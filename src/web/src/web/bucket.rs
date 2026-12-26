// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, button};
use crate::{
    raster::{Bucket, FillArea, Raster},
    session::Command,
};
use gpui::{Context, Div, div, prelude::*, rgb};

pub(super) struct Settings {
    pub similar: bool,
    tolerance: u8,
    opacity: u8,
    preserve_alpha: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            similar: false,
            tolerance: 0,
            opacity: 100,
            preserve_alpha: false,
        }
    }
}

impl Board {
    fn adjust_opacity(&mut self, delta: i8, cx: &mut Context<Self>) {
        let fill = &mut self.view.fill;
        fill.opacity = fill.opacity.saturating_add_signed(delta).clamp(1, 100);
        cx.notify();
    }

    pub(super) fn adjust_tolerance(&mut self, delta: i8, cx: &mut Context<Self>) {
        let fill = &mut self.view.fill;
        fill.tolerance = fill.tolerance.saturating_add_signed(delta).min(100);
        cx.notify();
    }

    pub(super) fn bucket_at(&mut self, (x, y): (u32, u32), cx: &mut Context<Self>) {
        let fill = &self.view.fill;
        let color = self.brush.color;
        let mut op = Bucket::exact(x, y, color);
        if let Some(rect) = self.view.selection {
            op.rect = rect;
        }
        op.area = if fill.similar {
            FillArea::Similar
        } else {
            FillArea::Connected
        };
        op.tolerance = fill.tolerance;
        op.opacity = fill.opacity;
        op.preserve_alpha = fill.preserve_alpha;
        if !op.valid() {
            return;
        }
        let effect = if self.view.selection.is_none()
            && !fill.similar
            && fill.tolerance == 0
            && fill.opacity == 100
            && !fill.preserve_alpha
        {
            Raster::Fill { x, y, color }
        } else {
            Raster::Bucket(op)
        };
        if self.ensure_edit_layer(cx) {
            self.action(Command::Raster(self.active, effect), cx);
        }
    }

    fn fill_selection(&mut self, cx: &mut Context<Self>) {
        if let Some(rect) = self.view.selection
            && self.pointer.is_none()
            && self.ensure_edit_layer(cx)
        {
            let op = Bucket {
                rect,
                area: FillArea::Selection,
                opacity: self.view.fill.opacity,
                preserve_alpha: self.view.fill.preserve_alpha,
                ..Bucket::exact(rect.x, rect.y, self.brush.color)
            };
            self.action(Command::Raster(self.active, Raster::Bucket(op)), cx);
        }
    }

    pub(super) fn bucket_controls(&self, cx: &mut Context<Self>) -> Div {
        let fill = &self.view.fill;
        let mut area = div().flex().flex_wrap().gap_1();
        for (label, similar) in [("Connected", false), ("Similar", true)] {
            area = area.child(button(label, fill.similar == similar).on_click(cx.listener(
                move |board, _, _, cx| {
                    board.view.fill.similar = similar;
                    cx.notify();
                },
            )));
        }
        let adjust = div()
            .id("fill-tolerance")
            .flex()
            .items_center()
            .justify_between()
            .child(
                button("−", false)
                    .on_click(cx.listener(|board, _, _, cx| board.adjust_tolerance(-5, cx))),
            )
            .child(format!("{}%", fill.tolerance))
            .child(
                button("+", false)
                    .on_click(cx.listener(|board, _, _, cx| board.adjust_tolerance(5, cx))),
            );
        let opacity = div()
            .id("fill-opacity")
            .flex()
            .items_center()
            .justify_between()
            .child(button("−", false).on_click(cx.listener(|b, _, _, cx| b.adjust_opacity(-5, cx))))
            .child(format!("{}%", fill.opacity))
            .child(button("+", false).on_click(cx.listener(|b, _, _, cx| b.adjust_opacity(5, cx))));
        let mut controls = div()
            .flex()
            .flex_col()
            .flex_none()
            .gap_1()
            .child(area)
            .child(div().text_xs().text_color(rgb(0xb7c4d7)).child("Tolerance"))
            .child(adjust)
            .child(div().text_xs().text_color(rgb(0xb7c4d7)).child("Opacity"))
            .child(opacity)
            .child(
                button("Keep alpha", fill.preserve_alpha).on_click(cx.listener(
                    |board, _, _, cx| {
                        board.view.fill.preserve_alpha = !board.view.fill.preserve_alpha;
                        cx.notify();
                    },
                )),
            );
        if self.view.selection.is_some() {
            controls = controls.child(
                button("Fill selection", false)
                    .on_click(cx.listener(|board, _, _, cx| board.fill_selection(cx))),
            );
        }
        controls
    }
}
