// SPDX-License-Identifier: GPL-3.0-or-later
use super::Board;
use crate::drawing::{SIDE, TILE, Tile, TileId};
use gpui::{RenderImage, Window};
use image::{Frame, Rgba, RgbaImage};
use std::{
    collections::BTreeMap,
    sync::{Arc, Weak},
};

pub(super) const SIZE: u32 = SIDE / TILE;

pub struct Thumbnail {
    tiles: BTreeMap<TileId, Weak<Tile>>,
    pixels: RgbaImage,
    pub image: Option<Arc<RenderImage>>,
}

fn background(x: u32, y: u32) -> u8 {
    if (x / 4 + y / 4) % 2 == 0 { 230 } else { 191 }
}

fn pixel(x: u32, y: u32, tile: Option<&Arc<Tile>>) -> Rgba<u8> {
    let bg = background(x, y);
    let Some(tile) = tile else {
        return Rgba([bg, bg, bg, 255]);
    };
    if let Tile::Gradient(effect, id) = tile.as_ref() {
        let [r, g, b] = effect.thumbnail(*id);
        return Rgba([b, g, r, 255]);
    }
    // Each preview pixel summarizes one premultiplied RGBA tile.
    let mut sums = [0u32; 4];
    tile.spans(|_, bytes| {
        for sample in bytes.chunks_exact(4) {
            for (sum, channel) in sums.iter_mut().zip(sample) {
                *sum += *channel as u32;
            }
        }
    });
    let [r, g, b, a] = sums.map(|sum| sum as f32 / (TILE * TILE) as f32);
    if a == 0. {
        return Rgba([bg, bg, bg, 255]);
    }
    // Boost faint marks so a thin stroke remains visible at 1:64 scale.
    let coverage = (a / 255.).sqrt();
    let channel =
        |sum: f32| (bg as f32 * (1. - coverage) + sum / a * 255. * coverage).round() as u8;
    Rgba([channel(b), channel(g), channel(r), 255])
}

impl Board {
    pub fn update_thumbnails(&mut self, window: &mut Window) {
        let drawing = &self.session.drawing;
        let mine = self.filter_layers();
        self.thumbnails.retain(|id, thumb| {
            let keep = drawing.layer(*id).is_some();
            if !keep && let Some(image) = thumb.image.take() {
                let _ = window.drop_image(image);
            }
            keep
        });
        for layer in &drawing.layers {
            if mine && !self.owns_layer(layer) {
                continue;
            }
            let tiles = &layer.drawing.tiles;
            let thumb = self
                .thumbnails
                .entry(layer.id)
                .or_insert_with(|| Thumbnail {
                    tiles: BTreeMap::new(),
                    pixels: RgbaImage::from_fn(SIZE, SIZE, |x, y| pixel(x, y, None)),
                    image: None,
                });
            let mut changed = thumb.image.is_none();
            thumb.tiles.retain(|&(x, y), _| {
                if tiles.contains_key(&(x, y)) {
                    return true;
                }
                thumb.pixels.put_pixel(x, y, pixel(x, y, None));
                changed = true;
                false
            });
            for (&(x, y), tile) in tiles {
                // Weak references detect edits without forcing a copy of a tile on each dab.
                let current = Arc::downgrade(tile);
                if thumb
                    .tiles
                    .get(&(x, y))
                    .is_some_and(|old| old.ptr_eq(&current))
                {
                    continue;
                }
                thumb.tiles.insert((x, y), current);
                thumb.pixels.put_pixel(x, y, pixel(x, y, Some(tile)));
                changed = true;
            }
            if changed {
                // Filtering a scaled 32px preview can sample the adjacent
                // atlas slot. Replicate the outer pixels like canvas tiles.
                let mut padded = RgbaImage::new(SIZE + 2, SIZE + 2);
                image::imageops::replace(&mut padded, &thumb.pixels, 1, 1);
                crate::resample::pad(padded.as_mut(), (SIZE as usize + 2) * 4);
                let image = Arc::new(RenderImage::new(smallvec::smallvec![Frame::new(padded)]));
                if let Some(old) = thumb.image.replace(image) {
                    let _ = window.drop_image(old);
                }
            }
        }
    }
}
