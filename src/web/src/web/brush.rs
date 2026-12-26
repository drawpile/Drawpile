// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, PointerEvent, button};
use crate::stabilizer::Mode;
use gpui::{Bounds, Context, Div, Pixels, div, prelude::*, px, rgb, rgba};
#[cfg(target_arch = "wasm32")]
use wasm_bindgen::{JsCast, prelude::*};

#[cfg(windows)]
pub(super) fn position(event: &PointerEvent) -> (f32, f32) {
    event.precise_position()
}

// The stable web-sys MouseEvent bindings return integer CSS pixels.
// Read the underlying PointerEvent values before scaling to the canvas.
#[cfg(target_arch = "wasm32")]
#[wasm_bindgen]
extern "C" {
    type Contact;
    #[wasm_bindgen(method, getter, structural, js_name = clientX)]
    fn x(this: &Contact) -> f32;
    #[wasm_bindgen(method, getter, structural, js_name = clientY)]
    fn y(this: &Contact) -> f32;
}

#[cfg(target_arch = "wasm32")]
pub(super) fn position(event: &PointerEvent) -> (f32, f32) {
    let contact = event.unchecked_ref::<Contact>();
    (contact.x(), contact.y())
}

impl Board {
    // The operating system cursor follows the raw input. Mark the actual
    // filtered tip separately, without writing an overlay to any layer.
    pub(super) fn pen_tip(&self, bounds: Bounds<Pixels>) -> Option<Div> {
        let (tip, diameter) = self.pen.tip()?;
        let scale = f32::from(bounds.size.width) / super::SIDE as f32;
        let size = (diameter * scale).max(8.) + 2.;
        Some(
            div()
                .absolute()
                .left(bounds.origin.x + px(tip.x * scale - size / 2.))
                .top(bounds.origin.y + px(tip.y * scale - size / 2.))
                .size(px(size))
                .rounded_full()
                .border_1()
                .border_color(rgba(0x111827bb))
                .child(
                    div()
                        .size_full()
                        .rounded_full()
                        .border_1()
                        .border_color(rgba(0xffffffee)),
                ),
        )
    }

    pub(super) fn pen_controls(&self, cx: &mut Context<Self>) -> Div {
        let settings = self.pen.settings;
        let mut modes = div().flex().gap_1().flex_wrap();
        for (label, mode) in [
            ("Off", Mode::Off),
            ("Average", Mode::Average),
            ("Timed", Mode::Timed),
        ] {
            modes = modes.child(button(label, settings.mode == mode).on_click(cx.listener(
                move |b, _, _, cx| {
                    b.pen.settings.mode = mode;
                    cx.notify();
                },
            )));
        }
        let mut controls = div()
            .id("freehand-options")
            .flex()
            .flex_col()
            .flex_none()
            .gap_1()
            .child(div().text_xs().text_color(rgb(0xb7c4d7)).child("Smoothing"))
            .child(modes);
        if settings.mode != Mode::Off {
            let strength = if settings.mode == Mode::Average {
                format!("{} points", settings.window)
            } else {
                format!("{} ms", settings.lag_ms)
            };
            controls = controls.child(
                div()
                    .flex()
                    .items_center()
                    .justify_between()
                    .child(button("−", false).on_click(cx.listener(|b, _, _, cx| {
                        b.pen.settings.adjust(false);
                        cx.notify();
                    })))
                    .child(strength)
                    .child(button("+", false).on_click(cx.listener(|b, _, _, cx| {
                        b.pen.settings.adjust(true);
                        cx.notify();
                    }))),
            );
            if settings.mode == Mode::Timed {
                controls = controls.child(button("Adjust for speed", settings.adaptive).on_click(
                    cx.listener(|b, _, _, cx| {
                        b.pen.settings.adaptive = !b.pen.settings.adaptive;
                        cx.notify();
                    }),
                ));
            }
            controls = controls.child(button("Finish strokes", settings.finish).on_click(
                cx.listener(|b, _, _, cx| {
                    b.pen.settings.finish = !b.pen.settings.finish;
                    cx.notify();
                }),
            ));
        }
        #[cfg(target_arch = "wasm32")]
        let pressure_available = true;
        #[cfg(windows)]
        let pressure_available = self.pressure_available();
        if pressure_available {
            controls = controls.child(button("Pen pressure", settings.pressure).on_click(
                cx.listener(|b, _, _, cx| {
                    b.pen.settings.pressure = !b.pen.settings.pressure;
                    cx.notify();
                }),
            ));
        }
        div().flex_none().child(controls)
    }
}
