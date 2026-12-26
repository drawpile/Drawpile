// SPDX-License-Identifier: GPL-3.0-or-later
use serde::{Deserialize, Serialize};
use std::{
    borrow::Cow,
    cell::RefCell,
    collections::{BTreeMap, HashMap},
    sync::Arc,
};

pub const SIDE: u32 = 2048;
pub const TILE: u32 = 64;
pub type TileId = (u32, u32);
pub(crate) type Pen = (Sample, f32);
pub const TILE_BYTES: usize = (TILE * TILE * 4) as usize;

// Reuse the compression workspace across tiles. Each tile remains independently decodable.
thread_local! {
    static ENCODER: RefCell<Vec<u8>> =
        RefCell::new(vec![0; lz4_flex::block::get_maximum_output_size(TILE_BYTES)]);
}

#[derive(Debug, Clone, PartialEq)]
pub enum Tile {
    Pixels(Vec<u8>),
    Packed(Vec<u8>),
}

impl Tile {
    pub fn pixels(&self) -> Cow<'_, [u8]> {
        match self {
            Self::Pixels(bytes) => Cow::Borrowed(bytes),
            Self::Packed(bytes) => Cow::Owned(Self::unpack(bytes).expect("invalid internal tile")),
        }
    }

    pub(crate) fn unpack(bytes: &[u8]) -> Option<Vec<u8>> {
        let mut raw = vec![0; TILE_BYTES];
        let len = lz4_flex::block::decompress_into(bytes, &mut raw).ok()?;
        (len == TILE_BYTES).then_some(raw)
    }

    fn pack(bytes: &[u8]) -> Vec<u8> {
        ENCODER.with_borrow_mut(|scratch| {
            let len =
                lz4_flex::block::compress_into(bytes, scratch).expect("tile buffer sized for LZ4");
            scratch[..len].to_vec()
        })
    }

    pub(crate) fn make_mut(tile: &mut Arc<Self>) -> &mut Vec<u8> {
        if let Self::Packed(bytes) = tile.as_ref() {
            *tile = Arc::new(Self::Pixels(
                Self::unpack(bytes).expect("invalid internal tile"),
            ));
        }
        match Arc::make_mut(tile) {
            Self::Pixels(bytes) => bytes,
            Self::Packed(_) => unreachable!(),
        }
    }
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
pub struct Sample {
    pub x: f32,
    pub y: f32,
    pub pressure: f32,
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
pub struct Brush {
    pub diameter: f32,
    pub color: [u8; 3],
    pub erase: bool,
}

impl Default for Brush {
    fn default() -> Self {
        Self {
            diameter: 4.,
            color: [0; 3],
            erase: false,
        }
    }
}

#[derive(Clone, Default, Serialize, Deserialize)]
pub struct Drawing {
    #[serde(with = "crate::checkpoint::tiles")]
    pub tiles: BTreeMap<TileId, Arc<Tile>>,
    pens: BTreeMap<u64, Pen>,
    // Only scratch drawings used for selective undo constrain raster writes.
    #[serde(skip)]
    pub(crate) clip: Option<std::collections::BTreeSet<TileId>>,
}

impl Drawing {
    pub(crate) fn pack(&mut self, shared: &mut HashMap<*const Tile, Arc<Tile>>) {
        for tile in self.tiles.values_mut() {
            if let Tile::Pixels(bytes) = tile.as_ref() {
                let packed = shared
                    .entry(Arc::as_ptr(tile))
                    .or_insert_with(|| Arc::new(Tile::Packed(Tile::pack(bytes))));
                *tile = packed.clone();
            }
        }
    }

    pub(crate) fn unpack_tiles(&mut self) {
        for tile in self.tiles.values_mut() {
            if matches!(tile.as_ref(), Tile::Packed(_)) {
                Tile::make_mut(tile);
            }
        }
    }

    pub(crate) fn tile_mut(&mut self, id: TileId) -> &mut Vec<u8> {
        let tile = self
            .tiles
            .entry(id)
            .or_insert_with(|| Arc::new(Tile::Pixels(vec![0; TILE_BYTES])));
        Tile::make_mut(tile)
    }

    pub fn snapshot(&self) -> Self {
        Self {
            tiles: self.tiles.clone(),
            pens: BTreeMap::new(),
            clip: None,
        }
    }

    pub fn end_stroke(&mut self, client: u64) {
        self.pens.remove(&client);
    }

    pub(crate) fn pen(&self, client: u64) -> Option<Pen> {
        self.pens.get(&client).copied()
    }

    pub(crate) fn restore_pen(&mut self, client: u64, pen: Option<Pen>) {
        if let Some(pen) = pen {
            self.pens.insert(client, pen);
        } else {
            self.end_stroke(client);
        }
    }

    pub fn draw(
        &mut self,
        client: u64,
        brush: Brush,
        sample: Sample,
        mut changed: impl FnMut(TileId),
    ) {
        let color = if brush.erase {
            [0.; 4]
        } else {
            [
                brush.color[0] as f32,
                brush.color[1] as f32,
                brush.color[2] as f32,
                255.,
            ]
        };
        let Some((from, mut distance_to_dab)) = self.pens.remove(&client) else {
            let stamp = Stamp::new(brush.diameter, sample);
            self.stamp(&stamp, color, &mut changed);
            self.pens.insert(client, (sample, stamp.spacing));
            return;
        };
        let dx = sample.x - from.x;
        let dy = sample.y - from.y;
        let distance = (dx * dx + dy * dy).sqrt();
        let mut stamps = std::iter::from_fn(|| {
            if distance_to_dab > distance {
                return None;
            }
            let t = distance_to_dab / distance;
            let stamp = Stamp::new(
                brush.diameter,
                Sample {
                    x: from.x + dx * t,
                    y: from.y + dy * t,
                    pressure: from.pressure + t * (sample.pressure - from.pressure),
                },
            );
            distance_to_dab += stamp.spacing;
            Some(stamp)
        })
        .peekable();
        while let Some(stamp) = stamps.next() {
            if let Some(id) = stamp.single_tile() {
                // The common case is a run of small dabs inside a tile. Borrow
                // its pixels once and invalidate it once for the entire run.
                if self.clip.as_ref().is_some_and(|tiles| !tiles.contains(&id)) {
                    continue;
                }
                let tile = self.tile_mut(id);
                stamp.paint(tile, id, color);
                while stamps
                    .peek()
                    .is_some_and(|next| next.single_tile() == Some(id))
                {
                    stamps.next().unwrap().paint(tile, id, color);
                }
                changed(id);
            } else {
                self.stamp(&stamp, color, &mut changed);
            }
        }
        self.pens
            .insert(client, (sample, distance_to_dab - distance));
    }

    fn stamp(&mut self, stamp: &Stamp, color: [f32; 4], changed: &mut impl FnMut(TileId)) {
        if stamp.point.pressure == 0. || stamp.left >= stamp.right || stamp.top >= stamp.bottom {
            return;
        }
        for ty in stamp.top / TILE..stamp.bottom.div_ceil(TILE) {
            for tx in stamp.left / TILE..stamp.right.div_ceil(TILE) {
                let id = (tx, ty);
                if self.clip.as_ref().is_some_and(|tiles| !tiles.contains(&id)) {
                    continue;
                }
                stamp.paint(self.tile_mut(id), id, color);
                changed(id);
            }
        }
    }
}

struct Stamp {
    point: Sample,
    radius: f32,
    spacing: f32,
    left: u32,
    top: u32,
    right: u32,
    bottom: u32,
}

impl Stamp {
    fn new(diameter: f32, mut point: Sample) -> Self {
        point.pressure = point.pressure.clamp(0., 1.);
        let lower = (point.pressure * 4.).floor() * 0.25;
        let size = lower * lower + (point.pressure - lower) * (2. * lower + 0.25);
        let diameter = diameter * size;
        let radius = (diameter / 2.).max(0.5);
        // Pixel centers outside this support have zero coverage.
        // Small dabs use a bilinear footprint with a full pixel of support.
        let support = radius.max(1.);
        let left = (point.x - support - 0.5).ceil().max(0.) as u32;
        let top = (point.y - support - 0.5).ceil().max(0.) as u32;
        let right = (point.x + support - 0.5).ceil().min(SIDE as f32) as u32;
        let bottom = (point.y + support - 0.5).ceil().min(SIDE as f32) as u32;
        Self {
            point,
            radius,
            spacing: (diameter * 0.05).max(1.),
            left,
            top,
            right,
            bottom,
        }
    }

    fn single_tile(&self) -> Option<TileId> {
        let id = (self.left / TILE, self.top / TILE);
        (self.point.pressure > 0.
            && self.left < self.right
            && self.top < self.bottom
            && self.right <= (id.0 + 1) * TILE
            && self.bottom <= (id.1 + 1) * TILE)
            .then_some(id)
    }

    fn paint(&self, pixels: &mut [u8], (tx, ty): TileId, color: [f32; 4]) {
        let x0 = tx * TILE;
        let y0 = ty * TILE;
        let radius2 = self.radius * self.radius;
        let left = self.left.max(x0);
        let right = self.right.min(x0 + TILE);
        for row in self.top.max(y0)..self.bottom.min(y0 + TILE) {
            let dy = (row as f32 + 0.5 - self.point.y).abs();
            let start = (((row - y0) * TILE + left - x0) * 4) as usize;
            let end = start + ((right - left) * 4) as usize;
            for (i, pixel) in pixels[start..end].chunks_exact_mut(4).enumerate() {
                let dx = (left as f32 + i as f32 + 0.5 - self.point.x).abs();
                let coverage = if self.radius < 1. {
                    (1. - dx).max(0.) * (1. - dy).max(0.)
                } else {
                    let normalized = (dx * dx + dy * dy) / radius2;
                    (1. - normalized * normalized).max(0.)
                };
                let alpha = self.point.pressure * coverage;
                if alpha > 0. {
                    for (target, source) in pixel.iter_mut().zip(color) {
                        let old = *target as f32;
                        *target = (old + alpha * (source - old)).round() as u8;
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample(x: f32, y: f32, pressure: f32) -> Sample {
        Sample { x, y, pressure }
    }

    #[test]
    fn grouped_dabs_match_individual_dabs_across_tile_edges() {
        for diameter in [1., 4., 31., 128.] {
            for erase in [false, true] {
                let brush = Brush {
                    diameter,
                    erase,
                    color: [23, 107, 234],
                };
                let color = if erase {
                    [0.; 4]
                } else {
                    [23., 107., 234., 255.]
                };
                let mut grouped = Drawing::default();
                let mut separate = Drawing::default();
                let from = sample(1., 55., 0.35);
                let to = sample(272., 85., 0.9);
                let mut changes = 0;
                for point in [from, to] {
                    grouped.draw(1, brush, point, |_| changes += 1);
                }
                let first = Stamp::new(diameter, from);
                let mut position = first.spacing;
                let dx = to.x - from.x;
                let dy = to.y - from.y;
                let distance = (dx * dx + dy * dy).sqrt();
                let mut individual = 0;
                separate.stamp(&first, color, &mut |_| individual += 1);
                while position <= distance {
                    let t = position / distance;
                    let stamp = Stamp::new(
                        diameter,
                        sample(
                            from.x + dx * t,
                            from.y + dy * t,
                            from.pressure + t * (to.pressure - from.pressure),
                        ),
                    );
                    separate.stamp(&stamp, color, &mut |_| individual += 1);
                    position += stamp.spacing;
                }
                assert_eq!(grouped.tiles, separate.tiles);
                if diameter == 4. {
                    assert!(changes < individual / 4);
                }
            }
        }
    }

    #[test]
    fn small_dab_covers_all_four_pixels_at_a_tile_corner() {
        let mut drawing = Drawing::default();
        let brush = Brush {
            diameter: 1.,
            ..Brush::default()
        };
        drawing.draw(0, brush, sample(64., 64., 0.3), |_| {});
        assert_eq!(drawing.tiles.len(), 4);
        for ((tx, ty), tile) in &drawing.tiles {
            let x = if *tx == 0 { TILE - 1 } else { 0 };
            let y = if *ty == 0 { TILE - 1 } else { 0 };
            assert_eq!(tile.pixels()[((y * TILE + x) * 4 + 3) as usize], 19);
        }
    }

    #[test]
    fn separate_strokes_do_not_connect_across_tiles() {
        let mut drawing = Drawing::default();
        let brush = Brush::default();
        drawing.draw(0, brush, sample(0., 0., 1.), |_| {});
        drawing.end_stroke(0);
        drawing.draw(0, brush, sample(2047., 2047., 1.), |_| {});
        assert_eq!(drawing.tiles.len(), 2);
        assert!(drawing.tiles.contains_key(&(0, 0)));
        assert!(drawing.tiles.contains_key(&(31, 31)));
    }

    #[test]
    fn pressure_and_erasing_modify_the_same_pixel() {
        let mut drawing = Drawing::default();
        let mut brush = Brush::default();
        drawing.draw(0, brush, sample(0.5, 0.5, 0.25), |_| {});
        let light = drawing.tiles[&(0, 0)].pixels()[3];
        assert!((1..255).contains(&light));
        drawing.end_stroke(0);
        drawing.draw(0, brush, sample(0.5, 0.5, 1.), |_| {});
        assert_eq!(drawing.tiles[&(0, 0)].pixels()[3], 255);
        drawing.end_stroke(0);
        brush.erase = true;
        drawing.draw(0, brush, sample(0.5, 0.5, 1.), |_| {});
        assert_eq!(drawing.tiles[&(0, 0)].pixels()[3], 0);
    }

    #[test]
    fn interpolation_carries_spacing_across_input_events() {
        let mut drawing = Drawing::default();
        let brush = Brush::default();
        for x in [63.5, 63.75, 64.5, 65.5] {
            drawing.draw(0, brush, sample(x, 0.5, 0.5), |_| {});
        }
        let mut reference = Drawing::default();
        for x in [63.5, 65.5] {
            reference.draw(0, brush, sample(x, 0.5, 0.5), |_| {});
        }
        assert_eq!(drawing.tiles, reference.tiles);
        assert_eq!(drawing.tiles.len(), 2);
    }
}
