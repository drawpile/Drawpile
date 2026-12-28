// SPDX-License-Identifier: GPL-3.0-or-later
mod brush;
mod bucket;
mod cache;
mod editor;
mod export;
mod gradient;
mod image_worker;
use export::{ExportFormat, ExportOptions};
mod icons;
mod network;
mod picker;
mod thumbnails;
mod tools;
use crate::drawing::{Brush, SIDE, Sample, TILE, TileId};
use crate::session::{Command, Replica};
use editor::{Tool, View};
use gpui::{
    App, Bounds, Context, Pixels, RenderImage, Window, WindowOptions, canvas, div, point,
    prelude::*, px, rgb, size,
};
use image::{Frame, RgbaImage};
use network::Connection;
use std::{
    collections::{BTreeMap, BTreeSet},
    sync::Arc,
};
use tools::button;
use wasm_bindgen::prelude::*;
use web_sys::PointerEvent;

#[derive(Default)]
struct Board {
    session: Replica,
    connection: Option<Connection>,
    brush: Brush,
    pen: crate::stabilizer::Input,
    gradient: gradient::Settings,
    export: ExportOptions,
    pointer: Option<i32>,
    raw_pen: Option<f64>,
    fast_ink: bool,
    dirty: BTreeSet<TileId>,
    images: BTreeMap<TileId, (u16, gpui_renderer_wgpu::CanvasImage)>,
    thumbnails: BTreeMap<u64, thumbnails::Thumbnail>,
    hue_ring: Option<Arc<RenderImage>>,
    input: Option<Closure<dyn FnMut(PointerEvent)>>,
    ready: bool,
    tile_pixels: u32,
    painting: bool,
    last_block: Option<TileId>,
    filter: crate::resample::TileFilter,
    active: u64,
    mine_only: Option<bool>,
    blend_menu: Option<u64>,
    keyboard: Option<Closure<dyn FnMut(web_sys::KeyboardEvent)>>,
    picker: Option<(web_sys::HtmlInputElement, Closure<dyn FnMut()>)>,
    hsv: crate::hsv::Hsv,
    color_drag: Option<(i32, picker::Channel)>,
    project_picker: Option<(web_sys::HtmlInputElement, Closure<dyn FnMut()>)>,
    view: View,
    wheel: Option<Closure<dyn FnMut(web_sys::WheelEvent)>>,
    keyup: Option<Closure<dyn FnMut(web_sys::KeyboardEvent)>>,
}

const RAIL: Pixels = px(48.);
const BLOCK: u32 = 4;

fn block_bounds(origin: gpui::Point<Pixels>, side: Pixels, (x, y): TileId) -> Bounds<Pixels> {
    Bounds {
        origin: origin + point(side * x as f32, side * y as f32),
        size: size(side, side),
    }
}

fn panel_widths(window: &Window) -> (Pixels, Pixels) {
    let width = f32::from(window.viewport_size().width);
    if width < 680. {
        let dock = px((width * 0.43).clamp(124., 194.));
        return (dock, dock);
    }
    (
        px((width * 0.172).round().clamp(146., 256.)),
        px((width * 0.178).round().clamp(158., 268.)),
    )
}

fn workspace(window: &Window) -> Bounds<Pixels> {
    let viewport = window.viewport_size();
    let (settings, layers) = panel_widths(window);
    let dock = if viewport.width < px(680.) {
        layers
    } else {
        settings + layers
    };
    let top = toolbar_height(window);
    Bounds {
        origin: point(RAIL, top),
        size: size(
            (viewport.width - RAIL - dock).max(px(1.)),
            (viewport.height - top).max(px(1.)),
        ),
    }
}

fn toolbar_height(window: &Window) -> Pixels {
    let width = window.viewport_size().width;
    if width >= px(680.) {
        px(44.)
    } else if width >= px(380.) {
        px(76.)
    } else {
        px(110.)
    }
}

fn paper(window: &Window) -> Bounds<Pixels> {
    let area = workspace(window);
    let side = (area.size.height.min(area.size.width) - px(48.)).max(px(1.));
    Bounds {
        origin: area.origin
            + point(
                (area.size.width - side) / 2.,
                (area.size.height - side) / 2.,
            ),
        size: size(side, side),
    }
}

impl Board {
    fn shortcut(
        &mut self,
        key: &str,
        ctrl: bool,
        shift: bool,
        window: &Window,
        cx: &mut Context<Self>,
    ) -> bool {
        if self.export.open {
            return self.export_key(key, cx);
        }
        if key == "escape" && self.blend_menu.take().is_some() {
            cx.notify();
            return true;
        }
        match (ctrl, key) {
            (true, "s") => self.export_file(
                if shift {
                    ExportFormat::Png
                } else {
                    ExportFormat::Project
                },
                cx,
            ),
            (true, "o") if self.connection.is_none() => self.open_file(cx),
            (false, "p") => self.show_export(cx),
            (true, "0" | "=" | "+" | "-") | (false, "1") => {
                // Keep pointer coordinates stable until an edit is finished.
                if self.pointer.is_none() && self.view.drag.is_none() {
                    match key {
                        "0" => self.view.reset_zoom(),
                        "1" => self.view.actual_size(window),
                        "-" => self.view.zoom_at(window, 0.8, None),
                        _ => self.view.zoom_at(window, 1.25, None),
                    }
                    cx.notify();
                }
            }
            (true, "a" | "d") if !shift => self.select_canvas(key == "a", cx),
            (true, "c" | "x") => self.copy_selection(key == "x", cx),
            (true, "v") => self.paste_selection(cx),
            (true, "z" | "y") => self.edit(key == "y" || shift, cx),
            (false, " " | "space") => self.view.space = true,
            (false, "escape") => self.set_tool(Tool::Draw, cx),
            (false, "delete") => self.delete_selection(cx),
            (false, "h" | "v") if self.view.selection.is_some() => {
                self.flip_selection(key == "v", cx)
            }
            (false, "[" | "]") if self.pointer.is_none() => {
                if self.view.tool == Tool::Fill {
                    self.adjust_tolerance(if key == "[" { -1 } else { 1 }, cx);
                    return true;
                }
                let delta = if key == "[" { -1. } else { 1. };
                self.brush.diameter = (self.brush.diameter + delta).clamp(1., 128.);
                cx.notify();
            }
            (false, "f") if self.pointer.is_none() => {
                self.view.fill.similar = shift;
                self.set_tool(Tool::Fill, cx);
            }
            (false, "g") if self.pointer.is_none() => {
                self.gradient.radial = shift;
                self.set_tool(Tool::Gradient, cx);
            }
            (false, "x") if self.view.tool == Tool::Gradient => self.swap_stops(cx),
            (false, "i") => self.set_tool(Tool::Pick, cx),
            (false, "s") => self.set_tool(Tool::Select, cx),
            (false, "u" | "r" | "o" | "b" | "e") => {
                self.brush.erase = key == "e";
                self.set_tool(
                    match key {
                        "u" => Tool::Line,
                        "r" => Tool::Rectangle,
                        "o" => Tool::Ellipse,
                        _ => Tool::Draw,
                    },
                    cx,
                );
            }
            (false, _) => return self.nudge_selection(key, shift, cx),
            _ => return false,
        }
        true
    }

    fn sample(&mut self, event: &PointerEvent, bounds: Bounds<Pixels>) -> bool {
        let scale = SIDE as f32 / f32::from(bounds.size.width);
        let (x, y) = brush::position(event);
        let x = (x - f32::from(bounds.origin.x)) * scale;
        let y = (y - f32::from(bounds.origin.y)) * scale;
        let sample = Sample {
            x: x.clamp(0., SIDE as f32),
            y: y.clamp(0., SIDE as f32),
            pressure: if event.pointer_type() == "mouse" {
                1.
            } else {
                event.pressure()
            },
        };
        let mut brush = self.brush;
        brush.erase |= event.buttons() & 32 != 0;
        let Some(sample) = self
            .pen
            .push(self.active, brush, sample, event.time_stamp())
        else {
            return false;
        };
        self.session.enqueue(
            Command::LayerPoint(self.active, brush, sample),
            &mut self.dirty,
        );
        true
    }

    fn set_fast_ink(&mut self, fast: bool) {
        if self.fast_ink == fast {
            return;
        }
        self.fast_ink = fast;
        if let Some(body) = web_sys::window()
            .and_then(|w| w.document())
            .and_then(|d| d.body())
        {
            if fast {
                let _ = body.set_attribute("data-fast-ink", "");
            } else {
                let _ = body.remove_attribute("data-fast-ink");
            }
        }
    }

    fn pointer(&mut self, event: PointerEvent, window: &Window, cx: &mut Context<Self>) {
        if self.export.open {
            return;
        }
        let kind = event.type_();
        if kind == "pointerrawupdate" {
            if self.pointer != Some(event.pointer_id())
                || event.pointer_type() != "pen"
                || event.buttons() == 0
                || self.view.drag.is_some()
            {
                return;
            }
            // Chrome can delay pointermove until the next frame. Once raw
            // samples arrive they already cover its coalesced ink positions.
            let now = event.time_stamp();
            if let Some(previous) = self.raw_pen.replace(now) {
                self.set_fast_ink((0.0..12.0).contains(&(now - previous)));
            }
        } else if kind == "pointermove"
            && self.raw_pen.is_some()
            && self.pointer == Some(event.pointer_id())
            && event.buttons() != 0
        {
            return;
        }
        if self.pick_color(&event, window, cx) {
            return;
        }
        let bounds = self.view.bounds(window);
        if kind == "pointerdown"
            && self.pointer.is_none()
            && matches!(event.button(), 0 | 1 | 5)
            && workspace(window).contains(&point(
                px(event.client_x() as f32),
                px(event.client_y() as f32),
            ))
            && bounds.contains(&point(
                px(event.client_x() as f32),
                px(event.client_y() as f32),
            ))
        {
            let viewing = matches!(self.view.tool, Tool::Pan | Tool::Pick)
                || self.view.space
                || event.button() == 1;
            // The bucket checks its selection before creating an owned layer.
            if !viewing && self.view.tool != Tool::Fill && !self.ensure_edit_layer(cx) {
                return;
            }
            if self.start_tool(&event, bounds, cx) {
                return;
            }
            self.pointer = Some(event.pointer_id());
            if let Some(canvas) = event
                .target()
                .and_then(|t| t.dyn_into::<web_sys::Element>().ok())
            {
                let _ = canvas.set_pointer_capture(event.pointer_id());
                // Limit high frequency events to the lifetime of a pen stroke.
                if event.pointer_type() == "pen"
                    && let Some(input) = &self.input
                {
                    let _ = canvas.add_event_listener_with_callback_and_bool(
                        "pointerrawupdate",
                        input.as_ref().unchecked_ref(),
                        true,
                    );
                }
            }
        }
        if self.pointer != Some(event.pointer_id()) {
            return;
        }
        if self.view.drag.is_some() {
            self.drag_tool(&event, window, cx);
            return;
        }
        if kind == "pointerup"
            || kind == "pointercancel"
            || kind == "lostpointercapture"
            || event.buttons() == 0
        {
            self.pointer = None;
            self.raw_pen = None;
            self.set_fast_ink(false);
            if event.pointer_type() == "pen"
                && let (Some(canvas), Some(input)) = (event.current_target(), &self.input)
            {
                let _ = canvas.remove_event_listener_with_callback_and_bool(
                    "pointerrawupdate",
                    input.as_ref().unchecked_ref(),
                    true,
                );
            }
            self.pen.end(kind == "pointerup", |layer, brush, point| {
                self.session
                    .enqueue(Command::LayerPoint(layer, brush, point), &mut self.dirty);
            });
            self.session.enqueue(Command::End, &mut self.dirty);
            self.flush(cx);
            cx.notify();
            return;
        }
        let changed = {
            let samples = (matches!(kind.as_str(), "pointermove" | "pointerrawupdate")
                && event.pointer_type() == "pen"
                && js_sys::Reflect::has(&event, &"getCoalescedEvents".into()).unwrap_or(false))
            .then(|| event.get_coalesced_events());
            if let Some(samples) = samples.filter(|samples| samples.length() > 0) {
                let mut changed = false;
                for sample in samples.iter() {
                    changed |= self.sample(sample.unchecked_ref(), bounds);
                }
                changed
            } else {
                self.sample(&event, bounds)
            }
        };
        if !changed {
            return;
        }
        if kind == "pointerdown" {
            self.flush(cx);
        } else {
            self.schedule_flush(cx);
        }
        cx.notify();
    }

    fn update_tiles(&mut self, window: &mut Window, tile_size: Pixels, visible: &BTreeSet<TileId>) {
        let pixels = (f32::from(tile_size) * window.scale_factor())
            .round()
            .max(1.) as u32;
        if pixels != self.tile_pixels {
            for (_, image) in std::mem::take(&mut self.images).into_values() {
                image.remove(window);
            }
            self.tile_pixels = pixels;
            self.filter.resize(pixels);
            self.dirty.extend(self.session.drawing.tile_ids());
        }
        // Keep document updates at 64px granularity, but upload a single image
        // per 4x4 block. Only the changed tiles need recompositing.
        let mut changed = BTreeMap::<(bool, TileId), Vec<TileId>>::new();
        // Offscreen edits remain dirty until the viewport reaches them.
        // They must not schedule endless redraws while the view stays still.
        self.dirty.retain(|&(x, y)| {
            let id = (x / BLOCK, y / BLOCK);
            if !visible.contains(&id) {
                return true;
            }
            // Continue after the last block. A stream of new changes on
            // the left must not starve dirty blocks on the right.
            let wrap = self.last_block.is_some_and(|last| id <= last);
            changed.entry((wrap, id)).or_default().push((x, y));
            false
        });
        let tile = pixels.min(TILE) as usize;
        let side = tile * BLOCK as usize + 2;
        let stride = side * 4;
        // Panning at high zoom must not gradually pin a full-resolution
        // canvas in both WASM and the atlas. Keep a small offscreen fringe.
        let spare = (2 * 1024 * 1024) / (side * stride);
        if self.images.len() > visible.len() + spare {
            let evict = self.images.len() - visible.len() - spare;
            for ((bx, by), (mask, image)) in self
                .images
                .extract_if(.., |id, _| !visible.contains(id))
                .take(evict)
            {
                image.remove(window);
                // Dirty edits that haven't been painted yet remain in the
                // set. Also reconstruct previously painted tiles on return.
                for bit in 0..BLOCK * BLOCK {
                    if mask & (1 << bit) != 0 {
                        self.dirty
                            .insert((bx * BLOCK + bit % BLOCK, by * BLOCK + bit / BLOCK));
                    }
                }
            }
        }
        let elapsed_ms = {
            let clock = web_sys::window().unwrap().performance().unwrap();
            let start = clock.now();
            move || clock.now() - start
        };
        // A large initial snapshot otherwise needs many partial presents.
        // Keep the smaller slice for active input and incremental edits.
        let budget_ms = if self.pointer.is_none() && changed.len() >= 16 {
            6.
        } else {
            4.
        };
        let mut changed = changed.into_iter();
        for ((_, block), ids) in changed.by_ref() {
            self.last_block = Some(block);
            let prev = self.images.get(&block);
            let mut mask = prev.map_or(0, |(mask, _)| *mask);
            let mut bytes =
                prev.map_or_else(|| vec![255; side * stride], |(_, old)| old.bytes().to_vec());
            for (x, y) in ids {
                let col = (x % BLOCK) as usize;
                let row = (y % BLOCK) as usize;
                let bit = 1 << (row * BLOCK as usize + col);
                let start = (row * tile + 1) * stride + (col * tile + 1) * 4;
                if let Some(rgba) = self.session.drawing.composite((x, y)) {
                    mask |= bit;
                    self.filter.write(&rgba, &mut bytes[start..], stride);
                } else if mask & bit != 0 {
                    mask &= !bit;
                    for row in 0..tile {
                        let offset = start + row * stride;
                        bytes[offset..offset + 4 * tile].fill(255);
                    }
                }
            }
            if mask != 0 {
                crate::resample::pad(&mut bytes, stride);
                if let Some((_, old)) = prev
                    && old.bytes() == bytes
                {
                    self.images.get_mut(&block).unwrap().0 = mask;
                } else {
                    let padded = RgbaImage::from_raw(side as u32, side as u32, bytes).unwrap();
                    let image = RenderImage::new(smallvec::smallvec![Frame::new(padded)]);
                    if let Some((stored, old)) = self.images.get_mut(&block) {
                        *stored = mask;
                        old.replace(image);
                    } else {
                        self.images
                            .insert(block, (mask, gpui_renderer_wgpu::CanvasImage::new(image)));
                    }
                }
            } else if let Some((_, old)) = self.images.remove(&block) {
                old.remove(window);
            }
            // Bound the time spent recompositing large edits on the UI thread.
            // Keep the previous block visible until its replacement is ready.
            if elapsed_ms() >= budget_ms {
                break;
            }
        }
        let painting = changed.len() > 0;
        if !painting {
            self.last_block = None;
        }
        for (_, ids) in changed {
            self.dirty.extend(ids);
        }
        if painting != self.painting {
            self.painting = painting;
            {
                let body = web_sys::window()
                    .unwrap()
                    .document()
                    .unwrap()
                    .body()
                    .unwrap();
                if painting {
                    let _ = body.set_attribute("data-painting", "");
                } else {
                    let _ = body.remove_attribute("data-painting");
                }
            }
        }
        if painting {
            window.request_animation_frame();
        }
    }
}

impl Render for Board {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        self.select_owned_layer();
        if self
            .blend_menu
            .is_some_and(|id| id != self.active || !self.owns(id))
        {
            self.blend_menu = None;
        }
        let bounds = self.view.bounds(window);
        let tile_size = bounds.size.width * (TILE as f32 / SIDE as f32);
        let block_size = tile_size * BLOCK as f32;
        let area = workspace(window);
        let count = SIDE / TILE / BLOCK;
        let visible: BTreeSet<_> = (0..count)
            .flat_map(|x| (0..count).map(move |y| (x, y)))
            .filter(|&id| block_bounds(bounds.origin, block_size, id).intersects(&area))
            .collect();
        self.update_tiles(window, tile_size, &visible);
        self.hue_ring.get_or_insert_with(picker::ring);
        if !self.painting && self.pointer.is_none() && !self.session.drawing.has_active_strokes() {
            self.update_thumbnails(window);
        }
        let images: Vec<_> = self
            .images
            .iter()
            .filter(|(id, _)| visible.contains(id))
            .map(|(&id, (_, image))| (id, image.clone()))
            .collect();
        let preview = self.shape_preview(bounds);
        // The filtered canvas images include opaque white paper. Only
        // sparse views need a separate background beneath them.
        let needs_paper = images.len() < visible.len();
        let margin = tile_size / self.tile_pixels.min(TILE) as f32;
        let preview_color = self.preview_color();
        let first_frame = !std::mem::replace(&mut self.ready, true);
        let surface = canvas(
            |_, _, _| (),
            move |bounds, _, window, _| {
                if first_frame {
                    web_sys::window()
                        .unwrap()
                        .document()
                        .unwrap()
                        .body()
                        .unwrap()
                        .set_attribute("data-ready", "")
                        .unwrap();
                }
                for (id, image) in images {
                    let tile = block_bounds(bounds.origin, block_size, id);
                    let padded = Bounds {
                        origin: tile.origin - point(margin, margin),
                        size: size(block_size + margin * 2., block_size + margin * 2.),
                    };
                    image
                        .paint(window, tile, padded)
                        .expect("tile upload failed");
                }
                if let Some(path) = preview {
                    window.paint_path(path, preview_color);
                }
            },
        )
        .absolute()
        .top(bounds.origin.y)
        .left(bounds.origin.x)
        .size(bounds.size.width)
        .when(needs_paper, |canvas| canvas.bg(rgb(0xffffff)));

        let root = div()
            .size_full()
            .overflow_hidden()
            .font_family("IBM Plex Sans")
            .relative()
            // The Web renderer clears the workspace to #17191e.
            .child(surface)
            .child(self.selection_overlay(bounds))
            .child(self.gradient_handles(bounds))
            .children(self.pen_tip(bounds))
            .child(self.rail(window, cx))
            .child(self.editor(window, cx))
            .child(self.layer_panel(window, cx))
            .child(self.toolbar(window, cx))
            .when(self.export.open, |root| root.child(self.export_dialog(cx)));
        root
    }
}

#[wasm_bindgen]
extern "C" {
    #[wasm_bindgen(js_namespace = window, js_name = drawpilePaintPhase)]
    fn paint_phase(phase: &str) -> js_sys::Promise;
}

#[wasm_bindgen]
pub fn start(webgl2: bool) {
    console_error_panic_hook::set_once();
    gpui_platform_web::init_logging();
    use gpui_platform_web::{WebBackendPreference, WebPlatform};
    let backend = if webgl2 {
        WebBackendPreference::WebGl
    } else {
        WebBackendPreference::Auto
    };
    let application = gpui::Application::with_platform(std::rc::Rc::new(
        WebPlatform::new_with_backend(false, backend),
    ));
    application.run(|cx: &mut App| {
        cx.text_system()
            .add_fonts(vec![std::borrow::Cow::Borrowed(include_bytes!(
                "../fonts/IBMPlexSans-Regular.ttf"
            ))])
            .expect("load IBM Plex Sans");
        cx.spawn(async move |app| {
            // Pipelines are now prepared on the device. Give the browser
            // a paint opportunity before creating and drawing the window.
            let _ = wasm_bindgen_futures::JsFuture::from(paint_phase("pipelines-ready")).await;
            let Ok(handle) = app
                .open_window(WindowOptions::default(), |_, cx| {
                    cx.new(|_| Board::default())
                })
                .await
            else {
                if let Some(message) = web_sys::window()
                    .and_then(|w| w.document())
                    .and_then(|d| d.get_element_by_id("graphics-error"))
                {
                    let _ = message.remove_attribute("hidden");
                }
                return;
            };
            let canvas = web_sys::window()
                .unwrap()
                .document()
                .unwrap()
                .query_selector("canvas")
                .unwrap()
                .expect("GPUI canvas");
            let mut input_app = app.clone();
            let input = Closure::<dyn FnMut(PointerEvent)>::new(move |event: PointerEvent| {
                let _ = handle.update(&mut input_app, |board, window, cx| {
                    board.pointer(event, window, cx)
                });
            });
            for name in [
                "pointerdown",
                "pointermove",
                "pointerup",
                "pointercancel",
                "lostpointercapture",
            ] {
                canvas
                    .add_event_listener_with_callback_and_bool(
                        name,
                        input.as_ref().unchecked_ref(),
                        true,
                    )
                    .unwrap();
            }
            let mut keyboard_app = app.clone();
            let keyboard = Closure::<dyn FnMut(web_sys::KeyboardEvent)>::new(
                move |event: web_sys::KeyboardEvent| {
                    let key = event.key().to_ascii_lowercase();
                    if !event.alt_key() {
                        let _ = handle.update(&mut keyboard_app, |board, window, cx| {
                            if board.shortcut(
                                &key,
                                event.ctrl_key() || event.meta_key(),
                                event.shift_key(),
                                window,
                                cx,
                            ) {
                                event.prevent_default();
                            }
                        });
                    }
                },
            );
            web_sys::window()
                .unwrap()
                .add_event_listener_with_callback("keydown", keyboard.as_ref().unchecked_ref())
                .unwrap();
            let mut keyup_app = app.clone();
            let keyup = Closure::<dyn FnMut(web_sys::KeyboardEvent)>::new(
                move |event: web_sys::KeyboardEvent| {
                    if event.key() == " " {
                        let _ =
                            handle.update(&mut keyup_app, |board, _, _| board.view.space = false);
                    }
                },
            );
            web_sys::window()
                .unwrap()
                .add_event_listener_with_callback("keyup", keyup.as_ref().unchecked_ref())
                .unwrap();
            let mut wheel_app = app.clone();
            let wheel = Closure::<dyn FnMut(web_sys::WheelEvent)>::new(
                move |event: web_sys::WheelEvent| {
                    let _ = handle.update(&mut wheel_app, |board, window, cx| {
                        if board.export.open
                            || board.pointer.is_some()
                            || !workspace(window).contains(&point(
                                px(event.client_x() as f32),
                                px(event.client_y() as f32),
                            ))
                        {
                            return;
                        }
                        event.prevent_default();
                        let factor = if event.delta_y() < 0. { 1.2 } else { 1. / 1.2 };
                        board.view.zoom_at(
                            window,
                            factor,
                            Some((event.client_x() as f32, event.client_y() as f32)),
                        );
                        cx.notify();
                    });
                },
            );
            canvas
                .add_event_listener_with_callback("wheel", wheel.as_ref().unchecked_ref())
                .unwrap();
            handle
                .update(app, |board, _, cx| {
                    board.input = Some(input);
                    board.wheel = Some(wheel);
                    board.keyup = Some(keyup);
                    board.keyboard = Some(keyboard);
                    board.install_picker(cx);
                    board.install_project_picker(cx);
                    board.join_room(cx);
                })
                .unwrap();
        })
        .detach();
    });
}
