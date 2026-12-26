// SPDX-License-Identifier: GPL-3.0-or-later
//! Flood fill reads immutable tile masks before it paints. A replacement
//! color can match the seed and can never make the search revisit a pixel.
use super::{Drawing, Rect, SIDE, TILE, Tile, TileId};
use serde::{Deserialize, Serialize};
use std::{collections::BTreeSet, sync::Arc};

const N: usize = TILE as usize;
const ACROSS: u32 = SIDE / TILE;
const _: () = assert!(TILE == u64::BITS && SIDE.is_multiple_of(TILE));
type Rows = [u64; N];

#[derive(Clone, Copy, Debug, Serialize, Deserialize, Default, PartialEq, Eq)]
pub enum FillArea {
    #[default]
    Connected,
    Similar,
    Selection,
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
pub struct Bucket {
    pub rect: Rect,
    pub seed: (u32, u32),
    pub color: [u8; 3],
    pub area: FillArea,
    pub tolerance: u8,
    pub opacity: u8,
    pub preserve_alpha: bool,
}

impl Bucket {
    pub fn exact(x: u32, y: u32, color: [u8; 3]) -> Self {
        Self {
            rect: Rect {
                x: 0,
                y: 0,
                w: SIDE,
                h: SIDE,
            },
            seed: (x, y),
            color,
            area: FillArea::Connected,
            tolerance: 0,
            opacity: 100,
            preserve_alpha: false,
        }
    }

    pub fn valid(self) -> bool {
        let r = self.rect;
        r.valid()
            && self.tolerance <= 100
            && (1..=100).contains(&self.opacity)
            && (r.x..r.x + r.w).contains(&self.seed.0)
            && (r.y..r.y + r.h).contains(&self.seed.1)
    }

    // The existing coverage scales the color as well as the alpha when
    // preserving opacity. Round just once, in premultiplied space.
    fn blend(self, pixel: &mut [u8]) {
        if self.opacity == 100 && !self.preserve_alpha {
            pixel[..3].copy_from_slice(&self.color);
            pixel[3] = 255;
            return;
        }
        let amount = u32::from(self.opacity);
        let coverage = if self.preserve_alpha {
            u32::from(pixel[3])
        } else {
            255
        };
        let [r, g, b] = self.color;
        for (dst, src) in pixel.iter_mut().zip([r, g, b, 255]) {
            let value = u32::from(src) * coverage * amount + u32::from(*dst) * 255 * (100 - amount);
            *dst = ((value + 12750) / 25500) as u8;
        }
    }

    pub(super) fn apply(self, drawing: &mut Drawing, dirty: &mut BTreeSet<TileId>) {
        if !self.valid() {
            return;
        }
        let [r, g, b] = self.color;
        let color = [r, g, b, 255];
        let (x, y) = self.seed;
        let target = drawing.pixel(x, y);
        if (self.area != FillArea::Selection && self.tolerance == 0 && target == color)
            || (drawing.tiles.is_empty() && self.preserve_alpha)
        {
            return;
        }

        // A previous solid fill can cover all 1,024 tiles with one shared
        // allocation. Check its pixels once, including after a checkpoint.
        let shared = drawing.tiles.len() == (ACROSS * ACROSS) as usize
            && drawing.tiles.get(&(0, 0)).is_some_and(|first| {
                drawing.tiles.values().all(|tile| Arc::ptr_eq(first, tile))
                    && first.pixels().chunks_exact(4).all(|p| p == target)
            });
        let uniform = drawing.tiles.is_empty() || shared || self.area == FillArea::Selection;
        let can_share =
            drawing.tiles.is_empty() || shared || (!self.preserve_alpha && self.opacity == 100);
        let matcher = Matcher::new(target, self.tolerance);
        let mut coverage = if !uniform && self.area == FillArea::Connected {
            let mut search = Search::new(drawing, self.rect, &matcher);
            search.flood(x, y);
            search.tiles
        } else {
            Vec::new()
        };
        let mut solid = None;
        for id in self.rect.tiles() {
            if drawing
                .clip
                .as_ref()
                .is_some_and(|clip| !clip.contains(&id))
            {
                continue;
            }
            let rows = if uniform {
                bounds(self.rect, id)
            } else if self.area == FillArea::Similar {
                matcher.mask(drawing, self.rect, id)
            } else {
                let Some(tile) = coverage[index(id)].take() else {
                    continue;
                };
                tile.selected
            };
            if rows == [0; N] {
                continue;
            }
            if self.preserve_alpha && !drawing.tiles.contains_key(&id) {
                continue;
            }
            if can_share && rows == [u64::MAX; N] {
                let tile = solid.get_or_insert_with(|| {
                    let mut pixel = target;
                    self.blend(&mut pixel);
                    Arc::new(Tile::Pixels(pixel.repeat(N * N)))
                });
                drawing.tiles.insert(id, tile.clone());
            } else {
                let pixels = drawing.tile_mut(id);
                for (y, mut bits) in rows.into_iter().enumerate() {
                    while bits != 0 {
                        let x = bits.trailing_zeros() as usize;
                        bits &= bits - 1;
                        let offset = (y * N + x) * 4;
                        self.blend(&mut pixels[offset..offset + 4]);
                    }
                }
            }
            dirty.insert(id);
        }
    }
}

fn bounds(rect: Rect, (tx, ty): TileId) -> Rows {
    let x = tx * TILE;
    let y = ty * TILE;
    let left = rect.x.saturating_sub(x);
    let right = (rect.x + rect.w - x).min(TILE);
    let top = rect.y.saturating_sub(y) as usize;
    let bottom = (rect.y + rect.h - y).min(TILE) as usize;
    let mut rows = [0; N];
    rows[top..bottom].fill((u64::MAX << left) & (u64::MAX >> (TILE - right)));
    rows
}

struct Matcher {
    target: [u8; 4],
    straight: [u8; 4],
    limit: u32,
}

fn straight([r, g, b, a]: [u8; 4]) -> [u8; 4] {
    if a == 0 || a == 255 {
        return [r, g, b, a];
    }
    let alpha = u16::from(a);
    let [r, g, b] = [r, g, b].map(|v| ((u16::from(v) * 255 + alpha / 2) / alpha).min(255) as u8);
    [r, g, b, a]
}

impl Matcher {
    fn new(target: [u8; 4], tolerance: u8) -> Self {
        Self {
            target,
            straight: straight(target),
            limit: (255 * u32::from(tolerance)).pow(2) / 10000,
        }
    }

    fn accepts(&self, pixel: [u8; 4]) -> bool {
        if self.target == pixel {
            return true;
        }
        if self.limit == 0 {
            return false;
        }
        // Near-transparent seeds use alpha only, like the desktop fill tool.
        if self.target[3] < 13 {
            return u32::from(pixel[3]).pow(2) <= self.limit;
        }
        let color = straight(pixel);
        let mut distance = 0;
        for (a, b) in color.into_iter().zip(self.straight) {
            distance += u32::from(a.abs_diff(b)).pow(2);
        }
        distance <= self.limit
    }

    fn mask(&self, drawing: &Drawing, rect: Rect, id: TileId) -> Rows {
        let mut rows = bounds(rect, id);
        let Some(tile) = drawing.tiles.get(&id) else {
            return if self.accepts([0; 4]) { rows } else { [0; N] };
        };
        let pixels = tile.pixels();
        for (mask, row) in rows.iter_mut().zip(pixels.chunks_exact(4 * N)) {
            if *mask == 0 {
                continue;
            }
            let mut hits = 0;
            for (x, p) in row.chunks_exact(4).enumerate() {
                if self.accepts(p.try_into().unwrap()) {
                    hits |= 1 << x;
                }
            }
            *mask &= hits;
        }
        rows
    }
}

fn index((x, y): TileId) -> usize {
    (y * ACROSS + x) as usize
}

struct Mask {
    available: Rows,
    selected: Rows,
    queued: u64,
}

impl Mask {
    fn visit(&mut self, row: usize, seeds: u64) -> bool {
        let bits = &mut self.available[row];
        if *bits & seeds == 0 {
            return false;
        }
        while *bits & seeds != 0 {
            // Find the left edge of this run. Adding its low bit flips
            // every consecutive 1 and the first 0; retain only the 1s.
            let x = (*bits & seeds).trailing_zeros();
            let left = x + 1 - (*bits << (63 - x)).leading_ones();
            let run = *bits & !bits.wrapping_add(1 << left);
            self.selected[row] |= run;
            *bits ^= run;
        }
        let pending = self.queued & (1 << row) != 0;
        self.queued |= 1 << row;
        !pending
    }
}

// A tile is inspected only when the component reaches its boundary. There
// can be at most one pending entry per tile row, even in a comb-like region.
struct Search<'a> {
    drawing: &'a Drawing,
    rect: Rect,
    matcher: &'a Matcher,
    tiles: Vec<Option<Box<Mask>>>,
    stack: Vec<(u32, u32)>,
}

impl<'a> Search<'a> {
    fn new(drawing: &'a Drawing, rect: Rect, matcher: &'a Matcher) -> Self {
        Self {
            drawing,
            rect,
            matcher,
            tiles: (0..ACROSS * ACROSS).map(|_| None).collect(),
            stack: Vec::new(),
        }
    }

    fn visit(&mut self, col: u32, y: u32, seeds: u64) {
        let id = (col, y / TILE);
        let mask = self.tiles[index(id)].get_or_insert_with(|| {
            Box::new(Mask {
                available: self.matcher.mask(self.drawing, self.rect, id),
                selected: [0; N],
                queued: 0,
            })
        });
        if mask.visit((y % TILE) as usize, seeds) {
            self.stack.push((col, y));
        }
    }

    fn flood(&mut self, x: u32, y: u32) {
        let rect = self.rect;
        self.visit(x / TILE, y, 1 << (x % TILE));
        while let Some((col, y)) = self.stack.pop() {
            let mask = self.tiles[index((col, y / TILE))].as_mut().unwrap();
            let row = (y % TILE) as usize;
            mask.queued &= !(1 << row);
            let selected = mask.selected[row];
            if y > rect.y {
                self.visit(col, y - 1, selected);
            }
            if y + 1 < rect.y + rect.h {
                self.visit(col, y + 1, selected);
            }
            if selected & 1 != 0 && col * TILE > rect.x {
                self.visit(col - 1, y, 1 << 63);
            }
            if selected >> 63 != 0 && (col + 1) * TILE < rect.x + rect.w {
                self.visit(col + 1, y, 1);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{document::Document, raster::Raster};

    #[test]
    fn compare_to_pixel_search_across_tile_boundaries_and_clipped_edges() {
        let rect = Rect {
            x: 52,
            y: 40,
            w: 161,
            h: 112,
        };
        let wall = [10, 20, 30, 255];
        let close = [11, 21, 31, 255];
        let color = [9, 21, 30];
        let replacement = [9, 21, 30, 255];
        for variation in 0..8 {
            let mut drawing = Drawing::default();
            let mut dirty = BTreeSet::new();
            let mut expected = Vec::new();
            let mut random = variation + 1u32;
            for y in rect.y..rect.y + rect.h {
                for x in rect.x..rect.x + rect.w {
                    random = random.wrapping_mul(1664525).wrapping_add(1013904223);
                    let p = if (x, y) == (64, 64) {
                        wall
                    } else if x == 127 || (random >> 24) < 65 {
                        [0; 4]
                    } else if random & 1 == 0 {
                        wall
                    } else {
                        close
                    };
                    drawing.paint_run(x, x + 1, y, p, &mut dirty);
                    expected.push(p);
                }
            }
            let area = if variation % 2 == 0 {
                FillArea::Connected
            } else {
                FillArea::Similar
            };
            let tolerance = if variation % 4 < 2 { 0 } else { 1 };
            let op = Bucket {
                area,
                rect,
                tolerance,
                ..Bucket::exact(64, 64, color)
            };
            let index = |x: u32, y: u32| ((y - rect.y) * rect.w + x - rect.x) as usize;
            let mut stack = vec![(64, 64)];
            if area == FillArea::Similar {
                for y in rect.y..rect.y + rect.h {
                    for x in rect.x..rect.x + rect.w {
                        stack.push((x, y));
                    }
                }
            }
            while let Some((x, y)) = stack.pop() {
                let value = &mut expected[index(x, y)];
                if *value == wall || (tolerance > 0 && *value == close) {
                    *value = replacement;
                    if area == FillArea::Connected {
                        if x > rect.x {
                            stack.push((x - 1, y));
                        }
                        if y > rect.y {
                            stack.push((x, y - 1));
                        }
                        if x + 1 < rect.x + rect.w {
                            stack.push((x + 1, y));
                        }
                        if y + 1 < rect.y + rect.h {
                            stack.push((x, y + 1));
                        }
                    }
                }
            }
            if variation >= 4 {
                drawing.pack(&mut Default::default());
            }
            dirty.clear();
            op.apply(&mut drawing, &mut dirty);
            drawing.unpack_tiles();
            for y in rect.y..rect.y + rect.h {
                for x in rect.x..rect.x + rect.w {
                    assert_eq!(
                        drawing.pixel(x, y),
                        expected[index(x, y)],
                        "case {variation} at {x},{y}"
                    );
                }
            }
            assert_eq!(drawing.pixel(51, 63), [0; 4]);
            assert_eq!(drawing.pixel(213, 63), [0; 4]);
        }
    }

    #[test]
    fn restricted_selection_preserves_premultiplied_alpha_and_rejects_bad_seeds() {
        let mut drawing = Drawing::default();
        let mut dirty = BTreeSet::new();
        drawing.paint_run(61, 66, 17, [0, 0, 128, 128], &mut dirty);
        let mut op = Bucket {
            area: FillArea::Selection,
            preserve_alpha: true,
            rect: Rect {
                x: 63,
                y: 17,
                w: 2,
                h: 2,
            },
            ..Bucket::exact(64, 17, [255, 128, 0])
        };
        op.apply(&mut drawing, &mut dirty);
        assert_eq!(drawing.pixel(62, 17), [0, 0, 128, 128]);
        assert_eq!(drawing.pixel(63, 17), [128, 64, 0, 128]);
        assert_eq!(drawing.pixel(64, 17), [128, 64, 0, 128]);
        assert_eq!(drawing.pixel(64, 18), [0; 4]);
        assert!(Matcher::new([128, 64, 0, 128], 1).accepts([127, 63, 0, 127]));
        assert!(Matcher::new([0; 4], 4).accepts([10, 0, 0, 10]));
        assert!(!Matcher::new([0; 4], 4).accepts([0, 11, 0, 11]));
        op.tolerance = 101;
        assert!(!Raster::Bucket(op).valid());
        op.tolerance = 0;
        op.seed.0 = 65;
        assert!(!Raster::Bucket(op).valid());
        op.rect.x = u32::MAX;
        assert!(!Raster::Bucket(op).valid());
    }

    #[test]
    fn opacity_interpolates_pixels_and_keeps_uniform_tiles_shared() {
        let mut drawing = Drawing::default();
        let mut dirty = BTreeSet::new();
        let mut op = Bucket {
            opacity: 50,
            ..Bucket::exact(0, 0, [255, 0, 0])
        };
        op.apply(&mut drawing, &mut dirty);
        assert_eq!(drawing.pixel(45, 99), [128, 0, 0, 128]);
        assert!(Arc::ptr_eq(
            &drawing.tiles[&(0, 0)],
            &drawing.tiles[&(31, 31)]
        ));
        op.color = [0, 0, 255];
        op.preserve_alpha = true;
        op.apply(&mut drawing, &mut dirty);
        assert_eq!(drawing.pixel(45, 99), [64, 0, 64, 128]);
        op.rect.w = 17;
        op.preserve_alpha = false;
        op.apply(&mut drawing, &mut dirty);
        assert_eq!(drawing.pixel(16, 99), [32, 0, 160, 192]);
        assert_eq!(drawing.pixel(17, 99), [64, 0, 64, 128]);
        op.opacity = 0;
        assert!(!op.valid());
    }

    #[test]
    fn undo_of_barrier_recomputes_only_selected_connectivity() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let bounds = Rect {
            x: 55,
            y: 40,
            w: 185,
            h: 80,
        };
        let barrier = Bucket {
            rect: Rect {
                x: 127,
                w: 1,
                ..bounds
            },
            area: FillArea::Selection,
            ..Bucket::exact(127, 40, [0; 3])
        };
        let op = Bucket {
            rect: bounds,
            ..Bucket::exact(70, 60, [255, 0, 0])
        };
        doc.raster(1, 0, Raster::Bucket(barrier), &mut dirty);
        doc.raster(2, 0, Raster::Bucket(op), &mut dirty);
        assert_eq!(doc.color(126, 60), [255, 0, 0]);
        assert_eq!(doc.color(200, 60), [255; 3]);
        dirty.clear();
        doc.undo(1, false, &mut dirty);
        assert_eq!(doc.color(200, 60), [255, 0, 0]);
        assert_eq!(doc.color(200, 120), [255; 3]);
        assert!(
            dirty
                .iter()
                .all(|id| bounds.tiles().any(|tile| tile == *id))
        );
        doc.undo(1, true, &mut dirty);
        assert_eq!(doc.color(127, 60), [0; 3]);
        assert_eq!(doc.color(200, 60), [255; 3]);
    }

    #[test]
    fn untouched_tiles_stay_packed_and_full_replacements_share_storage() {
        let mut drawing = Drawing::default();
        let mut dirty = BTreeSet::new();
        Bucket::exact(0, 0, [12, 55, 64]).apply(&mut drawing, &mut dirty);
        drawing.pack(&mut Default::default());
        let untouched = drawing.tiles[&(3, 0)].clone();
        let op = Bucket {
            rect: Rect {
                x: 0,
                y: 0,
                w: 128,
                h: 64,
            },
            ..Bucket::exact(0, 0, [10, 30, 25])
        };
        dirty.clear();
        op.apply(&mut drawing, &mut dirty);
        assert_eq!(dirty.len(), 2);
        assert!(Arc::ptr_eq(&untouched, &drawing.tiles[&(3, 0)]));
        assert!(Arc::ptr_eq(
            &drawing.tiles[&(0, 0)],
            &drawing.tiles[&(1, 0)]
        ));
        assert_eq!(drawing.pixel(127, 63), [10, 30, 25, 255]);
        assert_eq!(drawing.pixel(128, 63), [12, 55, 64, 255]);
    }
}
