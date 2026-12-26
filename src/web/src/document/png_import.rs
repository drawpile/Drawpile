// SPDX-License-Identifier: GPL-3.0-or-later
//! Local image import. Imported pixels become the immutable input to layer
//! replay. Never send the file or its metadata to a room.
use super::{Document, Drawing, SIDE, TILE};
use png::{BitDepth, Compression, Decoder, Encoder, Limits, Transformations};
use std::{io::Cursor, sync::Arc};

impl Document {
    pub(crate) fn import_png(bytes: &[u8]) -> Option<(Self, Vec<u8>)> {
        let mut decoder = Decoder::new(Cursor::new(bytes));
        decoder.set_limits(Limits {
            bytes: 32 * 1024 * 1024,
        });
        decoder.set_ignore_text_chunk(true);
        decoder.set_ignore_iccp_chunk(true);
        decoder.set_transformations(Transformations::normalize_to_color8());
        let header = decoder.read_header_info().ok()?;
        if header.width > SIDE || header.height > SIDE {
            return None;
        }
        let mut reader = decoder.read_info().ok()?;
        if reader.info().animation_control.is_some() {
            return None;
        }
        let mut pixels = vec![0; reader.output_buffer_size()?];
        let info = reader.next_frame(&mut pixels).ok()?;
        reader.finish().ok()?;
        if info.bit_depth != BitDepth::Eight {
            return None;
        }
        pixels.truncate(info.buffer_size());
        Self::import_pixels(pixels, info.width, info.height, info.color_type)
    }

    pub(super) fn import_pixels(
        mut pixels: Vec<u8>,
        width: u32,
        height: u32,
        color: png::ColorType,
    ) -> Option<(Self, Vec<u8>)> {
        if !(1..=SIDE).contains(&width)
            || !(1..=SIDE).contains(&height)
            || color == png::ColorType::Indexed
        {
            return None;
        }
        let channels = color.samples();
        let stride = width as usize * channels;
        if pixels.len() != stride * height as usize {
            return None;
        }
        let left = (SIDE - width) / 2;
        let top = (SIDE - height) / 2;
        let mut image = Drawing::default();
        for (row, bytes) in pixels.chunks_exact_mut(stride).enumerate() {
            let y = top + row as u32;
            // Fetch a destination tile once per span, skipping transparent spans.
            let mut x = left;
            let mut rest = bytes;
            while !rest.is_empty() {
                let length = (TILE - x % TILE) as usize;
                let (span, tail) = rest.split_at_mut((length * channels).min(rest.len()));
                if channels % 2 == 0 && span.chunks_exact(channels).all(|p| p[channels - 1] == 0) {
                    span.fill(0);
                    x += (span.len() / channels) as u32;
                    rest = tail;
                    continue;
                }
                let tile = image.tile_mut((x / TILE, y / TILE));
                for (i, pixel) in span.chunks_exact_mut(channels).enumerate() {
                    let (rgb, alpha) = match *pixel {
                        [gray] => ([gray; 3], 255),
                        [gray, a] => ([gray; 3], a),
                        [r, g, b] => ([r, g, b], 255),
                        [r, g, b, a] => ([r, g, b], a),
                        _ => return None,
                    };
                    if alpha == 0 {
                        pixel.fill(0);
                        continue;
                    }
                    let offset = ((y % TILE * TILE + x % TILE) as usize + i) * 4;
                    let premul = rgb.map(|c| ((c as u16 * alpha as u16 + 127) / 255) as u8);
                    tile[offset..offset + 3].copy_from_slice(&premul);
                    tile[offset + 3] = alpha;
                }
                x += (span.len() / channels) as u32;
                rest = tail;
            }
        }
        // Re-encode the visible source only. Exclude EXIF, text and trailing data.
        let mut source = Vec::new();
        let mut encoder = Encoder::new(&mut source, width, height);
        encoder.set_color(color);
        encoder.set_depth(BitDepth::Eight);
        encoder.set_compression(Compression::Fast);
        encoder
            .write_header()
            .ok()?
            .write_image_data(&pixels)
            .ok()?;
        let mut document = Self::default();
        let layer = Arc::make_mut(&mut document.layers[0]);
        layer.name = "Image".into();
        layer.base = image.clone();
        layer.drawing = image;
        Some((document, source))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        drawing::{Brush, Sample},
        session::{Command, Replica},
    };
    use png::ColorType;
    use std::collections::BTreeSet;

    fn image(width: u32, color: ColorType, data: &[u8]) -> Vec<u8> {
        let mut bytes = vec![];
        let mut encoder = Encoder::new(&mut bytes, width, 1);
        encoder.set_color(color);
        encoder.set_depth(BitDepth::Eight);
        encoder
            .write_header()
            .unwrap()
            .write_image_data(data)
            .unwrap();
        bytes
    }

    #[test]
    fn centered_png_survives_project_save_edit_and_undo() {
        let mut bytes = image(
            3,
            ColorType::Rgba,
            &[255, 0, 0, 255, 0, 0, 255, 128, 11, 22, 33, 0],
        );
        bytes.extend(b"ignored metadata");
        let mut session = Replica::from_file(&bytes).unwrap();
        let mid = SIDE / 2;
        let row = mid - 1;
        assert_eq!(session.drawing.color(mid - 2, row), [255, 0, 0]);
        assert_eq!(session.drawing.color(mid - 1, row), [127, 127, 255]);
        assert_eq!(session.drawing.color(mid, row), [255; 3]);
        assert_eq!(session.drawing.tile_ids().count(), 1);
        let mut dirty = BTreeSet::new();
        session.enqueue(
            Command::LayerPoint(
                0,
                Brush::default(),
                Sample {
                    x: (mid - 1) as f32,
                    y: row as f32,
                    pressure: 1.,
                },
            ),
            &mut dirty,
        );
        session.enqueue(Command::End, &mut dirty);
        let painted = session.drawing.color(mid - 1, row);
        assert_ne!(painted, [127, 127, 255]);
        let project = session.project().unwrap();
        assert!(!project.windows(16).any(|w| w == b"ignored metadata"));
        let mut loaded = Replica::from_file(&project).unwrap();
        assert_eq!(loaded.drawing.color(mid - 1, row), painted);
        loaded.enqueue(Command::Undo, &mut dirty);
        assert_eq!(loaded.drawing.color(mid - 1, row), [127, 127, 255]);
        loaded.enqueue(Command::Redo, &mut dirty);
        assert_eq!(loaded.drawing.color(mid - 1, row), painted);
        for _ in 0..16384 {
            loaded.enqueue(Command::End, &mut dirty);
        }
        let paged = loaded.project().unwrap();
        assert!(paged.starts_with(b"DPR3"));
        let mut local = Replica::from_file(&paged).unwrap();
        assert_eq!(local.drawing.color(mid - 1, row), painted);
        local.enqueue(Command::Undo, &mut dirty);
        assert_eq!(local.drawing.color(mid - 1, row), [127, 127, 255]);
    }

    #[test]
    fn span_boundaries_grayscale_and_invalid_inputs() {
        let bytes = image(130, ColorType::Grayscale, &[64; 130]);
        let local = Replica::from_file(&bytes).unwrap();
        assert_eq!(local.drawing.tile_ids().count(), 4);
        assert_eq!(local.drawing.color(SIDE / 2 + 64, SIDE / 2 - 1), [64; 3]);
        assert_eq!(local.drawing.color(SIDE / 2 + 65, SIDE / 2 - 1), [255; 3]);
        assert!(Replica::from_file(&bytes[..bytes.len() / 2]).is_none());
        assert!(Replica::from_file(b"DPR2\xff\xff\xff\xff").is_none());
        assert!(
            Replica::from_file(&image(
                SIDE + 1,
                ColorType::Grayscale,
                &vec![0; SIDE as usize + 1]
            ))
            .is_none()
        );
    }
}
