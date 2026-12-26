// SPDX-License-Identifier: GPL-3.0-or-later
use crate::drawing::{Brush, Drawing, SIDE, Sample, TILE, TILE_BYTES, Tile, TileId};
use serde::{Deserialize, Serialize};
use std::{collections::BTreeSet, sync::Arc};
mod gradient;
pub use gradient::{Gradient, Spread};

// Apply the axis swap first, then reflect the destination axes. The same
// mapping drives tile sharing, individual pixels and undo dependencies.
#[derive(Clone, Copy)]
pub(crate) struct Orientation {
    swap: bool,
    flip_x: bool,
    flip_y: bool,
}

impl Orientation {
    pub(crate) fn rotation(turns: u8) -> Self {
        Self {
            swap: turns % 2 == 1,
            flip_x: matches!(turns, 1 | 2),
            flip_y: matches!(turns, 2 | 3),
        }
    }

    pub(crate) fn mirror(vertical: bool) -> Self {
        Self {
            swap: false,
            flip_x: !vertical,
            flip_y: vertical,
        }
    }

    fn map(self, x: u32, y: u32, w: u32, h: u32) -> (u32, u32) {
        let (x, y, w, h) = if self.swap {
            (y, x, h, w)
        } else {
            (x, y, w, h)
        };
        (
            if self.flip_x { w - 1 - x } else { x },
            if self.flip_y { h - 1 - y } else { y },
        )
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct Rect {
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
}

impl Rect {
    pub fn between(a: (u32, u32), b: (u32, u32)) -> Self {
        Self {
            x: a.0.min(b.0),
            y: a.1.min(b.1),
            w: a.0.abs_diff(b.0) + 1,
            h: a.1.abs_diff(b.1) + 1,
        }
    }

    pub fn valid(self) -> bool {
        self.w > 0
            && self.h > 0
            && self.x.saturating_add(self.w) <= SIDE
            && self.y.saturating_add(self.h) <= SIDE
    }

    pub fn translate(self, dx: i32, dy: i32) -> Self {
        Self {
            x: self.x.saturating_add_signed(dx).min(SIDE - self.w),
            y: self.y.saturating_add_signed(dy).min(SIDE - self.h),
            ..self
        }
    }

    pub(crate) fn tiles(self) -> impl Iterator<Item = TileId> {
        (self.x / TILE..(self.x + self.w).div_ceil(TILE)).flat_map(move |x| {
            (self.y / TILE..(self.y + self.h).div_ceil(TILE)).map(move |y| (x, y))
        })
    }

    // Project a tile through the same nearest-neighbor mapping as blit.
    // Reverse projection finds the inputs needed to reconstruct an output.
    pub(crate) fn project(
        self,
        tile: TileId,
        other: Rect,
        orientation: Orientation,
        reverse: bool,
    ) -> Option<Rect> {
        let range = |origin: u32, size: u32, index: u32| {
            let start = (index * TILE).max(origin);
            let end = ((index + 1) * TILE).min(origin + size);
            (start < end).then(|| (start - origin, end - origin))
        };
        let mut x = range(self.x, self.w, tile.0)?;
        let mut y = range(self.y, self.h, tile.1)?;
        let mut w = self.w;
        let mut h = self.h;
        let flip = |(start, end): (u32, u32), size| (size - end, size - start);
        if reverse {
            if orientation.flip_x {
                x = flip(x, w);
            }
            if orientation.flip_y {
                y = flip(y, h);
            }
        }
        if orientation.swap {
            std::mem::swap(&mut x, &mut y);
            std::mem::swap(&mut w, &mut h);
        }
        let scale = |(start, end): (u32, u32), size: u32, length: u32| {
            if reverse {
                (start * length / size, (end - 1) * length / size + 1)
            } else {
                (
                    (start * length).div_ceil(size),
                    (end * length).div_ceil(size),
                )
            }
        };
        x = scale(x, w, other.w);
        y = scale(y, h, other.h);
        if !reverse {
            if orientation.flip_x {
                x = flip(x, other.w);
            }
            if orientation.flip_y {
                y = flip(y, other.h);
            }
        }
        (x.0 < x.1 && y.0 < y.1).then_some(Rect {
            x: other.x + x.0,
            y: other.y + y.0,
            w: x.1 - x.0,
            h: y.1 - y.0,
        })
    }
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub enum Shape {
    Line,
    Rectangle,
    Ellipse,
}

impl Shape {
    // Resolve constraints before sending the command. Preview and all
    // replicas then rasterize exactly the same pair of endpoints.
    pub fn constrained_end(self, start: (u32, u32), cursor: (u32, u32)) -> (u32, u32) {
        let (dx, dy) = (start.0.abs_diff(cursor.0), start.1.abs_diff(cursor.1));
        let span = dx.max(dy);
        if matches!(self, Self::Line) {
            // Nearest multiple of 45 degrees, with ties going diagonal.
            if (dx.min(dy) as f32) < span as f32 * (std::f32::consts::SQRT_2 - 1.) {
                return if dx > dy {
                    (cursor.0, start.1)
                } else {
                    (start.0, cursor.1)
                };
            }
        }
        let direction = |a: u32, b: u32| {
            if b < a || (a == b && a >= SIDE / 2) {
                (-1, a)
            } else {
                (1, SIDE - 1 - a)
            }
        };
        let (sx, limit_x) = direction(start.0, cursor.0);
        let (sy, limit_y) = direction(start.1, cursor.1);
        let length = if matches!(self, Self::Line) {
            (dx + dy).div_ceil(2)
        } else {
            span
        };
        let length = length.min(limit_x).min(limit_y) as i32;
        (
            start.0.saturating_add_signed(sx * length),
            start.1.saturating_add_signed(sy * length),
        )
    }

    pub fn points(self, a: (u32, u32), b: (u32, u32)) -> Vec<(f32, f32)> {
        let (x, y) = (a.0 as f32 + 0.5, a.1 as f32 + 0.5);
        let (end_x, end_y) = (b.0 as f32 + 0.5, b.1 as f32 + 0.5);
        match self {
            Self::Line => vec![(x, y), (end_x, end_y)],
            Self::Rectangle => vec![(x, y), (end_x, y), (end_x, end_y), (x, end_y), (x, y)],
            Self::Ellipse => {
                let (rx, ry) = ((end_x - x) / 2., (end_y - y) / 2.);
                let segments = ((rx.abs().max(ry.abs()) * 2.).ceil() as usize).clamp(16, 512);
                let mut points = Vec::with_capacity(segments + 1);
                for n in 0..segments {
                    let angle = std::f32::consts::TAU * n as f32 / segments as f32;
                    let (sin, cos) = libm::sincosf(angle);
                    points.push((x + rx + rx * cos, y + ry + ry * sin));
                }
                points.push(points[0]);
                points
            }
        }
    }
}

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
pub enum Raster {
    Shape {
        shape: Shape,
        start: (u32, u32),
        end: (u32, u32),
        brush: Brush,
    },
    Fill {
        x: u32,
        y: u32,
        color: [u8; 3],
    },
    Delete(Rect),
    Transform {
        from: Rect,
        to: Rect,
        turns: u8,
        copy: bool,
    },
    Flip {
        rect: Rect,
        vertical: bool,
    },
    Gradient {
        rect: Rect,
        gradient: Gradient,
    },
}

impl Raster {
    pub fn valid(self) -> bool {
        match self {
            Self::Shape {
                start, end, brush, ..
            } => {
                start.0 < SIDE
                    && start.1 < SIDE
                    && end.0 < SIDE
                    && end.1 < SIDE
                    && (1.0..=128.0).contains(&brush.diameter)
            }
            Self::Fill { x, y, .. } => x < SIDE && y < SIDE,
            Self::Gradient { rect, gradient } => rect.valid() && gradient.valid(),
            Self::Delete(rect) | Self::Flip { rect, .. } => rect.valid(),
            Self::Transform {
                from, to, turns, ..
            } => from.valid() && to.valid() && turns < 4,
        }
    }

    pub fn apply(self, client: u64, drawing: &mut Drawing, dirty: &mut BTreeSet<TileId>) {
        match self {
            Self::Shape {
                shape,
                start,
                end,
                brush,
            } => {
                for (x, y) in shape.points(start, end) {
                    drawing.draw(client, brush, Sample { x, y, pressure: 1. }, |tile| {
                        dirty.insert(tile);
                    });
                }
                drawing.end_stroke(client);
            }
            Self::Fill { x, y, color } => {
                drawing.fill(x, y, [color[0], color[1], color[2], 255], dirty)
            }
            Self::Delete(rect) => drawing.clear(rect, dirty),
            Self::Gradient { rect, gradient } => gradient.apply(rect, drawing, dirty),
            Self::Flip { rect, vertical } => {
                drawing.transform(rect, rect, Orientation::mirror(vertical), false, dirty)
            }
            Self::Transform {
                from,
                to,
                turns,
                copy,
            } => drawing.transform(from, to, Orientation::rotation(turns), copy, dirty),
        }
    }
}

fn tile_aligned(from: Rect, to: Rect, orientation: Orientation) -> bool {
    let size = if !orientation.swap {
        (from.w, from.h)
    } else {
        (from.h, from.w)
    };
    size == (to.w, to.h)
        && [from.x, from.y, from.w, from.h, to.x, to.y]
            .iter()
            .all(|v| v % TILE == 0)
}

// Adjacent coordinates of a filled layer can all point at one Arc.
// Rotate each distinct source once, preserving sharing for opaque output.
fn oriented_tile(tile: &Arc<Tile>, orientation: Orientation) -> Option<(Arc<Tile>, bool)> {
    let bytes = tile.pixels();
    if bytes.chunks_exact(4).all(|p| p[3] == 0) {
        return None;
    }
    let opaque = bytes.chunks_exact(4).all(|p| p[3] == 255);
    if !(orientation.swap || orientation.flip_x || orientation.flip_y)
        || bytes.chunks_exact(4).all(|p| p == &bytes[..4])
    {
        return Some((tile.clone(), opaque));
    }
    let mut output = vec![0; TILE_BYTES];
    for (i, src) in bytes.chunks_exact(4).enumerate() {
        let (x, y) = orientation.map(i as u32 % TILE, i as u32 / TILE, TILE, TILE);
        let at = ((y * TILE + x) * 4) as usize;
        output[at..at + 4].copy_from_slice(src);
    }
    Some((Arc::new(Tile::Pixels(output)), opaque))
}

fn over(dst: &mut [u8], pixel: &[u8]) {
    if pixel[3] == 255 {
        dst.copy_from_slice(pixel);
    } else if pixel[3] != 0 {
        let inverse = 255 - pixel[3] as u16;
        for (d, &s) in dst.iter_mut().zip(pixel) {
            *d = s + ((*d as u16 * inverse + 127) / 255) as u8;
        }
    }
}

impl Drawing {
    // Capture only the source pixels required by this operation. An unaligned
    // selection on a packed layer must not expand the rest of the canvas.
    pub(crate) fn region(&self, rect: Rect) -> Drawing {
        let mut source = Drawing::default();
        let columns = (rect.x + rect.w).div_ceil(TILE) - rect.x / TILE;
        let rows = (rect.y + rect.h).div_ceil(TILE) - rect.y / TILE;
        if (columns * rows) as usize <= self.tiles.len() {
            for id in rect.tiles() {
                if let Some(tile) = self.tiles.get(&id) {
                    source.tiles.insert(id, tile.clone());
                }
            }
        } else {
            for (&(x, y), tile) in &self.tiles {
                if x * TILE < rect.x + rect.w
                    && (x + 1) * TILE > rect.x
                    && y * TILE < rect.y + rect.h
                    && (y + 1) * TILE > rect.y
                {
                    source.tiles.insert((x, y), tile.clone());
                }
            }
        }
        source
    }

    fn transform(
        &mut self,
        from: Rect,
        to: Rect,
        orientation: Orientation,
        copy: bool,
        dirty: &mut BTreeSet<TileId>,
    ) {
        let mut source = self.region(from);
        if !tile_aligned(from, to, orientation) {
            source.unpack_tiles();
        }
        if !copy {
            self.clear(from, dirty);
        }
        self.blit(&source, from, to, orientation, dirty);
    }

    pub(crate) fn blit(
        &mut self,
        source: &Self,
        from: Rect,
        to: Rect,
        orientation: Orientation,
        dirty: &mut BTreeSet<TileId>,
    ) {
        if tile_aligned(from, to, orientation) {
            let mut transformed = std::collections::HashMap::new();
            for (x, y) in from.tiles() {
                let Some(tile) = source.tiles.get(&(x, y)) else {
                    continue;
                };
                let (dx, dy) = orientation.map(
                    x - from.x / TILE,
                    y - from.y / TILE,
                    from.w / TILE,
                    from.h / TILE,
                );
                let id = (to.x / TILE + dx, to.y / TILE + dy);
                if self.clip.as_ref().is_some_and(|clip| !clip.contains(&id)) {
                    continue;
                }
                let Some((src, opaque)) = transformed
                    .entry(Arc::as_ptr(tile))
                    .or_insert_with(|| oriented_tile(tile, orientation))
                else {
                    continue;
                };
                if *opaque {
                    if self
                        .tiles
                        .get(&id)
                        .is_some_and(|current| Arc::ptr_eq(current, src))
                    {
                        continue;
                    }
                    self.tiles.insert(id, src.clone());
                } else {
                    let target = self.tile_mut(id);
                    for (dst, pixel) in target.chunks_exact_mut(4).zip(src.pixels().chunks_exact(4))
                    {
                        over(dst, pixel);
                    }
                }
                dirty.insert(id);
            }
            return;
        }
        // Precompute nearest-neighbor coordinates per axis. Cache the source
        // tile across pixels, including vertical runs for quarter turns.
        let axis = |length: u32, start: u32, span: u32, reverse: bool| -> Vec<u32> {
            (0..length)
                .map(|i| {
                    let offset = i * span / length;
                    start + if reverse { span - 1 - offset } else { offset }
                })
                .collect()
        };
        let rotated = orientation.swap;
        let (xs, ys) = if rotated {
            (
                axis(to.h, from.x, from.w, orientation.flip_y),
                axis(to.w, from.y, from.h, orientation.flip_x),
            )
        } else {
            (
                axis(to.w, from.x, from.w, orientation.flip_x),
                axis(to.h, from.y, from.h, orientation.flip_y),
            )
        };
        let mut last = None;
        let mut input = None;
        for row in 0..to.h {
            let y = to.y + row;
            let mut col = 0;
            while col < to.w {
                let x = to.x + col;
                let (id, start) = address(x, y);
                let end = (col + TILE - x % TILE).min(to.w);
                if self.clip.as_ref().is_some_and(|tiles| !tiles.contains(&id)) {
                    col = end;
                    continue;
                }
                let mut output = None;
                for pos in col..end {
                    let (sx, sy) = if rotated {
                        (xs[row as usize], ys[pos as usize])
                    } else {
                        (xs[pos as usize], ys[row as usize])
                    };
                    let (source_id, index) = address(sx, sy);
                    if last != Some(source_id) {
                        last = Some(source_id);
                        input = source.tiles.get(&source_id).map(|tile| tile.pixels());
                    }
                    let Some(src) = &input else { continue };
                    let pixel = &src[index..index + 4];
                    if pixel[3] == 0 {
                        continue;
                    }
                    if output.is_none() {
                        dirty.insert(id);
                        output = Some(self.tile_mut(id));
                    }
                    let tile = output.as_mut().unwrap();
                    let offset = start + (pos - col) as usize * 4;
                    let dst = &mut tile[offset..offset + 4];
                    over(dst, pixel);
                }
                col = end;
            }
        }
    }
}

fn address(x: u32, y: u32) -> (TileId, usize) {
    (
        (x / TILE, y / TILE),
        ((y % TILE * TILE + x % TILE) * 4) as usize,
    )
}

impl Drawing {
    pub fn pixel(&self, x: u32, y: u32) -> [u8; 4] {
        let (id, offset) = address(x, y);
        self.tiles.get(&id).map_or([0; 4], |tile| {
            tile.pixels()[offset..offset + 4].try_into().unwrap()
        })
    }

    fn paint_run(
        &mut self,
        mut x: u32,
        end: u32,
        y: u32,
        color: [u8; 4],
        dirty: &mut BTreeSet<TileId>,
    ) {
        while x < end {
            let (id, start) = address(x, y);
            let next = (x + TILE - x % TILE).min(end);
            let tile = self.tile_mut(id);
            for pixel in tile[start..start + ((next - x) * 4) as usize].chunks_exact_mut(4) {
                pixel.copy_from_slice(&color);
            }
            dirty.insert(id);
            x = next;
        }
    }

    fn scan_row(&self, y: u32, row: &mut [[u8; 4]; SIDE as usize]) {
        for (col, output) in row.chunks_exact_mut(TILE as usize).enumerate() {
            if let Some(tile) = self.tiles.get(&(col as u32, y / TILE)) {
                let start = ((y % TILE) * TILE * 4) as usize;
                for (pixel, bytes) in output
                    .iter_mut()
                    .zip(tile.pixels()[start..].chunks_exact(4))
                {
                    pixel.copy_from_slice(bytes);
                }
            } else {
                output.fill([0; 4]);
            }
        }
    }

    fn clear(&mut self, rect: Rect, dirty: &mut BTreeSet<TileId>) {
        if tile_aligned(rect, rect, Orientation::rotation(0)) {
            for id in rect.tiles() {
                if self.clip.as_ref().is_none_or(|clip| clip.contains(&id))
                    && self.tiles.remove(&id).is_some()
                {
                    dirty.insert(id);
                }
            }
            return;
        }
        for y in rect.y..rect.y + rect.h {
            let mut x = rect.x;
            while x < rect.x + rect.w {
                let (id, start) = address(x, y);
                let end = (x + TILE - x % TILE).min(rect.x + rect.w);
                if self.clip.as_ref().is_some_and(|tiles| !tiles.contains(&id)) {
                    x = end;
                    continue;
                }
                if let Some(tile) = self.tiles.get_mut(&id) {
                    let range = start..start + ((end - x) * 4) as usize;
                    let pixels = Tile::make_mut(tile);
                    if pixels[range.clone()].iter().any(|&value| value != 0) {
                        pixels[range].fill(0);
                        dirty.insert(id);
                    }
                }
                x = end;
            }
        }
    }

    fn fill(&mut self, x: u32, y: u32, color: [u8; 4], dirty: &mut BTreeSet<TileId>) {
        let target = self.pixel(x, y);
        if target == color {
            return;
        }
        if self.tiles.is_empty() {
            let tile = Arc::new(Tile::Pixels(color.repeat((TILE * TILE) as usize)));
            for row in 0..SIDE / TILE {
                for col in 0..SIDE / TILE {
                    if self
                        .clip
                        .as_ref()
                        .is_some_and(|tiles| !tiles.contains(&(col, row)))
                    {
                        continue;
                    }
                    self.tiles.insert((col, row), tile.clone());
                    dirty.insert((col, row));
                }
            }
            return;
        }
        self.unpack_tiles();
        // Scan consecutive runs instead of retaining one queue entry per pixel.
        let mut pixels = [[0; 4]; SIDE as usize];
        let mut stack = vec![(x, y)];
        while let Some((x, y)) = stack.pop() {
            if self.pixel(x, y) != target {
                continue;
            }
            self.scan_row(y, &mut pixels);
            let mut left = x;
            while left > 0 && pixels[(left - 1) as usize] == target {
                left -= 1;
            }
            let mut right = x;
            while right + 1 < SIDE && pixels[(right + 1) as usize] == target {
                right += 1;
            }
            self.paint_run(left, right + 1, y, color, dirty);
            for row in [y.checked_sub(1), (y + 1 < SIDE).then_some(y + 1)]
                .into_iter()
                .flatten()
            {
                self.scan_row(row, &mut pixels);
                let mut inside = false;
                for col in left..=right {
                    let matches = pixels[col as usize] == target;
                    if matches && !inside {
                        stack.push((col, row));
                    }
                    inside = matches;
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn orientations() -> impl Iterator<Item = Orientation> {
        (0..4)
            .map(Orientation::rotation)
            .chain([Orientation::mirror(false), Orientation::mirror(true)])
    }

    #[test]
    fn region_only_shares_intersecting_tiles_on_dense_and_sparse_layers() {
        let rect = Rect {
            x: 63,
            y: 64,
            w: 2,
            h: 64,
        };
        for count in [1, 2, 8] {
            let mut drawing = Drawing::default();
            for x in 0..count {
                drawing.tile_mut((x, 1))[3] = 255;
            }
            drawing.pack(&mut Default::default());
            let source = drawing.region(rect);
            assert_eq!(source.tiles.len(), count.min(2) as usize);
            for (id, tile) in source.tiles {
                assert!(Arc::ptr_eq(&tile, &drawing.tiles[&id]));
            }
        }
    }

    #[test]
    fn shift_shapes_keep_equal_sides_and_stay_on_the_canvas() {
        assert_eq!(Shape::Line.constrained_end((15, 20), (75, 35)), (75, 20));
        assert_eq!(Shape::Line.constrained_end((15, 20), (12, 60)), (15, 60));
        assert_eq!(Shape::Line.constrained_end((70, 70), (10, 110)), (20, 120));
        for shape in [Shape::Rectangle, Shape::Ellipse] {
            for start in [(0, 0), (1000, 1020), (SIDE - 1, SIDE - 1)] {
                for cursor in [(27, 102), (0, 2000), (2047, 0), start] {
                    let end = shape.constrained_end(start, cursor);
                    let rect = Rect::between(start, end);
                    assert!(rect.valid());
                    assert_eq!(rect.w, rect.h);
                }
            }
        }
    }

    #[test]
    fn aligned_quarter_turns_match_the_general_blitter_and_respect_clip() {
        let from = Rect {
            x: 0,
            y: 0,
            w: 128,
            h: 192,
        };
        let mut source = Drawing::default();
        for id in from.tiles() {
            let tile = source.tile_mut(id);
            for (i, p) in tile.chunks_exact_mut(4).enumerate() {
                let alpha = if id.0 == 0 { 255 } else { [0, 128, 255][i % 3] };
                p.copy_from_slice(&[(i % 64) as u8, (i / 64) as u8, id.1 as u8, alpha]);
            }
        }
        for orientation in orientations() {
            let (w, h) = if !orientation.swap {
                (128, 192)
            } else {
                (192, 128)
            };
            let to = Rect {
                x: 256,
                y: 256,
                w,
                h,
            };
            let mut fast = Drawing::default();
            let mut reference = Drawing::default();
            let mut dirty = BTreeSet::new();
            for target in [&mut fast, &mut reference] {
                target.fill(0, 0, [20, 90, 150, 255], &mut dirty);
            }
            // A one-pixel shift forces the generic, unaligned blitter.
            reference.blit(
                &source,
                from,
                Rect { x: 257, ..to },
                orientation,
                &mut dirty,
            );
            fast.clip = Some(to.tiles().filter(|&id| id != (4, 4)).collect());
            dirty.clear();
            fast.blit(&source, from, to, orientation, &mut dirty);
            assert_eq!(dirty, fast.clip.clone().unwrap());
            for y in to.y..to.y + h {
                for x in to.x..to.x + w {
                    let expected = if address(x, y).0 == (4, 4) {
                        [20, 90, 150, 255]
                    } else {
                        reference.pixel(x + 1, y)
                    };
                    assert_eq!(fast.pixel(x, y), expected);
                }
            }
            fast.clear(to, &mut dirty);
            assert_eq!(fast.pixel(256, 256), [20, 90, 150, 255]);
            assert_eq!(fast.pixel(320, 256), [0; 4]);
        }
    }

    #[test]
    fn projected_tiles_cover_the_pixels_read_by_rotated_scaled_blits() {
        let from = Rect {
            x: 35,
            y: 19,
            w: 173,
            h: 109,
        };
        let to = Rect {
            x: 291,
            y: 252,
            w: 89,
            h: 215,
        };
        for orientation in orientations() {
            let mut source = Drawing::default();
            for id in from.tiles() {
                let tile = source.tile_mut(id);
                for pixel in tile.chunks_exact_mut(4) {
                    pixel.copy_from_slice(&[id.0 as u8, id.1 as u8, 0, 255]);
                }
            }
            let mut result = Drawing::default();
            result.blit(&source, from, to, orientation, &mut BTreeSet::new());
            let mut observed = BTreeSet::new();
            for y in to.y..to.y + to.h {
                for x in to.x..to.x + to.w {
                    let [sx, sy, _, _] = result.pixel(x, y);
                    observed.insert(((sx as u32, sy as u32), (x / TILE, y / TILE)));
                }
            }
            for (src, dst) in observed {
                assert!(
                    from.project(src, to, orientation, false)
                        .unwrap()
                        .tiles()
                        .any(|id| id == dst)
                );
                assert!(
                    to.project(dst, from, orientation, true)
                        .unwrap()
                        .tiles()
                        .any(|id| id == src)
                );
            }
        }
    }

    #[test]
    fn rotated_scaled_blit_crosses_tile_boundaries_and_preserves_transparency() {
        let mut source = Drawing::default();
        let mut target = Drawing::default();
        let mut dirty = BTreeSet::new();
        let from = Rect {
            x: 63,
            y: 62,
            w: 2,
            h: 3,
        };
        let to = Rect {
            x: 61,
            y: 63,
            w: 6,
            h: 4,
        };
        for y in 0..3 {
            for x in 0..2 {
                let alpha = if x == 0 && y == 0 { 0 } else { 128 };
                let color = [alpha * x as u8, y as u8 * 32, 0, alpha];
                source.paint_run(63 + x, 64 + x, 62 + y, color, &mut dirty);
            }
        }
        for y in 63..67 {
            target.paint_run(61, 67, y, [0, 0, 255, 255], &mut dirty);
        }
        dirty.clear();
        target.blit(&source, from, to, Orientation::rotation(1), &mut dirty);
        for y in 0..4 {
            for x in 0..6 {
                let src = source.pixel(63 + y / 2, 64 - x / 2);
                assert_eq!(
                    target.pixel(61 + x, 63 + y),
                    [src[0], src[1], 255 - src[3], 255]
                );
            }
        }
        assert_eq!(dirty.len(), 4);
        assert_eq!(target.pixel(60, 63), [0; 4]);
    }
}
