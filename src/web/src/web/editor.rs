// SPDX-License-Identifier: GPL-3.0-or-later
use super::PointerEvent;
use super::{Board, button, paper};
use crate::{
    drawing::SIDE,
    raster::{Raster, Rect, Shape},
    session::Command,
};
use gpui::{Bounds, Context, Div, Pixels, Window, div, point, prelude::*, px, rgb};

#[derive(Default, Clone, Copy, PartialEq)]
pub enum Tool {
    #[default]
    Draw,
    Fill,
    Pick,
    Select,
    Pan,
    Line,
    Rectangle,
    Ellipse,
    Gradient,
}

#[derive(Default)]
pub struct View {
    pub tool: Tool,
    pub(super) fill: super::bucket::Settings,
    zoom: Zoom,
    pub offset: (f32, f32),
    pub drag: Option<Drag>,
    pub selection: Option<Rect>,
    pub space: bool,
}

pub enum Drag {
    Pan(f32, f32),
    Select((u32, u32)),
    Move(Rect, (u32, u32)),
    Shape(Shape, (u32, u32), (u32, u32)),
    Gradient((u32, u32), (u32, u32)),
}

#[derive(Default, Clone, Copy)]
enum Zoom {
    #[default]
    Fit,
    Actual,
    Relative(f32),
}

impl Zoom {
    fn scale(self, fitted: Pixels) -> f32 {
        let actual = SIDE as f32 / f32::from(fitted);
        match self {
            Self::Fit => 1.,
            Self::Actual => actual,
            Self::Relative(scale) => scale.clamp(actual.min(1.), actual.max(16.)),
        }
    }

    fn pan_limit(self, fitted: Pixels) -> f32 {
        f32::from(fitted) * (self.scale(fitted) - 1.).max(0.) / 2.
    }
}

impl View {
    pub fn bounds(&self, window: &Window) -> Bounds<Pixels> {
        let mut bounds = paper(window);
        let zoom = self.zoom.scale(bounds.size.width);
        let limit = self.zoom.pan_limit(bounds.size.width);
        let delta = bounds.size.width * ((zoom - 1.) / 2.);
        bounds.origin += point(
            px(self.offset.0.clamp(-limit, limit)) - delta,
            px(self.offset.1.clamp(-limit, limit)) - delta,
        );
        bounds.size.width *= zoom;
        bounds.size.height *= zoom;
        bounds
    }

    pub fn zoom_at(&mut self, window: &Window, factor: f32, cursor: Option<(f32, f32)>) {
        let base = paper(window);
        let scale = self.zoom.scale(base.size.width) * factor;
        self.set_scale(base, Zoom::Relative(scale), cursor);
    }

    pub fn actual_size(&mut self, window: &Window) {
        self.set_scale(paper(window), Zoom::Actual, None);
    }

    fn set_scale(&mut self, base: Bounds<Pixels>, zoom: Zoom, cursor: Option<(f32, f32)>) {
        let center = (
            f32::from(base.origin.x + base.size.width / 2.),
            f32::from(base.origin.y + base.size.height / 2.),
        );
        let (x, y) = cursor.unwrap_or(center);
        let width = base.size.width;
        let old_limit = self.zoom.pan_limit(width);
        let ratio = zoom.scale(width) / self.zoom.scale(width);
        self.zoom = zoom;
        let limit = zoom.pan_limit(width);
        self.offset.0 = ((self.offset.0.clamp(-old_limit, old_limit) + center.0 - x) * ratio + x
            - center.0)
            .clamp(-limit, limit);
        self.offset.1 = ((self.offset.1.clamp(-old_limit, old_limit) + center.1 - y) * ratio + y
            - center.1)
            .clamp(-limit, limit);
    }

    pub fn reset_zoom(&mut self) {
        self.zoom = Zoom::Fit;
        self.offset = (0., 0.);
    }
}

#[test]
fn actual_size_stays_one_to_one_on_resize_and_preserves_the_view_center() {
    let mut view = View::default();
    for width in [708., 2048., 3072., 100.] {
        let base = Bounds {
            origin: point(px(86.), px(68.)),
            size: gpui::size(px(width), px(width)),
        };
        view.set_scale(base, Zoom::Actual, None);
        assert!((view.zoom.scale(px(width)) * width - SIDE as f32).abs() < 0.01);
        assert_eq!(view.offset, (0., 0.));
        assert_eq!(
            view.zoom.pan_limit(px(width)),
            ((SIDE as f32 - width) / 2.).max(0.)
        );
    }
    let base = Bounds {
        origin: point(px(86.), px(68.)),
        size: gpui::size(px(512.), px(512.)),
    };
    view.set_scale(base, Zoom::Relative(2.), None);
    view.offset = (64., -32.);
    view.set_scale(base, Zoom::Actual, None);
    assert_eq!(view.offset, (128., -64.));
    view.reset_zoom();
    assert_eq!(view.zoom.scale(px(512.)), 1.);
    assert_eq!(view.offset, (0., 0.));
}

fn position(event: &PointerEvent, bounds: Bounds<Pixels>) -> (u32, u32) {
    let scale = SIDE as f32 / f32::from(bounds.size.width);
    let x = (event.client_x() as f32 - f32::from(bounds.origin.x)) * scale;
    let y = (event.client_y() as f32 - f32::from(bounds.origin.y)) * scale;
    (
        x.clamp(0., SIDE as f32 - 1.) as u32,
        y.clamp(0., SIDE as f32 - 1.) as u32,
    )
}

impl Board {
    pub fn set_tool(&mut self, tool: Tool, cx: &mut Context<Self>) {
        if self.pointer.is_some() {
            return;
        }
        self.view.tool = tool;
        if !matches!(tool, Tool::Select | Tool::Gradient | Tool::Fill) {
            self.view.selection = None;
        }
        cx.notify();
    }

    pub fn start_tool(
        &mut self,
        event: &PointerEvent,
        bounds: Bounds<Pixels>,
        cx: &mut Context<Self>,
    ) -> bool {
        let (x, y) = position(event, bounds);
        if event.button() == 1 || self.view.space || self.view.tool == Tool::Pan {
            self.view.drag = Some(Drag::Pan(event.client_x() as f32, event.client_y() as f32));
        } else {
            match self.view.tool {
                Tool::Draw => return false,
                Tool::Gradient => {
                    self.view.drag = Some(Drag::Gradient((x, y), (x, y)));
                }
                Tool::Line | Tool::Rectangle | Tool::Ellipse => {
                    let shape = match self.view.tool {
                        Tool::Line => Shape::Line,
                        Tool::Rectangle => Shape::Rectangle,
                        _ => Shape::Ellipse,
                    };
                    self.view.drag = Some(Drag::Shape(shape, (x, y), (x, y)));
                }
                Tool::Fill => self.bucket_at((x, y), cx),
                Tool::Pick => {
                    self.select_color(self.session.drawing.color(x, y), cx);
                    self.view.tool = Tool::Draw;
                }
                Tool::Select => {
                    let hit = self
                        .view
                        .selection
                        .filter(|r| (r.x..r.x + r.w).contains(&x) && (r.y..r.y + r.h).contains(&y));
                    self.view.drag = Some(if let Some(rect) = hit {
                        Drag::Move(rect, (x, y))
                    } else {
                        self.view.selection = Some(Rect::between((x, y), (x, y)));
                        Drag::Select((x, y))
                    });
                }
                Tool::Pan => unreachable!(),
            }
        }
        if self.view.drag.is_some() {
            self.pointer = Some(event.pointer_id());
        }
        cx.notify();
        true
    }

    pub fn drag_tool(&mut self, event: &PointerEvent, window: &Window, cx: &mut Context<Self>) {
        let point = position(event, self.view.bounds(window));
        let done = event.type_() != "pointermove" || event.buttons() == 0;
        let cancel = matches!(
            event.type_().as_str(),
            "pointercancel" | "lostpointercapture"
        );
        match self.view.drag.as_mut().unwrap() {
            Drag::Gradient(start, end) => {
                *end = if event.shift_key() {
                    Shape::Line.constrained_end(*start, point)
                } else {
                    point
                };
                if done && !cancel && start != end {
                    let (start, end) = (*start, *end);
                    let rect = self.view.selection.unwrap_or(Rect {
                        x: 0,
                        y: 0,
                        w: SIDE,
                        h: SIDE,
                    });
                    let gradient = self.gradient.effect(self.brush.color, start, end);
                    self.action(
                        Command::Raster(self.active, Raster::Gradient { rect, gradient }),
                        cx,
                    );
                }
            }
            Drag::Shape(shape, start, end) => {
                *end = if event.shift_key() {
                    shape.constrained_end(*start, point)
                } else {
                    point
                };
                if done && !cancel {
                    let op = Raster::Shape {
                        shape: *shape,
                        start: *start,
                        end: *end,
                        brush: self.brush,
                    };
                    self.action(Command::Raster(self.active, op), cx);
                }
            }
            Drag::Pan(x, y) => {
                let limit = self.view.zoom.pan_limit(paper(window).size.width);
                self.view.offset.0 =
                    (self.view.offset.0.clamp(-limit, limit) + event.client_x() as f32 - *x)
                        .clamp(-limit, limit);
                self.view.offset.1 =
                    (self.view.offset.1.clamp(-limit, limit) + event.client_y() as f32 - *y)
                        .clamp(-limit, limit);
                *x = event.client_x() as f32;
                *y = event.client_y() as f32;
            }
            Drag::Select(start) => {
                let end = if event.shift_key() {
                    Shape::Rectangle.constrained_end(*start, point)
                } else {
                    point
                };
                self.view.selection = (!cancel).then(|| Rect::between(*start, end))
            }
            Drag::Move(from, start) => {
                let source = *from;
                let target = source.translate(
                    point.0 as i32 - start.0 as i32,
                    point.1 as i32 - start.1 as i32,
                );
                self.view.selection = Some(if cancel { source } else { target });
                if done && !cancel && target != source {
                    self.apply_transform(source, target, false, false, cx);
                }
            }
        }
        if done {
            self.view.drag = None;
            self.pointer = None;
        }
        cx.notify();
    }

    pub(super) fn select_canvas(&mut self, all: bool, cx: &mut Context<Self>) {
        if self.pointer.is_some() {
            return;
        }
        if all {
            self.view.tool = Tool::Select;
        }
        self.view.selection = all.then_some(Rect {
            x: 0,
            y: 0,
            w: SIDE,
            h: SIDE,
        });
        cx.notify();
    }

    fn can_edit_selection(&self) -> bool {
        #[cfg(windows)]
        if self.connection.is_some() && self.status() != "Connected" {
            return false;
        }
        self.pointer.is_none()
            && self
                .session
                .drawing
                .layer(self.active)
                .is_some_and(|layer| self.owns_layer(layer) && layer.visible && !layer.locked)
    }

    pub(super) fn nudge_selection(
        &mut self,
        key: &str,
        shift: bool,
        cx: &mut Context<Self>,
    ) -> bool {
        let Some(from) = self.view.selection else {
            return false;
        };
        let step = if shift { 10 } else { 1 };
        let to = match key {
            "arrowup" | "up" => from.translate(0, -step),
            "arrowdown" | "down" => from.translate(0, step),
            "arrowleft" | "left" => from.translate(-step, 0),
            "arrowright" | "right" => from.translate(step, 0),
            _ => return false,
        };
        if to != from && self.can_edit_selection() {
            self.apply_transform(from, to, false, false, cx);
        }
        true
    }

    pub(super) fn flip_selection(&mut self, vertical: bool, cx: &mut Context<Self>) {
        if self.can_edit_selection()
            && let Some(rect) = self.view.selection
        {
            self.action(
                Command::Raster(self.active, Raster::Flip { rect, vertical }),
                cx,
            );
        }
    }

    fn transform(&mut self, factor: f32, rotate: bool, copy: bool, cx: &mut Context<Self>) {
        let Some(from) = self.view.selection.filter(|_| self.can_edit_selection()) else {
            return;
        };
        let (width, height) = if rotate {
            (from.h, from.w)
        } else {
            (from.w, from.h)
        };
        let w = (width as f32 * factor).round().clamp(1., SIDE as f32) as u32;
        let h = (height as f32 * factor).round().clamp(1., SIDE as f32) as u32;
        let mut to = Rect {
            x: from.x.min(SIDE - w),
            y: from.y.min(SIDE - h),
            w,
            h,
        };
        if copy {
            let dx = if from.x + from.w + 16 <= SIDE {
                16
            } else {
                -16
            };
            to = to.translate(dx, dx);
        }
        self.apply_transform(from, to, rotate, copy, cx);
    }

    fn apply_transform(
        &mut self,
        from: Rect,
        to: Rect,
        rotate: bool,
        copy: bool,
        cx: &mut Context<Self>,
    ) {
        self.action(
            Command::Raster(
                self.active,
                Raster::Transform {
                    from,
                    to,
                    turns: u8::from(rotate),
                    copy,
                },
            ),
            cx,
        );
        self.view.selection = Some(to);
    }

    pub fn delete_selection(&mut self, cx: &mut Context<Self>) {
        if self.can_edit_selection()
            && let Some(rect) = self.view.selection.take()
        {
            self.action(Command::Raster(self.active, Raster::Delete(rect)), cx);
        }
    }

    pub fn copy_selection(&mut self, cut: bool, cx: &mut Context<Self>) {
        if self.pointer.is_some() || (cut && !self.can_edit_selection()) {
            return;
        }
        if let Some(rect) = self.view.selection {
            self.session
                .enqueue(Command::Copy(self.active, rect), &mut self.dirty);
            if cut {
                self.delete_selection(cx);
            } else {
                self.flush(cx);
                cx.notify();
            }
        }
    }

    pub fn paste_selection(&mut self, cx: &mut Context<Self>) {
        if !self.can_edit_selection() {
            return;
        }
        let Some(rect) = self.session.clipboard_rect() else {
            return;
        };
        let target = self.view.selection.map_or(rect, |selected| Rect {
            x: selected.x.min(SIDE - rect.w),
            y: selected.y.min(SIDE - rect.h),
            ..rect
        });
        self.set_tool(Tool::Select, cx);
        self.view.selection = Some(target);
        self.action(Command::Paste(self.active, target), cx);
    }

    pub fn selection_overlay(&self, bounds: Bounds<Pixels>) -> Div {
        let Some(rect) = self.view.selection else {
            return div();
        };
        let scale = f32::from(bounds.size.width) / SIDE as f32;
        div()
            .absolute()
            .left(bounds.origin.x + px(rect.x as f32 * scale))
            .top(bounds.origin.y + px(rect.y as f32 * scale))
            .w(px(rect.w as f32 * scale))
            .h(px(rect.h as f32 * scale))
            .border_1()
            .border_color(rgb(0x3278e6))
    }

    pub fn shape_preview(&self, bounds: Bounds<Pixels>) -> Option<gpui::Path> {
        let scale = f32::from(bounds.size.width) / SIDE as f32;
        let (shape, start, end, thickness) = match &self.view.drag {
            Some(Drag::Shape(shape, start, end)) => {
                (*shape, start, end, self.brush.diameter * scale)
            }
            Some(Drag::Gradient(start, end)) if start != end => (Shape::Line, start, end, 6.),
            _ => return None,
        };
        let mut path = gpui::PathBuilder::stroke(px(thickness.max(1.)));
        for (index, (x, y)) in shape.points(*start, *end).into_iter().enumerate() {
            let p = bounds.origin + point(px(x * scale), px(y * scale));
            if index == 0 {
                path.move_to(p);
            } else {
                path.line_to(p);
            }
        }
        path.build().ok()
    }

    pub fn editor(&self, window: &Window, cx: &mut Context<Self>) -> impl IntoElement {
        let compact = window.viewport_size().width < px(680.);
        let (width, layers) = super::panel_widths(window);
        let sidebar = div()
            .absolute()
            .top(super::toolbar_height(window))
            .right(if compact { px(0.) } else { layers })
            .bottom(if compact {
                (window.viewport_size().height - super::toolbar_height(window)) / 2.
            } else {
                px(0.)
            })
            .w(width)
            .px_2()
            .py_2()
            .text_sm()
            .bg(rgb(0x24272e))
            .text_color(rgb(0xe5e7eb))
            .border_l_1()
            .border_color(rgb(0x383e48))
            .flex()
            .flex_col()
            .gap_2()
            .child(self.color_picker(window));
        let mut panel = div()
            .id("editor")
            .flex_1()
            .min_h_0()
            .overflow_y_scroll()
            .overflow_x_hidden()
            .flex()
            .flex_col()
            .gap_2()
            .child(self.swatches(cx).flex_none());
        let tool = match self.view.tool {
            Tool::Draw if self.brush.erase => "Eraser",
            Tool::Draw => "Brush",
            Tool::Fill => "Fill",
            Tool::Gradient => "Gradient",
            Tool::Pick => "Eyedropper",
            Tool::Select => "Selection",
            Tool::Pan => "Pan",
            Tool::Line => "Line",
            Tool::Rectangle => "Rectangle",
            Tool::Ellipse => "Ellipse",
        };
        panel = panel.child(
            div()
                .mt_1()
                .pt_2()
                .border_t_1()
                .border_color(rgb(0x3a414b))
                .font_weight(gpui::FontWeight::MEDIUM)
                .child(tool),
        );
        if matches!(
            self.view.tool,
            Tool::Draw | Tool::Rectangle | Tool::Ellipse | Tool::Line
        ) {
            panel = panel.child(
                div()
                    .flex()
                    .items_center()
                    .justify_between()
                    .child(button("−", false).on_click(cx.listener(|board, _, _, cx| {
                        board.brush.diameter = (board.brush.diameter / 2.).floor().max(1.);
                        cx.notify();
                    })))
                    .child(format!("{} px", self.brush.diameter))
                    .child(button("+", false).on_click(cx.listener(|board, _, _, cx| {
                        board.brush.diameter = (board.brush.diameter * 2.).min(128.);
                        cx.notify();
                    }))),
            );
            let mut sizes = div().flex().items_center().justify_between().flex_none();
            for size in [1, 2, 4, 8, 16, 32] {
                let active = self.brush.diameter == size as f32;
                let side = px((f32::from(width) - 20.) / 6.).min(px(32.));
                sizes = sizes.child(
                    div()
                        .id(("brush-size", size as usize))
                        .w(side)
                        .h(px(46.))
                        .rounded_md()
                        .cursor_pointer()
                        .flex()
                        .flex_col()
                        .items_center()
                        .justify_center()
                        .bg(rgb(if active { 0x315c9e } else { 0x2d323b }))
                        .hover(|style| style.bg(rgb(if active { 0x3769b6 } else { 0x414956 })))
                        .child(
                            div()
                                .h(px(22.))
                                .flex()
                                .items_center()
                                .justify_center()
                                .child(
                                    div()
                                        .rounded_full()
                                        .bg(rgb(0xe5edf9))
                                        .size(px((size as f32 * 0.55 + 1.5).min(18.))),
                                ),
                        )
                        .child(div().text_xs().child(size.to_string()))
                        .on_click(cx.listener(move |board, _, _, cx| {
                            board.brush.diameter = size as f32;
                            cx.notify();
                        })),
                );
            }
            panel = panel.child(sizes);
        }
        if self.view.tool == Tool::Draw {
            panel = panel.child(self.pen_controls(cx));
        }
        if self.view.tool == Tool::Gradient {
            panel = panel.child(self.gradient_controls(cx));
        }
        if self.view.tool == Tool::Fill {
            panel = panel.child(self.bucket_controls(cx));
        }
        let hint = match self.view.tool {
            Tool::Gradient => Some("Shift · Snap to 45°   X · Swap"),
            Tool::Line => Some("Shift · Snap to 45°"),
            Tool::Select if self.view.selection.is_some() => Some("Arrows · 1 px   Shift · 10 px"),
            Tool::Rectangle | Tool::Select => Some("Shift · Square"),
            Tool::Ellipse => Some("Shift · Circle"),
            Tool::Draw => Some("[  ]   Adjust size"),
            Tool::Fill => Some("[  ]   Adjust tolerance"),
            _ => None,
        };
        if let Some(hint) = hint {
            panel = panel.child(div().text_xs().text_color(rgb(0xb7c4d7)).child(hint));
        }
        if let Some(Drag::Shape(_, start, end)) = &self.view.drag {
            let rect = Rect::between(*start, *end);
            panel = panel.child(
                div()
                    .text_color(rgb(0x9fc4ff))
                    .child(format!("{} × {} px", rect.w, rect.h)),
            );
        }
        if self.view.tool == Tool::Select {
            panel = panel.child(
                div()
                    .flex()
                    .flex_wrap()
                    .justify_between()
                    .flex_none()
                    .child(
                        button("Select all", false)
                            .on_click(cx.listener(|b, _, _, cx| b.select_canvas(true, cx))),
                    )
                    .child(
                        button("Deselect", false)
                            .opacity(if self.view.selection.is_some() {
                                1.
                            } else {
                                0.4
                            })
                            .on_click(cx.listener(|b, _, _, cx| b.select_canvas(false, cx))),
                    ),
            );
        }
        if self.view.tool == Tool::Select && self.view.selection.is_none() {
            panel = panel.child(
                div()
                    .text_color(rgb(0xb9c2d0))
                    .child("Drag to select an area"),
            );
        }
        if let Some(rect) = self.view.selection {
            panel = panel.child(div().px_2().child(format!("{} × {} px", rect.w, rect.h)));
            panel =
                panel.child(
                    div()
                        .flex()
                        .flex_wrap()
                        .justify_between()
                        .child(button("Copy", false).on_click(
                            cx.listener(|board, _, _, cx| board.copy_selection(false, cx)),
                        ))
                        .child(button("Cut", false).on_click(
                            cx.listener(|board, _, _, cx| board.copy_selection(true, cx)),
                        )),
                );
            for (label, factor, rotate, copy) in [
                ("Rotate 90°", 1., true, false),
                ("Scale 125%", 1.25, false, false),
                ("Scale 80%", 0.8, false, false),
                ("Duplicate", 1., false, true),
            ] {
                panel = panel.child(button(label, false).on_click(cx.listener(
                    move |board, _, _, cx| {
                        board.transform(factor, rotate, copy, cx);
                    },
                )));
            }
            panel = panel.child(
                div()
                    .flex()
                    .flex_wrap()
                    .justify_between()
                    .flex_none()
                    .child(
                        button("Flip H", false)
                            .on_click(cx.listener(|b, _, _, cx| b.flip_selection(false, cx))),
                    )
                    .child(
                        button("Flip V", false)
                            .on_click(cx.listener(|b, _, _, cx| b.flip_selection(true, cx))),
                    ),
            );
            panel = panel.child(
                button("Delete area", false)
                    .on_click(cx.listener(|board, _, _, cx| board.delete_selection(cx))),
            );
        }
        if self.session.clipboard_rect().is_some() {
            panel = panel.child(
                button("Paste", false)
                    .on_click(cx.listener(|board, _, _, cx| board.paste_selection(cx))),
            );
        }
        sidebar.child(panel)
    }
}
