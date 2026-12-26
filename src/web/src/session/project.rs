// SPDX-License-Identifier: GPL-3.0-or-later
//! DPR3 stores the optional PNG, archived WebSocket prefix, sealed command
//! pages and final partial page, in that order. Lengths and CRC32 are LE u32.
//! No network identity, pending acknowledgements or room credentials persist.
use super::{Command, ProjectLog, ProjectPage, Replica};
use crate::{checkpoint::Archive, document::Document};
use bincode::Options;
use std::collections::BTreeSet;

const MAX_BYTES: usize = 64 << 20;
const MAX_PAGES: usize = 8192;
const PAGE: usize = ProjectLog::PAGE;

fn take_u32(input: &mut &[u8]) -> Option<usize> {
    let (bytes, rest) = input.split_first_chunk::<4>()?;
    *input = rest;
    Some(u32::from_le_bytes(*bytes) as usize)
}

fn take_block<'a>(input: &mut &'a [u8]) -> Option<&'a [u8]> {
    let len = take_u32(input)?;
    let (block, rest) = input.split_at_checked(len)?;
    *input = rest;
    Some(block)
}

fn block(out: &mut Vec<u8>, data: &[u8]) {
    out.extend((data.len() as u32).to_le_bytes());
    out.extend_from_slice(data);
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
    fn encoded(&self) -> (u8, &[u8]) {
        match self {
            Self::Columns(data) => (0, data),
            Self::Rows(data) => (1, data),
        }
    }

    pub(super) fn decode(&self) -> Option<Vec<(u64, Command)>> {
        match self {
            Self::Columns(bytes) => crate::columns::unpack::<_, PAGE>(bytes),
            Self::Rows(bytes) => {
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
    pub(super) fn use_paged_project(&self) -> bool {
        self.history.pages.len() >= 16
            || self.archive.as_ref().is_some_and(|a| a.parts().0 >= 1024)
            || self.pending.len() >= 256
    }

    pub(super) fn paged_project(&self) -> Option<Vec<u8>> {
        // Only the unsealed tail and unacknowledged local edits need encoding.
        let mut last = ProjectLog {
            pages: Vec::new(),
            tail: self.history.tail.clone(),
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
        let (batches, archive) = self
            .archive
            .as_ref()
            .map(Archive::parts)
            .unwrap_or_default();
        let tail = bincode::serialize(&last.tail).ok()?;
        let mut size = 28 + png.len() + archive.len() + tail.len();
        for page in pages.clone() {
            size = size.checked_add(5 + page.encoded().1.len())?;
        }
        if size > MAX_BYTES {
            return None;
        }
        let mut out = Vec::with_capacity(size);
        out.extend(b"DPR3");
        block(&mut out, png);
        out.extend((batches as u32).to_le_bytes());
        block(&mut out, archive);
        out.extend((count as u32).to_le_bytes());
        for page in pages {
            let (tag, data) = page.encoded();
            out.push(tag);
            block(&mut out, data);
        }
        out.extend((last.tail.len() as u32).to_le_bytes());
        out.extend(tail);
        out.extend(crc32fast::hash(&out).to_le_bytes());
        debug_assert_eq!(out.len(), size);
        Some(out)
    }

    pub(super) fn from_paged_project(bytes: &[u8]) -> Option<Self> {
        let mut reader = ProjectReader::new(bytes)?;
        while reader.advance()? {}
        reader.finish()
    }
}

// Browser callers yield between steps. Native callers run the same decoder
// to completion on the background executor. Only finish() exposes a drawing.
pub(crate) struct ProjectReader<'a> {
    local: Replica,
    dirty: BTreeSet<crate::drawing::TileId>,
    archive: &'a [u8],
    batches: usize,
    current: std::vec::IntoIter<super::Batch>,
    input: &'a [u8],
    pages: usize,
}

impl<'a> ProjectReader<'a> {
    pub(crate) fn new(bytes: &'a [u8]) -> Option<Self> {
        if bytes.len() > MAX_BYTES {
            return None;
        }
        Self::checked(bytes, crc32fast::hash(bytes.split_last_chunk::<4>()?.0))
    }

    pub(crate) fn checked(bytes: &'a [u8], checksum: u32) -> Option<Self> {
        let (payload, crc) = bytes.split_last_chunk::<4>()?;
        if bytes.len() > MAX_BYTES || checksum != u32::from_le_bytes(*crc) {
            return None;
        }
        let mut input = payload.strip_prefix(b"DPR3")?;
        let png = take_block(&mut input)?;
        let mut local = Replica::default();
        if !png.is_empty() {
            let (drawing, source) = Document::import_png(png)?;
            local.local_png = Some(source);
            local.drawing = drawing;
        }
        let batches = take_u32(&mut input)?;
        let archive = take_block(&mut input)?;
        if batches != 0 || !archive.is_empty() {
            local.archive = Some(Archive::parse(batches, archive)?);
        }
        let pages = take_u32(&mut input)?;
        if pages > MAX_PAGES {
            return None;
        }
        Some(Self {
            local,
            dirty: BTreeSet::new(),
            archive,
            batches,
            current: Default::default(),
            input,
            pages,
        })
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn remaining_bytes(&self) -> usize {
        self.input.len() + self.archive.len()
    }

    pub(crate) fn advance(&mut self) -> Option<bool> {
        if self.current.len() == 0 && !self.archive.is_empty() {
            self.current = Archive::read_page(&mut self.archive, &mut self.batches)?.into_iter();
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
        let (&tag, rest) = self.input.split_first()?;
        self.input = rest;
        let data = take_block(&mut self.input)?;
        let page = match tag {
            0 => ProjectPage::Columns(data.to_vec()),
            1 => ProjectPage::Rows(data.to_vec()),
            _ => return None,
        };
        self.apply(&page.decode()?)?;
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
        if self.batches != 0
            || !self.archive.is_empty()
            || self.current.len() != 0
            || self.pages != 0
        {
            return None;
        }
        let tail = take_u32(&mut self.input)?;
        if tail >= PAGE {
            return None;
        }
        let entries = rows(self.input, tail)?;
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
