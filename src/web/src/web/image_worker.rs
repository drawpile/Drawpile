// SPDX-License-Identifier: GPL-3.0-or-later
//! The UI takes a copy-on-write snapshot and composites it in tile rows.
//! A short-lived worker reuses the compiled module with its own linear memory.
use super::{
    ExportFormat,
    tools::{download_array, yield_to_browser},
};
use crate::{
    document::Document,
    drawing::{SIDE, TILE},
};
use js_sys::Uint8Array;
use wasm_bindgen::prelude::*;
use wasm_bindgen_futures::{JsFuture, spawn_local};

#[wasm_bindgen]
extern "C" {
    #[wasm_bindgen(catch, js_namespace = window, js_name = drawpileEncode)]
    async fn encode(
        module: JsValue,
        pixels: Uint8Array,
        mime: &str,
        quality: u8,
    ) -> Result<Uint8Array, JsValue>;
}

#[wasm_bindgen]
pub fn encode_image(pixels: &[u8], mime: &str, quality: u8) -> Result<Vec<u8>, JsError> {
    let count = (SIDE * SIDE) as usize;
    match mime {
        "image/png" if pixels.len() == count * 4 => Ok(Document::png_pixels(pixels)?),
        "image/jpeg" if pixels.len() == count * 3 => Ok(Document::jpeg_pixels(pixels, quality)?),
        "image/webp" if pixels.len() == count * 3 => Ok(Document::webp_pixels(pixels)?),
        _ => Err(JsError::new("Invalid export format or pixel count")),
    }
}

async fn composite<const CHANNELS: usize>(snapshot: &Document) -> Result<Uint8Array, JsValue> {
    let clock = web_sys::window().unwrap().performance().unwrap();
    let pixels = Uint8Array::new_with_length(SIDE * SIDE * CHANNELS as u32);
    let mut strip = vec![0; (TILE * SIDE) as usize * CHANNELS];
    let mut deadline = clock.now() + 5.;
    for y in 0..SIDE / TILE {
        strip.fill(255);
        for x in (0..SIDE / TILE).step_by(4) {
            snapshot.flatten_tiles::<CHANNELS>(y, x..(x + 4).min(SIDE / TILE), &mut strip);
            if clock.now() >= deadline {
                JsFuture::from(yield_to_browser()).await?;
                deadline = clock.now() + 5.;
            }
        }
        let offset = y * strip.len() as u32;
        pixels
            .subarray(offset, offset + strip.len() as u32)
            .copy_from(&strip);
    }
    Ok(pixels)
}

async fn run(snapshot: &Document, format: ExportFormat) -> Result<Uint8Array, JsValue> {
    let (pixels, quality) = match format {
        ExportFormat::Png => (composite::<4>(snapshot).await?, 0),
        ExportFormat::Jpeg(q) => (composite::<3>(snapshot).await?, q),
        ExportFormat::Webp => (composite::<3>(snapshot).await?, 0),
        ExportFormat::Project => unreachable!(),
    };
    encode(wasm_bindgen::module(), pixels, format.mime(), quality).await
}

pub(super) fn save(drawing: &Document, format: ExportFormat) {
    let window = web_sys::window().unwrap();
    let body = window.document().unwrap().body().unwrap();
    // Bound temporary storage even when a shortcut is held down.
    if body.has_attribute("data-exporting") {
        return;
    }
    let _ = body.set_attribute("data-exporting", format.filename());
    let snapshot = drawing.clone();
    spawn_local(async move {
        let result = run(&snapshot, format).await.or_else(|err| {
            // Module workers can be unavailable or blocked by the site's CSP.
            // The input buffer may have been transferred, so use the snapshot.
            format
                .encode(&snapshot)
                .map(|data| Uint8Array::from(data.as_slice()))
                .ok_or(err)
        });
        let _ = body.remove_attribute("data-exporting");
        if result
            .and_then(|data| download_array(&data, format.mime(), format.filename()))
            .is_err()
        {
            let _ = window.alert_with_message("Image export failed");
        }
    });
}
