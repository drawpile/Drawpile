// SPDX-License-Identifier: GPL-3.0-or-later
use crate::drawing::{Brush, Drawing, Pen, SIDE, Sample, TILE, TILE_BYTES, Tile, TileId};
use crate::raster::{Orientation, Raster, Rect};
use std::{
    collections::{BTreeMap, BTreeSet},
    sync::Arc,
};

pub const MAX_LAYERS: usize = 255;

mod blend;
pub use blend::Blend;
use blend::blend_tile;
pub(crate) mod ora;
mod pen_page;
#[cfg(any(test, target_arch = "wasm32"))]
mod pictures;
mod png_import;

#[derive(Clone, serde::Serialize, serde::Deserialize)]
pub struct Layer {
    pub id: u64,
    pub owner: u64,
    pub visible: bool,
    pub opacity: u8,
    pub name: String,
    pub locked: bool,
    pub blend: Blend,
    base: Drawing,
    pub(crate) drawing: Drawing,
    history: MarkLog,
    #[serde(skip)]
    boundary: Option<Arc<Boundary>>,
}

// Raster edits retain both sides. Small brush layers periodically keep
// just the input at the start of a stroke to bound ordinary undo replay.
struct Boundary {
    stroke: u64,
    next: usize,
    before: Drawing,
    after: Option<Drawing>,
}

// Rebase and snapshot creation share completed pages. Only the partially
// filled tail needs copying when another replica appends to this layer.
#[derive(Clone, Default, serde::Serialize, serde::Deserialize)]
struct MarkLog {
    pages: Vec<Arc<MarkPage>>,
    #[serde(skip)]
    store: crate::sealed::PageStore,
}

// Sealed pages are shared by snapshots, optimistic edits and the live
// document. Paste sources are packed separately and can share tile data.
#[derive(Clone, serde::Serialize, serde::Deserialize)]
enum MarkPage {
    Open(Vec<Mark>),
    Packed(#[serde(with = "sealed_marks")] PackedMarks),
}

#[derive(Clone)]
struct PackedMarks {
    bytes: crate::sealed::SealedBytes,
    pen: Option<PenIndex>,
}

// Derived locally at seal/validation time. Never trust external metadata to
// skip drawing work, or change the checkpoint wire format for this index.
#[derive(Clone)]
struct PenIndex {
    min_stroke: u64,
    max_stroke: u64,
    first: (u8, u8),
    last: (u8, u8),
}

impl PenIndex {
    fn empty() -> Self {
        Self {
            min_stroke: u64::MAX,
            max_stroke: 0,
            first: (255, 255),
            last: (0, 0),
        }
    }

    fn build(marks: &[Mark]) -> Option<Self> {
        let mut index = Self::empty();
        for mark in marks {
            index.include(mark)?;
        }
        Some(index)
    }

    fn include(&mut self, mark: &Mark) -> Option<()> {
        // Strokes may interleave. The first and last entries alone do
        // not determine the minimum and maximum stroke in a page.
        self.min_stroke = self.min_stroke.min(mark.stroke);
        self.max_stroke = self.max_stroke.max(mark.stroke);
        match mark.kind {
            MarkKind::Point(_, _, s) => {
                self.first.0 = self.first.0.min(s.first.0);
                self.first.1 = self.first.1.min(s.first.1);
                self.last.0 = self.last.0.max(s.last.0);
                self.last.1 = self.last.1.max(s.last.1);
            }
            MarkKind::End => {}
            _ => return None,
        }
        Some(())
    }

    fn intersects(&self, tiles: &BTreeSet<TileId>) -> bool {
        tiles.iter().any(|&(x, y)| {
            (self.first.0 as u32..=self.last.0 as u32).contains(&x)
                && (self.first.1 as u32..=self.last.1 as u32).contains(&y)
        })
    }
}

mod sealed_marks {
    use super::{Mark, MarkKind, MarkLog, PackedMarks, PenIndex, pen_page};
    use serde::{Deserializer, Serializer, de::Error};

    // Checkpoint layers are deserialized synchronously in separate calls.
    // Give each layer a fresh weak cursor, even if the previous one failed.
    #[cfg(target_arch = "wasm32")]
    thread_local! {
        pub(super) static INCOMING: std::cell::RefCell<crate::sealed::PageStore> =
            Default::default();
    }

    pub(super) fn encode(marks: &[Mark]) -> Option<Vec<u8>> {
        if marks.iter().any(|m| matches!(m.kind, MarkKind::Paste(..))) {
            return None;
        }
        pen_page::pack(marks).or_else(|| crate::columns::pack::<_, { MarkLog::PAGE_SIZE }>(marks))
    }

    pub(super) fn decode(bytes: &[u8]) -> Option<Vec<Mark>> {
        if let Some(data) = bytes.strip_prefix(pen_page::TAG) {
            return pen_page::unpack(data);
        }
        let marks = crate::columns::unpack::<Mark, { MarkLog::PAGE_SIZE }>(bytes)?;
        (marks.len() == MarkLog::PAGE_SIZE
            && !marks.iter().any(|m| matches!(m.kind, MarkKind::Paste(..))))
        .then_some(marks)
    }

    pub(super) fn serialize<S: Serializer>(
        page: &PackedMarks,
        serializer: S,
    ) -> Result<S::Ok, S::Error> {
        serializer.serialize_bytes(&page.bytes.read())
    }

    pub(super) fn deserialize<'de, D: Deserializer<'de>>(
        deserializer: D,
    ) -> Result<PackedMarks, D::Error> {
        let bytes: &[u8] = serde::Deserialize::deserialize(deserializer)?;
        let pen = if let Some(data) = bytes.strip_prefix(pen_page::TAG) {
            // Validate every point while constructing the index. Avoid a
            // temporary Vec<Mark> and a second scan on every layer at join.
            let mut index = PenIndex::empty();
            pen_page::visit(data, |mark| index.include(&mark))
                .ok_or_else(|| D::Error::custom("invalid pen page"))?;
            Some(index)
        } else {
            let marks =
                decode(bytes).ok_or_else(|| D::Error::custom("invalid sealed mark page"))?;
            PenIndex::build(&marks)
        };
        #[cfg(target_arch = "wasm32")]
        let bytes = INCOMING.with_borrow_mut(|store| store.copy(bytes));
        #[cfg(not(target_arch = "wasm32"))]
        let bytes = bytes.to_vec().into();
        Ok(PackedMarks { bytes, pen })
    }
}

impl MarkPage {
    fn len(&self) -> usize {
        match self {
            Self::Open(marks) => marks.len(),
            Self::Packed(_) => MarkLog::PAGE_SIZE,
        }
    }

    fn read(&self) -> Vec<Mark> {
        match self {
            Self::Open(marks) => marks.clone(),
            Self::Packed(page) => {
                sealed_marks::decode(&page.bytes.read()).expect("validated mark page")
            }
        }
    }
}

impl MarkLog {
    const PAGE_SIZE: usize = 256;

    fn len(&self) -> usize {
        self.pages.last().map_or(0, |last| {
            (self.pages.len() - 1) * Self::PAGE_SIZE + last.len()
        })
    }

    fn push(&mut self, mark: Mark) {
        if self
            .pages
            .last()
            .is_none_or(|page| page.len() >= Self::PAGE_SIZE)
        {
            self.pages.push(Arc::new(MarkPage::Open(Vec::with_capacity(
                Self::PAGE_SIZE,
            ))));
        }
        let page = Arc::make_mut(self.pages.last_mut().unwrap());
        let MarkPage::Open(marks) = page else {
            unreachable!()
        };
        marks.push(mark);
        if marks.len() == Self::PAGE_SIZE
            && let Some(bytes) = sealed_marks::encode(marks)
        {
            *page = MarkPage::Packed(PackedMarks {
                bytes: self.store.seal(bytes),
                pen: PenIndex::build(marks),
            });
        }
    }

    fn iter(&self) -> impl DoubleEndedIterator<Item = Mark> {
        self.from(0)
    }

    fn from(&self, start: usize) -> impl DoubleEndedIterator<Item = Mark> {
        self.matching(start, |_| true)
    }

    fn matching(
        &self,
        start: usize,
        include: impl Fn(&PenIndex) -> bool,
    ) -> impl DoubleEndedIterator<Item = Mark> {
        self.pages
            .iter()
            .skip(start / Self::PAGE_SIZE)
            .enumerate()
            .filter(move |(_, page)| match page.as_ref() {
                MarkPage::Open(_) => true,
                MarkPage::Packed(p) => p.pen.as_ref().is_none_or(&include),
            })
            .flat_map(move |(i, page)| {
                let skip = if i == 0 { start % Self::PAGE_SIZE } else { 0 };
                page.read().into_iter().skip(skip)
            })
    }
}

impl Layer {
    #[cfg(target_arch = "wasm32")]
    pub(crate) fn history_pages(&self, pages: &mut crate::sealed::Pages, spill: bool) {
        // Leave the tail and its append slab hot. A replay can cross page
        // boundaries after a transform, so restore the entire affected layer.
        let log = &self.history.pages;
        let end = if spill {
            log.len().saturating_sub(16)
        } else {
            log.len()
        };
        for page in &log[..end] {
            if let MarkPage::Packed(packed) = page.as_ref() {
                pages.add(&packed.bytes, spill);
            }
        }
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn decode_checkpoint(read: impl FnOnce() -> Option<Self>) -> Option<Self> {
        sealed_marks::INCOMING.take();
        let mut layer = read()?;
        layer.history.store = sealed_marks::INCOMING.take();
        Some(layer)
    }

    pub fn owned_by(&self, client: u64, base_owner: u64) -> bool {
        client != 0 && client == if self.id == 0 { base_owner } else { self.owner }
    }

    fn replay(&mut self, stroke: u64, hidden: &BTreeSet<u64>, dirty: &mut BTreeSet<TileId>) {
        if self.boundary.as_ref().is_some_and(|b| stroke < b.stroke) {
            self.boundary = None;
        }
        let (base, start) = match &self.boundary {
            Some(b) if hidden.contains(&b.stroke) => (&b.before, b.next),
            Some(b) => (b.after.as_ref().unwrap_or(&b.before), b.next),
            None => (&self.base, 0),
        };
        let marks = || self.history.from(start);
        if self
            .boundary
            .as_ref()
            .is_some_and(|b| b.stroke == stroke && b.after.is_some())
        {
            // Switching between the cached raster inputs and outputs only
            // requires replaying the subsequent strokes.
            let mut drawing = base.clone();
            let mut changed = BTreeSet::new();
            for mark in marks().filter(|mark| !hidden.contains(&mark.stroke)) {
                mark.apply(&mut drawing, &mut changed);
            }
            for (&id, old) in &self.drawing.tiles {
                if drawing
                    .tiles
                    .get(&id)
                    .is_none_or(|tile| !Arc::ptr_eq(old, tile))
                {
                    dirty.insert(id);
                }
            }
            dirty.extend(
                drawing
                    .tiles
                    .keys()
                    .filter(|id| !self.drawing.tiles.contains_key(id))
                    .copied(),
            );
            self.drawing = drawing;
            return;
        }

        // Follow just the changed pixels forward through later transforms.
        // A stroke may have points on both sides of a concurrent edit.
        let mut affected = BTreeSet::new();
        for mark in self
            .history
            .matching(start, |p| (p.min_stroke..=p.max_stroke).contains(&stroke))
        {
            if mark.stroke == stroke {
                affected.extend(mark.tiles());
            } else if !affected.is_empty() && !hidden.contains(&mark.stroke) {
                match mark.kind {
                    MarkKind::Raster(Raster::Transform {
                        from, to, turns, ..
                    }) => {
                        extend_projection(
                            &mut affected,
                            from,
                            to,
                            Orientation::rotation(turns),
                            false,
                        );
                    }
                    MarkKind::Raster(Raster::Flip { rect, vertical }) => {
                        extend_projection(
                            &mut affected,
                            rect,
                            rect,
                            Orientation::mirror(vertical),
                            false,
                        );
                    }
                    MarkKind::Raster(Raster::Fill { .. }) => {
                        // Flood connectivity can change far from the edited tile.
                        affected.extend(canvas().tiles());
                    }
                    MarkKind::Raster(Raster::Bucket(bucket))
                        if bucket.area != crate::raster::FillArea::Selection
                            && bucket.rect.tiles().any(|id| affected.contains(&id)) =>
                    {
                        affected.extend(bucket.rect.tiles());
                    }
                    _ => {}
                }
            }
        }
        if affected.is_empty() {
            return;
        }

        // Work backwards to find the source tiles of any transforms that
        // write to the result. Only the affected set will be published.
        enum Replay<'a> {
            Pen(&'a MarkPage, usize, Arc<BTreeSet<TileId>>),
            Mixed(Vec<Mark>),
        }
        let mut needed = Arc::new(affected.clone());
        let mut replay = Vec::new();
        let first_stroke = std::cell::OnceCell::new();
        let is_first =
            |stroke| *first_stroke.get_or_init(|| marks().next().map(|m| m.stroke)) == Some(stroke);
        for (i, page) in self
            .history
            .pages
            .iter()
            .enumerate()
            .skip(start / MarkLog::PAGE_SIZE)
            .rev()
        {
            let skip = start.saturating_sub(i * MarkLog::PAGE_SIZE);
            // Brush pages cannot change which source tiles a transform needs.
            // Keep only a reference and the tile set at this point in time.
            if let MarkPage::Packed(PackedMarks {
                pen: Some(index), ..
            }) = page.as_ref()
            {
                if index.intersects(&needed) {
                    replay.push(Replay::Pen(page, skip, needed.clone()));
                }
                continue;
            }
            let mut selected = Vec::new();
            for mark in page
                .read()
                .into_iter()
                .skip(skip)
                .rev()
                .filter(|mark| !hidden.contains(&mark.stroke))
            {
                if !mark.tiles().any(|id| needed.contains(&id)) {
                    continue;
                }
                match mark.kind {
                    MarkKind::Raster(Raster::Transform {
                        from, to, turns, ..
                    }) => {
                        extend_projection(
                            Arc::make_mut(&mut needed),
                            to,
                            from,
                            Orientation::rotation(turns),
                            true,
                        );
                    }
                    MarkKind::Raster(Raster::Flip { rect, vertical }) => {
                        extend_projection(
                            Arc::make_mut(&mut needed),
                            rect,
                            rect,
                            Orientation::mirror(vertical),
                            true,
                        );
                    }
                    MarkKind::Raster(Raster::Fill { .. })
                        if !base.tiles.is_empty() || !is_first(mark.stroke) =>
                    {
                        Arc::make_mut(&mut needed).extend(canvas().tiles());
                    }
                    MarkKind::Raster(Raster::Bucket(bucket))
                        if bucket.area != crate::raster::FillArea::Selection
                            && (!base.tiles.is_empty() || !is_first(mark.stroke)) =>
                    {
                        Arc::make_mut(&mut needed).extend(bucket.rect.tiles());
                    }
                    _ => {}
                }
                selected.push(mark);
            }
            if !selected.is_empty() {
                replay.push(Replay::Mixed(selected));
            }
        }
        let mut scratch = Drawing::default();
        for &id in needed.iter() {
            if let Some(tile) = base.tiles.get(&id) {
                scratch.tiles.insert(id, tile.clone());
            }
        }
        scratch.clip = Some(Arc::unwrap_or_clone(needed));
        let mut changed = BTreeSet::new();
        let mut apply = |mark: Mark| {
            if let MarkKind::Point(_, _, segment) = mark.kind {
                scratch.restore_pen(mark.client, segment.pen);
            }
            mark.apply(&mut scratch, &mut changed);
        };
        for step in replay.into_iter().rev() {
            match step {
                Replay::Mixed(selected) => selected.into_iter().rev().for_each(&mut apply),
                Replay::Pen(page, skip, tiles) => {
                    for mark in page.read().into_iter().skip(skip) {
                        if !hidden.contains(&mark.stroke)
                            && mark.tiles().any(|id| tiles.contains(&id))
                        {
                            apply(mark);
                        }
                    }
                }
            }
        }
        for id in affected {
            if let Some(tile) = scratch.tiles.remove(&id) {
                self.drawing.tiles.insert(id, tile);
            } else {
                self.drawing.tiles.remove(&id);
            }
            dirty.insert(id);
        }
    }
}

fn canvas() -> Rect {
    Rect {
        x: 0,
        y: 0,
        w: SIDE,
        h: SIDE,
    }
}

fn extend_projection(
    tiles: &mut BTreeSet<TileId>,
    from: Rect,
    to: Rect,
    orientation: Orientation,
    reverse: bool,
) {
    let projected: Vec<_> = tiles
        .iter()
        .filter_map(|&id| from.project(id, to, orientation, reverse))
        .flat_map(Rect::tiles)
        .collect();
    tiles.extend(projected);
}

// A point's interpolation state is independent of the pixels it paints.
// Remember it so replay can skip non-intersecting points without changing
// brush spacing or connecting strokes from different users.
#[derive(Clone, Copy, serde::Serialize, serde::Deserialize)]
struct Segment {
    pen: Option<Pen>,
    first: (u8, u8),
    last: (u8, u8),
}

impl Segment {
    fn record(&mut self, (x, y): TileId) {
        // Tile coordinates are in 0..32 for the 2048px canvas.
        let (x, y) = (x as u8, y as u8);
        self.first.0 = self.first.0.min(x);
        self.first.1 = self.first.1.min(y);
        self.last.0 = self.last.0.max(x);
        self.last.1 = self.last.1.max(y);
    }

    fn bounds(self) -> Option<Rect> {
        if self.first.0 == u8::MAX {
            return None;
        }
        Some(Rect {
            x: self.first.0 as u32 * TILE,
            y: self.first.1 as u32 * TILE,
            w: (self.last.0 as u32 + 1 - self.first.0 as u32) * TILE,
            h: (self.last.1 as u32 + 1 - self.first.1 as u32) * TILE,
        })
    }
}

#[derive(Clone, serde::Serialize, serde::Deserialize)]
struct Mark {
    client: u64,
    stroke: u64,
    kind: MarkKind,
}

#[derive(Clone, serde::Serialize, serde::Deserialize)]
enum MarkKind {
    Point(Brush, Sample, Segment),
    End,
    Raster(Raster),
    Paste(Arc<Drawing>, Rect, Rect),
}

#[derive(Default, Clone, serde::Serialize, serde::Deserialize)]
struct Edits {
    clipboard: Option<(Arc<Drawing>, Rect)>,
    current: Option<(u64, u64)>,
    undo: Vec<(u64, u64)>,
    redo: Vec<(u64, u64)>,
}

#[derive(Clone, serde::Serialize, serde::Deserialize)]
pub struct Document {
    // Checkpoints transmit each layer independently of the document metadata.
    #[serde(skip)]
    // A speculative local edit must not copy unrelated tile maps, undo
    // stacks or mark page lists. Ownership is checked before mutation.
    pub layers: Vec<Arc<Layer>>,
    edits: BTreeMap<u64, Arc<Edits>>,
    hidden_strokes: BTreeSet<u64>,
    next_stroke: u64,
    next_layer: usize,
}

impl Default for Document {
    fn default() -> Self {
        let mut document = Self {
            layers: Vec::new(),
            edits: BTreeMap::new(),
            hidden_strokes: BTreeSet::new(),
            next_stroke: 0,
            next_layer: 1,
        };
        document.add(0);
        document
    }
}

impl Document {
    pub(crate) fn pack_tiles(&mut self) {
        let mut shared = std::collections::HashMap::new();
        for layer in &mut self.layers {
            let layer = Arc::make_mut(layer);
            // The server keeps only the packed snapshot between refreshes.
            layer.boundary = None;
            layer.base.pack(&mut shared);
            layer.drawing.pack(&mut shared);
            for page in &mut layer.history.pages {
                let MarkPage::Open(marks) = page.as_ref() else {
                    continue;
                };
                if !marks
                    .iter()
                    .any(|mark| matches!(mark.kind, MarkKind::Paste(..)))
                {
                    continue;
                }
                let MarkPage::Open(marks) = Arc::make_mut(page) else {
                    unreachable!()
                };
                for mark in marks {
                    if let MarkKind::Paste(source, ..) = &mut mark.kind {
                        Arc::make_mut(source).pack(&mut shared);
                    }
                }
            }
        }
        for edit in self.edits.values_mut() {
            if edit.clipboard.is_some()
                && let Some((drawing, _)) = &mut Arc::make_mut(edit).clipboard
            {
                Arc::make_mut(drawing).pack(&mut shared);
            }
        }
    }

    pub fn has_active_strokes(&self) -> bool {
        self.edits.values().any(|edits| edits.current.is_some())
    }

    pub fn add(&mut self, id: u64) {
        self.add_owned(id, 0);
    }

    pub(crate) fn add_owned(&mut self, id: u64, owner: u64) {
        if self.layers.len() >= MAX_LAYERS || self.layers.iter().any(|layer| layer.id == id) {
            return;
        }
        self.layers.push(Arc::new(Layer {
            id,
            owner,
            name: format!("Layer {}", self.next_layer),
            opacity: 100,
            visible: true,
            locked: false,
            blend: Blend::Normal,
            base: Drawing::default(),
            drawing: Drawing::default(),
            history: MarkLog::default(),
            boundary: None,
        }));
        self.next_layer += 1;
    }

    pub fn layer(&self, id: u64) -> Option<&Layer> {
        self.layers
            .iter()
            .find(|layer| layer.id == id)
            .map(Arc::as_ref)
    }

    pub fn owned_by(&self, id: u64, client: u64, base_owner: u64) -> bool {
        self.layer(id)
            .is_some_and(|layer| layer.owned_by(client, base_owner))
    }

    pub fn tile_ids(&self) -> impl Iterator<Item = TileId> + '_ {
        self.layers
            .iter()
            .flat_map(|layer| layer.drawing.tiles.keys().copied())
    }

    pub fn rename(&mut self, id: u64, name: &str) {
        if let Some(layer) = self.layers.iter_mut().find(|layer| layer.id == id) {
            Arc::make_mut(layer).name = name.to_owned();
        }
    }

    fn forget_layer_history(&mut self, id: u64, history: &MarkLog) {
        for mark in history.iter() {
            self.hidden_strokes.remove(&mark.stroke);
        }
        for edits in self.edits.values_mut() {
            let edits = Arc::make_mut(edits);
            edits.undo.retain(|(layer, _)| *layer != id);
            edits.redo.retain(|(layer, _)| *layer != id);
            if edits.current.is_some_and(|(layer, _)| layer == id) {
                edits.current = None;
            }
        }
    }

    fn merge_down(&mut self, index: usize, below: u64, dirty: &mut BTreeSet<TileId>) {
        if index == 0 || self.layers[index - 1].id != below {
            return;
        }
        let pair = &self.layers[index - 1..=index];
        if pair
            .iter()
            .any(|l| !l.visible || l.locked || l.blend != Blend::Normal)
        {
            return;
        }
        let mut merged = Drawing::default();
        let mut shared = std::collections::HashMap::new();
        let ids: BTreeSet<_> = pair
            .iter()
            .flat_map(|l| l.drawing.tiles.keys().copied())
            .collect();
        for id in ids {
            // A fill may refer to one immutable tile at every coordinate.
            // Blend identical pairs once and preserve sharing in the result.
            let tiles = [
                pair[0].drawing.tiles.get(&id),
                pair[1].drawing.tiles.get(&id),
            ];
            let key = tiles.map(|tile| tile.map(Arc::as_ptr));
            let result = shared.entry(key).or_insert_with(|| {
                let mut pixels = vec![0; TILE_BYTES];
                for (layer, tile) in pair.iter().zip(tiles) {
                    if let Some(tile) = tile {
                        blend_tile(&mut pixels, &tile.pixels(), layer.opacity, Blend::Normal);
                    }
                }
                Arc::new(Tile::Pixels(pixels))
            });
            merged.tiles.insert(id, result.clone());
            dirty.insert(id);
        }
        let upper = self.layers.remove(index);
        self.forget_layer_history(upper.id, &upper.history);
        let lower = Arc::make_mut(&mut self.layers[index - 1]);
        let history = std::mem::take(&mut lower.history);
        lower.base = merged.snapshot();
        lower.drawing = merged;
        lower.boundary = None;
        lower.opacity = 100;
        self.forget_layer_history(below, &history);
    }

    pub fn change_layer(&mut self, id: u64, change: LayerChange, dirty: &mut BTreeSet<TileId>) {
        let Some(index) = self.layers.iter().position(|layer| layer.id == id) else {
            return;
        };
        let can_remove = self.layers.len() > 1 && !self.layers[index].locked;
        let layer = &mut self.layers[index];
        if !matches!(change, LayerChange::Lock(_)) {
            dirty.extend(layer.drawing.tiles.keys().copied());
        }
        match change {
            LayerChange::Lock(locked) => Arc::make_mut(layer).locked = locked,
            LayerChange::Blend(blend) => Arc::make_mut(layer).blend = blend,
            LayerChange::Duplicate(new_id) => {
                if new_id == 0 || self.layers.len() >= MAX_LAYERS || self.layer(new_id).is_some() {
                    return;
                }
                let source = &self.layers[index];
                let copy = Layer {
                    id: new_id,
                    owner: source.owner,
                    name: format!("{} copy", source.name),
                    visible: source.visible,
                    opacity: source.opacity,
                    blend: source.blend,
                    locked: false,
                    base: source.drawing.snapshot(),
                    drawing: source.drawing.snapshot(),
                    history: MarkLog::default(),
                    boundary: None,
                };
                self.layers.insert(index + 1, Arc::new(copy));
            }
            LayerChange::MergeDown(below) => self.merge_down(index, below, dirty),
            LayerChange::Visible(visible) => Arc::make_mut(layer).visible = visible,
            LayerChange::Opacity(opacity) => Arc::make_mut(layer).opacity = opacity.min(100),
            LayerChange::Move(up) => {
                let next = if up {
                    index + 1
                } else {
                    index.saturating_sub(1)
                };
                if next < self.layers.len() {
                    self.layers.swap(index, next);
                }
            }
            LayerChange::Remove if can_remove => {
                let layer = self.layers.remove(index);
                self.forget_layer_history(id, &layer.history);
            }
            LayerChange::Remove => {}
        }
    }

    pub fn point(
        &mut self,
        client: u64,
        id: u64,
        brush: Brush,
        sample: Sample,
        dirty: &mut BTreeSet<TileId>,
    ) {
        if self
            .edits
            .get(&client)
            .and_then(|edits| edits.current)
            .is_some_and(|(layer, _)| layer != id)
        {
            self.end(client);
        }
        let Some(layer) = self.layers.iter_mut().find(|layer| layer.id == id) else {
            return;
        };
        if layer.locked {
            return;
        }
        let layer = Arc::make_mut(layer);
        let edits = Arc::make_mut(self.edits.entry(client).or_default());
        let (_, stroke) = *edits.current.get_or_insert_with(|| {
            self.next_stroke += 1;
            edits.redo.clear();
            // Keep one bounded checkpoint per small personal layer. The
            // starting stroke itself must be replayed on redo. An earlier
            // undo invalidates this prefix just like a raster boundary.
            let next = layer.history.len();
            if layer.owner == client
                && layer.drawing.tiles.len() <= 16
                && next >= layer.boundary.as_ref().map_or(0, |b| b.next) + MarkLog::PAGE_SIZE
            {
                layer.boundary = Some(Arc::new(Boundary {
                    stroke: self.next_stroke,
                    next,
                    before: layer.drawing.clone(),
                    after: None,
                }));
            }
            (id, self.next_stroke)
        });
        let mut segment = Segment {
            pen: layer.drawing.pen(client),
            first: (u8::MAX, u8::MAX),
            last: (0, 0),
        };
        layer.drawing.draw(client, brush, sample, |tile| {
            segment.record(tile);
            dirty.insert(tile);
        });
        layer.history.push(Mark {
            client,
            stroke,
            kind: MarkKind::Point(brush, sample, segment),
        });
        // Spread the work across the page and across remote artists.
        // Do not disturb either side of a raster edit or a pending rebase.
        #[cfg(any(test, target_arch = "wasm32"))]
        if (layer.history.len() ^ client as usize) & 7 == 0
            && let Some(boundary) = layer.boundary.as_mut().and_then(Arc::get_mut)
            && boundary.after.is_none()
        {
            boundary.before.pack_detached();
        }
    }

    pub fn end(&mut self, client: u64) {
        let Some(edits) = self.edits.get_mut(&client) else {
            return;
        };
        let edits = Arc::make_mut(edits);
        let Some((id, stroke)) = edits.current.take() else {
            return;
        };
        let Some(layer) = self.layers.iter_mut().find(|layer| layer.id == id) else {
            return;
        };
        let layer = Arc::make_mut(layer);
        layer.history.push(Mark {
            client,
            stroke,
            kind: MarkKind::End,
        });
        layer.drawing.end_stroke(client);
        edits.undo.push((id, stroke));
    }

    pub fn can_edit(&self, client: u64, redo: bool) -> bool {
        self.edits.get(&client).is_some_and(|edits| {
            if redo {
                !edits.redo.is_empty()
            } else {
                !edits.undo.is_empty()
            }
        })
    }

    pub fn raster(&mut self, client: u64, id: u64, op: Raster, dirty: &mut BTreeSet<TileId>) {
        if !op.valid() {
            return;
        }
        self.apply_edit(client, id, MarkKind::Raster(op), dirty);
    }

    pub fn copy(&mut self, client: u64, id: u64, rect: Rect) {
        if !rect.valid() {
            return;
        }
        let Some(layer) = self.layer(id) else { return };
        let source = layer.drawing.region(rect);
        Arc::make_mut(self.edits.entry(client).or_default()).clipboard =
            Some((Arc::new(source), rect));
    }

    pub fn clipboard_rect(&self, client: u64) -> Option<Rect> {
        self.edits
            .get(&client)?
            .clipboard
            .as_ref()
            .map(|(_, rect)| *rect)
    }

    pub fn paste(&mut self, client: u64, id: u64, to: Rect, dirty: &mut BTreeSet<TileId>) {
        if !to.valid() {
            return;
        }
        let Some((source, from)) = self.edits.get(&client).and_then(|e| e.clipboard.clone()) else {
            return;
        };
        self.apply_edit(client, id, MarkKind::Paste(source, from, to), dirty);
    }

    fn apply_edit(&mut self, client: u64, id: u64, kind: MarkKind, dirty: &mut BTreeSet<TileId>) {
        self.end(client);
        let Some(layer) = self.layers.iter_mut().find(|layer| layer.id == id) else {
            return;
        };
        if layer.locked {
            return;
        }
        self.next_stroke += 1;
        let stroke = self.next_stroke;
        let layer = Arc::make_mut(layer);
        let edits = Arc::make_mut(self.edits.entry(client).or_default());
        edits.redo.clear();
        edits.undo.push((id, stroke));
        let mark = Mark {
            client,
            stroke,
            kind,
        };
        let before = layer.drawing.clone();
        mark.apply(&mut layer.drawing, dirty);
        layer.history.push(mark);
        layer.boundary = Some(Arc::new(Boundary {
            stroke,
            next: layer.history.len(),
            before,
            after: Some(layer.drawing.clone()),
        }));
    }

    pub fn color(&self, x: u32, y: u32) -> [u8; 3] {
        let Some(tile) = self.composite((x / TILE, y / TILE)) else {
            return [255; 3];
        };
        let offset = ((y % TILE * TILE + x % TILE) * 4) as usize;
        tile[offset..offset + 3].try_into().unwrap()
    }

    pub fn undo(&mut self, client: u64, redo: bool, dirty: &mut BTreeSet<TileId>) {
        self.end(client);
        let Some(edits) = self.edits.get_mut(&client) else {
            return;
        };
        let edits = Arc::make_mut(edits);
        let (from, to) = if redo {
            (&mut edits.redo, &mut edits.undo)
        } else {
            (&mut edits.undo, &mut edits.redo)
        };
        let Some((id, stroke)) = from.pop() else {
            return;
        };
        to.push((id, stroke));
        if redo {
            self.hidden_strokes.remove(&stroke);
        } else {
            self.hidden_strokes.insert(stroke);
        }
        let Some(layer) = self.layers.iter_mut().find(|layer| layer.id == id) else {
            return;
        };
        Arc::make_mut(layer).replay(stroke, &self.hidden_strokes, dirty);
    }

    pub fn composite(&self, id: TileId) -> Option<Vec<u8>> {
        let mut output = None;
        let mut layers = self.layers.iter();
        let mut checked = false;
        while let Some(layer) = layers.next() {
            if !layer.visible || layer.opacity == 0 {
                continue;
            }
            let Some(tile) = layer.drawing.tiles.get(&id) else {
                continue;
            };
            if matches!(tile.as_ref(), Tile::Gradient(..)) {
                // Skip procedural layers covered by a higher opaque gradient.
                // Ordinary brush tiles need no extra lookups.
                if !checked {
                    checked = true;
                    let rest = layers.as_slice();
                    if let Some(index) = rest.iter().rposition(|l| {
                        l.visible
                            && l.opacity == 100
                            && l.blend == Blend::Normal
                            && matches!(
                                l.drawing.tiles.get(&id).map(AsRef::as_ref),
                                Some(Tile::Gradient(..))
                            )
                    }) {
                        layers = rest[index..].iter();
                        continue;
                    }
                }
                if layer.opacity == 100 && layer.blend == Blend::Normal {
                    output = Some(tile.pixels().into_owned());
                    continue;
                }
            }
            let pixels = output.get_or_insert_with(|| vec![255; TILE_BYTES]);
            tile.spans(|offset, bytes| {
                blend_tile(
                    &mut pixels[offset..offset + bytes.len()],
                    bytes,
                    layer.opacity,
                    layer.blend,
                );
            });
        }
        output
    }

    // The Web client can hand off one tile row at a time without growing
    // the main WASM heap to fit a full-resolution export.
    pub(crate) fn flatten_tiles<const CHANNELS: usize>(
        &self,
        y: u32,
        columns: std::ops::Range<u32>,
        pixels: &mut [u8],
    ) {
        debug_assert_eq!(pixels.len(), (SIDE * TILE) as usize * CHANNELS);
        for x in columns {
            let Some(tile) = self.composite((x, y)) else {
                continue;
            };
            for (row, bytes) in tile.chunks_exact((TILE * 4) as usize).enumerate() {
                let index = (row * SIDE as usize + (x * TILE) as usize) * CHANNELS;
                let target = &mut pixels[index..index + TILE as usize * CHANNELS];
                if CHANNELS == 4 {
                    target.copy_from_slice(bytes);
                } else {
                    for (out, rgba) in target.chunks_exact_mut(CHANNELS).zip(bytes.chunks_exact(4))
                    {
                        out.copy_from_slice(&rgba[..CHANNELS]);
                    }
                }
            }
        }
    }

    fn flattened<const CHANNELS: usize>(&self) -> Vec<u8> {
        let mut pixels = vec![255; (SIDE * SIDE) as usize * CHANNELS];
        for (y, strip) in pixels
            .chunks_exact_mut((SIDE * TILE) as usize * CHANNELS)
            .enumerate()
        {
            self.flatten_tiles::<CHANNELS>(y as u32, 0..SIDE / TILE, strip);
        }
        pixels
    }

    pub fn png(&self) -> Result<Vec<u8>, png::EncodingError> {
        Self::png_pixels(&self.flattened::<4>())
    }

    pub(crate) fn png_pixels(pixels: &[u8]) -> Result<Vec<u8>, png::EncodingError> {
        Self::rgba_png(SIDE, SIDE, pixels)
    }

    pub(crate) fn rgba_png(
        width: u32,
        height: u32,
        pixels: &[u8],
    ) -> Result<Vec<u8>, png::EncodingError> {
        let mut data = Vec::new();
        let mut encoder = png::Encoder::new(&mut data, width, height);
        encoder.set_color(png::ColorType::Rgba);
        encoder.set_depth(png::BitDepth::Eight);
        encoder.set_compression(png::Compression::Fast);
        encoder.write_header()?.write_image_data(pixels)?;
        Ok(data)
    }
}

impl Mark {
    fn tiles(&self) -> impl Iterator<Item = TileId> {
        let mut extra = None;
        let rect = match self.kind {
            MarkKind::Point(_, _, segment) => segment.bounds(),
            MarkKind::End => None,
            MarkKind::Raster(Raster::Fill { .. }) => Some(canvas()),
            MarkKind::Raster(Raster::Bucket(bucket)) => Some(bucket.rect),
            MarkKind::Raster(
                Raster::Delete(rect) | Raster::Flip { rect, .. } | Raster::Gradient { rect, .. },
            )
            | MarkKind::Paste(_, _, rect) => Some(rect),
            MarkKind::Raster(Raster::Transform { from, to, copy, .. }) => {
                if !copy {
                    extra = Some(from);
                }
                Some(to)
            }
            MarkKind::Raster(Raster::Shape {
                start, end, brush, ..
            }) => {
                let rect = Rect::between(start, end);
                let radius = (brush.diameter / 2.).ceil() as u32;
                let x = rect.x.saturating_sub(radius);
                let y = rect.y.saturating_sub(radius);
                Some(Rect {
                    x,
                    y,
                    w: (rect.x + rect.w + radius).min(SIDE) - x,
                    h: (rect.y + rect.h + radius).min(SIDE) - y,
                })
            }
        };
        rect.into_iter().chain(extra).flat_map(Rect::tiles)
    }

    fn apply(&self, drawing: &mut Drawing, dirty: &mut BTreeSet<TileId>) {
        match &self.kind {
            MarkKind::Point(brush, sample, _) => {
                drawing.draw(self.client, *brush, *sample, |tile| {
                    dirty.insert(tile);
                })
            }
            MarkKind::End => drawing.end_stroke(self.client),
            MarkKind::Raster(op) => op.apply(self.client, drawing, dirty),
            MarkKind::Paste(source, from, to) => {
                drawing.blit(source, *from, *to, Orientation::rotation(0), dirty)
            }
        }
    }
}

#[derive(Debug, Clone, Copy, serde::Serialize, serde::Deserialize)]
pub enum LayerChange {
    Lock(bool),
    Duplicate(u64),
    MergeDown(u64),
    Blend(Blend),
    Visible(bool),
    Opacity(u8),
    Move(bool),
    Remove,
}

#[cfg(test)]
mod tests {
    use super::*;

    fn dot(document: &mut Document, client: u64, layer: u64, color: [u8; 3]) {
        let brush = Brush {
            color,
            ..Brush::default()
        };
        let sample = Sample {
            x: 0.5,
            y: 0.5,
            pressure: 1.,
        };
        document.point(client, layer, brush, sample, &mut BTreeSet::new());
        document.end(client);
    }

    #[test]
    fn undo_across_sealed_brush_pages_matches_full_replay() {
        let mut drawing = Document::default();
        drawing.add_owned(7, 1);
        let mut dirty = BTreeSet::new();
        for i in 0..300 {
            drawing.point(
                1,
                7,
                Brush::default(),
                Sample {
                    x: (i % 60 + 1) as f32,
                    y: (i / 60 + 1) as f32 * 10.,
                    pressure: 0.75,
                },
                &mut dirty,
            );
            drawing.end(1);
        }
        assert_eq!(
            drawing.layer(7).unwrap().boundary.as_ref().unwrap().next,
            512
        );
        let mut reference = drawing.clone();
        Arc::make_mut(&mut reference.layers[1]).boundary = None;
        for redo in [false, true] {
            for _ in 0..46 {
                drawing.undo(1, redo, &mut dirty);
                reference.undo(1, redo, &mut dirty);
                assert_eq!(
                    drawing.layers[1].drawing.tiles,
                    reference.layers[1].drawing.tiles
                );
            }
        }
    }

    #[test]
    fn history_shares_completed_pages_when_appending_after_a_clone() {
        let mut drawing = Document::default();
        let mut dirty = BTreeSet::new();
        for _ in 0..=MarkLog::PAGE_SIZE {
            drawing.point(
                1,
                0,
                Brush::default(),
                Sample {
                    x: 4.,
                    y: 4.,
                    pressure: 1.,
                },
                &mut dirty,
            );
        }
        let snapshot = drawing.clone();
        drawing.end(1);
        let before = &snapshot.layers[0].history;
        let after = &drawing.layers[0].history;
        assert!(Arc::ptr_eq(&before.pages[0], &after.pages[0]));
        assert!(matches!(before.pages[0].as_ref(), MarkPage::Packed(_)));
        let bytes = bincode::serialize(before).unwrap();
        let restored: MarkLog = bincode::deserialize(&bytes).unwrap();
        assert_eq!(restored.from(249).count(), 8);
        assert_eq!(restored.from(249).rev().count(), 8);
        assert_eq!(restored.matching(249, |_| false).count(), 1);
        assert_eq!(bincode::serialize(&restored).unwrap(), bytes);
        assert!(sealed_marks::decode(&[255; 20]).is_none());
        assert_eq!(before.pages[1].len(), 1);
        assert_eq!(after.pages[1].len(), 2);
        drawing.undo(1, false, &mut dirty);
        assert_eq!(drawing.color(4, 4), [255; 3]);
        assert_ne!(snapshot.color(4, 4), [255; 3]);
    }

    #[test]
    fn restored_brush_pages_follow_old_strokes_through_a_later_copy() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let dab = |doc: &mut Document, client, x, color| {
            doc.point(
                client,
                0,
                Brush {
                    color,
                    ..Default::default()
                },
                Sample {
                    x,
                    y: 10.,
                    pressure: 1.,
                },
                &mut BTreeSet::new(),
            );
            doc.end(client);
        };
        dab(&mut doc, 1, 74., [0, 255, 0]);
        let original = doc.color(74, 10);
        assert_ne!(original, [255; 3]);
        for _ in 1..128 {
            dab(&mut doc, 2, 1800., [0, 0, 255]);
        }
        for _ in 0..128 {
            dab(&mut doc, 2, 10., [255, 0, 0]);
        }
        doc.raster(
            3,
            0,
            Raster::Transform {
                from: Rect {
                    x: 0,
                    y: 0,
                    w: 64,
                    h: 64,
                },
                to: Rect {
                    x: 64,
                    y: 0,
                    w: 64,
                    h: 64,
                },
                turns: 0,
                copy: true,
            },
            &mut dirty,
        );
        for _ in 0..256 {
            dab(&mut doc, 2, 1800., [0, 0, 255]);
        }
        // Rebuild the page index as a late joiner, without the local boundary.
        doc.pack_tiles();
        let bytes = bincode::serialize(&doc.layers[0]).unwrap();
        doc.layers[0] = bincode::deserialize(&bytes).unwrap();
        let history = &doc.layers[0].history;
        assert_eq!(history.matching(0, |_| false).count(), 257);
        let distant = doc.layers[0].drawing.tiles[&(28, 0)].clone();
        dirty.clear();
        doc.undo(1, false, &mut dirty);
        assert_eq!(dirty, BTreeSet::from([(1, 0)]));
        assert_eq!(doc.color(74, 10), [255, 0, 0]);
        assert!(Arc::ptr_eq(
            &distant,
            &doc.layers[0].drawing.tiles[&(28, 0)]
        ));
        doc.undo(3, false, &mut dirty);
        assert_eq!(doc.color(74, 10), [255; 3]);
        doc.undo(1, true, &mut dirty);
        assert_eq!(doc.color(74, 10), original);
        doc.undo(3, true, &mut dirty);
        assert_eq!(doc.color(74, 10), [255, 0, 0]);
    }

    #[test]
    fn pen_index_includes_interleaved_strokes_and_empty_segments() {
        let end = |stroke| Mark {
            client: 1,
            stroke,
            kind: MarkKind::End,
        };
        let index = PenIndex::build(&[end(7), end(90), end(2), end(8)]).unwrap();
        assert_eq!((index.min_stroke, index.max_stroke), (2, 90));
        assert!(!index.intersects(&BTreeSet::from([(0, 0)])));
    }

    #[test]
    fn undo_keeps_other_users_strokes_in_original_order() {
        let mut document = Document::default();
        let mut dirty = BTreeSet::new();
        dot(&mut document, 1, 0, [255, 0, 0]);
        dot(&mut document, 2, 0, [0, 0, 255]);
        document.undo(1, false, &mut dirty);
        document.undo(1, true, &mut dirty);
        assert_eq!(&document.composite((0, 0)).unwrap()[..4], &[0, 0, 255, 255]);
        document.undo(2, false, &mut dirty);
        assert_eq!(&document.composite((0, 0)).unwrap()[..4], &[255, 0, 0, 255]);
        dot(&mut document, 2, 0, [0, 255, 0]);
        assert!(!document.can_edit(2, true));
    }

    #[test]
    fn undo_replays_crossing_strokes_without_repainting_distant_tiles() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let point = |x| Sample {
            x,
            y: 45.,
            pressure: 0.7,
        };
        let brush = Brush {
            diameter: 22.,
            ..Brush::default()
        };
        doc.point(2, 0, brush, point(10.), &mut dirty);
        doc.point(2, 0, brush, point(105.), &mut dirty);
        doc.point(1, 0, brush, point(186.), &mut dirty);
        doc.end(1);
        doc.point(2, 0, brush, point(200.), &mut dirty);
        doc.point(2, 0, brush, point(320.), &mut dirty);
        let original = doc.layers[0].drawing.clone();
        let mut expected = Drawing::default();
        for x in [10., 105., 200., 320.] {
            expected.draw(2, brush, point(x), |_| {});
        }
        dirty.clear();
        doc.undo(1, false, &mut dirty);
        assert_eq!(doc.layers[0].drawing.tiles, expected.tiles);
        assert!(dirty.iter().all(|&(x, _)| x == 2));
        doc.undo(1, true, &mut dirty);
        assert_eq!(doc.layers[0].drawing.tiles, original.tiles);
        doc.point(2, 0, brush, point(400.), &mut dirty);
        let mut continued = original;
        continued.draw(2, brush, point(400.), |_| {});
        assert_eq!(doc.layers[0].drawing.tiles, continued.tiles);
    }

    #[test]
    fn mirrored_stroke_tracks_undo_and_redo_across_tile_boundaries() {
        for vertical in [false, true] {
            let mut doc = Document::default();
            let mut dirty = BTreeSet::new();
            dot(&mut doc, 1, 0, [0, 0, 255]);
            let rect = Rect {
                x: 0,
                y: 0,
                w: 193,
                h: 135,
            };
            doc.raster(2, 0, Raster::Flip { rect, vertical }, &mut dirty);
            let (x, y) = if vertical { (0, 134) } else { (192, 0) };
            assert_eq!(doc.color(x, y), [0, 0, 255]);
            assert_eq!(doc.color(0, 0), [255; 3]);
            doc.undo(1, false, &mut dirty);
            assert_eq!(doc.color(x, y), [255; 3]);
            doc.undo(1, true, &mut dirty);
            assert_eq!(doc.color(x, y), [0, 0, 255]);
            doc.undo(2, false, &mut dirty);
            assert_eq!(doc.color(0, 0), [0, 0, 255]);
        }
    }

    #[test]
    fn undo_before_a_transform_invalidates_its_cached_input() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        dot(&mut doc, 1, 0, [255, 0, 0]);
        doc.raster(
            2,
            0,
            Raster::Transform {
                from: Rect {
                    x: 0,
                    y: 0,
                    w: 64,
                    h: 64,
                },
                to: Rect {
                    x: 64,
                    y: 0,
                    w: 64,
                    h: 64,
                },
                turns: 0,
                copy: true,
            },
            &mut dirty,
        );
        assert_eq!(doc.color(64, 0), [255, 0, 0]);
        dot(&mut doc, 3, 0, [0, 0, 255]);
        doc.point(
            3,
            0,
            Brush::default(),
            Sample {
                x: 1024.,
                y: 1024.,
                pressure: 1.,
            },
            &mut dirty,
        );
        doc.end(3);
        let distant = doc.layers[0].drawing.tiles[&(16, 16)].clone();
        dirty.clear();
        doc.undo(1, false, &mut dirty);
        assert_eq!(dirty, BTreeSet::from([(0, 0), (1, 0)]));
        assert!(Arc::ptr_eq(
            &distant,
            &doc.layers[0].drawing.tiles[&(16, 16)]
        ));
        assert_eq!(doc.color(64, 0), [255; 3]);
        doc.undo(2, false, &mut dirty);
        assert_eq!(doc.color(0, 0), [0, 0, 255]);
        doc.undo(1, true, &mut dirty);
        doc.undo(2, true, &mut dirty);
        assert_eq!(doc.color(64, 0), [255, 0, 0]);
    }

    #[test]
    fn duplicate_and_merge_preserve_transparent_pixels_and_future_undo() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        doc.add(1);
        dot(&mut doc, 1, 1, [120, 60, 40]);
        doc.change_layer(1, LayerChange::Opacity(50), &mut dirty);
        doc.change_layer(1, LayerChange::Duplicate(2), &mut dirty);
        let before = doc.color(0, 0);
        doc.change_layer(2, LayerChange::MergeDown(1), &mut dirty);
        assert_eq!(doc.layers.len(), 2);
        let merged = doc.color(0, 0);
        // The merged layer stores premultiplied channels in eight bits.
        assert!(merged.iter().zip(before).all(|(a, b)| a.abs_diff(b) <= 1));
        assert_eq!(doc.color(20, 20), [255; 3]);
        dot(&mut doc, 2, 1, [255, 0, 0]);
        doc.undo(2, false, &mut dirty);
        assert_eq!(doc.color(0, 0), merged);
        doc.change_layer(1, LayerChange::Lock(true), &mut dirty);
        dot(&mut doc, 2, 1, [255, 0, 0]);
        doc.change_layer(1, LayerChange::Remove, &mut dirty);
        assert_eq!(doc.layers.len(), 2);
        assert_eq!(doc.color(0, 0), merged);
    }

    #[test]
    fn blend_modes_use_the_visible_backdrop() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        dot(&mut doc, 1, 0, [255, 0, 0]);
        doc.add(1);
        dot(&mut doc, 1, 1, [0, 0, 255]);
        doc.change_layer(1, LayerChange::Blend(Blend::Multiply), &mut dirty);
        assert_eq!(doc.color(0, 0), [0, 0, 0]);
        doc.change_layer(1, LayerChange::Blend(Blend::Screen), &mut dirty);
        assert_eq!(doc.color(0, 0), [255, 0, 255]);
        doc.change_layer(1, LayerChange::MergeDown(0), &mut dirty);
        assert_eq!(doc.layers.len(), 2);
    }

    #[test]
    fn clipboard_keeps_original_pixels_after_cut_and_cross_layer_paste() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let rect = Rect {
            x: 0,
            y: 0,
            w: 4,
            h: 4,
        };
        dot(&mut doc, 1, 0, [255, 0, 0]);
        doc.copy(1, 0, rect);
        doc.raster(1, 0, Raster::Delete(rect), &mut dirty);
        doc.add(2);
        doc.paste(1, 2, rect.translate(64, 0), &mut dirty);
        assert_eq!(doc.color(64, 0), [255, 0, 0]);
        assert_eq!(doc.color(0, 0), [255; 3]);
        doc.undo(1, false, &mut dirty);
        assert_eq!(doc.color(64, 0), [255; 3]);
        doc.undo(1, true, &mut dirty);
        assert_eq!(doc.color(64, 0), [255, 0, 0]);
    }

    #[test]
    fn export_strips_match_composite_across_row_and_column_boundaries() {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        for &(x, y) in &[(255.9, 63.9), (512., 1019.), (2047.5, 2047.5)] {
            doc.point(
                1,
                0,
                Brush {
                    color: [112, 62, 7],
                    ..Brush::default()
                },
                Sample { x, y, pressure: 1. },
                &mut dirty,
            );
            doc.end(1);
        }
        let mut strip = vec![0; (SIDE * TILE * 3) as usize];
        for y in 0..SIDE / TILE {
            strip.fill(255);
            for x in (0..SIDE / TILE).step_by(4) {
                doc.flatten_tiles::<3>(y, x..x + 4, &mut strip);
            }
            for x in 0..SIDE / TILE {
                let Some(tile) = doc.composite((x, y)) else {
                    continue;
                };
                for (r, row) in tile.chunks_exact((TILE * 4) as usize).enumerate() {
                    let i = (r * SIDE as usize + (x * TILE) as usize) * 3;
                    for (p, pixel) in row.chunks_exact(4).enumerate() {
                        assert_eq!(&strip[i + p * 3..i + p * 3 + 3], &pixel[..3]);
                    }
                }
            }
        }
    }

    #[test]
    fn opacity_visibility_order_and_png_match() {
        let mut document = Document::default();
        let mut dirty = BTreeSet::new();
        dot(&mut document, 1, 0, [255, 0, 0]);
        document.add(2);
        dot(&mut document, 2, 2, [0, 0, 255]);
        document.change_layer(2, LayerChange::Opacity(50), &mut dirty);
        let composite = document.composite((0, 0)).unwrap();
        assert_eq!(&composite[..4], &[128, 0, 128, 255]);
        let bytes = document.png().unwrap();
        let mut reader = png::Decoder::new(std::io::Cursor::new(bytes))
            .read_info()
            .unwrap();
        let mut pixels = vec![0; reader.output_buffer_size().unwrap()];
        let info = reader.next_frame(&mut pixels).unwrap();
        assert_eq!((info.width, info.height), (SIDE, SIDE));
        assert_eq!(&pixels[..4], &composite[..4]);
        document.change_layer(2, LayerChange::Move(false), &mut dirty);
        assert_eq!(&document.composite((0, 0)).unwrap()[..4], &[255, 0, 0, 255]);
        document.change_layer(0, LayerChange::Visible(false), &mut dirty);
        assert_eq!(
            &document.composite((0, 0)).unwrap()[..4],
            &[128, 128, 255, 255]
        );
        document.change_layer(2, LayerChange::Remove, &mut dirty);
        assert!(document.composite((0, 0)).is_none());
    }
}
