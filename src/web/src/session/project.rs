// SPDX-License-Identifier: GPL-3.0-or-later
//! DPR3 stores the optional PNG, archived WebSocket prefix, sealed command
//! pages and final partial page, in that order. Lengths and CRC32 are LE u32.
//! No network identity, pending acknowledgements or room credentials persist.
use super::{Command, ProjectLog, ProjectPage, Replica};
use crate::{checkpoint::Archive, document::Document};
use bincode::Options;
use std::collections::BTreeSet;
use std::io::{Read, Take};

const MAX_BYTES: usize = 64 << 20;
const MAX_PAGES: usize = 8192;
const PAGE: usize = ProjectLog::PAGE;

fn take_u32(input: &mut impl Read) -> Option<usize> {
    let mut bytes = [0; 4];
    input.read_exact(&mut bytes).ok()?;
    Some(u32::from_le_bytes(bytes) as usize)
}

fn take_block(input: &mut Take<impl Read>) -> Option<Vec<u8>> {
    let len = take_u32(input)?;
    if len as u64 > input.limit() {
        return None;
    }
    let mut block = vec![0; len];
    input.read_exact(&mut block).ok()?;
    Some(block)
}

fn block(emit: &mut impl FnMut(&[u8]), data: &[u8]) {
    emit(&(data.len() as u32).to_le_bytes());
    emit(data);
}

fn rows(data: &[u8], count: usize) -> Option<Vec<(u64, Command)>> {
    if data.get(..8)? != (count as u64).to_le_bytes() || data.len() > 8 + 256 * count {
        return None;
    }
    bincode::DefaultOptions::new()
        .with_fixint_encoding()
        .with_limit(data.len() as u64)
        .reject_trailing_bytes()
        .deserialize(data)
        .ok()
}

impl ProjectPage {
    pub(super) fn encoded(&self) -> (u8, &crate::sealed::SealedBytes) {
        match self {
            Self::Columns(data) => (0, data),
            Self::Rows(data) => (1, data),
            Self::Strokes(data) => (2, data),
            Self::Predicted(data) => (3, data),
        }
    }

    pub(super) fn decode(
        &self,
        writers: &mut super::strokes::Writers,
    ) -> Option<Vec<(u64, Command)>> {
        match self {
            Self::Predicted(bytes) => super::strokes::unpack_predicted(&bytes.read(), writers),
            Self::Columns(bytes) => crate::columns::unpack::<_, PAGE>(&bytes.read()),
            Self::Strokes(bytes) => super::strokes::unpack(&bytes.read()),
            Self::Rows(bytes) => {
                let data = bytes.read();
                let bytes = data.as_ref();
                let (size, _) = lz4_flex::block::uncompressed_size(bytes).ok()?;
                if size > 8 + 256 * PAGE {
                    return None;
                }
                rows(
                    &lz4_flex::block::decompress_size_prepended(bytes).ok()?,
                    PAGE,
                )
            }
        }
    }
}

impl Replica {
    pub(crate) fn use_paged_project(&self) -> bool {
        self.history.pages.len() >= 16
            || self.archive.as_ref().is_some_and(|a| a.parts().0 >= 1024)
            || self.pending.len() >= 256
    }

    pub(super) fn paged_project(&self) -> Option<Vec<u8>> {
        self.encode_paged(Vec::with_capacity, |out, _, data| {
            out.extend_from_slice(data)
        })
    }

    // Allocate the output once in its destination (Rust Vec or JS typed
    // array), then send each segment directly to its final position.
    pub(crate) fn encode_paged<T>(
        &self,
        allocate: impl FnOnce(usize) -> T,
        mut write: impl FnMut(&mut T, usize, &[u8]),
    ) -> Option<T> {
        // Only the unsealed tail and unacknowledged local edits need encoding.
        let mut last = ProjectLog {
            pages: Vec::new(),
            tail: self.history.tail.clone(),
            writers: self.history.writers.clone(),
        };
        for batch in &self.pending {
            for command in &batch.commands {
                last.push((batch.client, command.clone()));
            }
        }
        let count = self.history.pages.len() + last.pages.len();
        if count > MAX_PAGES {
            return None;
        }
        let pages = self.history.pages.iter().chain(&last.pages);
        let png = self.local_png.as_deref().unwrap_or_default();
        let archive = self.archive.as_ref().map(Archive::parts);
        let batches = archive.map_or(0, |(count, _)| count);
        let archive_len = archive.map_or(0, |(_, data)| data.len());
        let tail = bincode::serialize(&last.tail).ok()?;
        let mut size = 28 + png.len() + archive_len + tail.len();
        for page in pages.clone() {
            size = size.checked_add(5 + page.encoded().1.len())?;
        }
        if size > MAX_BYTES {
            return None;
        }
        let mut out = allocate(size);
        let mut offset = 0;
        let mut crc = crc32fast::Hasher::new();
        let mut emit = |bytes: &[u8]| {
            crc.update(bytes);
            write(&mut out, offset, bytes);
            offset += bytes.len();
        };
        emit(b"DPR3");
        block(&mut emit, png);
        emit(&(batches as u32).to_le_bytes());
        emit(&(archive_len as u32).to_le_bytes());
        if let Some((_, data)) = archive {
            const CHUNK: usize = 256 * 1024;
            for start in (0..archive_len).step_by(CHUNK) {
                emit(&data.range(start..(start + CHUNK).min(archive_len)));
            }
        }
        emit(&(count as u32).to_le_bytes());
        for page in pages {
            let (tag, data) = page.encoded();
            emit(&[tag]);
            block(&mut emit, &data.read());
        }
        emit(&(last.tail.len() as u32).to_le_bytes());
        emit(&tail);
        write(&mut out, offset, &crc.finalize().to_le_bytes());
        debug_assert_eq!(offset + 4, size);
        Some(out)
    }

    pub(super) fn from_paged_project(bytes: &[u8]) -> Option<Self> {
        let (payload, crc) = bytes.split_last_chunk::<4>()?;
        if bytes.len() > MAX_BYTES {
            return None;
        }
        let mut reader =
            ProjectReader::checked(payload, payload.len(), *crc, crc32fast::hash(payload))?;
        while reader.advance()? {}
        reader.finish()
    }
}

// Browser callers yield between steps. Native callers run the same decoder
// to completion on the background executor. Only finish() exposes a drawing.
pub(crate) struct ProjectReader<R: Read> {
    local: Replica,
    dirty: BTreeSet<crate::drawing::TileId>,
    archive_left: usize,
    batches: usize,
    current: std::vec::IntoIter<super::Batch>,
    input: Take<R>,
    pages: usize,
}

impl<R: Read> ProjectReader<R> {
    pub(crate) fn checked(source: R, len: usize, crc: [u8; 4], checksum: u32) -> Option<Self> {
        if len > MAX_BYTES - 4 || checksum != u32::from_le_bytes(crc) {
            return None;
        }
        let mut input = source.take(len as u64);
        let mut magic = [0; 4];
        input.read_exact(&mut magic).ok()?;
        if &magic != b"DPR3" {
            return None;
        }
        let png = take_block(&mut input)?;
        let mut local = Replica::default();
        if !png.is_empty() {
            let (drawing, source) = Document::import_png(&png)?;
            local.local_png = Some(source);
            local.drawing = drawing;
        }
        let batches = take_u32(&mut input)?;
        let archive = take_block(&mut input)?;
        let archive_left = archive.len();
        if batches != 0 || !archive.is_empty() {
            local.archive = Some(Archive::from_owned(batches, archive)?);
        }
        let pages = take_u32(&mut input)?;
        if pages > MAX_PAGES {
            return None;
        }
        Some(Self {
            local,
            dirty: BTreeSet::new(),
            archive_left,
            batches,
            current: Default::default(),
            input,
            pages,
        })
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn remaining_bytes(&self) -> usize {
        self.input.limit() as usize + self.archive_left
    }

    pub(crate) fn advance(&mut self) -> Option<bool> {
        if self.current.len() == 0 && self.archive_left > 0 {
            self.current = self
                .local
                .archive
                .as_ref()?
                .next_page(&mut self.archive_left, &mut self.batches)?
                .into_iter();
        }
        if self.current.len() != 0 {
            let mut steps = 0;
            for batch in self.current.by_ref() {
                steps += batch.commands.len();
                for command in batch.commands {
                    command.apply(&mut self.local.drawing, batch.client, &mut self.dirty);
                }
                if steps >= PAGE {
                    break;
                }
            }
            return Some(true);
        }
        if self.batches != 0 {
            return None;
        }
        if self.pages == 0 {
            return Some(false);
        }
        let mut tag = [0];
        self.input.read_exact(&mut tag).ok()?;
        let data = take_block(&mut self.input)?.into();
        let page = match tag[0] {
            0 => ProjectPage::Columns(data),
            1 => ProjectPage::Rows(data),
            2 => ProjectPage::Strokes(data),
            3 => ProjectPage::Predicted(data),
            _ => return None,
        };
        let commands = page.decode(&mut self.local.history.writers)?;
        self.apply(&commands)?;
        self.local.history.pages.push(page);
        self.pages -= 1;
        Some(true)
    }

    fn apply(&mut self, entries: &[(u64, Command)]) -> Option<()> {
        for (client, cmd) in entries {
            if !cmd.valid() {
                return None;
            }
            cmd.apply(&mut self.local.drawing, *client, &mut self.dirty);
        }
        Some(())
    }

    pub(crate) fn finish(mut self) -> Option<Replica> {
        if self.batches != 0 || self.archive_left != 0 || self.current.len() != 0 || self.pages != 0
        {
            return None;
        }
        let tail = take_u32(&mut self.input)?;
        if tail >= PAGE {
            return None;
        }
        if self.input.limit() > (8 + 256 * tail) as u64 {
            return None;
        }
        let mut data = vec![0; self.input.limit() as usize];
        self.input.read_exact(&mut data).ok()?;
        let entries = rows(&data, tail)?;
        self.apply(&entries)?;
        self.local.history.tail = entries;
        Some(self.local)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::drawing::{Brush, Sample};

    #[test]
    fn pending_points_use_a_private_dictionary_and_reopened_pages_can_continue() {
        let mut state = Replica::new(7);
        let mut dirty = BTreeSet::new();
        let point = |x| {
            Command::LayerPoint(
                0,
                Brush::default(),
                Sample {
                    x,
                    y: 5.,
                    pressure: 1.,
                },
            )
        };
        for i in 0..PAGE * 2 - 1 {
            state.history.push((7, point((i % 8) as f32)));
        }
        state.enqueue(point(14.), &mut dirty);
        let bytes = state.paged_project().unwrap();
        assert_eq!(bytes, state.paged_project().unwrap());
        let mut local = Replica::from_project(&bytes).unwrap();
        assert_eq!(bytes, local.paged_project().unwrap());
        for i in 0..PAGE {
            local.history.push((7, point((i % 11) as f32)));
        }
        let loaded = Replica::from_project(&local.paged_project().unwrap()).unwrap();
        assert_eq!(local.project().unwrap(), loaded.project().unwrap());
    }

    #[test]
    fn saves_sealed_pages_and_pending_edits_once() {
        let mut state = Replica::new(7);
        let mut dirty = BTreeSet::new();
        for i in 0..PAGE * 17 - 1 {
            state
                .history
                .push((4, Command::Rename(0, format!("絵 {i}"))));
        }
        state.enqueue(
            Command::Point(
                Brush::default(),
                Sample {
                    x: 12.,
                    y: 42.,
                    pressure: 1.,
                },
            ),
            &mut dirty,
        );
        state.enqueue(Command::End, &mut dirty);
        let bytes = state.project().unwrap();
        assert!(bytes.starts_with(b"DPR3"));
        let local = Replica::from_file(&bytes).unwrap();
        assert_eq!(local.client(), 0);
        assert_eq!(local.pending_count(), 0);
        assert_eq!(local.history.pages.len(), 17);
        assert_eq!(local.history.tail.len(), 1);
        assert_eq!(local.drawing.color(12, 42), state.drawing.color(12, 42));
        assert_eq!(local.project().unwrap(), bytes);
    }

    #[test]
    fn streamed_pages_handle_short_reads_and_do_not_accept_a_missing_tail() {
        struct Tiny<'a>(&'a [u8]);
        impl Read for Tiny<'_> {
            fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
                let n = buf.len().min(3);
                self.0.read(&mut buf[..n])
            }
        }
        let mut local = Replica::default();
        for i in 0..PAGE + 5 {
            local
                .history
                .push((2, Command::Rename(0, format!("Layer {i}"))));
        }
        let data = local.paged_project().unwrap();
        let (body, crc) = data.split_last_chunk::<4>().unwrap();
        let load = |source| {
            let mut reader =
                ProjectReader::checked(Tiny(source), body.len(), *crc, crc32fast::hash(body))?;
            while reader.advance()? {}
            reader.finish()
        };
        assert!(load(&body[..body.len() - 1]).is_none());
        assert_eq!(load(body).unwrap().paged_project().unwrap(), data);
    }

    #[test]
    fn rejects_corrupt_or_oversized_project_sections_even_with_recomputed_crc() {
        let mut state = Replica::default();
        state.history.push((1, Command::End));
        let bytes = state.paged_project().unwrap();
        for i in 0..bytes.len() {
            assert!(Replica::from_file(&bytes[..i]).is_none());
        }
        for pos in [4, 8, 12, 16, 20, 24] {
            let mut copy = bytes[..bytes.len() - 4].to_vec();
            copy[pos..pos + 4].fill(0xff);
            copy.extend(crc32fast::hash(&copy).to_le_bytes());
            assert!(Replica::from_file(&copy).is_none());
        }
        state.history.push((1, Command::Rename(0, String::new())));
        assert!(Replica::from_file(&state.paged_project().unwrap()).is_none());
    }
}
