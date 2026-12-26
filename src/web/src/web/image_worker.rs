// SPDX-License-Identifier: GPL-3.0-or-later
//! The UI takes a copy-on-write snapshot and composites it in tile rows.
//! A short-lived worker reuses the compiled module with its own linear memory.
use super::{
    ExportFormat,
    tools::{download_array, download_parts, yield_to_browser},
};
use crate::{
    document::{Document, ora},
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
        width: u32,
        height: u32,
    ) -> Result<Uint8Array, JsValue>;
}

#[wasm_bindgen]
pub fn encode_image(
    pixels: &[u8],
    mime: &str,
    quality: u8,
    width: u32,
    height: u32,
) -> Result<Vec<u8>, JsError> {
    let count = (SIDE * SIDE) as usize;
    match mime {
        "image/png"
            if (1..=SIDE).contains(&width)
                && (1..=SIDE).contains(&height)
                && pixels.len() == (width * height * 4) as usize =>
        {
            Ok(Document::rgba_png(width, height, pixels)?)
        }
        "image/openraster" if pixels.len() == count * 4 => {
            // Return both previews in one transfer of the composite.
            let thumb = ora::thumbnail(pixels)?;
            let mut bytes = (thumb.len() as u32).to_le_bytes().to_vec();
            bytes.extend_from_slice(&thumb);
            bytes.extend(Document::png_pixels(pixels)?);
            Ok(bytes)
        }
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
        ExportFormat::Png | ExportFormat::Ora => (composite::<4>(snapshot).await?, 0),
        ExportFormat::Jpeg(q) => (composite::<3>(snapshot).await?, q),
        ExportFormat::Webp => (composite::<3>(snapshot).await?, 0),
        ExportFormat::Project => unreachable!(),
    };
    encode(
        wasm_bindgen::module(),
        pixels,
        format.mime(),
        quality,
        SIDE,
        SIDE,
    )
    .await
}

// The archive is not a single contiguous allocation in the UI WASM heap.
// Blob construction can consume the individual entries directly.
struct Parts(js_sys::Array);
impl std::io::Write for Parts {
    fn write(&mut self, bytes: &[u8]) -> std::io::Result<usize> {
        self.0.push(&Uint8Array::from(bytes));
        Ok(bytes.len())
    }
    fn flush(&mut self) -> std::io::Result<()> {
        Ok(())
    }
}

async fn layer_pixels(image: &ora::LayerImage<'_>) -> Result<Uint8Array, JsValue> {
    let clock = web_sys::window().unwrap().performance().unwrap();
    let mut deadline = clock.now() + 5.;
    let pixels = Uint8Array::new_with_length(image.len() as u32);
    let mut strip = vec![0; image.strip_len()];
    for index in 0..image.len() / strip.len() {
        image.write_strip(index, &mut strip);
        let offset = (index * strip.len()) as u32;
        pixels
            .subarray(offset, offset + strip.len() as u32)
            .copy_from(&strip);
        if clock.now() >= deadline {
            JsFuture::from(yield_to_browser()).await?;
            deadline = clock.now() + 5.;
        }
    }
    Ok(pixels)
}

async fn save_ora(snapshot: &Document) -> Result<(), JsValue> {
    let format = ExportFormat::Ora;
    let mut archive = ora::Archive::new(Parts(js_sys::Array::new())).map_err(JsError::from)?;
    let clock = web_sys::window().unwrap().performance().unwrap();
    let mut deadline = clock.now() + 5.;
    for layer in snapshot.layers.iter().rev() {
        let image = layer.ora_image();
        // Do not pay worker startup for the small personal brush layers.
        let encoded = if image.len() > 256 * 1024 {
            encode(
                wasm_bindgen::module(),
                layer_pixels(&image).await?,
                "image/png",
                0,
                image.width,
                image.height,
            )
            .await
            .ok()
            .map(|bytes| bytes.to_vec())
        } else {
            None
        };
        let png = match encoded {
            Some(png) => png,
            None => Document::rgba_png(image.width, image.height, &image.pixels())
                .map_err(JsError::from)?,
        };
        archive
            .layer(layer, image.x, image.y, &png)
            .map_err(JsError::from)?;
        if clock.now() >= deadline {
            JsFuture::from(yield_to_browser()).await?;
            deadline = clock.now() + 5.;
        }
    }
    let previews = match run(snapshot, format).await {
        Ok(bytes) => bytes.to_vec(),
        Err(_) => {
            let pixels = composite::<4>(snapshot).await?.to_vec();
            encode_image(&pixels, format.mime(), 0, SIDE, SIDE)?
        }
    };
    let (len, images) = previews
        .split_at_checked(4)
        .ok_or_else(|| JsError::new("Missing ORA previews"))?;
    let len = u32::from_le_bytes(len.try_into().unwrap()) as usize;
    let (thumbnail, merged) = images
        .split_at_checked(len)
        .ok_or_else(|| JsError::new("Invalid ORA previews"))?;
    let parts = archive.finish(merged, thumbnail).map_err(JsError::from)?;
    download_parts(&parts.0, format.mime(), format.filename())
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
        if format == ExportFormat::Ora {
            let result = save_ora(&snapshot).await;
            let _ = body.remove_attribute("data-exporting");
            if result.is_err() {
                let _ = window.alert_with_message("OpenRaster export failed");
            }
            return;
        }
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
