// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, SIDE, button};
use crate::document::Document;
use gpui::{Context, Div, div, prelude::*, px, rgb, rgba};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum ExportFormat {
    Project,
    Png,
    Jpeg(u8),
    Webp,
    #[cfg(windows)]
    Ora,
}

impl ExportFormat {
    pub(super) fn filename(self) -> &'static str {
        match self {
            Self::Project => "drawing.dpr",
            Self::Png => "drawpile.png",
            Self::Jpeg(_) => "drawpile.jpg",
            Self::Webp => "drawpile.webp",
            #[cfg(windows)]
            Self::Ora => "drawpile.ora",
        }
    }

    #[cfg(target_arch = "wasm32")]
    pub(super) fn mime(self) -> &'static str {
        match self {
            Self::Project => "application/octet-stream",
            Self::Png => "image/png",
            Self::Jpeg(_) => "image/jpeg",
            Self::Webp => "image/webp",
        }
    }

    pub(super) fn encode(self, drawing: &Document) -> Option<Vec<u8>> {
        match self {
            Self::Project => None,
            Self::Png => drawing.png().ok(),
            Self::Jpeg(quality) => drawing.jpeg(quality).ok(),
            Self::Webp => drawing.webp().ok(),
            #[cfg(windows)]
            Self::Ora => None, // streamed directly to a temporary file
        }
    }
}

pub(super) struct ExportOptions {
    pub(super) open: bool,
    format: ExportFormat,
    quality: u8,
}

impl Default for ExportOptions {
    fn default() -> Self {
        Self {
            open: false,
            format: ExportFormat::Jpeg(90),
            quality: 90,
        }
    }
}

impl Board {
    pub(super) fn show_export(&mut self, cx: &mut Context<Self>) {
        if self.pointer.is_none() && self.color_drag.is_none() {
            self.export.open = true;
            cx.notify();
        }
    }

    fn close_export(&mut self, save: bool, cx: &mut Context<Self>) {
        self.export.open = false;
        cx.notify();
        if save {
            self.export_file(self.export.format, cx);
        }
    }

    fn change_quality(&mut self, delta: i16, cx: &mut Context<Self>) {
        let quality = (i16::from(self.export.quality) + delta).clamp(1, 100) as u8;
        self.export.quality = quality;
        self.export.format = ExportFormat::Jpeg(quality);
        cx.notify();
    }

    pub(super) fn export_key(&mut self, key: &str, cx: &mut Context<Self>) -> bool {
        match key {
            "escape" => self.close_export(false, cx),
            "enter" => self.close_export(true, cx),
            "arrowleft" | "left" if matches!(self.export.format, ExportFormat::Jpeg(_)) => {
                self.change_quality(-1, cx)
            }
            "arrowright" | "right" if matches!(self.export.format, ExportFormat::Jpeg(_)) => {
                self.change_quality(1, cx)
            }
            #[cfg(windows)]
            "4" => {
                self.export.format = ExportFormat::Ora;
                cx.notify();
            }
            "1" | "2" | "3" => {
                self.export.format = match key {
                    "1" => ExportFormat::Png,
                    "2" => ExportFormat::Jpeg(self.export.quality),
                    _ => ExportFormat::Webp,
                };
                cx.notify();
            }
            _ => return false,
        }
        true
    }

    pub(super) fn export_dialog(&self, cx: &mut Context<Self>) -> Div {
        let mut formats = div().flex().gap_2();
        for (label, format) in [
            ("PNG", ExportFormat::Png),
            ("JPEG", ExportFormat::Jpeg(self.export.quality)),
            ("WebP", ExportFormat::Webp),
            #[cfg(windows)]
            ("ORA", ExportFormat::Ora),
        ] {
            formats = formats.child(
                button(label, self.export.format == format)
                    .flex_1()
                    .text_center()
                    .on_click(cx.listener(move |board, _, _, cx| {
                        board.export.format = format;
                        cx.notify();
                    })),
            );
        }
        let layered = match self.export.format {
            #[cfg(windows)]
            ExportFormat::Ora => true,
            _ => false,
        };
        let scope = if layered {
            "All layers, including hidden"
        } else {
            "Visible layers on white"
        };
        let options = div().flex().h(px(32.)).items_center().justify_between();
        let options = if let ExportFormat::Jpeg(quality) = self.export.format {
            options.child("Quality").child(
                div()
                    .flex()
                    .items_center()
                    .gap_2()
                    .child(
                        button("−5", false)
                            .on_click(cx.listener(|b, _, _, cx| b.change_quality(-5, cx))),
                    )
                    .child(div().w(px(40.)).text_center().child(format!("{quality}%")))
                    .child(
                        button("+5", false)
                            .on_click(cx.listener(|b, _, _, cx| b.change_quality(5, cx))),
                    ),
            )
        } else if layered {
            options
                .text_color(rgb(0xadbcd1))
                .child("OpenRaster · No undo history")
        } else {
            options
                .text_color(rgb(0xadbcd1))
                .child("Lossless compression")
        };
        div()
            .absolute()
            .inset_0()
            .occlude()
            .flex()
            .items_center()
            .justify_center()
            .bg(rgba(0x0b0f17a0))
            .child(
                div()
                    .id("export-dialog")
                    .w(px(296.))
                    .max_w_full()
                    .p_4()
                    .flex()
                    .flex_col()
                    .gap_3()
                    .rounded_lg()
                    .border_1()
                    .border_color(rgb(0x465064))
                    .bg(rgb(0x242830))
                    .text_color(rgb(0xf1f5fc))
                    .text_sm()
                    .child(div().text_lg().child("Export image"))
                    .child(
                        div()
                            .text_xs()
                            .text_color(rgb(0xbac7da))
                            .child(format!("{SIDE} × {SIDE} px  ·  {scope}")),
                    )
                    .child(formats)
                    .child(options)
                    .child(
                        div()
                            .flex()
                            .gap_2()
                            .justify_end()
                            .child(
                                button("Cancel", false)
                                    .on_click(cx.listener(|b, _, _, cx| b.close_export(false, cx))),
                            )
                            .child(
                                button("Export", true)
                                    .on_click(cx.listener(|b, _, _, cx| b.close_export(true, cx))),
                            ),
                    ),
            )
    }
}
