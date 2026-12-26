// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use gpui::{
    Div, FocusHandle, KeyDownEvent, KeyUpEvent, MouseButton, MouseDownEvent, MouseMoveEvent,
    MouseUpEvent, PathPromptOptions, ScrollEvent, WindowBounds,
};
use std::{cell::Cell, rc::Rc};

mod files;
mod input;
mod room;
mod tablet;
use files::Launch;
pub(super) use room::Connection;

#[derive(Default)]
pub(super) struct Native {
    tablet: Option<Rc<tablet::Tablet>>,
    focus: Option<FocusHandle>,
    dialog: Option<Dialog>,
    field: input::Field,
}

enum Dialog {
    Confirm(&'static str, Command),
    Open(Box<Replica>),
    Rename(u64),
    Color,
    Notice(String),
}

pub(super) struct PointerEvent {
    pen: Option<tablet::Pen>,
    kind: &'static str,
    position: gpui::Point<Pixels>,
    button: Option<MouseButton>,
    shift: bool,
}

impl PointerEvent {
    pub(super) fn precise_position(&self) -> (f32, f32) {
        (self.position.x.into(), self.position.y.into())
    }

    pub(super) fn time_stamp(&self) -> f64 {
        if let Some(pen) = self.pen {
            return pen.millis as f64;
        }
        static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
        START
            .get_or_init(std::time::Instant::now)
            .elapsed()
            .as_secs_f64()
            * 1000.
    }

    pub(super) fn client_x(&self) -> i32 {
        f32::from(self.position.x).round() as i32
    }
    pub(super) fn client_y(&self) -> i32 {
        f32::from(self.position.y).round() as i32
    }
    pub(super) fn pointer_id(&self) -> i32 {
        self.pen.map_or(1, |pen| -1 - i32::from(pen.id))
    }
    pub(super) fn pointer_type(&self) -> &'static str {
        if self.pen.is_some() { "pen" } else { "mouse" }
    }
    pub(super) fn pressure(&self) -> f32 {
        self.pen.map_or(1., |pen| pen.pressure)
    }
    pub(super) fn type_(&self) -> String {
        self.kind.into()
    }
    pub(super) fn shift_key(&self) -> bool {
        self.shift
    }
    pub(super) fn button(&self) -> i16 {
        match self.button {
            Some(MouseButton::Left) => 0,
            Some(MouseButton::Middle) => 1,
            _ => -1,
        }
    }
    pub(super) fn buttons(&self) -> u16 {
        match (self.kind, self.button) {
            ("pointerup" | "pointercancel", _) => 0,
            _ if self.pen.is_some_and(|pen| pen.erase) => 32,
            (_, Some(MouseButton::Left)) => 1,
            (_, Some(MouseButton::Middle)) => 4,
            _ => 0,
        }
    }
}

impl Board {
    pub(super) fn pressure_available(&self) -> bool {
        self.native.tablet.is_some()
    }

    fn dialog(&mut self, dialog: Dialog, text: String, cx: &mut Context<Self>) {
        self.native.dialog = Some(dialog);
        self.native.field = input::Field::new(text);
        self.view.space = false;
        cx.notify();
    }

    pub(super) fn choose_color(&mut self, color: u32, cx: &mut Context<Self>) {
        self.dialog(Dialog::Color, format!("{color:06X}"), cx);
    }

    pub(super) fn rename_layer(&mut self, id: u64, name: &str, cx: &mut Context<Self>) {
        self.dialog(Dialog::Rename(id), name.into(), cx);
    }

    pub(super) fn confirm_action(
        &mut self,
        message: &'static str,
        command: Command,
        cx: &mut Context<Self>,
    ) {
        self.dialog(Dialog::Confirm(message, command), String::new(), cx);
    }

    fn accept(&mut self, cx: &mut Context<Self>) {
        if self.native.field.composing() {
            return;
        }
        let Some(dialog) = self.native.dialog.take() else {
            return;
        };
        let text = self.native.field.text().trim();
        match dialog {
            Dialog::Confirm(_, command) => self.confirmed_action(command, cx),
            Dialog::Open(project) => {
                self.dirty.extend(self.session.drawing.tile_ids());
                self.session = *project;
                self.dirty.extend(self.session.drawing.tile_ids());
                self.active = self.session.drawing.layers.last().unwrap().id;
                self.view = Default::default();
            }
            Dialog::Rename(id) => {
                let command = Command::Rename(id, text.into());
                if command.valid() && self.owns(id) {
                    self.action(command, cx);
                } else {
                    self.native.dialog = Some(dialog);
                }
            }
            Dialog::Color => {
                let value = text.strip_prefix('#').unwrap_or(text);
                if value.len() == 6
                    && value.bytes().all(|c| c.is_ascii_hexdigit())
                    && let Ok(color) = u32::from_str_radix(value, 16)
                {
                    let [_, r, g, b] = color.to_be_bytes();
                    self.select_color([r, g, b], cx);
                } else {
                    self.native.dialog = Some(dialog);
                }
            }
            Dialog::Notice(_) => {}
        }
        cx.notify();
    }

    fn key_down(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let stroke = &event.keystroke;
        let key = stroke.key.as_str();
        if self.native.dialog.is_some() {
            if self.native.field.composing() {
                return;
            }
            match key {
                "escape" => {
                    self.native.dialog = None;
                    cx.notify();
                }
                "enter" => self.accept(cx),
                _ if self.edit_field(stroke, window, cx) => {}
                _ => return,
            }
            cx.stop_propagation();
        } else if !stroke.modifiers.alt {
            self.shortcut(
                key,
                stroke.modifiers.control,
                stroke.modifiers.shift,
                window,
                cx,
            );
        }
    }

    pub(super) fn native_events(
        &mut self,
        root: Div,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let focus = self.native.focus.get_or_insert_with(|| {
            let focus = cx.focus_handle();
            window.focus(&focus, cx);
            focus
        });
        let modal = self.native.dialog.is_some();
        if let Some(tablet) = &self.native.tablet {
            let enabled = !modal
                && !self.export.open
                && self.view.tool == Tool::Draw
                && !self.view.space
                && self.color_drag.is_none();
            tablet.viewport(
                enabled.then(|| workspace(window).intersect(&self.view.bounds(window))),
                window.scale_factor(),
            );
        }
        let mut root = if let Some(dialog) = &self.native.dialog {
            let label = match dialog {
                Dialog::Rename(_) => "Layer name",
                Dialog::Color => "Color · RRGGBB",
                Dialog::Confirm(msg, _) => msg,
                Dialog::Open(_) => "Replace the current local drawing?",
                Dialog::Notice(msg) => msg.as_str(),
            };
            root.child(
                div()
                    .absolute()
                    .inset_0()
                    .occlude()
                    .bg(gpui::rgba(0x0b0f17b0))
                    .flex()
                    .items_center()
                    .justify_center()
                    .child(
                        div()
                            .bg(rgb(0x242830))
                            .rounded_lg()
                            .p_4()
                            .flex()
                            .flex_col()
                            .gap_3()
                            .text_color(rgb(0xffffff))
                            .child(label.to_owned())
                            .when(matches!(dialog, Dialog::Color | Dialog::Rename(_)), |el| {
                                el.child(input::render(focus.clone(), cx))
                            })
                            .child(
                                div()
                                    .flex()
                                    .gap_2()
                                    .justify_end()
                                    .child(button("Cancel", false).on_click(cx.listener(
                                        |b, _, _, cx| {
                                            b.native.dialog = None;
                                            cx.notify();
                                        },
                                    )))
                                    .child(
                                        button("OK", true)
                                            .on_click(cx.listener(|b, _, _, cx| b.accept(cx))),
                                    ),
                            ),
                    ),
            )
        } else {
            root
        }
        .track_focus(focus)
        .on_key_down(cx.listener(Self::key_down))
        .on_key_up(cx.listener(|b, e: &KeyUpEvent, _, _| {
            if e.keystroke.key == "space" {
                b.view.space = false;
            }
        }));
        if modal || self.export.open {
            return root;
        }
        root = root
            .on_mouse_move(cx.listener(|b, e: &MouseMoveEvent, w, cx| {
                if b.pointer.is_some() || b.color_drag.is_some() {
                    b.pointer(
                        PointerEvent {
                            pen: None,
                            kind: "pointermove",
                            position: e.position,
                            button: e.pressed_button,
                            shift: e.modifiers.shift,
                        },
                        w,
                        cx,
                    );
                }
            }))
            .on_scroll(cx.listener(|b, e: &ScrollEvent, w, cx| {
                if b.pointer.is_none() && workspace(w).contains(&e.position) {
                    let dy = e.delta.pixel_delta(px(16.)).y;
                    if dy == px(0.) {
                        return;
                    }
                    b.view.zoom_at(
                        w,
                        if dy > px(0.) { 1.2 } else { 1. / 1.2 },
                        Some((e.position.x.into(), e.position.y.into())),
                    );
                    cx.notify();
                }
            }));
        for button in [MouseButton::Left, MouseButton::Middle] {
            root = root
                .on_mouse_down(
                    button,
                    cx.listener(move |b, e: &MouseDownEvent, w, cx| {
                        b.pointer(
                            PointerEvent {
                                pen: None,
                                kind: "pointerdown",
                                position: e.position,
                                button: Some(button),
                                shift: e.modifiers.shift,
                            },
                            w,
                            cx,
                        );
                    }),
                )
                .on_mouse_up(
                    button,
                    cx.listener(move |b, e: &MouseUpEvent, w, cx| {
                        b.pointer(
                            PointerEvent {
                                pen: None,
                                kind: "pointerup",
                                position: e.position,
                                button: Some(button),
                                shift: e.modifiers.shift,
                            },
                            w,
                            cx,
                        );
                    }),
                );
        }
        root
    }

    pub(super) fn open_file(&mut self, cx: &mut Context<Self>) {
        let paths = cx.prompt_for_paths(PathPromptOptions {
            files: true,
            directories: false,
            multiple: false,
            prompt: None,
        });
        cx.spawn(async move |board, cx| {
            let Ok(Ok(Some(paths))) = paths.await else {
                return;
            };
            let Some(path) = paths.into_iter().next() else {
                return;
            };
            let _ = board.update(cx, |b, cx| b.load_path(path, cx));
        })
        .detach();
    }

    fn load_path(&mut self, path: std::path::PathBuf, cx: &mut Context<Self>) {
        cx.spawn(async move |board, cx| {
            let project = cx
                .background_executor()
                .spawn(async move { files::load(&path) })
                .await;
            let _ = board.update(cx, |b, cx| {
                if b.connection.is_some() || b.pointer.is_some() || b.native.dialog.is_some() {
                    return;
                }
                let Some(project) = project else {
                    b.dialog(
                        Dialog::Notice(
                            "Open a DPR or a still PNG, JPEG or WebP up to 2048 × 2048 (64 MiB limit).".into(),
                        ),
                        String::new(),
                        cx,
                    );
                    return;
                };
                b.dialog(Dialog::Open(Box::new(project)), String::new(), cx);
                // Check again after loading. The user could draw while the file is read.
                if b.session.is_blank_local() {
                    b.accept(cx);
                }
            });
        })
        .detach();
    }

    pub(super) fn export_file(&self, format: ExportFormat, cx: &mut Context<Self>) {
        enum Content {
            Project(Option<Vec<u8>>),
            Image(crate::document::Document),
        }
        let name = format.filename();
        let path = cx.prompt_for_new_path(&std::env::current_dir().unwrap_or_default(), Some(name));
        cx.spawn(async move |board, cx| {
            let Ok(Ok(Some(path))) = path.await else {
                return;
            };
            let Ok(content) = board.update(cx, |b, _| match format {
                ExportFormat::Project => Content::Project(b.session.project().ok()),
                _ => Content::Image(b.session.drawing.clone()),
            }) else {
                return;
            };
            let saved = cx
                .background_executor()
                .spawn(async move {
                    use std::io::Write;
                    let bytes = match content {
                        Content::Project(project) => project?,
                        Content::Image(drawing) if format == ExportFormat::Ora => {
                            return files::save(&path, |file| drawing.write_ora(file)).ok();
                        }
                        Content::Image(drawing) => format.encode(&drawing)?,
                    };
                    files::save(&path, |file| file.write_all(&bytes)).ok()
                })
                .await;
            if saved.is_none() {
                let _ = board.update(cx, |b, cx| {
                    b.dialog(
                        Dialog::Notice("Could not save drawing.".into()),
                        String::new(),
                        cx,
                    )
                });
            }
        })
        .detach();
    }
}

pub fn start_desktop() {
    let launch = Launch::parse(std::env::args_os().skip(1));
    let smoke = matches!(launch, Launch::Smoke);
    let presented = Rc::new(Cell::new(false));
    let success = presented.clone();
    let platform = gpui_platform_windows::WindowsPlatform::new(false).expect("initialize Windows");
    gpui::Application::with_platform(Rc::new(platform))
        .with_quit_mode(gpui::QuitMode::LastWindowClosed)
        .run(move |cx: &mut App| {
            if smoke {
                let timeout = cx
                    .background_executor()
                    .timer(std::time::Duration::from_secs(10));
                cx.spawn(async move |app| {
                    timeout.await;
                    eprintln!("GPUI test timed out waiting for presentation");
                    app.update(|cx| cx.quit());
                })
                .detach();
            }
            cx.text_system()
                .add_fonts(vec![std::borrow::Cow::Borrowed(include_bytes!(
                    "../../fonts/IBMPlexSans-Regular.ttf"
                ))])
                .expect("load IBM Plex Sans");
            let bounds = Bounds::centered(None, size(px(1280.), px(800.)), cx);
            let opening = cx.open_window(
                WindowOptions {
                    window_bounds: Some(WindowBounds::Windowed(bounds)),
                    ..Default::default()
                },
                move |window, cx| {
                    window.set_window_title("Drawpile Rust");
                    let board = cx.new(|cx| {
                        let mut board = Board::default();
                        board.native.tablet = tablet::attach(window, cx);
                        match launch {
                            Launch::Room(room) => board.join_room(&room, cx),
                            Launch::Open(path) => board.load_path(path, cx),
                            Launch::Invalid => board.dialog(
                                Dialog::Notice(
                                    "Use one file, --open <path>, --blank or --room=8080/room-name"
                                        .into(),
                                ),
                                String::new(),
                                cx,
                            ),
                            Launch::Blank | Launch::Smoke => {}
                        }
                        board
                    });
                    if smoke {
                        let test_board = board.clone();
                        window.on_next_frame(move |window, cx| {
                            test_board.update(cx, |b, cx| {
                                let center = b.view.bounds(window).center();
                                assert!(b.shortcut("1", false, false, window, cx));
                                assert!((f32::from(b.view.bounds(window).size.width) - SIDE as f32).abs() < 0.01);
                                assert!(b.shortcut("-", true, false, window, cx));
                                assert!(b.shortcut("=", true, false, window, cx));
                                assert!(b.shortcut("0", true, false, window, cx));
                                assert_eq!(b.view.bounds(window).center(), center);
                                assert!(b.pressure_available(), "Windows Ink listener failed to attach");
                                for kind in ["pointerdown", "pointerup"] {
                                    b.pointer(
                                        PointerEvent {
                                            pen: None,
                                            kind,
                                            position: center,
                                            button: Some(MouseButton::Left),
                                            shift: false,
                                        },
                                        window,
                                        cx,
                                    );
                                }
                                assert!(b.session.drawing.tile_ids().next().is_some());
                                assert!(b.session.can_edit(false));
                                b.blend_menu = Some(b.active);
                                b.rename_layer(b.active, "initial", cx);
                            });
                            window.on_next_frame(move |window, cx| {
                                test_board.update(cx, |b, cx| {
                                    assert!(!b.images.is_empty());
                                    input::smoke_test(b, window, cx);
                                    assert!(b.shortcut("escape", false, false, window, cx));
                                    assert!(b.blend_menu.is_none());
                                    b.edit(false, cx);
                                    assert!(b.session.can_edit(true));
                                    b.edit(true, cx);
                                    assert!(b.session.drawing.tile_ids().next().is_some());
                                    let center = b.view.bounds(window).center();
                                    b.view.selection = Some(crate::raster::Rect {
                                        x: 960,
                                        y: 960,
                                        w: 128,
                                        h: 128,
                                    });
                                    assert!(b.shortcut("g", false, true, window, cx));
                                    for (kind, position) in [
                                        ("pointerdown", center),
                                        ("pointerup", center + point(px(80.), px(0.))),
                                    ] {
                                        b.pointer(
                                            PointerEvent {
                                                pen: None,
                                                kind,
                                                position,
                                                button: Some(MouseButton::Left),
                                                shift: false,
                                            },
                                            window,
                                            cx,
                                        );
                                    }
                                    let shade = b.session.drawing.color(1048, 1024);
                                    assert!(shade[0] > 0 && shade[0] < 255);
                                    assert_eq!(b.session.drawing.color(1100, 1024), [255; 3]);
                                    b.edit(false, cx);
                                    assert_eq!(b.session.drawing.color(1048, 1024), [255; 3]);
                                    b.edit(true, cx);
                                    assert_eq!(b.session.drawing.color(1048, 1024), shade);
                                    assert!(b.shortcut("b", false, false, window, cx));
                                    b.pen.settings.mode = crate::stabilizer::Mode::Average;
                                    b.brush.diameter = 12.;
                                    b.brush.color = [30, 40, 50];
                                    let end = center + point(px(120.),px(0.));
                                    for (kind,position) in [
                                        ("pointerdown", center + point(px(80.),px(0.))),
                                        ("pointermove", end), ("pointerup", end),
                                    ] {
                                        b.pointer(PointerEvent {
                                            pen: None,
                                            kind, position, button: Some(MouseButton::Left), shift:false,
                                        },window,cx);
                                    }
                                    let x = 1024 + (120. * SIDE as f32 / f32::from(b.view.bounds(window).size.width)) as u32;
                                    assert_eq!(b.session.drawing.color(x,1024),b.brush.color);
                                    b.edit(false,cx);
                                    assert_eq!(b.session.drawing.color(x,1024),[255;3]);
                                    tablet::smoke_test(b, window, cx);
                                });
                                success.set(true);
                                eprintln!(
                                    "GPUI stroke, Windows Ink samples, erasing, smoothing, tile upload, gradient, undo, redo and IME composition passed"
                                );
                                window.remove_window();
                            });
                            window.refresh();
                        });
                    }
                    board
                },
            );
            cx.spawn(async move |cx| {
                if let Err(error) = opening.await {
                    eprintln!("Cannot open window: {error}");
                    cx.update(|cx| cx.quit());
                }
            })
            .detach();
        });
    if smoke {
        assert!(presented.get(), "Window closed before presentation");
    }
}
