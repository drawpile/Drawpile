// SPDX-License-Identifier: GPL-3.0-or-later
use super::PointerEvent;
use super::{Board, panel_widths, toolbar_height};
use crate::hsv::Hsv;
use gpui::{
    Bounds, Context, Pixels, Window, canvas, div, fill, linear_color_stop, linear_gradient, point,
    prelude::*, px, rgb, rgba, size,
};
#[cfg(target_arch = "wasm32")]
use wasm_bindgen::JsCast;

#[derive(Clone, Copy)]
pub enum Channel {
    SaturationValue,
    Hue,
}

fn controls(window: &Window) -> (Bounds<Pixels>, Bounds<Pixels>) {
    let (settings, layers) = panel_widths(window);
    let viewport = window.viewport_size();
    let compact = viewport.width < px(680.);
    let available = (viewport.height - toolbar_height(window)) / if compact { 2. } else { 1. };
    let side = (settings - px(24.)).min((available - px(160.)).max(px(72.)));
    let origin = point(
        viewport.width - settings - if compact { px(0.) } else { layers } + (settings - side) / 2.,
        toolbar_height(window) + px(8.),
    );
    let wheel = Bounds {
        origin,
        size: size(side, side),
    };
    let square = Bounds {
        origin: origin + point(side * 0.21, side * 0.21),
        size: size(side * 0.58, side * 0.58),
    };
    (square, wheel)
}

fn hue_at(x: f32, y: f32) -> f32 {
    (x.atan2(-y) / std::f32::consts::TAU).rem_euclid(1.)
}

pub fn ring() -> std::sync::Arc<gpui::RenderImage> {
    let image = image::RgbaImage::from_fn(384, 384, |x, y| {
        let x = (x as f32 + 0.5) / 384. - 0.5;
        let y = (y as f32 + 0.5) / 384. - 0.5;
        let distance = x.hypot(y);
        if !(0.43..=0.5).contains(&distance) {
            return image::Rgba([0; 4]);
        }
        let [r, g, b] = Hsv {
            hue: hue_at(x, y),
            saturation: 1.,
            value: 1.,
        }
        .rgb();
        image::Rgba([b, g, r, 255])
    });
    std::sync::Arc::new(gpui::RenderImage::new(smallvec::smallvec![
        image::Frame::new(image)
    ]))
}

pub(super) fn gradient(from: u32, to: u32, angle: f32) -> gpui::Background {
    linear_gradient(
        angle,
        linear_color_stop(rgba(from), 0.),
        linear_color_stop(rgba(to), 1.),
    )
}

impl Board {
    pub fn pick_color(
        &mut self,
        event: &PointerEvent,
        window: &Window,
        cx: &mut Context<Self>,
    ) -> bool {
        let (square, wheel) = controls(window);
        let pos = point(px(event.client_x() as f32), px(event.client_y() as f32));
        let delta = pos - wheel.center();
        let x = f32::from(delta.x);
        let y = f32::from(delta.y);
        let id = event.pointer_id();
        if event.type_() == "pointerdown"
            && event.button() == 0
            && self.pointer.is_none()
            && self.color_drag.is_none()
        {
            let channel = if square.contains(&pos) {
                Channel::SaturationValue
            } else if (0.41..=0.53).contains(&(x.hypot(y) / f32::from(wheel.size.width))) {
                Channel::Hue
            } else {
                return false;
            };
            self.color_drag = Some((id, channel));
            #[cfg(target_arch = "wasm32")]
            if let Some(target) = event
                .target()
                .and_then(|target| target.dyn_into::<web_sys::Element>().ok())
            {
                let _ = target.set_pointer_capture(id);
            }
        }
        let Some((active, channel)) = self.color_drag else {
            return false;
        };
        if active != id {
            return false;
        }
        if matches!(
            event.type_().as_str(),
            "pointercancel" | "lostpointercapture"
        ) {
            self.color_drag = None;
            return true;
        }
        match channel {
            Channel::SaturationValue => {
                self.hsv.saturation = ((pos.x - square.origin.x) / square.size.width).clamp(0., 1.);
                self.hsv.value =
                    1. - ((pos.y - square.origin.y) / square.size.height).clamp(0., 1.);
            }
            Channel::Hue => self.hsv.hue = hue_at(x, y),
        }
        self.use_color(self.hsv.rgb(), cx);
        if event.buttons() == 0 {
            self.color_drag = None;
        }
        true
    }

    pub fn color_picker(&self, window: &Window) -> impl IntoElement {
        let (square, wheel) = controls(window);
        let ring = self.hue_ring.as_ref().unwrap().clone();
        let hsv = self.hsv;
        let [r, g, b] = self.brush.color;
        let [hr, hg, hb] = Hsv {
            hue: hsv.hue,
            saturation: 1.,
            value: 1.,
        }
        .rgb();
        let base = u32::from_be_bytes([hr, hg, hb, 255]);
        let angle = hsv.hue * std::f32::consts::TAU;
        let indicator = |left: gpui::Pixels, top: gpui::Pixels| {
            div()
                .absolute()
                .left(left - px(7.))
                .top(top - px(7.))
                .size(px(14.))
                .rounded_full()
                .border_1()
                .border_color(rgb(0x141414))
                .child(
                    div()
                        .size_full()
                        .rounded_full()
                        .border_2()
                        .border_color(rgb(0xffffff)),
                )
        };
        let side = wheel.size.width;
        div()
            .flex_none()
            .flex()
            .flex_col()
            .items_center()
            .child(
                div()
                    .relative()
                    .size(side)
                    .child(
                        canvas(
                            |_, _, _| (),
                            move |bounds, _, window, _| {
                                let _ = window.paint_image(
                                    bounds,
                                    bounds,
                                    gpui::Corners::default(),
                                    ring,
                                    0,
                                    false,
                                );
                                let square = Bounds {
                                    origin: bounds.origin + point(side * 0.21, side * 0.21),
                                    size: square.size,
                                };
                                window.paint_quad(fill(square, gradient(0xffffffff, base, 90.)));
                                window.paint_quad(fill(
                                    square,
                                    gradient(0x00000000, 0x000000ff, 180.),
                                ));
                            },
                        )
                        .size_full()
                        .cursor_crosshair(),
                    )
                    .child(indicator(
                        side * (0.21 + hsv.saturation * 0.58),
                        side * (0.79 - hsv.value * 0.58),
                    ))
                    .child(indicator(
                        side * (0.5 + 0.465 * angle.sin()),
                        side * (0.5 - 0.465 * angle.cos()),
                    )),
            )
            .child(
                div()
                    .text_sm()
                    .text_color(rgb(0xdde3ea))
                    .pt_1()
                    .child(format!("#{r:02X}{g:02X}{b:02X}")),
            )
    }
}
