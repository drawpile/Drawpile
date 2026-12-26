// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, SIDE, button, editor::Drag, picker};
use crate::raster::{Gradient, Spread};
use gpui::{Bounds, Context, Div, Pixels, div, prelude::*, px, rgb};

pub(super) struct Settings {
    pub radial: bool,
    spread: Spread,
    editing_end: bool,
    other: [u8; 3],
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            radial: false,
            spread: Spread::Pad,
            editing_end: false,
            other: [255; 3],
        }
    }
}

impl Settings {
    fn colors(&self, current: [u8; 3]) -> [[u8; 3]; 2] {
        if self.editing_end {
            [self.other, current]
        } else {
            [current, self.other]
        }
    }

    pub fn effect(&self, current: [u8; 3], start: (u32, u32), end: (u32, u32)) -> Gradient {
        Gradient {
            start,
            end,
            colors: self.colors(current),
            radial: self.radial,
            spread: self.spread,
        }
    }
}

fn color([r, g, b]: [u8; 3]) -> u32 {
    u32::from_be_bytes([0, r, g, b])
}

impl Board {
    pub(super) fn preview_color(&self) -> gpui::Background {
        let Some(Drag::Gradient(start, end)) = &self.view.drag else {
            return rgb(color(self.brush.color)).into();
        };
        let [a, b] = self.gradient.colors(self.brush.color).map(color);
        let dx = end.0 as f32 - start.0 as f32;
        let dy = end.1 as f32 - start.1 as f32;
        let angle = (dy.atan2(dx).to_degrees() + 90.).rem_euclid(360.);
        picker::gradient((a << 8) | 255, (b << 8) | 255, angle)
    }

    pub(super) fn swap_stops(&mut self, cx: &mut Context<Self>) {
        if self.pointer.is_none() {
            let other = std::mem::replace(&mut self.gradient.other, self.brush.color);
            self.select_color(other, cx);
        }
    }

    pub(super) fn gradient_handles(&self, bounds: Bounds<Pixels>) -> Div {
        let Some(Drag::Gradient(start, end)) = &self.view.drag else {
            return div();
        };
        let scale = f32::from(bounds.size.width) / SIDE as f32;
        let mut handles = div().absolute().top(px(0.)).left(px(0.));
        for ((x, y), c) in [*start, *end]
            .into_iter()
            .zip(self.gradient.colors(self.brush.color))
        {
            handles = handles.child(
                div()
                    .absolute()
                    .left(bounds.origin.x + px((x as f32 + 0.5) * scale - 7.))
                    .top(bounds.origin.y + px((y as f32 + 0.5) * scale - 7.))
                    .size(px(14.))
                    .rounded_full()
                    .border_2()
                    .border_color(rgb(0x3278e6))
                    .bg(rgb(color(c))),
            );
        }
        handles
    }

    pub(super) fn gradient_controls(&self, cx: &mut Context<Self>) -> Div {
        let [a, b] = self.gradient.colors(self.brush.color).map(color);
        let row = || {
            div()
                .flex()
                .flex_wrap()
                .gap_1()
                .items_center()
                .justify_between()
        };
        let mut stops = row();
        for (label, end, c) in [("Start", false, a), ("End", true, b)] {
            stops = stops.child(
                button(label, self.gradient.editing_end == end)
                    .flex()
                    .items_center()
                    .gap_1()
                    .child(
                        div()
                            .size(px(14.))
                            .rounded_sm()
                            .bg(rgb(c))
                            .border_1()
                            .border_color(rgb(0x8491a6)),
                    )
                    .on_click(cx.listener(move |board, _, _, cx| {
                        if board.pointer.is_none() && board.gradient.editing_end != end {
                            board.gradient.editing_end = end;
                            board.swap_stops(cx);
                        }
                    })),
            );
        }
        let mut shape = row();
        for (label, radial) in [("Linear", false), ("Radial", true)] {
            shape = shape.child(
                button(label, self.gradient.radial == radial)
                    .flex_1()
                    .on_click(cx.listener(move |board, _, _, cx| {
                        board.gradient.radial = radial;
                        cx.notify();
                    })),
            );
        }
        let mut spread = row();
        for (label, value) in [
            ("Pad", Spread::Pad),
            ("Repeat", Spread::Repeat),
            ("Reflect", Spread::Reflect),
        ] {
            spread = spread.child(button(label, self.gradient.spread == value).on_click(
                cx.listener(move |board, _, _, cx| {
                    board.gradient.spread = value;
                    cx.notify();
                }),
            ));
        }
        div()
            .flex()
            .flex_col()
            .gap_2()
            .flex_none()
            .text_xs()
            .child(div().w_full().h(px(20.)).rounded_md().bg(picker::gradient(
                (a << 8) | 255,
                (b << 8) | 255,
                90.,
            )))
            .child(stops)
            .child(shape)
            .child(spread)
            .child(
                div()
                    .text_color(rgb(0xb7c4d7))
                    .child(if self.view.selection.is_some() {
                        "Apply to selection"
                    } else {
                        "Apply to entire layer"
                    }),
            )
    }
}
