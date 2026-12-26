// SPDX-License-Identifier: GPL-3.0-or-later
//! Still images for the two GPUI clients. Decode once, apply orientation, and
//! store only lossless pixels as the base for future edits and project saves.
use super::{Document, SIDE};
use image::{
    ColorType, DynamicImage, ImageDecoder, Limits,
    codecs::{jpeg::JpegDecoder, webp::WebPDecoder},
};
use std::io::Cursor;

#[cfg(target_arch = "wasm32")]
impl Document {
    pub(crate) fn jpeg(&self, quality: u8) -> image::ImageResult<Vec<u8>> {
        Self::jpeg_pixels(&self.flattened::<3>(), quality)
    }

    pub(crate) fn jpeg_pixels(pixels: &[u8], quality: u8) -> image::ImageResult<Vec<u8>> {
        let mut out = Vec::new();
        image::codecs::jpeg::JpegEncoder::new_with_quality(&mut out, quality.clamp(1, 100))
            .encode(pixels, SIDE, SIDE, image::ExtendedColorType::Rgb8)?;
        Ok(out)
    }

    pub(crate) fn webp(&self) -> image::ImageResult<Vec<u8>> {
        Self::webp_pixels(&self.flattened::<3>())
    }

    pub(crate) fn webp_pixels(pixels: &[u8]) -> image::ImageResult<Vec<u8>> {
        let mut out = Vec::new();
        image::codecs::webp::WebPEncoder::new_lossless(&mut out).encode(
            pixels,
            SIDE,
            SIDE,
            image::ExtendedColorType::Rgb8,
        )?;
        Ok(out)
    }
}

impl Document {
    pub(crate) fn import_jpeg(bytes: &[u8]) -> Option<(Self, Vec<u8>)> {
        Self::import_picture(JpegDecoder::new(Cursor::new(bytes)).ok()?)
    }

    pub(crate) fn import_webp(bytes: &[u8]) -> Option<(Self, Vec<u8>)> {
        let decoder = WebPDecoder::new(Cursor::new(bytes)).ok()?;
        if decoder.has_animation() {
            return None;
        }
        Self::import_picture(decoder)
    }

    fn import_picture(mut decoder: impl ImageDecoder) -> Option<(Self, Vec<u8>)> {
        let (w, h) = decoder.dimensions();
        if !(1..=SIDE).contains(&w) || !(1..=SIDE).contains(&h) {
            return None;
        }
        let mut limits = Limits::default();
        limits.max_image_width = Some(SIDE);
        limits.max_image_height = Some(SIDE);
        limits.max_alloc = Some(32 * 1024 * 1024);
        decoder.set_limits(limits).ok()?;
        let orientation = decoder.orientation().ok()?;
        let mut image = DynamicImage::from_decoder(decoder).ok()?;
        image.apply_orientation(orientation);
        let (width, height) = (image.width(), image.height());
        let color = match image.color() {
            ColorType::L8 => png::ColorType::Grayscale,
            ColorType::La8 => png::ColorType::GrayscaleAlpha,
            ColorType::Rgb8 => png::ColorType::Rgb,
            ColorType::Rgba8 => png::ColorType::Rgba,
            _ => return None,
        };
        Self::import_pixels(image.into_bytes(), width, height, color)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::session::Replica;
    use image::{
        ExtendedColorType, ImageEncoder,
        codecs::{jpeg::JpegEncoder, webp::WebPEncoder},
    };

    #[test]
    fn jpeg_rotates_once_and_keeps_decoded_pixels_on_project_reload() {
        let mut bytes = Vec::new();
        let mut encoder = JpegEncoder::new_with_quality(&mut bytes, 95);
        // TIFF orientation 6, stored inside JPEG APP1.
        encoder
            .set_exif_metadata(vec![
                73, 73, 42, 0, 8, 0, 0, 0, 1, 0, 18, 1, 3, 0, 1, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0,
            ])
            .unwrap();
        encoder
            .encode(&[42; 32 * 8], 32, 8, ExtendedColorType::L8)
            .unwrap();
        let session = Replica::from_file(&bytes).unwrap();
        let mid = SIDE / 2;
        let sample = session.drawing.color(mid, mid - 12);
        assert!(sample[0].abs_diff(42) <= 2);
        assert_eq!(session.drawing.color(mid - 12, mid), [255; 3]);
        let project = session.project().unwrap();
        assert!(project.starts_with(b"DPR2"));
        assert!(!project.windows(6).any(|s| s == b"Exif\0\0"));
        let restored = Replica::from_project(&project).unwrap();
        assert_eq!(restored.drawing.color(mid, mid - 12), sample);
        assert_eq!(restored.drawing.color(mid - 12, mid), [255; 3]);
    }

    #[test]
    fn webp_alpha_and_invalid_or_oversized_pictures() {
        let mut bytes = Vec::new();
        WebPEncoder::new_lossless(&mut bytes)
            .encode(
                &[0, 255, 0, 128, 255, 0, 0, 255],
                2,
                1,
                ExtendedColorType::Rgba8,
            )
            .unwrap();
        let local = Replica::from_file(&bytes).unwrap();
        assert_eq!(local.drawing.color(1023, 1023), [127, 255, 127]);
        assert_eq!(local.drawing.color(1024, 1023), [255, 0, 0]);
        assert!(Replica::from_file(&bytes[..14]).is_none());
        assert!(Replica::from_file(&[0xff, 0xd8, 0xff, 0]).is_none());
        let mut wide = Vec::new();
        JpegEncoder::new(&mut wide)
            .encode(
                &vec![0; SIDE as usize + 1],
                SIDE + 1,
                1,
                ExtendedColorType::L8,
            )
            .unwrap();
        assert!(Replica::from_file(&wide).is_none());
    }
}
