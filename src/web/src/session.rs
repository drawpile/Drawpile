// SPDX-License-Identifier: GPL-3.0-or-later
use crate::document::{Document, LayerChange};
use crate::drawing::{Brush, SIDE, Sample, TileId};
use crate::raster::{Raster, Rect};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeSet, VecDeque};

pub const MAX_COMMANDS: usize = 64;
pub(crate) mod project;
mod strokes;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub enum Command {
    Point(Brush, Sample),
    LayerPoint(u64, Brush, Sample),
    AddLayer(u64),
    Rename(u64, String),
    ChangeLayer(u64, LayerChange),
    Raster(u64, Raster),
    Copy(u64, Rect),
    Paste(u64, Rect),
    Undo,
    Redo,
    End,
    Clear,
}

impl Command {
    pub fn valid(&self) -> bool {
        match self {
            Self::Rename(_, name) => {
                !name.trim().is_empty()
                    && name.chars().count() <= 48
                    && !name.chars().any(char::is_control)
            }
            Self::Point(brush, point) | Self::LayerPoint(_, brush, point) => {
                (1.0..=128.0).contains(&brush.diameter)
                    && (0.0..=1.0).contains(&point.pressure)
                    && (-1.0..=SIDE as f32 + 1.0).contains(&point.x)
                    && (-1.0..=SIDE as f32 + 1.0).contains(&point.y)
            }
            Self::ChangeLayer(_, LayerChange::Opacity(value)) => *value <= 100,
            Self::AddLayer(id) => *id != 0,
            Self::Raster(_, op) => op.valid(),
            Self::Copy(_, rect) | Self::Paste(_, rect) => rect.valid(),
            _ => true,
        }
    }

    pub fn apply(&self, drawing: &mut Document, client: u64, dirty: &mut BTreeSet<TileId>) {
        match *self {
            Self::Rename(id, ref name) => drawing.rename(id, name),
            Self::Point(brush, point) => drawing.point(client, 0, brush, point, dirty),
            Self::LayerPoint(id, brush, point) => drawing.point(client, id, brush, point, dirty),
            Self::AddLayer(id) => drawing.add_owned(id, client),
            Self::ChangeLayer(id, change) => {
                let count = drawing.layers.len();
                drawing.change_layer(id, change, dirty);
                // The base layer's owner is supplied by the room handshake.
                // A new duplicate always belongs to the client who created it.
                if let LayerChange::Duplicate(new) = change
                    && drawing.layers.len() > count
                    && let Some(layer) = drawing.layers.iter_mut().find(|layer| layer.id == new)
                {
                    std::sync::Arc::make_mut(layer).owner = client;
                }
            }
            Self::Raster(id, op) => drawing.raster(client, id, op, dirty),
            Self::Copy(id, rect) => drawing.copy(client, id, rect),
            Self::Paste(id, rect) => drawing.paste(client, id, rect, dirty),
            Self::Undo => drawing.undo(client, false, dirty),
            Self::Redo => drawing.undo(client, true, dirty),
            Self::End => drawing.end(client),
            Self::Clear => {
                dirty.extend(drawing.tile_ids());
                *drawing = Document::default();
            }
        }
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Batch {
    pub client: u64,
    pub id: u64,
    pub commands: Vec<Command>,
}

impl Batch {
    pub fn valid(&self) -> bool {
        self.client != 0
            && self.id != 0
            && !self.commands.is_empty()
            && self.commands.len() <= MAX_COMMANDS
            && self.commands.iter().all(Command::valid)
    }
}

#[derive(Debug, Serialize, Deserialize)]
pub struct Sync {
    pub epoch: u64,
    pub offset: usize,
    pub batches: Vec<Batch>,
    pub ready: bool,
}

// Undo uses the layer's mark log. This second, globally ordered copy is
// needed only for .dpr export, so never grow a canvas-sized Vec of Commands.
#[derive(Default, Clone)]
struct ProjectLog {
    pages: Vec<ProjectPage>,
    tail: Vec<(u64, Command)>,
    writers: strokes::Writers,
}

#[derive(Clone)]
enum ProjectPage {
    Predicted(crate::sealed::SealedBytes),
    Strokes(crate::sealed::SealedBytes),
    Columns(crate::sealed::SealedBytes),
    Rows(crate::sealed::SealedBytes),
}

impl ProjectLog {
    const PAGE: usize = 1024;

    fn push(&mut self, entry: (u64, Command)) {
        self.tail.push(entry);
        if self.tail.len() == Self::PAGE {
            if let Some(data) = strokes::pack(&self.tail, &mut self.writers) {
                self.pages.push(ProjectPage::Predicted(data.into()));
                self.tail.clear();
                return;
            }
            self.pages.push(
                match crate::columns::pack::<_, { Self::PAGE }>(&self.tail) {
                    Some(data) => ProjectPage::Columns(data.into()),
                    None => {
                        let raw =
                            bincode::serialize(&self.tail).expect("serializable project commands");
                        ProjectPage::Rows(lz4_flex::block::compress_prepend_size(&raw).into())
                    }
                },
            );
            self.tail.clear();
        }
    }

    fn write<S: serde::ser::SerializeSeq>(&self, seq: &mut S) -> Result<(), S::Error> {
        use serde::ser::Error;
        let mut writers = strokes::Writers::default();
        for page in &self.pages {
            let commands = page
                .decode(&mut writers)
                .ok_or_else(|| S::Error::custom("invalid project page"))?;
            for command in commands {
                seq.serialize_element(&command)?;
            }
        }
        for command in &self.tail {
            seq.serialize_element(command)?;
        }
        Ok(())
    }
}

// Tile buffers are shared until a write. Server echoes acknowledge local edits
// without repainting them, while remote edits rebase the pending operations.
#[derive(Default)]
pub struct Replica {
    pub drawing: Document,
    confirmed: Option<Document>,
    pub epoch: u64,
    pub offset: usize,
    client: u64,
    next_id: u64,
    pending: VecDeque<Batch>,
    archive: Option<crate::checkpoint::Archive>,
    local_png: Option<Vec<u8>>,
    history: ProjectLog,
    sent: usize,
}

impl Replica {
    // Hold the exact click-time command stream while storage is pending.
    // Sealed buffers are shared. No canvas or Undo tile maps are cloned.
    #[cfg(target_arch = "wasm32")]
    pub(crate) fn export_snapshot(&self) -> Self {
        Self {
            pending: self.pending.clone(),
            archive: self.archive.clone(),
            local_png: self.local_png.clone(),
            history: self.history.clone(),
            ..Self::default()
        }
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn release_export(&self) {
        for page in &self.history.pages {
            page.encoded().1.release_stored();
        }
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn project_pages(&self, spill: bool) -> crate::sealed::Pages {
        let mut pages = crate::sealed::Pages::default();
        let log = &self.history.pages;
        let end = if spill {
            log.len().saturating_sub(128)
        } else {
            log.len()
        };
        for page in &log[..end] {
            pages.add(page.encoded().1, spill);
            if spill && pages.full() {
                break;
            }
        }
        pages
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn cold_pages(&self, base_owner: u64) -> crate::sealed::Pages {
        crate::sealed::Pages::next_sweep();
        let mut pages = self.project_pages(true);
        for layer in &self.drawing.layers {
            if pages.full() {
                break;
            }
            // Local actions and their speculative rebase are synchronous.
            // Only evict remote layers, whose ordered input can be paused.
            if !layer.owned_by(self.client, base_owner) {
                layer.history_pages(&mut pages, true);
            }
        }
        pages
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn replay_pages(&self, sync: &Sync, base_owner: u64) -> crate::sealed::Pages {
        let mut pages = crate::sealed::Pages::default();
        if self.epoch != sync.epoch || crate::sealed::history_offloaded_bytes() == 0 {
            return pages;
        }
        let document = self.confirmed.as_ref().unwrap_or(&self.drawing);
        for batch in &sync.batches {
            if batch.commands.iter().any(|cmd| {
                matches!(
                    cmd,
                    Command::Undo
                        | Command::Redo
                        | Command::ChangeLayer(_, LayerChange::Remove | LayerChange::MergeDown(_))
                )
            }) {
                for layer in &document.layers {
                    if layer.owned_by(batch.client, base_owner) {
                        layer.history_pages(&mut pages, false);
                    }
                }
            }
        }
        pages
    }

    pub fn identify(&mut self, client: u64, last_id: u64) {
        self.client = client;
        self.next_id = self.next_id.max(last_id);
    }

    pub fn client(&self) -> u64 {
        self.client
    }

    pub(crate) fn install_checkpoint(
        &mut self,
        epoch: u64,
        offset: usize,
        drawing: Document,
        archive: crate::checkpoint::Archive,
        dirty: &mut BTreeSet<TileId>,
    ) {
        dirty.extend(self.drawing.tile_ids());
        dirty.extend(drawing.tile_ids());
        self.epoch = epoch;
        self.offset = offset;
        self.archive = Some(archive);
        self.history = ProjectLog::default();
        self.drawing = drawing;
        if !self.pending.is_empty() {
            self.confirmed = Some(self.drawing.clone());
            for batch in &self.pending {
                for command in &batch.commands {
                    command.apply(&mut self.drawing, batch.client, dirty);
                }
            }
        }
    }

    pub fn new(client: u64) -> Self {
        Self {
            client,
            ..Self::default()
        }
    }

    pub fn enqueue(&mut self, command: Command, dirty: &mut BTreeSet<TileId>) {
        if self.client != 0 && self.pending.is_empty() {
            self.confirmed = Some(self.drawing.clone());
        }
        command.apply(&mut self.drawing, self.client, dirty);
        if self.client == 0 {
            self.history.push((0, command));
            return;
        }
        if self.sent == self.pending.len()
            || self.pending.back().unwrap().commands.len() == MAX_COMMANDS
        {
            self.next_id += 1;
            self.pending.push_back(Batch {
                client: self.client,
                id: self.next_id,
                commands: Vec::new(),
            });
        }
        self.pending.back_mut().unwrap().commands.push(command);
    }

    pub fn reconnect(&mut self) {
        self.sent = 0;
    }

    pub fn project(&self) -> serde_json::Result<Vec<u8>> {
        if self.use_paged_project() {
            return self
                .paged_project()
                .ok_or_else(|| serde::ser::Error::custom("DPR3 size limit exceeded"));
        }
        let mut bytes = Vec::new();
        if let Some(png) = &self.local_png {
            bytes.extend(b"DPR2");
            bytes.extend((png.len() as u32).to_le_bytes());
            bytes.extend(png);
        }
        serde_json::to_writer(&mut bytes, &(1u32, ProjectCommands(self)))?;
        Ok(bytes)
    }

    #[cfg(any(test, target_arch = "wasm32"))]
    pub(crate) fn is_blank_local(&self) -> bool {
        self.client == 0
            && self.archive.is_none()
            && self.local_png.is_none()
            && self.history.pages.is_empty()
            && self.history.tail.is_empty()
    }

    pub fn from_file(bytes: &[u8]) -> Option<Self> {
        let (drawing, source) = match bytes {
            b if b.starts_with(b"\x89PNG\r\n\x1a\n") => Document::import_png(b)?,
            #[cfg(any(test, target_arch = "wasm32"))]
            b if b.starts_with(b"\xff\xd8\xff") => Document::import_jpeg(b)?,
            #[cfg(any(test, target_arch = "wasm32"))]
            b if b.starts_with(b"RIFF") && b.get(8..12) == Some(b"WEBP") => {
                Document::import_webp(b)?
            }
            _ => return Self::from_project(bytes),
        };
        Some(Self {
            drawing,
            local_png: Some(source),
            ..Self::default()
        })
    }

    pub fn from_project(bytes: &[u8]) -> Option<Self> {
        if bytes.starts_with(b"DPR3") {
            return Self::from_paged_project(bytes);
        }
        let (mut drawing, local_png, bytes) = if let Some(rest) = bytes.strip_prefix(b"DPR2") {
            let (len, payload) = rest.split_first_chunk::<4>()?;
            let (png, json) = payload.split_at_checked(u32::from_le_bytes(*len) as usize)?;
            let (drawing, source) = Document::import_png(png)?;
            (drawing, Some(source), json)
        } else {
            (Document::default(), None, bytes)
        };
        let (version, commands): (u32, Vec<(u64, Command)>) = serde_json::from_slice(bytes).ok()?;
        if version != 1
            || commands.len() > 2_097_152
            || !commands.iter().all(|(_, command)| command.valid())
        {
            return None;
        }
        let mut dirty = BTreeSet::new();
        let mut history = ProjectLog::default();
        for (client, command) in commands {
            command.apply(&mut drawing, client, &mut dirty);
            history.push((client, command));
        }
        Some(Self {
            drawing,
            local_png,
            history,
            ..Self::default()
        })
    }

    pub fn can_edit(&self, redo: bool) -> bool {
        self.drawing.can_edit(self.client, redo)
    }

    pub fn clipboard_rect(&self) -> Option<Rect> {
        self.drawing.clipboard_rect(self.client)
    }

    pub fn has_unsent(&self) -> bool {
        self.sent < self.pending.len()
    }

    pub fn pending_count(&self) -> usize {
        self.pending.len()
    }

    pub fn flush(&mut self, mut send: impl FnMut(&Batch) -> bool) {
        while let Some(batch) = self.pending.get(self.sent) {
            if !send(batch) {
                break;
            }
            self.sent += 1;
        }
    }

    // None means the cursor diverged. An acknowledgement alone needs no repaint.
    pub fn receive(&mut self, sync: Sync, dirty: &mut BTreeSet<TileId>) -> Option<bool> {
        let reset = self.epoch != sync.epoch;
        if sync.offset != if reset { 0 } else { self.offset } {
            return None;
        }
        if reset {
            self.epoch = sync.epoch;
            self.offset = 0;
            dirty.extend(self.drawing.tile_ids());
            self.drawing = Document::default();
            self.confirmed = (!self.pending.is_empty()).then(Document::default);
            self.history = ProjectLog::default();
            self.archive = None;
        }
        let mut rebase = reset;
        let mut confirmed_tiles = BTreeSet::new();
        for batch in sync.batches {
            self.offset += 1;
            if batch.client == self.client
                && self
                    .pending
                    .front()
                    .is_some_and(|pending| pending.id == batch.id)
            {
                self.pending.pop_front();
                self.sent = self.sent.saturating_sub(1);
            } else {
                // A pending edit must be rebased once this remote batch
                // arrives. Release the optimistic view before applying the
                // batch so unrelated layers stay unique in the confirmed copy.
                if !rebase && self.confirmed.is_some() {
                    self.drawing = Document::default();
                }
                rebase = true;
            }
            // Once all pending commands are acknowledged, the optimistic drawing
            // already has their pixels. Drop the snapshot instead of rendering twice.
            if self.pending.is_empty() && !rebase {
                self.confirmed = None;
                for command in batch.commands {
                    self.history.push((batch.client, command));
                }
                continue;
            }
            let (target, changed) = match self.confirmed.as_mut() {
                Some(confirmed) => (confirmed, &mut confirmed_tiles),
                None => (&mut self.drawing, &mut *dirty),
            };
            for command in batch.commands {
                command.apply(target, batch.client, changed);
                self.history.push((batch.client, command));
            }
        }
        if rebase && let Some(confirmed) = self.confirmed.take() {
            dirty.extend(confirmed_tiles);
            self.drawing = confirmed;
            if !self.pending.is_empty() {
                self.confirmed = Some(self.drawing.clone());
            }
            for batch in &self.pending {
                for command in &batch.commands {
                    command.apply(&mut self.drawing, batch.client, dirty);
                }
            }
        }
        if self.pending.is_empty() {
            self.confirmed = None;
        }
        Some(rebase)
    }
}

struct ProjectCommands<'a>(&'a Replica);

impl Serialize for ProjectCommands<'_> {
    fn serialize<S: serde::Serializer>(&self, serializer: S) -> Result<S::Ok, S::Error> {
        use serde::ser::SerializeSeq;
        let mut seq = serializer.serialize_seq(None)?;
        if let Some(archive) = &self.0.archive {
            archive.write(&mut seq)?;
        }
        self.0.history.write(&mut seq)?;
        for batch in &self.0.pending {
            for command in &batch.commands {
                seq.serialize_element(&(batch.client, command))?;
            }
        }
        seq.end()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn point(x: f32) -> Command {
        Command::Point(
            Brush::default(),
            Sample {
                x,
                y: 20.,
                pressure: 0.8,
            },
        )
    }

    fn sync(offset: usize, batches: Vec<Batch>) -> Sync {
        Sync {
            epoch: 1,
            offset,
            batches,
            ready: true,
        }
    }

    #[test]
    fn blend_modes_round_trip_in_a_shared_project() {
        use crate::document::Blend;
        let mut state = Replica::default();
        let mut dirty = BTreeSet::new();
        for (i, mode) in [
            Blend::Overlay,
            Blend::Lighten,
            Blend::Darken,
            Blend::Add,
            Blend::Subtract,
            Blend::Difference,
            Blend::HardLight,
            Blend::PinLight,
        ]
        .into_iter()
        .enumerate()
        {
            let id = i as u64 + 1;
            state.enqueue(Command::AddLayer(id), &mut dirty);
            let command = Command::ChangeLayer(id, LayerChange::Blend(mode));
            let data = serde_json::to_vec(&command).unwrap();
            state.enqueue(serde_json::from_slice(&data).unwrap(), &mut dirty);
            let loaded = Replica::from_project(&state.project().unwrap()).unwrap();
            assert_eq!(loaded.drawing.layer(id).unwrap().blend, mode);
        }
    }

    #[test]
    fn speculative_strokes_share_untouched_layers_across_a_remote_edit() {
        use std::sync::Arc;
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        local.receive(sync(0, vec![]), &mut dirty).unwrap();
        local.drawing.add_owned(1, 2);
        local.drawing.add_owned(2, 3);
        let spectator = local.drawing.layers[2].clone();
        let remote = Arc::as_ptr(&local.drawing.layers[1]);
        local.enqueue(point(20.), &mut dirty);
        let confirmed = local.confirmed.as_ref().unwrap();
        assert!(!Arc::ptr_eq(&local.drawing.layers[0], &confirmed.layers[0]));
        assert!(Arc::ptr_eq(&local.drawing.layers[1], &confirmed.layers[1]));
        let change = Batch {
            client: 2,
            id: 1,
            commands: vec![Command::Rename(1, "ink".into())],
        };
        local.receive(sync(0, vec![change]), &mut dirty).unwrap();
        assert_eq!(local.drawing.layers[1].name, "ink");
        assert_eq!(Arc::as_ptr(&local.drawing.layers[1]), remote);
        assert!(Arc::ptr_eq(&local.drawing.layers[2], &spectator));
        assert!(local.drawing.composite((0, 0)).is_some());
        assert!(
            local
                .confirmed
                .as_ref()
                .unwrap()
                .composite((0, 0))
                .is_none()
        );
    }

    #[test]
    #[ignore = "timing probe, run in release mode with --ignored --nocapture"]
    fn active_writer_128_layers() {
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        local.receive(sync(0, vec![]), &mut dirty).unwrap();
        for id in 0..128 {
            local.drawing.add_owned(id, id + 1);
            local.drawing.raster(
                id + 1,
                id,
                Raster::Fill {
                    x: 0,
                    y: 0,
                    color: [250; 3],
                },
                &mut dirty,
            );
        }
        let mut times = Vec::new();
        for i in 0..100 {
            dirty.clear();
            let start = std::time::Instant::now();
            local.enqueue(point(10. + i as f32), &mut dirty);
            local.enqueue(Command::End, &mut dirty);
            let mut sent = Vec::new();
            local.flush(|b| {
                sent.push(b.clone());
                true
            });
            let remote = Batch {
                client: 2,
                id: i + 1,
                commands: vec![
                    Command::LayerPoint(
                        1,
                        Brush::default(),
                        Sample {
                            x: 128.,
                            y: 10. + i as f32,
                            pressure: 1.,
                        },
                    ),
                    Command::End,
                ],
            };
            local
                .receive(sync(local.offset, vec![remote]), &mut dirty)
                .unwrap();
            local.receive(sync(local.offset, sent), &mut dirty).unwrap();
            times.push(start.elapsed().as_micros());
            assert!(dirty.contains(&(2, (10 + i as u32) / 64)));
            assert_eq!(local.pending_count(), 0);
        }
        times.sort_unstable();
        println!(
            "active writer (us) median={} p95={} max={}",
            times[49], times[94], times[99]
        );
    }

    #[test]
    fn empty_added_layer_is_still_local_work() {
        let mut local = Replica::default();
        assert!(local.is_blank_local());
        local.enqueue(Command::AddLayer(3), &mut BTreeSet::new());
        assert!(local.drawing.tile_ids().next().is_none());
        assert!(!local.is_blank_local());
        assert!(
            !Replica::from_project(&local.project().unwrap())
                .unwrap()
                .is_blank_local()
        );
    }

    #[test]
    fn compressed_project_pages_preserve_order_pending_edits_and_epoch_reset() {
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        let commands: Vec<_> = (0..ProjectLog::PAGE * 2 + 3)
            .map(|i| (2 + (i % 5) as u64, Command::Rename(0, format!("layer {i}"))))
            .collect();
        let batches = commands
            .iter()
            .enumerate()
            .map(|(i, (client, cmd))| Batch {
                client: *client,
                id: i as u64 + 1,
                commands: vec![cmd.clone()],
            })
            .collect();
        local.receive(sync(0, batches), &mut dirty).unwrap();
        assert_eq!(local.history.pages.len(), 2);
        assert_eq!(local.history.tail.len(), 3);
        local.enqueue(point(12.75), &mut dirty);
        let mut expected = commands;
        expected.push((1, point(12.75)));
        let project = serde_json::to_vec(&(1u32, expected)).unwrap();
        assert_eq!(local.project().unwrap(), project);
        let loaded = Replica::from_project(&project).unwrap();
        assert_eq!(loaded.project().unwrap(), project);
        local
            .receive(
                Sync {
                    epoch: 2,
                    ..sync(0, vec![])
                },
                &mut dirty,
            )
            .unwrap();
        assert_eq!(
            local.project().unwrap(),
            serde_json::to_vec(&(1u32, [(1, point(12.75))])).unwrap()
        );
    }

    #[test]
    fn reconnect_lost_ack_does_not_apply_a_stroke_twice() {
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        local.enqueue(point(10.), &mut dirty);
        local.enqueue(Command::End, &mut dirty);
        let expected = local.drawing.composite((0, 0));
        let mut sent = Vec::new();
        local.flush(|batch| {
            sent.push(batch.clone());
            true
        });
        assert_eq!(sent.len(), 1);
        local.reconnect();
        assert_eq!(local.receive(sync(0, sent), &mut dirty), Some(true));
        assert_eq!(local.pending_count(), 0);
        assert_eq!(local.drawing.composite((0, 0)), expected);
        assert!(local.confirmed.is_none());
    }

    #[test]
    fn acknowledgements_do_not_dirty_tiles_and_mixed_frames_rebase_once() {
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        assert_eq!(local.receive(sync(0, vec![]), &mut dirty), Some(true));
        let mut sent = Vec::new();
        for x in [10., 30., 50.] {
            local.enqueue(point(x), &mut dirty);
            local.flush(|batch| {
                sent.push(batch.clone());
                true
            });
        }
        dirty.clear();
        assert_eq!(
            local.receive(sync(0, vec![sent[0].clone()]), &mut dirty),
            Some(false)
        );
        assert!(dirty.is_empty());
        let remote = Batch {
            client: 2,
            id: 1,
            commands: vec![Command::Clear],
        };
        let mixed = vec![sent[1].clone(), remote];
        assert_eq!(
            local.receive(sync(1, mixed.clone()), &mut dirty),
            Some(true)
        );
        assert_eq!(local.pending_count(), 1);
        assert_eq!(
            local.receive(sync(3, vec![sent[2].clone()]), &mut dirty),
            Some(false)
        );
        let mut late = Replica::new(3);
        let history = vec![
            sent[0].clone(),
            mixed[0].clone(),
            mixed[1].clone(),
            sent[2].clone(),
        ];
        assert_eq!(late.receive(sync(0, history), &mut dirty), Some(true));
        assert_eq!(
            local.drawing.composite((0, 0)),
            late.drawing.composite((0, 0))
        );
    }

    #[test]
    fn pending_stroke_survives_remote_clear_and_rebases_in_server_order() {
        let mut local = Replica::new(1);
        let mut dirty = BTreeSet::new();
        local.enqueue(point(10.), &mut dirty);
        local.enqueue(Command::End, &mut dirty);
        let mut history = vec![Batch {
            client: 2,
            id: 1,
            commands: vec![Command::Clear],
        }];
        assert_eq!(
            local.receive(sync(0, history.clone()), &mut dirty),
            Some(true)
        );
        assert!(local.drawing.composite((0, 0)).is_some());
        assert_eq!(local.pending_count(), 1);
        let pending = local.pending.front().unwrap().clone();
        history.push(pending.clone());
        assert_eq!(
            local.receive(sync(1, vec![pending]), &mut dirty),
            Some(false)
        );
        let mut late = Replica::new(3);
        assert_eq!(late.receive(sync(0, history), &mut dirty), Some(true));
        assert_eq!(
            local.drawing.composite((0, 0)),
            late.drawing.composite((0, 0))
        );
        assert_eq!(local.receive(sync(1, Vec::new()), &mut dirty), None);
        assert_eq!(local.offset, 2);
    }
}
