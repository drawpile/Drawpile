// SPDX-License-Identifier: GPL-3.0-or-later
//! OpenRaster 0.0.6 export. Write one PNG at a time. The ZIP members are
//! already compressed or small, so only the stored method is needed.
use super::{Blend, Document, Layer, SIDE, TILE};
use std::io::{self, Write};

const MIME: &[u8] = b"image/openraster";
const THUMB: u32 = 256;

// Only internally generated ASCII paths enter the archive. Layer names go in
// the XML manifest and are never interpreted as paths. No ZIP64 or seeking.
pub(crate) struct Archive<W> {
    output: W,
    directory: Vec<u8>,
    count: u16,
    offset: u32,
    stack: String,
}

fn limit() -> io::Error {
    io::Error::other("OpenRaster file exceeds ZIP32 limits")
}

impl<W: Write> Archive<W> {
    pub(crate) fn new(output: W) -> io::Result<Self> {
        let mut writer = Self {
            output,
            directory: Vec::new(),
            count: 0,
            offset: 0,
            stack: format!(
                r#"<?xml version="1.0" encoding="UTF-8"?><image w="{SIDE}" h="{SIDE}" version="0.0.6"><stack>"#
            ),
        };
        writer.entry("mimetype", MIME)?;
        Ok(writer)
    }

    fn entry(&mut self, name: &str, data: &[u8]) -> io::Result<()> {
        let size = u32::try_from(data.len()).map_err(|_| limit())?;
        let len = u16::try_from(name.len()).map_err(|_| limit())?;
        let next = self
            .offset
            .checked_add(30 + u32::from(len))
            .and_then(|p| p.checked_add(size))
            .ok_or_else(limit)?;
        self.count = self.count.checked_add(1).ok_or_else(limit)?;

        let mut header = [0; 30];
        header[..4].copy_from_slice(b"PK\x03\x04");
        header[4] = 20; // version 2.0
        header[12] = 33; // DOS date 1980-01-01
        header[14..18].copy_from_slice(&crc32fast::hash(data).to_le_bytes());
        header[18..22].copy_from_slice(&size.to_le_bytes());
        header[22..26].copy_from_slice(&size.to_le_bytes());
        header[26..28].copy_from_slice(&len.to_le_bytes());
        self.output.write_all(&header)?;
        self.output.write_all(name.as_bytes())?;
        self.output.write_all(data)?;

        self.directory.extend_from_slice(b"PK\x01\x02\x14\x00");
        self.directory.extend_from_slice(&header[4..]);
        self.directory.extend_from_slice(&[0; 10]);
        self.directory.extend_from_slice(&self.offset.to_le_bytes());
        self.directory.extend_from_slice(name.as_bytes());
        self.offset = next;
        Ok(())
    }

    pub(crate) fn layer(&mut self, layer: &Layer, x: u32, y: u32, png: &[u8]) -> io::Result<()> {
        let path = format!("data/layer-{:04}.png", self.count);
        self.entry(&path, png)?;
        let name = layer
            .name
            .replace(['\u{fffe}', '\u{ffff}'], "�")
            .replace('&', "&amp;")
            .replace('"', "&quot;")
            .replace('<', "&lt;")
            .replace('>', "&gt;");
        let visibility = if layer.visible { "visible" } else { "hidden" };
        let locked = if layer.locked { "true" } else { "false" };
        let opacity = f64::from(layer.opacity) / 100.;
        let op = match layer.blend {
            Blend::Normal => "svg:src-over",
            Blend::Multiply => "svg:multiply",
            Blend::Screen => "svg:screen",
            Blend::Overlay => "svg:overlay",
            Blend::Lighten => "svg:lighten",
            Blend::Darken => "svg:darken",
            Blend::Add => "svg:plus",
            Blend::Subtract => "krita:subtract",
            Blend::Difference => "svg:difference",
            Blend::HardLight => "svg:hard-light",
            Blend::PinLight => "krita:pin_light",
        };
        self.stack.push_str(&format!(r#"<layer name="{name}" src="{path}" x="{x}" y="{y}" opacity="{opacity:.2}" visibility="{visibility}" edit-locked="{locked}" composite-op="{op}"/>"#));
        Ok(())
    }

    pub(crate) fn finish(mut self, merged: &[u8], thumbnail: &[u8]) -> io::Result<W> {
        // The editor always composites on white. Keep it separately editable
        // rather than flattening the bottom transparent painting layer.
        self.stack.push_str(r#"<layer name="Background" src="data/background.png" edit-locked="true"/></stack></image>"#);
        self.entry("data/background.png", &white_background()?)?;
        let stack = std::mem::take(&mut self.stack);
        self.entry("stack.xml", stack.as_bytes())?;
        self.entry("mergedimage.png", merged)?;
        self.entry("Thumbnails/thumbnail.png", thumbnail)?;

        let size = u32::try_from(self.directory.len()).map_err(|_| limit())?;
        self.offset
            .checked_add(size)
            .and_then(|n| n.checked_add(22))
            .ok_or_else(limit)?;
        self.output.write_all(&self.directory)?;
        self.output.write_all(b"PK\x05\x06\0\0\0\0")?;
        self.output.write_all(&self.count.to_le_bytes().repeat(2))?;
        self.output.write_all(&size.to_le_bytes())?;
        self.output.write_all(&self.offset.to_le_bytes())?;
        self.output.write_all(&[0, 0])?;
        self.output.flush()?;
        Ok(self.output)
    }
}

fn white_background() -> io::Result<Vec<u8>> {
    let mut data = Vec::new();
    let mut encoder = png::Encoder::new(&mut data, SIDE, SIDE);
    encoder.set_color(png::ColorType::Grayscale);
    encoder.set_depth(png::BitDepth::One);
    encoder.set_compression(png::Compression::Fast);
    encoder
        .write_header()?
        .write_image_data(&vec![255; (SIDE * SIDE / 8) as usize])?;
    Ok(data)
}

pub(crate) struct LayerImage<'a> {
    layer: &'a Layer,
    pub x: u32,
    pub y: u32,
    pub width: u32,
    pub height: u32,
}

impl Layer {
    pub(crate) fn ora_image(&self) -> LayerImage<'_> {
        let mut x = SIDE;
        let mut y = SIDE;
        let mut right = 0;
        let mut bottom = 0;
        for &(tx, ty) in self.drawing.tiles.keys() {
            x = x.min(tx * TILE);
            y = y.min(ty * TILE);
            right = right.max((tx + 1) * TILE);
            bottom = bottom.max((ty + 1) * TILE);
        }
        if right == 0 {
            return LayerImage {
                layer: self,
                x: 0,
                y: 0,
                width: 1,
                height: 1,
            };
        }
        LayerImage {
            layer: self,
            x,
            y,
            width: right - x,
            height: bottom - y,
        }
    }
}

impl LayerImage<'_> {
    pub fn len(&self) -> usize {
        (self.width * self.height * 4) as usize
    }

    pub fn strip_len(&self) -> usize {
        (self.width * self.height.min(TILE) * 4) as usize
    }

    // A strip holds one tile row, or one transparent pixel for an empty layer.
    // The browser reuses the strip when transferring a large image to JS.
    pub fn write_strip(&self, index: usize, rgba: &mut [u8]) {
        debug_assert_eq!(rgba.len(), self.strip_len());
        rgba.fill(0);
        let ty = self.y / TILE + index as u32;
        for col in 0..self.width / TILE {
            let tx = self.x / TILE + col;
            let Some(tile) = self.layer.drawing.tiles.get(&(tx, ty)) else {
                continue;
            };
            let base = col * TILE;
            let pixels = tile.pixels();
            for (r, row) in pixels.chunks_exact(TILE as usize * 4).enumerate() {
                let start = (base as usize + r * self.width as usize) * 4;
                for (pixel, src) in rgba[start..start + row.len()]
                    .chunks_exact_mut(4)
                    .zip(row.chunks_exact(4))
                {
                    let a = u32::from(src[3]);
                    if a == 0 {
                        continue;
                    }
                    for i in 0..3 {
                        pixel[i] = ((u32::from(src[i]) * 255 + a / 2) / a).min(255) as u8;
                    }
                    pixel[3] = src[3];
                }
            }
        }
    }

    pub fn pixels(&self) -> Vec<u8> {
        let mut rgba = vec![0; self.len()];
        for (index, strip) in rgba.chunks_exact_mut(self.strip_len()).enumerate() {
            self.write_strip(index, strip);
        }
        rgba
    }
}

pub(crate) fn thumbnail(pixels: &[u8]) -> io::Result<Vec<u8>> {
    const SCALE: usize = (SIDE / THUMB) as usize;
    const AREA: u32 = (SCALE * SCALE) as u32;
    let mut small = vec![0; (THUMB * THUMB * 4) as usize];
    for (y, strip) in pixels.chunks_exact(SIDE as usize * 4 * SCALE).enumerate() {
        for x in 0..THUMB as usize {
            let mut sum = [0u32; 4];
            for row in strip.chunks_exact(SIDE as usize * 4) {
                for p in row[x * SCALE * 4..][..SCALE * 4].chunks_exact(4) {
                    for i in 0..4 {
                        sum[i] += u32::from(p[i]);
                    }
                }
            }
            let start = (y * THUMB as usize + x) * 4;
            for i in 0..4 {
                small[start + i] = ((sum[i] + AREA / 2) / AREA) as u8;
            }
        }
    }
    Ok(Document::rgba_png(THUMB, THUMB, &small)?)
}

impl Document {
    pub fn write_ora(&self, output: impl Write) -> io::Result<()> {
        let mut archive = Archive::new(output)?;
        for layer in self.layers.iter().rev() {
            let image = layer.ora_image();
            let png = Self::rgba_png(image.width, image.height, &image.pixels())?;
            archive.layer(layer, image.x, image.y, &png)?;
        }
        let pixels = self.flattened::<4>();
        archive.finish(&Self::png_pixels(&pixels)?, &thumbnail(&pixels)?)?;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        document::LayerChange,
        drawing::{Brush, Sample},
    };
    use std::collections::BTreeSet;

    fn fixture(count: u64) -> Document {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        for i in 1..=count {
            doc.add(i);
            doc.point(
                i,
                i,
                Brush {
                    color: [255, 32, 0],
                    ..Brush::default()
                },
                Sample {
                    x: (i % 16 * 128 + 30) as f32,
                    y: (i / 16 * 128 + 20) as f32,
                    pressure: 0.7,
                },
                &mut dirty,
            );
            doc.end(i);
        }
        doc.rename(count, "描画 & <mask> \"1\"");
        for change in [
            LayerChange::Blend(Blend::Multiply),
            LayerChange::Opacity(70),
            LayerChange::Visible(false),
            LayerChange::Lock(true),
        ] {
            doc.change_layer(count, change, &mut dirty);
        }
        doc
    }

    #[test]
    fn cropped_rgba_preserves_translucent_and_blank_layers() {
        let doc = fixture(2);
        let image = doc.layer(2).unwrap().ora_image();
        assert_eq!(
            (image.x, image.y, image.width, image.height),
            (256, 0, TILE, TILE)
        );
        let start = ((20 * TILE + 30) * 4) as usize;
        let pixel = &image.pixels()[start..start + 4];
        assert_eq!(pixel[0], 255);
        assert!(pixel[1].abs_diff(32) <= 1);
        assert_eq!(pixel[2], 0);
        assert!((1..255).contains(&pixel[3]));
        let blank = doc.layer(0).unwrap().ora_image();
        assert_eq!((blank.x, blank.y, blank.width, blank.height), (0, 0, 1, 1));
        assert_eq!(blank.pixels(), [0; 4]);
    }

    #[test]
    fn sparse_strips_clear_previous_pixels_and_respect_crop() {
        let mut layer = fixture(2).layer(2).unwrap().clone();
        let tile = layer.drawing.tiles[&(4, 0)].clone();
        layer.drawing.tiles.clear();
        layer.drawing.tiles.insert((4, 3), tile.clone());
        layer.drawing.tiles.insert((6, 5), tile);
        let image = layer.ora_image();
        assert_eq!((image.x, image.y), (4 * TILE, 3 * TILE));
        assert_eq!((image.width, image.height), (3 * TILE, 3 * TILE));
        let mut strip = vec![255; image.strip_len()];
        image.write_strip(0, &mut strip);
        let at = ((20 * image.width + 30) * 4) as usize;
        let alpha = strip[at + 3];
        assert!(alpha > 0);
        image.write_strip(1, &mut strip);
        assert!(strip.iter().all(|v| *v == 0));
        image.write_strip(2, &mut strip);
        assert_eq!(strip[at + 3], 0);
        assert_eq!(strip[at + 8 * TILE as usize + 3], alpha);
    }

    #[test]
    fn archive_order_crc_and_manifest() {
        let doc = fixture(2);
        let mut bytes = Vec::new();
        doc.write_ora(&mut bytes).unwrap();
        let footer = &bytes[bytes.len() - 22..];
        assert_eq!(&footer[..4], b"PK\x05\x06");
        let n = u16::from_le_bytes(footer[10..12].try_into().unwrap());
        let read32 = |field: &[u8]| u32::from_le_bytes(field.try_into().unwrap()) as usize;
        let mut pos = read32(&footer[16..20]);
        let mut names = Vec::new();
        for _ in 0..n {
            let entry = &bytes[pos..];
            assert_eq!(&entry[..4], b"PK\x01\x02");
            let len = u16::from_le_bytes(entry[28..30].try_into().unwrap()) as usize;
            let name = std::str::from_utf8(&entry[46..46 + len]).unwrap();
            let offset = read32(&entry[42..46]);
            let local = &bytes[offset..];
            assert_eq!(&local[..4], b"PK\x03\x04");
            assert_eq!(&local[30..30 + len], name.as_bytes());
            let start = 30 + len;
            let data = &local[start..start + read32(&entry[24..28])];
            assert_eq!(crc32fast::hash(data) as usize, read32(&entry[16..20]));
            match name {
                "mimetype" => {
                    assert_eq!(offset, 0);
                    assert_eq!(data, MIME);
                }
                "stack.xml" => {
                    let xml = std::str::from_utf8(data).unwrap();
                    assert!(xml.contains("描画 &amp; &lt;mask&gt; &quot;1&quot;"));
                    assert!(xml.contains(r#"src="data/layer-0001.png" x="256" y="0" opacity="0.70" visibility="hidden" edit-locked="true" composite-op="svg:multiply""#));
                    assert!(xml.ends_with("</stack></image>"));
                }
                "mergedimage.png" => assert_eq!(data, doc.png().unwrap()),
                _ => assert_eq!(&data[..8], b"\x89PNG\r\n\x1a\n"),
            }
            names.push(name);
            pos += 46 + len;
        }
        assert_eq!(
            names,
            [
                "mimetype",
                "data/layer-0001.png",
                "data/layer-0002.png",
                "data/layer-0003.png",
                "data/background.png",
                "stack.xml",
                "mergedimage.png",
                "Thumbnails/thumbnail.png"
            ]
        );
        assert_eq!(pos, bytes.len() - 22);
    }

    #[test]
    fn rejects_overflow_and_short_writes() {
        assert!(Archive::new(&mut [0u8; 20][..]).is_err());
        let mut archive = Archive::new(Vec::new()).unwrap();
        archive.offset = u32::MAX - 16;
        assert!(archive.entry("layer", b"png").is_err());
    }

    #[test]
    #[ignore = "manual layered export benchmark and optional external reader fixture"]
    fn ora_128_layers() {
        let doc = fixture(127);
        let start = std::time::Instant::now();
        let mut data = Vec::new();
        doc.write_ora(&mut data).unwrap();
        println!("128 layers, {} bytes, {:?}", data.len(), start.elapsed());
        if let Some(path) = std::env::var_os("DRAWPILE_ORA_FIXTURE") {
            std::fs::File::create_new(path)
                .unwrap()
                .write_all(&data)
                .unwrap();
        }
    }
}
