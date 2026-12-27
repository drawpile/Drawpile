// SPDX-License-Identifier: GPL-3.0-or-later
use crate::raster::Gradient;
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
const BLOCK: usize = 8;
const GRID: usize = TILE as usize / BLOCK;
const BLOCK_BYTES: usize = BLOCK * BLOCK * 4;
const ROW_BYTES: usize = BLOCK * 4;
// Two bytes of byte offset plus one run of eight premultiplied pixels.
type TileRow = [u8; 2 + ROW_BYTES];

fn row_offset(row: &TileRow) -> usize {
    u16::from_le_bytes([row[0], row[1]]) as usize
}

// A thin stroke usually occupies only a few 8x8 blocks in a 64x64 tile.
// Zero means transparent, otherwise the slot is a one-based block index.
#[derive(Debug, Clone)]
pub struct SparseTile {
    slots: [u8; GRID * GRID],
    blocks: Vec<[u8; BLOCK_BYTES]>,
}

impl SparseTile {
    fn new() -> Self {
        Self {
            slots: [0; GRID * GRID],
            blocks: Vec::new(),
        }
    }

    fn block_mut(&mut self, index: usize) -> &mut [u8; BLOCK_BYTES] {
        let slot = &mut self.slots[index];
        if *slot == 0 {
            self.blocks.push([0; BLOCK_BYTES]);
            *slot = self.blocks.len() as u8;
        }
        &mut self.blocks[*slot as usize - 1]
    }

    fn spans(&self, mut visit: impl FnMut(usize, &[u8])) {
        for (index, &slot) in self.slots.iter().enumerate() {
            if slot == 0 {
                continue;
            }
            let start = (index / GRID * BLOCK * TILE as usize + index % GRID * BLOCK) * 4;
            for (row, bytes) in self.blocks[slot as usize - 1]
                .chunks_exact(BLOCK * 4)
                .enumerate()
            {
                visit(start + row * TILE as usize * 4, bytes);
            }
        }
    }

    fn expand(&self) -> Vec<u8> {
        let mut pixels = vec![0; TILE_BYTES];
        self.spans(|offset, bytes| pixels[offset..offset + bytes.len()].copy_from_slice(bytes));
        pixels
    }

    fn from_rows(rows: &[TileRow]) -> Self {
        let mut sparse = Self::new();
        for row in rows {
            let offset = row_offset(row) / 4;
            let y = offset / TILE as usize;
            let x = offset % TILE as usize;
            let block = sparse.block_mut(y / BLOCK * GRID + x / BLOCK);
            let start = y % BLOCK * ROW_BYTES;
            block[start..start + ROW_BYTES].copy_from_slice(&row[2..]);
        }
        sparse
    }
}

// Reuse the compression workspace across tiles. Each tile remains independently decodable.
thread_local! {
    static ENCODER: RefCell<Vec<u8>> =
        RefCell::new(vec![0; lz4_flex::block::get_maximum_output_size(TILE_BYTES)]);
    static ROWS: RefCell<Vec<TileRow>> =
        RefCell::new(Vec::with_capacity(TILE_BYTES / ROW_BYTES));
}

#[derive(Debug, Clone)]
pub enum Tile {
    Gradient(Gradient, TileId),
    Pixels(Vec<u8>),
    Sparse(SparseTile),
    Rows(Box<[TileRow]>),
    Packed(Vec<u8>),
}

impl PartialEq for Tile {
    fn eq(&self, other: &Self) -> bool {
        self.pixels() == other.pixels()
    }
}

impl Tile {
    pub fn pixels(&self) -> Cow<'_, [u8]> {
        match self {
            Self::Gradient(effect, id) => Cow::Owned(effect.pixels(*id)),
            Self::Pixels(bytes) => Cow::Borrowed(bytes),
            Self::Sparse(sparse) => Cow::Owned(sparse.expand()),
            Self::Rows(rows) => {
                let mut pixels = vec![0; TILE_BYTES];
                for row in rows {
                    let offset = row_offset(row);
                    pixels[offset..offset + ROW_BYTES].copy_from_slice(&row[2..]);
                }
                Cow::Owned(pixels)
            }
            Self::Packed(bytes) => Cow::Owned(
                Self::unpack(bytes)
                    .expect("invalid internal tile")
                    .pixels()
                    .into_owned(),
            ),
        }
    }

    pub(crate) fn spans(&self, mut visit: impl FnMut(usize, &[u8])) {
        match self {
            Self::Sparse(sparse) => sparse.spans(visit),
            Self::Rows(rows) => {
                for row in rows {
                    visit(row_offset(row), &row[2..]);
                }
            }
            _ => visit(0, &self.pixels()),
        }
    }

    // Brush writes need random access. Between strokes the compositor
    // only visits non-empty rows and can drop the spare block capacity.
    pub(crate) fn compact(&mut self) {
        let Self::Sparse(sparse) = self else { return };
        let compact = ROWS.with_borrow_mut(|rows| {
            rows.clear();
            sparse.spans(|offset, bytes| {
                if bytes != [0; ROW_BYTES] {
                    let mut row = [0; 2 + ROW_BYTES];
                    row[..2].copy_from_slice(&(offset as u16).to_le_bytes());
                    row[2..].copy_from_slice(bytes);
                    rows.push(row);
                }
            });
            (rows.len() * size_of::<TileRow>() * 4 < sparse.blocks.capacity() * BLOCK_BYTES * 3)
                .then(|| Self::Rows(rows.as_slice().into()))
        });
        if let Some(tile) = compact {
            *self = tile;
        }
    }

    // Packed tiles retain their layout. The prefix is either a dense marker
    // or the list of occupied block positions in allocation order.
    pub(crate) fn unpack(bytes: &[u8]) -> Option<Self> {
        let (&count, data) = bytes.split_first()?;
        if count == 254 {
            use bincode::Options;
            let (effect, id): (Gradient, TileId) = bincode::DefaultOptions::new()
                .with_fixint_encoding()
                .reject_trailing_bytes()
                .deserialize(data)
                .ok()?;
            return (effect.valid() && id.0 < SIDE / TILE && id.1 < SIDE / TILE)
                .then_some(Self::Gradient(effect, id));
        }
        if count == u8::MAX {
            let mut pixels = vec![0; TILE_BYTES];
            let len = lz4_flex::block::decompress_into(data, &mut pixels).ok()?;
            return (len == TILE_BYTES).then_some(Self::Pixels(pixels));
        }
        let count = count as usize;
        if count > GRID * GRID {
            return None;
        }
        let (positions, packed) = data.split_at_checked(count)?;
        let mut sparse = SparseTile::new();
        for (slot, &index) in positions.iter().enumerate() {
            let entry = sparse.slots.get_mut(index as usize)?;
            if *entry != 0 {
                return None;
            }
            *entry = (slot + 1) as u8;
        }
        sparse.blocks.resize(count, [0; BLOCK_BYTES]);
        let bytes = sparse.blocks.as_flattened_mut();
        let len = lz4_flex::block::decompress_into(packed, bytes).ok()?;
        (len == bytes.len()).then_some(Self::Sparse(sparse))
    }

    fn pack(&self) -> Vec<u8> {
        let mut positions = [0; GRID * GRID];
        let (count, bytes) = match self {
            Self::Gradient(effect, id) => {
                let mut out = vec![254];
                bincode::serialize_into(&mut out, &(effect, id)).unwrap();
                return out;
            }
            Self::Pixels(bytes) => (u8::MAX, bytes.as_slice()),
            Self::Rows(rows) => return Self::Sparse(SparseTile::from_rows(rows)).pack(),
            Self::Sparse(sparse) => {
                for (index, &slot) in sparse.slots.iter().enumerate() {
                    if slot != 0 {
                        positions[slot as usize - 1] = index as u8;
                    }
                }
                (sparse.blocks.len() as u8, sparse.blocks.as_flattened())
            }
            Self::Packed(_) => unreachable!(),
        };
        ENCODER.with_borrow_mut(|scratch| {
            let len =
                lz4_flex::block::compress_into(bytes, scratch).expect("tile buffer sized for LZ4");
            let mut packed =
                Vec::with_capacity(1 + len + if count == u8::MAX { 0 } else { count as usize });
            packed.push(count);
            if count != u8::MAX {
                packed.extend_from_slice(&positions[..count as usize]);
            }
            packed.extend_from_slice(&scratch[..len]);
            packed
        })
    }

    pub(crate) fn make_mut(tile: &mut Arc<Self>) -> &mut Vec<u8> {
        if !matches!(tile.as_ref(), Self::Pixels(_)) {
            *tile = Arc::new(Self::Pixels(tile.pixels().into_owned()));
        }
        match Arc::make_mut(tile) {
            Self::Pixels(bytes) => bytes,
            _ => unreachable!(),
        }
    }

    fn paint_row(
        &mut self,
        row: usize,
        left: usize,
        right: usize,
        mut paint: impl FnMut(usize, &mut [u8]),
    ) {
        match self {
            Self::Pixels(bytes) => {
                let start = row * TILE as usize * 4;
                paint(left, &mut bytes[start + left * 4..start + right * 4]);
            }
            Self::Sparse(sparse) => {
                let mut x = left;
                while x < right {
                    let index = row / BLOCK * GRID + x / BLOCK;
                    let end = right.min((x / BLOCK + 1) * BLOCK);
                    let start = (row % BLOCK * BLOCK + x % BLOCK) * 4;
                    let block = sparse.block_mut(index);
                    paint(x, &mut block[start..start + (end - x) * 4]);
                    x = end;
                }
            }
            Self::Packed(_) | Self::Rows(_) | Self::Gradient(..) => unreachable!(),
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
    #[serde(skip)]
    touched: std::collections::BTreeSet<TileId>,
    // Only scratch drawings used for selective undo constrain raster writes.
    #[serde(skip)]
    pub(crate) clip: Option<std::collections::BTreeSet<TileId>>,
}

impl Drawing {
    // A brush boundary initially shares every tile with the live layer.
    // Only a later write detaches a copy. Pack at most one detached tile
    // per turn, leaving shared pixels and already compact tiles untouched.
    #[cfg(any(test, target_arch = "wasm32"))]
    pub(crate) fn pack_detached(&mut self) {
        for tile in self.tiles.values_mut() {
            let Some(tile) = Arc::get_mut(tile) else {
                continue;
            };
            if matches!(tile, Tile::Pixels(_) | Tile::Sparse(_)) {
                *tile = Tile::Packed(tile.pack());
                break;
            }
        }
    }

    pub(crate) fn pack(&mut self, shared: &mut HashMap<*const Tile, Arc<Tile>>) {
        for tile in self.tiles.values_mut() {
            if !matches!(tile.as_ref(), Tile::Packed(_)) {
                let packed = shared
                    .entry(Arc::as_ptr(tile))
                    .or_insert_with(|| Arc::new(Tile::Packed(tile.pack())));
                *tile = packed.clone();
            }
        }
    }

    pub(crate) fn unpack_tiles(&mut self) {
        for tile in self.tiles.values_mut() {
            if !matches!(tile.as_ref(), Tile::Pixels(_)) {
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

    fn brush_tile(&mut self, id: TileId) -> &mut Tile {
        if cfg!(any(test, target_arch = "wasm32")) && self.tiles.len() >= 16 {
            self.touched.insert(id);
        }
        let tile = self
            .tiles
            .entry(id)
            .or_insert_with(|| Arc::new(Tile::Sparse(SparseTile::new())));
        if let Tile::Packed(bytes) = tile.as_ref() {
            *tile = Arc::new(Tile::unpack(bytes).expect("invalid internal tile"));
        } else if let Tile::Rows(rows) = tile.as_ref() {
            *tile = Arc::new(Tile::Sparse(SparseTile::from_rows(rows)));
        }
        if matches!(tile.as_ref(), Tile::Gradient(..)) {
            Tile::make_mut(tile);
        }
        Arc::make_mut(tile)
    }

    pub fn snapshot(&self) -> Self {
        Self {
            tiles: self.tiles.clone(),
            pens: BTreeMap::new(),
            touched: Default::default(),
            clip: None,
        }
    }

    pub fn end_stroke(&mut self, client: u64) {
        self.pens.remove(&client);
        for id in std::mem::take(&mut self.touched) {
            if let Some(tile) = self.tiles.get_mut(&id).and_then(Arc::get_mut) {
                tile.compact();
            }
        }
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
        let Some((from, mut distance_to_dab)) = self.pens.get(&client).copied() else {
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
                let tile = self.brush_tile(id);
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
                stamp.paint(self.brush_tile(id), id, color);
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

// Coverage interpolation stays in [0, 255]. WebAssembly has no direct
// round-away-from-zero instruction. Guard the float immediately below 0.5
// because adding 0.5 to that value rounds up to exactly 1.0.
#[inline]
fn round_component(value: f32) -> u8 {
    if value < 0.5 { 0 } else { (value + 0.5) as u8 }
}

fn pressure_diameter(diameter: f32, pressure: f32) -> f32 {
    let lower = (pressure * 4.).floor() * 0.25;
    let size = lower * lower + (pressure - lower) * (2. * lower + 0.25);
    diameter * size
}

#[cfg(any(test, target_arch = "wasm32"))]
impl Brush {
    pub(crate) fn tip_size(self, point: Sample) -> f32 {
        pressure_diameter(self.diameter, point.pressure.clamp(0., 1.)).max(1.)
    }
}

impl Stamp {
    fn new(diameter: f32, mut point: Sample) -> Self {
        point.pressure = point.pressure.clamp(0., 1.);
        let diameter = pressure_diameter(diameter, point.pressure);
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

    fn paint(&self, tile: &mut Tile, (tx, ty): TileId, color: [f32; 4]) {
        let x0 = tx * TILE;
        let y0 = ty * TILE;
        let radius2 = self.radius * self.radius;
        let left = self.left.max(x0);
        let right = self.right.min(x0 + TILE);
        for row in self.top.max(y0)..self.bottom.min(y0 + TILE) {
            let dy = (row as f32 + 0.5 - self.point.y).abs();
            tile.paint_row(
                (row - y0) as usize,
                (left - x0) as usize,
                (right - x0) as usize,
                |x, pixels| {
                    for (i, pixel) in pixels.chunks_exact_mut(4).enumerate() {
                        let dx = (x0 as f32 + x as f32 + i as f32 + 0.5 - self.point.x).abs();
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
                                if old != source {
                                    *target = round_component(old + alpha * (source - old));
                                }
                            }
                        }
                    }
                },
            );
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn byte_rounding_agrees_at_all_half_steps() {
        for i in 0..=255 {
            let half = i as f32 + 0.5;
            for v in [i as f32, half.next_down(), half, half.next_up()] {
                assert_eq!(round_component(v), v.round() as u8, "{v:?}");
            }
        }
    }

    #[test]
    #[ignore = "release timing for a small edit on a packed layer"]
    fn small_selection_on_packed_layer() {
        use crate::raster::{Raster, Rect};
        use std::{collections::BTreeSet, time::Instant};
        let mut drawing = Drawing::default();
        let mut dirty = BTreeSet::new();
        Raster::Fill {
            x: 0,
            y: 0,
            color: [12, 34, 56],
        }
        .apply(1, &mut drawing, &mut dirty);
        drawing.tile_mut((0, 0))[4 * 65..4 * 66].copy_from_slice(&[255, 0, 0, 255]);
        drawing.pack(&mut HashMap::new());
        let mut times = Vec::new();
        let op = Raster::Flip {
            rect: Rect {
                x: 1,
                y: 1,
                w: 80,
                h: 80,
            },
            vertical: false,
        };
        for _ in 0..40 {
            let mut candidate = drawing.clone();
            dirty.clear();
            let start = Instant::now();
            op.apply(1, &mut candidate, &mut dirty);
            times.push(start.elapsed().as_nanos());
            assert_eq!(candidate.pixel(80, 1), [255, 0, 0, 255]);
            assert_eq!(candidate.pixel(1, 1), [12, 34, 56, 255]);
            assert_eq!(dirty.len(), 4);
        }
        times.sort_unstable();
        println!(
            "80px packed flip (ns) median={} p95={} max={}",
            times[19], times[37], times[39]
        );
    }

    fn sample(x: f32, y: f32, pressure: f32) -> Sample {
        Sample { x, y, pressure }
    }

    #[test]
    fn boundary_compression_only_touches_detached_tiles_one_at_a_time() {
        let mut live = Drawing::default();
        for x in 0..3 {
            live.tile_mut((x, 0))[3] = (x + 1) as u8;
        }
        let mut boundary = live.clone();
        live.tile_mut((0, 0))[3] = 77;
        live.tile_mut((1, 0))[3] = 88;
        for count in [1, 2, 2] {
            boundary.pack_detached();
            assert_eq!(
                boundary
                    .tiles
                    .values()
                    .filter(|t| matches!(t.as_ref(), Tile::Packed(_)))
                    .count(),
                count
            );
            assert!(Arc::ptr_eq(&live.tiles[&(2, 0)], &boundary.tiles[&(2, 0)]));
            for x in 0..3 {
                assert_eq!(boundary.tiles[&(x, 0)].pixels()[3], (x + 1) as u8);
            }
        }
        assert_eq!(live.tiles[&(0, 0)].pixels()[3], 77);
    }

    #[test]
    fn compact_rows_round_trip_repaint_and_composite_without_expanding() {
        let mut drawing = Drawing::default();
        let mut dense = Drawing::default();
        let mut brush = Brush {
            diameter: 6.,
            color: [17, 95, 208],
            erase: false,
        };
        for erase in [false, true] {
            brush.erase = erase;
            for p in [sample(0., 56., 0.4), sample(2047., 63., 0.9)] {
                drawing.draw(1, brush, p, |_| {});
                dense.draw(1, brush, p, |_| {});
            }
            drawing.end_stroke(1);
            dense.touched.clear();
            dense.end_stroke(1);
            assert_eq!(drawing.tiles, dense.tiles);
            assert!(drawing.tiles.values().any(|t| matches!(**t, Tile::Rows(_))));
            for tile in drawing.tiles.values() {
                let mut pixels = vec![0; TILE_BYTES];
                tile.spans(|start, bytes| {
                    pixels[start..start + bytes.len()].copy_from_slice(bytes)
                });
                assert_eq!(pixels.as_slice(), tile.pixels().as_ref());
                assert_eq!(Tile::unpack(&tile.pack()).unwrap(), **tile);
            }
        }
    }

    #[test]
    fn sparse_blocks_match_dense_pixels_and_survive_packing() {
        let mut sparse = Tile::Sparse(SparseTile::new());
        let mut dense = Tile::Pixels(vec![0; TILE_BYTES]);
        for (x, y, diameter) in [
            (63., 62., 7.),
            (30., 17., 20.),
            (7., 7., 4.),
            (42., 44., 21.),
        ] {
            let stamp = Stamp::new(diameter, sample(x, y, 0.75));
            for tile in [&mut sparse, &mut dense] {
                stamp.paint(tile, (0, 0), [100., 150., 20., 255.]);
            }
        }
        assert_eq!(sparse, dense);
        for tile in [&sparse, &dense, &Tile::Sparse(SparseTile::new())] {
            let bytes = tile.pack();
            assert_eq!(Tile::unpack(&bytes).unwrap(), *tile);
            assert!(Tile::unpack(&bytes[..bytes.len() - 1]).is_none());
        }
        assert!(Tile::unpack(&[2, 0, 0]).is_none());
        assert!(Tile::unpack(&[1, 64]).is_none());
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
