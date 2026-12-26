// SPDX-License-Identifier: GPL-3.0-or-later
//! Fully covered tiles keep the gradient and its original coordinates, even
//! when moved to a different tile. Only edited or clipped tiles need pixels.
use super::{Drawing, Rect, SIDE, TILE, TILE_BYTES, Tile, TileId};
use serde::{Deserialize, Serialize};
use std::{collections::BTreeSet, sync::Arc};

#[derive(Debug, Default, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub enum Spread {
    #[default]
    Pad,
    Repeat,
    Reflect,
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        document::{Document, LayerChange},
        drawing::{Brush, Sample},
        raster::Raster,
    };
    fn gradient() -> Gradient {
        Gradient {
            start: (100, 100),
            end: (200, 100),
            colors: [[0, 0, 0], [255, 255, 255]],
            radial: false,
            spread: Spread::Pad,
        }
    }

    #[test]
    fn projection_radius_negative_spreads_and_validation() {
        let mut g = gradient();
        assert_eq!(g.index(150, 90), 128);
        assert_eq!(g.index(50, 100), 0);
        assert_eq!(g.index(250, 100), 255);
        g.spread = Spread::Repeat;
        assert_eq!(g.index(75, 100), 191);
        assert_eq!(g.index(225, 100), 64);
        g.spread = Spread::Reflect;
        assert_eq!(g.index(75, 100), 64);
        assert_eq!(g.index(225, 100), 191);
        g.radial = true;
        assert_eq!(g.index(130, 140), 128);
        assert_eq!(g.index(100, 0), 255);
        g.end = g.start;
        assert!(!g.valid());
        g.end = (SIDE, 0);
        assert!(!g.valid());
    }

    #[test]
    fn partial_tiles_keep_background_and_clipped_replays_skip_other_tiles() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        doc.raster(
            1,
            0,
            Raster::Fill {
                x: 0,
                y: 0,
                color: [128, 0, 255],
            },
            &mut dirty,
        );
        let rect = Rect {
            x: 57,
            y: 63,
            w: 113,
            h: 76,
        };
        let op = Raster::Gradient {
            rect,
            gradient: gradient(),
        };
        doc.raster(1, 0, op, &mut dirty);
        assert_eq!(doc.color(56, 63), [128, 0, 255]);
        assert_eq!(doc.color(57, 63), [0; 3]);
        assert_eq!(doc.color(150, 100), [128; 3]);
        assert_eq!(doc.color(170, 100), [128, 0, 255]);
        assert_eq!(doc.color(150, 139), [128, 0, 255]);
        doc.undo(1, false, &mut dirty);
        assert_eq!(doc.color(100, 100), [128, 0, 255]);
        doc.undo(1, true, &mut dirty);
        assert_eq!(doc.color(100, 100), [0; 3]);
        let mut scratch = Drawing::default();
        scratch.clip = Some([(1, 1)].into_iter().collect());
        dirty.clear();
        op.apply(1, &mut scratch, &mut dirty);
        assert_eq!(dirty, BTreeSet::from([(1, 1)]));
        assert_eq!(scratch.tiles.len(), 1);
        assert!(matches!(*scratch.tiles[&(1, 1)], Tile::Gradient(..)));
    }

    #[test]
    fn upper_opaque_gradient_hides_lower_layers_until_brush_or_visibility_change() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let rect = Rect {
            x: 0,
            y: 0,
            w: 256,
            h: 256,
        };
        doc.raster(
            1,
            0,
            Raster::Gradient {
                rect,
                gradient: gradient(),
            },
            &mut dirty,
        );
        doc.add(7);
        let mut other = gradient();
        other.colors = [[128, 64, 0]; 2];
        doc.raster(
            1,
            7,
            Raster::Gradient {
                rect,
                gradient: other,
            },
            &mut dirty,
        );
        assert_eq!(doc.color(150, 100), [128, 64, 0]);
        doc.change_layer(7, LayerChange::Opacity(50), &mut dirty);
        assert_eq!(doc.color(150, 100), [128, 96, 64]);
        doc.change_layer(7, LayerChange::Visible(false), &mut dirty);
        assert_eq!(doc.color(150, 100), [128; 3]);
        doc.change_layer(7, LayerChange::Visible(true), &mut dirty);
        doc.change_layer(7, LayerChange::Opacity(100), &mut dirty);
        doc.point(
            1,
            7,
            Brush::default(),
            Sample {
                x: 150.5,
                y: 100.5,
                pressure: 1.,
            },
            &mut dirty,
        );
        doc.end(1);
        assert_eq!(doc.color(150, 100), [0; 3]);
        doc.undo(1, false, &mut dirty);
        assert_eq!(doc.color(150, 100), [128, 64, 0]);
    }
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub struct Gradient {
    pub start: (u32, u32),
    pub end: (u32, u32),
    pub colors: [[u8; 3]; 2],
    pub radial: bool,
    pub spread: Spread,
}

impl Gradient {
    pub(crate) fn valid(self) -> bool {
        self.start != self.end
            && [self.start, self.end]
                .iter()
                .all(|&(x, y)| x < SIDE && y < SIDE)
    }

    fn shade(self, index: usize) -> [u8; 4] {
        let [a, b] = self.colors;
        let mix =
            |c: usize| ((a[c] as usize * (255 - index) + b[c] as usize * index + 127) / 255) as u8;
        [mix(0), mix(1), mix(2), 255]
    }

    #[inline]
    fn index(self, px: u32, py: u32) -> usize {
        let dx = self.end.0 as i32 - self.start.0 as i32;
        let dy = self.end.1 as i32 - self.start.1 as i32;
        let length_sq = (dx * dx + dy * dy) as f32;
        let x = px as i32 - self.start.0 as i32;
        let y = py as i32 - self.start.1 as i32;
        let t = if self.radial {
            ((x * x + y * y) as f32 / length_sq).sqrt()
        } else {
            (x * dx + y * dy) as f32 / length_sq
        };
        let t = match self.spread {
            Spread::Pad => t.clamp(0., 1.),
            Spread::Repeat => t - t.floor(),
            Spread::Reflect => 1. - (t - 2. * (t * 0.5).floor() - 1.).abs(),
        };
        (t * 255. + 0.5) as usize
    }

    #[cfg(any(target_arch = "wasm32", all(windows, feature = "desktop")))]
    pub(crate) fn thumbnail(self, id: TileId) -> [u8; 3] {
        // A small sampling grid avoids rendering another 4M pixels after
        // a full-layer gradient just to update a 32x32 thumbnail.
        let mut sums = [0u32; 3];
        for y in (8..TILE).step_by(16) {
            for x in (8..TILE).step_by(16) {
                let color = self.shade(self.index(id.0 * TILE + x, id.1 * TILE + y));
                for i in 0..3 {
                    sums[i] += color[i] as u32;
                }
            }
        }
        sums.map(|s| ((s + 8) / 16) as u8)
    }

    pub(crate) fn pixels(self, id: TileId) -> Vec<u8> {
        let ramp: [[u8; 4]; 256] = std::array::from_fn(|i| self.shade(i));
        let mut pixels = vec![0; TILE_BYTES];
        for (row, line) in pixels.chunks_exact_mut(TILE as usize * 4).enumerate() {
            let y = id.1 * TILE + row as u32;
            for (column, pixel) in line.chunks_exact_mut(4).enumerate() {
                pixel.copy_from_slice(&ramp[self.index(id.0 * TILE + column as u32, y)]);
            }
        }
        pixels
    }

    pub(super) fn apply(self, rect: Rect, drawing: &mut Drawing, dirty: &mut BTreeSet<TileId>) {
        if !self.valid() || !rect.valid() {
            return;
        }
        for id in rect.tiles() {
            if drawing
                .clip
                .as_ref()
                .is_some_and(|clip| !clip.contains(&id))
            {
                continue;
            }
            let (x, y) = (id.0 * TILE, id.1 * TILE);
            let left = rect.x.saturating_sub(x);
            let top = rect.y.saturating_sub(y);
            let right = (rect.x + rect.w - x).min(TILE);
            let bottom = (rect.y + rect.h - y).min(TILE);
            if (left, top, right, bottom) == (0, 0, TILE, TILE) {
                drawing.tiles.insert(id, Arc::new(Tile::Gradient(self, id)));
            } else {
                let source = self.pixels(id);
                let dest = drawing.tile_mut(id);
                for row in top..bottom {
                    let span =
                        ((row * TILE + left) * 4) as usize..((row * TILE + right) * 4) as usize;
                    dest[span.clone()].copy_from_slice(&source[span]);
                }
            }
            dirty.insert(id);
        }
    }
}
