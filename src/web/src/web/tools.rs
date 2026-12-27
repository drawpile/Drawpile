// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, ExportFormat};
use crate::{
    document::{Blend, Layer, LayerChange, MAX_LAYERS},
    drawing::SIDE,
    raster::{Raster, Rect},
    session::Command,
};
use gpui::{Context, Div, Stateful, div, prelude::*, px, rgb};
use wasm_bindgen::prelude::*;
use web_sys::{Blob, BlobPropertyBag, HtmlAnchorElement, HtmlInputElement, Url};

pub fn random_id() -> u64 {
    let mut bytes = [0; 8];
    web_sys::window()
        .unwrap()
        .crypto()
        .unwrap()
        .get_random_values_with_u8_array(&mut bytes)
        .unwrap();
    u64::from_le_bytes(bytes).max(1)
}

pub fn button(id: &'static str, active: bool) -> Stateful<Div> {
    div()
        .id(id)
        .px_2()
        .py_1()
        .rounded_md()
        .cursor_pointer()
        .bg(rgb(if active { 0x315c9e } else { 0x2b2f37 }))
        .hover(move |style| style.bg(rgb(if active { 0x3769b6 } else { 0x3a414b })))
        .text_color(rgb(0xffffff))
        .child(id)
}

impl Blend {
    fn label(self) -> &'static str {
        match self {
            Self::Normal => "Normal",
            Self::Multiply => "Multiply",
            Self::Screen => "Screen",
            Self::Overlay => "Overlay",
            Self::Darken => "Darken",
            Self::Lighten => "Lighten",
            Self::Add => "Add",
            Self::Subtract => "Subtract",
            Self::Difference => "Difference",
            Self::HardLight => "Hard light",
            Self::PinLight => "Pin light",
        }
    }
}

impl Board {
    fn blend_picker(layer: &Layer, cx: &mut Context<Self>) -> Stateful<Div> {
        use Blend::*;
        let id = layer.id;
        let current = layer.blend;
        let mut menu = div()
            .id("layer-blend-picker")
            .flex()
            .flex_col()
            .gap_1()
            .flex_none();
        for pair in [
            [Some(Normal), Some(Multiply)],
            [Some(Screen), Some(Overlay)],
            [Some(Darken), Some(Lighten)],
            [Some(Add), Some(Subtract)],
            [Some(HardLight), Some(PinLight)],
            [Some(Difference), None],
        ] {
            let mut row = div().flex().gap_1().h(px(26.));
            for mode in pair {
                let label = mode.map_or("Cancel", Blend::label);
                row = row.child(
                    button(label, mode == Some(current))
                        .text_xs()
                        .px_1()
                        .flex_1()
                        .min_w_0()
                        .truncate()
                        .on_click(cx.listener(move |board, _, _, cx| {
                            board.blend_menu = None;
                            if let Some(blend) = mode
                                && blend != current
                                && board.active == id
                                && board.owns(id)
                            {
                                board.action(
                                    Command::ChangeLayer(id, LayerChange::Blend(blend)),
                                    cx,
                                );
                            }
                            cx.notify();
                        })),
                );
            }
            menu = menu.child(row);
        }
        menu
    }

    pub fn owns(&self, id: u64) -> bool {
        self.session
            .drawing
            .layer(id)
            .is_some_and(|layer| self.owns_layer(layer))
    }

    pub fn owns_layer(&self, layer: &Layer) -> bool {
        self.connection
            .as_ref()
            .is_none_or(|conn| layer.owned_by(self.session.client(), conn.base_owner))
    }

    pub fn filter_layers(&self) -> bool {
        self.connection.is_some()
            && self
                .mine_only
                .unwrap_or_else(|| self.session.drawing.layers.len() > 32 && self.owns(self.active))
    }

    pub(super) fn select_owned_layer(&mut self) -> bool {
        if self.owns(self.active) {
            return true;
        }
        let Some(layer) = self
            .session
            .drawing
            .layers
            .iter()
            .rev()
            .find(|layer| self.owns_layer(layer))
        else {
            return false;
        };
        self.active = layer.id;
        true
    }

    pub fn ensure_edit_layer(&mut self, cx: &mut Context<Self>) -> bool {
        // Input can arrive before the next render. Only allocate a layer
        // once the initial sync has established that none belongs to us.
        if self
            .connection
            .as_ref()
            .is_some_and(|conn| !conn.initial_sync_complete)
        {
            return false;
        }
        if !self.select_owned_layer() {
            if self.session.client() == 0 || self.session.drawing.layers.len() >= MAX_LAYERS {
                return false;
            }
            let id = random_id();
            self.action(Command::AddLayer(id), cx);
            self.active = id;
        }
        self.session
            .drawing
            .layer(self.active)
            .is_some_and(|layer| layer.visible && !layer.locked)
    }

    pub fn action(&mut self, command: Command, cx: &mut Context<Self>) {
        if self.connection.is_some() && self.session.client() == 0 {
            return;
        }
        let merged = match &command {
            Command::ChangeLayer(id, LayerChange::MergeDown(below)) => Some((*id, *below)),
            _ => None,
        };
        self.session.enqueue(command, &mut self.dirty);
        if let Some((id, below)) = merged
            && self.session.drawing.layer(id).is_none()
        {
            self.active = below;
        }
        self.flush(cx);
        cx.notify();
    }

    pub(super) fn confirmed_action(&mut self, command: Command, cx: &mut Context<Self>) {
        if matches!(
            command,
            Command::Raster(_, Raster::Delete(_)) | Command::Clear
        ) {
            self.view.selection = None;
        }
        self.action(command, cx);
    }

    pub fn edit(&mut self, redo: bool, cx: &mut Context<Self>) {
        if self.pointer.is_none() && self.session.can_edit(redo) {
            self.action(if redo { Command::Redo } else { Command::Undo }, cx);
        }
    }

    pub fn select_color(&mut self, color: [u8; 3], cx: &mut Context<Self>) {
        self.hsv = crate::hsv::Hsv::from_rgb(color, self.hsv);
        self.use_color(color, cx);
    }

    pub fn use_color(&mut self, color: [u8; 3], cx: &mut Context<Self>) {
        self.brush.color = color;
        self.brush.erase = false;
        if matches!(
            self.view.tool,
            super::Tool::Fill
                | super::Tool::Line
                | super::Tool::Rectangle
                | super::Tool::Ellipse
                | super::Tool::Gradient
        ) {
            cx.notify();
        } else {
            self.set_tool(super::Tool::Draw, cx);
        }
    }
}

impl Board {
    fn choose_color(&mut self, color: u32, _cx: &mut Context<Self>) {
        if let Some((input, _)) = &self.picker {
            input.set_value(&format!("#{color:06x}"));
            input.click();
        }
    }

    pub(super) fn open_file(&mut self, _cx: &mut Context<Self>) {
        if let Some((input, _)) = &self.project_picker {
            input.click();
        }
    }

    pub(super) fn export_file(&self, format: ExportFormat, _cx: &mut Context<Self>) {
        if matches!(format, ExportFormat::Project) {
            let mut pages = self.session.project_pages(false);
            if pages.empty() {
                Self::save_project(&self.session);
            } else {
                let snapshot = self.session.export_snapshot();
                wasm_bindgen_futures::spawn_local(async move {
                    loop {
                        if pages.restore().await.is_none() {
                            let _ = web_sys::window().unwrap().alert_with_message(
                                "History unavailable. Rejoin the room before exporting this project.",
                            );
                            break;
                        }
                        pages = snapshot.project_pages(false);
                        if pages.empty() {
                            Self::save_project(&snapshot);
                            break;
                        }
                    }
                    snapshot.release_export();
                });
            }
        } else {
            super::image_worker::save(&self.session.drawing, format);
        }
    }

    fn confirm_action(&mut self, message: &'static str, command: Command, cx: &mut Context<Self>) {
        if web_sys::window()
            .unwrap()
            .confirm_with_message(message)
            .unwrap_or(false)
        {
            self.confirmed_action(command, cx);
        }
    }

    fn rename_layer(&mut self, id: u64, name: &str, cx: &mut Context<Self>) {
        let Ok(Some(value)) = web_sys::window()
            .unwrap()
            .prompt_with_message_and_default("Layer name", name)
        else {
            return;
        };
        let command = Command::Rename(id, value.trim().to_string());
        if command.valid() {
            self.action(command, cx);
        }
    }

    fn share(&self, _cx: &mut Context<Self>) {
        let window = web_sys::window().unwrap();
        if let Ok(href) = window.location().href()
            && let Ok(url) = web_sys::Url::new(&href)
        {
            // Each participant chooses the renderer for their own device.
            url.search_params().delete("renderer");
            let _ = window.prompt_with_message_and_default(
                "Copy this link to invite someone to draw in this room",
                &url.href(),
            );
        }
    }

    pub fn install_picker(&mut self, cx: &mut Context<Self>) {
        let document = web_sys::window().unwrap().document().unwrap();
        let input: HtmlInputElement = document.create_element("input").unwrap().unchecked_into();
        input.set_type("color");
        input.set_id("brush-color");
        input.set_hidden(true);
        document.body().unwrap().append_child(&input).unwrap();
        let mut app = cx.to_async();
        let board = cx.weak_entity();
        let picker = input.clone();
        let change = Closure::<dyn FnMut()>::new(move || {
            let value = picker.value();
            if let Ok(rgb) = u32::from_str_radix(value.trim_start_matches('#'), 16) {
                let [_, r, g, b] = rgb.to_be_bytes();
                let _ = board.update(&mut app, |board, cx| board.select_color([r, g, b], cx));
            }
        });
        input.set_oninput(Some(change.as_ref().unchecked_ref()));
        self.picker = Some((input, change));
    }

    pub fn install_project_picker(&mut self, cx: &mut Context<Self>) {
        let document = web_sys::window().unwrap().document().unwrap();
        let input: HtmlInputElement = document.create_element("input").unwrap().unchecked_into();
        input.set_type("file");
        input.set_accept(
            ".dpr,.png,.jpg,.jpeg,.webp,image/png,image/jpeg,image/webp,application/json",
        );
        input.set_id("project-file");
        input.set_hidden(true);
        document.body().unwrap().append_child(&input).unwrap();
        let app = cx.to_async();
        let board = cx.weak_entity();
        let picker = input.clone();
        let change = Closure::<dyn FnMut()>::new(move || {
            let Some(file) = picker.files().and_then(|files| files.get(0)) else {
                return;
            };
            picker.set_value("");
            let mut app = app.clone();
            let board = board.clone();
            wasm_bindgen_futures::spawn_local(async move {
                let window = web_sys::window().unwrap();
                let document = window.document().unwrap();
                let body = document.body().unwrap();
                if body.has_attribute("data-loading") {
                    return;
                }
                let _ = body.set_attribute("data-loading", "");
                let status = document.get_element_by_id("load-status").unwrap();
                status.set_text_content(Some("Opening…"));
                let cancelled = || body.get_attribute("data-loading").as_deref() == Some("cancel");
                let project = read_project(file, &status, &cancelled).await;
                let stopped = cancelled();
                let _ = body.remove_attribute("data-loading");
                if stopped {
                    return;
                }
                let Some(project) = project else {
                    let _ = window.alert_with_message(
                        "Open a DPR or a still PNG, JPEG or WebP up to 2048 × 2048 (64 MiB limit).",
                    );
                    return;
                };
                let _ = board.update(&mut app, |board, cx| {
                    if board.connection.is_some() || board.pointer.is_some() {
                        return;
                    }
                    if !board.session.is_blank_local()
                        && !window
                            .confirm_with_message("Replace the current local drawing?")
                            .unwrap_or(false)
                    {
                        return;
                    }
                    board.dirty.extend(board.session.drawing.tile_ids());
                    board.session = project;
                    board.dirty.extend(board.session.drawing.tile_ids());
                    board.active = board.session.drawing.layers.last().unwrap().id;
                    board.view = Default::default();
                    cx.notify();
                });
            });
        });
        input.set_onchange(Some(change.as_ref().unchecked_ref()));
        self.project_picker = Some((input, change));
    }

    fn save_project(session: &crate::session::Replica) {
        let result = if session.use_paged_project() {
            session
                .encode_paged(
                    |size| js_sys::Uint8Array::new_with_length(size as u32),
                    |out, pos, bytes| {
                        out.subarray(pos as u32, (pos + bytes.len()) as u32)
                            .copy_from(bytes)
                    },
                )
                .ok_or_else(|| JsValue::from_str("DPR3 size limit exceeded"))
                .and_then(|data| download_array(&data, "application/octet-stream", "drawing.dpr"))
        } else {
            session
                .project()
                .map_err(|err| JsValue::from_str(&err.to_string()))
                .and_then(|data| {
                    let mime = if data.starts_with(b"DPR") {
                        "application/octet-stream"
                    } else {
                        "application/json"
                    };
                    download(&data, mime, "drawing.dpr")
                })
        };
        if result.is_err() {
            let _ = web_sys::window()
                .unwrap()
                .alert_with_message("Project export failed");
        }
    }
}

struct BrowserFile {
    data: js_sys::Uint8Array,
    position: u32,
}

impl std::io::Read for BrowserFile {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        let n = buf.len().min((self.data.length() - self.position) as usize);
        let end = self.position + n as u32;
        self.data
            .subarray(self.position, end)
            .copy_to(&mut buf[..n]);
        self.position = end;
        Ok(n)
    }
}

#[wasm_bindgen]
extern "C" {
    #[wasm_bindgen(js_namespace = window, js_name = drawpileYield)]
    pub(super) fn yield_to_browser() -> js_sys::Promise;
}

async fn read_project(
    file: web_sys::File,
    status: &web_sys::Element,
    cancelled: &impl Fn() -> bool,
) -> Option<crate::session::Replica> {
    use wasm_bindgen_futures::JsFuture;
    if file.size() > 64. * 1024. * 1024. {
        return None;
    }
    let buffer = JsFuture::from(file.array_buffer()).await.ok()?;
    if cancelled() {
        return None;
    }
    let src = js_sys::Uint8Array::new(&buffer);
    if src.subarray(0, 4).to_vec() != b"DPR3" {
        return crate::session::Replica::from_file(&src.to_vec());
    }
    let clock = web_sys::window()?.performance()?;
    let mut deadline = clock.now() + 7.;
    // Leave the file in the browser buffer. Only the compressed pages
    // retained by the drawing need a permanent copy in linear memory.
    let size = src.length() as u64;
    let mut crc = crc32fast::Hasher::new();
    let end = src.length() - 4;
    for start in (0..end).step_by(1024 * 1024) {
        let chunk = src.subarray(start, end.min(start + 1024 * 1024)).to_vec();
        crc.update(&chunk);
        if clock.now() >= deadline {
            JsFuture::from(yield_to_browser()).await.ok()?;
            if cancelled() {
                return None;
            }
            deadline = clock.now() + 7.;
        }
    }
    let mut expected = [0; 4];
    src.subarray(end, src.length()).copy_to(&mut expected);
    let mut reader = crate::session::project::ProjectReader::checked(
        BrowserFile {
            data: src,
            position: 0,
        },
        end as usize,
        expected,
        crc.finalize(),
    )?;
    let mut last = None;
    while reader.advance()? {
        if clock.now() < deadline {
            continue;
        }
        let progress = 100 - (100u64 * reader.remaining_bytes() as u64).div_ceil(size);
        if last != Some(progress) {
            status.set_text_content(Some(&format!("Opening… {progress}%")));
            last = Some(progress);
        }
        JsFuture::from(yield_to_browser()).await.ok()?;
        if cancelled() {
            return None;
        }
        deadline = clock.now() + 7.;
    }
    reader.finish()
}

fn download(data: &[u8], mime: &str, name: &str) -> Result<(), JsValue> {
    download_array(&js_sys::Uint8Array::from(data), mime, name)
}

pub(super) fn download_array(
    data: &js_sys::Uint8Array,
    mime: &str,
    name: &str,
) -> Result<(), JsValue> {
    let parts = js_sys::Array::new();
    parts.push(data);
    download_parts(&parts, mime, name)
}

pub(super) fn download_parts(parts: &js_sys::Array, mime: &str, name: &str) -> Result<(), JsValue> {
    let window = web_sys::window().unwrap();
    let options = BlobPropertyBag::new();
    options.set_type(mime);
    let blob = Blob::new_with_u8_array_sequence_and_options(parts, &options)?;
    let url = Url::create_object_url_with_blob(&blob)?;
    let link: HtmlAnchorElement = window
        .document()
        .unwrap()
        .create_element("a")?
        .unchecked_into();
    link.set_href(&url);
    link.set_download(name);
    link.click();
    let release = Closure::once_into_js(move || {
        let _ = Url::revoke_object_url(&url);
    });
    window.set_timeout_with_callback_and_timeout_and_arguments_0(release.unchecked_ref(), 1000)?;
    Ok(())
}

impl Board {
    pub fn swatches(&self, cx: &mut Context<Self>) -> Div {
        let color = u32::from_be_bytes([
            0,
            self.brush.color[0],
            self.brush.color[1],
            self.brush.color[2],
        ]);
        let mut tools = div().flex().items_center().justify_between().child(
            div()
                .id("color")
                .cursor_pointer()
                .size(px(24.))
                .rounded_md()
                .border_1()
                .border_color(rgb(0x87929d))
                .bg(rgb(color))
                .on_click(cx.listener(move |board, _, _, cx| board.choose_color(color, cx))),
        );
        for (i, color) in [0x141414, 0xe65050, 0xf3b53e, 0x2aaf87, 0x2870df, 0x8b55cb]
            .into_iter()
            .enumerate()
        {
            let [_, r, g, b] = u32::to_be_bytes(color);
            tools = tools.child(
                div()
                    .id(("swatch", i))
                    .size(px(16.))
                    .rounded_full()
                    .bg(rgb(color))
                    .cursor_pointer()
                    .on_click(
                        cx.listener(move |board, _, _, cx| board.select_color([r, g, b], cx)),
                    ),
            );
        }
        tools
    }

    pub fn toolbar(&self, window: &gpui::Window, cx: &mut Context<Self>) -> Div {
        let zoom =
            (self.view.bounds(window).size.width / px(crate::drawing::SIDE as f32) * 100.).round();
        div()
            .flex()
            .flex_wrap()
            .items_center()
            .px_2()
            .gap_1()
            .text_sm()
            .h(super::toolbar_height(window))
            .bg(rgb(0x24272e))
            .border_b_1()
            .border_color(rgb(0x393d47))
            .when(self.connection.is_none(), |bar| {
                bar.child(
                    button("Open", false)
                        .on_click(cx.listener(|board, _, _, cx| board.open_file(cx))),
                )
            })
            .child(button("Save", false).on_click(
                cx.listener(|board, _, _, cx| board.export_file(ExportFormat::Project, cx)),
            ))
            .child(
                button("PNG", false).on_click(
                    cx.listener(|board, _, _, cx| board.export_file(ExportFormat::Png, cx)),
                ),
            )
            .child(div().w(px(1.)).h(px(18.)).bg(rgb(0x434852)).mx_1())
            .child(
                button("Undo", false)
                    .opacity(if self.session.can_edit(false) {
                        1.
                    } else {
                        0.4
                    })
                    .on_click(cx.listener(|board, _, _, cx| board.edit(false, cx))),
            )
            .child(
                button("Redo", false)
                    .opacity(if self.session.can_edit(true) { 1. } else { 0.4 })
                    .on_click(cx.listener(|board, _, _, cx| board.edit(true, cx))),
            )
            .child(div().w(px(1.)).h(px(18.)).bg(rgb(0x434852)).mx_1())
            .child(
                button("−", false).on_click(cx.listener(|board, _, window, cx| {
                    board.view.zoom_at(window, 0.8, None);
                    cx.notify();
                })),
            )
            .child(
                button("Fit", false).on_click(cx.listener(|board, _, _, cx| {
                    board.view.reset_zoom();
                    cx.notify();
                })),
            )
            .child(
                button("+", false).on_click(cx.listener(|board, _, window, cx| {
                    board.view.zoom_at(window, 1.25, None);
                    cx.notify();
                })),
            )
            .child(
                div()
                    .id("actual-size")
                    .cursor_pointer()
                    .hover(|s| s.bg(rgb(0x39404c)))
                    .rounded_sm()
                    .text_color(rgb(0xb8c3d3))
                    .text_center()
                    .w(px(48.))
                    .child(format!("{zoom:.0}%"))
                    .on_click(cx.listener(|board, _, window, cx| {
                        board.view.actual_size(window);
                        cx.notify();
                    })),
            )
            .child(
                button("Clear", false).on_click(cx.listener(|board, _, _, cx| {
                    if board.connection.is_some() {
                        if !board.owns(board.active) {
                            return;
                        }
                        let rect = Rect {
                            x: 0,
                            y: 0,
                            w: SIDE,
                            h: SIDE,
                        };
                        board.confirm_action(
                            "Clear your selected layer?",
                            Command::Raster(board.active, Raster::Delete(rect)),
                            cx,
                        );
                    } else {
                        board.confirmed_action(Command::Clear, cx);
                    }
                })),
            )
            .child(button("Export…", false).on_click(cx.listener(|b, _, _, cx| b.show_export(cx))))
            .child(div().flex_1())
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_2()
                    .px_2()
                    .text_color(rgb(0xc6ceda))
                    .child(div().size(px(7.)).rounded_full().bg(rgb(
                        match self.status().as_str() {
                            "Local" => 0x9ba7bb,
                            "Connected" => 0x48d8a0,
                            _ => 0xffbd5c,
                        },
                    )))
                    .child(self.status()),
            )
            .when(self.connection.is_some(), |bar| {
                bar.child(
                    button("Share", true).on_click(cx.listener(|board, _, _, cx| board.share(cx))),
                )
            })
    }

    fn layer_row(
        &self,
        layer: &Layer,
        window: &gpui::Window,
        cx: &mut Context<Self>,
    ) -> Stateful<Div> {
        let id = layer.id;
        let visible = layer.visible;
        let own = self.owns_layer(layer);
        let selected = own && self.active == id;
        let mode = layer.blend.label();
        let compact = window.viewport_size().width < px(680.);
        let image = self
            .thumbnails
            .get(&id)
            .and_then(|thumb| thumb.image.clone());
        div()
            .id(("layer", id as usize))
            .flex()
            .items_center()
            .gap_2()
            .px_1()
            .py_1()
            .flex_none()
            .rounded_sm()
            .when(own, |row| row.cursor_pointer())
            .border_l_2()
            .border_color(rgb(if selected { 0x71a6ff } else { 0x373c46 }))
            .bg(rgb(if selected { 0x2c4771 } else { 0x2c3039 }))
            .hover(|style| style.bg(rgb(if selected { 0x34517f } else { 0x383d47 })))
            .child(
                div()
                    .id("visibility")
                    .flex_none()
                    .text_xs()
                    .text_color(rgb(if visible { 0xdce6f5 } else { 0x9099a6 }))
                    .child(if !own {
                        "View"
                    } else if visible {
                        "Hide"
                    } else {
                        "Show"
                    })
                    .on_click(cx.listener(move |board, _, _, cx| {
                        cx.stop_propagation();
                        if !own {
                            return;
                        }
                        board.action(Command::ChangeLayer(id, LayerChange::Visible(!visible)), cx);
                    })),
            )
            .child(
                gpui::canvas(
                    |_, _, _| (),
                    move |bounds, _, window, _| {
                        if let Some(image) = image {
                            let margin = bounds.size.width / super::thumbnails::SIZE as f32;
                            let _ = window.paint_image(
                                bounds,
                                bounds.dilate(margin),
                                gpui::Corners::default(),
                                image,
                                0,
                                false,
                            );
                        }
                    },
                )
                .size(if compact || window.viewport_size().width < px(1000.) {
                    px(28.)
                } else {
                    px(36.)
                })
                .flex_none(),
            )
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    .flex()
                    .flex_col()
                    .child(div().truncate().child(layer.name.clone()))
                    .child(
                        div()
                            .text_xs()
                            .truncate()
                            .text_color(rgb(0xb7c4d7))
                            .child(format!(
                                "{}% {mode}{}",
                                layer.opacity,
                                if !own {
                                    " · Read only"
                                } else if layer.locked {
                                    " · Locked"
                                } else {
                                    ""
                                }
                            )),
                    ),
            )
            .on_click(cx.listener(move |board, _, _, cx| {
                if !own {
                    return;
                }
                board.blend_menu = None;
                board.active = id;
                cx.notify();
            }))
    }

    pub fn layer_panel(&self, window: &gpui::Window, cx: &mut Context<Self>) -> Stateful<Div> {
        let layers = &self.session.drawing.layers;
        let active = self.active;
        let compact = window.viewport_size().width < px(680.);
        let width = super::panel_widths(window).1;
        let mine = self.filter_layers();
        let visible_count = if mine {
            layers.iter().filter(|layer| self.owns_layer(layer)).count()
        } else {
            layers.len()
        };
        let title = if width < px(182.) {
            "Layers".to_string()
        } else if mine {
            format!("Layers {visible_count}/{}", layers.len())
        } else {
            format!("Layers {}", layers.len())
        };
        let pin = window.viewport_size().height > if compact { px(710.) } else { px(375.) };
        let mut panel = div()
            .id("layers")
            .absolute()
            .right(px(0.))
            .top(if compact {
                (window.viewport_size().height + super::toolbar_height(window)) / 2.
            } else {
                super::toolbar_height(window)
            })
            .bottom(px(0.))
            .bg(rgb(0x22252c))
            .border_l_1()
            .border_color(rgb(0x383e48))
            .when(compact, |panel| panel.border_t_1())
            .w(width)
            .flex()
            .flex_col()
            .gap_1()
            .px_2()
            .py_2()
            .when(!pin, |el| el.overflow_y_scroll())
            .text_sm()
            .text_color(rgb(0xdde3ea))
            .child(
                div()
                    .flex()
                    .flex_none()
                    .flex_wrap()
                    .items_center()
                    .justify_between()
                    .child(div().text_sm().child(title))
                    .when(self.connection.is_some(), |header| {
                        header.child(button("Mine", mine).text_xs().px_1().on_click(cx.listener(
                            move |board, _, _, cx| {
                                board.mine_only = Some(!mine);
                                cx.notify();
                            },
                        )))
                    })
                    .child(
                        button("Add", false)
                            .opacity(if layers.len() < MAX_LAYERS { 1. } else { 0.4 })
                            .on_click(cx.listener(|board, _, _, cx| {
                                if board.session.drawing.layers.len() < MAX_LAYERS {
                                    let id = random_id();
                                    board.action(Command::AddLayer(id), cx);
                                    board.active = id;
                                }
                            })),
                    ),
            );
        let virtualized = pin && visible_count > 32;
        let mut rows = div()
            .id(if mine { "my-layers" } else { "all-layers" })
            .flex()
            .flex_col()
            .gap_1()
            .pt_1()
            .when(pin, |el| el.flex_1().min_h_0())
            .when(pin && !virtualized, |el| el.overflow_y_scroll());
        if virtualized {
            // Spectators see all layers. Lay out and paint only visible
            // rows, while the selected layer's controls remain pinned.
            let indices: Vec<_> = layers
                .iter()
                .enumerate()
                .rev()
                .filter(|(_, layer)| !mine || self.owns_layer(layer))
                .map(|(index, _)| index)
                .collect();
            rows = rows.child(
                gpui::uniform_list(
                    "visible-layer-rows",
                    indices.len(),
                    cx.processor(move |board, range: std::ops::Range<usize>, window, cx| {
                        range
                            .filter_map(|row| {
                                let layer = board.session.drawing.layers.get(*indices.get(row)?)?;
                                Some(div().pb_1().child(board.layer_row(layer, window, cx)))
                            })
                            .collect()
                    }),
                )
                .flex_1()
                .min_h_0()
                .w_full(),
            );
        }
        if visible_count == 0 {
            rows = rows.child(
                div()
                    .text_xs()
                    .text_color(rgb(0xb7c4d7))
                    .child("Draw to create your first layer."),
            );
        }
        for (index, layer) in layers.iter().enumerate().rev() {
            let id = layer.id;
            let own = self.owns_layer(layer);
            if mine && !own {
                continue;
            }
            let selected = own && active == id;
            let mode = layer.blend.label();
            if !virtualized {
                rows = rows.child(self.layer_row(layer, window, cx));
            }
            if selected {
                if self.blend_menu == Some(id) {
                    panel = panel.child(Self::blend_picker(layer, cx));
                    continue;
                }
                let opacity = layer.opacity;
                let locked = layer.locked;
                let name = layer.name.clone();
                let below = index.checked_sub(1).map(|i| layers[i].id);
                let can_merge = index > 0
                    && layers[index - 1..=index].iter().all(|layer| {
                        self.owns_layer(layer)
                            && layer.visible
                            && !layer.locked
                            && layer.blend == Blend::Normal
                    });
                let control =
                    |label| button(label, false).when(width < px(200.), |b| b.text_xs().px_1());
                let action = |name: &'static str, change: LayerChange, cx: &mut Context<Self>| {
                    control(name).on_click(cx.listener(move |board, _, _, cx| {
                        board.action(Command::ChangeLayer(id, change), cx);
                    }))
                };
                panel = panel
                    .child(
                        div()
                            .flex()
                            .flex_wrap()
                            .items_center()
                            .justify_between()
                            .child(action("Up", LayerChange::Move(true), cx))
                            .child(action("Down", LayerChange::Move(false), cx))
                            .child(
                                control("Delete")
                                    .opacity(if layers.len() > 1 && !locked { 1. } else { 0.4 })
                                    .on_click(cx.listener(move |board, _, _, cx| {
                                        if !locked && board.session.drawing.layers.len() > 1
                                        {
                                            board.confirm_action("Delete this layer for everyone?",
                                                Command::ChangeLayer(id, LayerChange::Remove),
                                                cx,
                                            );
                                        }
                                    })),
                            ),
                    )
                    .child(
                        div()
                            .flex()
                            .flex_wrap()
                            .items_center()
                            .justify_between()
                            .child(action(
                                "−10",
                                LayerChange::Opacity(opacity.saturating_sub(10)),
                                cx,
                            ))
                            .child(format!("{opacity}%"))
                            .child(action(
                                "+10",
                                LayerChange::Opacity((opacity + 10).min(100)),
                                cx,
                            )),
                    )
                    .child(div().flex().flex_wrap().items_center().justify_between()
                        .child(action(if locked { "Unlock" } else { "Lock" }, LayerChange::Lock(!locked), cx))
                        .child(div().id("active-blend").child(control(mode).flex().gap_1().items_center().child(super::icons::chevron_down()).on_click(cx.listener(move |board, _, _, cx| {
                            board.blend_menu = Some(id);
                            cx.notify();
                        })))))
                    .child(div().flex().flex_wrap().items_center().justify_between()
                        .child(control("Rename").on_click(cx.listener(move |board, _, _, cx| {
                            board.rename_layer(id, &name, cx);
                        })))
                        .child(control("Copy").opacity(if layers.len() < MAX_LAYERS { 1. } else { 0.4 })
                            .on_click(cx.listener(move |board, _, _, cx| {
                                if board.session.drawing.layers.len() < MAX_LAYERS {
                                    let copy = random_id();
                                    board.action(Command::ChangeLayer(id, LayerChange::Duplicate(copy)), cx);
                                    board.active = copy;
                                }
                            })))
                        .child(control("Merge").opacity(if can_merge { 1. } else { 0.4 })
                            .on_click(cx.listener(move |board, _, _, cx| {
                                if !can_merge { return; }
                                let Some(below) = below else { return };
                                board.confirm_action(
                                    "Merge with the layer below? Undo history for both layers will be cleared.",
                                    Command::ChangeLayer(id, LayerChange::MergeDown(below)), cx);
                            }))));
            }
        }
        panel.child(rows)
    }
}
