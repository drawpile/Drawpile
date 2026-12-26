// SPDX-License-Identifier: GPL-3.0-or-later
//! Store completed history directly in checkpoint archive format. The
//! unsealed tail and a small read cache cover live delivery and catch-up.
use drawpile_web::checkpoint::ArchiveBlock;
use std::{collections::VecDeque, ops::Range, sync::Arc};

const BATCHES: usize = 2048;
const HOT: usize = 3;

#[derive(Clone, Default)]
struct Page {
    first: usize,
    data: Vec<u8>,
    ends: Vec<u32>,
}

impl Page {
    fn get(&self, offset: usize) -> &[u8] {
        let index = offset - self.first;
        let start = if index == 0 {
            0
        } else {
            self.ends[index - 1] as usize
        };
        &self.data[start..self.ends[index] as usize]
    }

    fn push(&mut self, bytes: &[u8]) {
        self.data.extend_from_slice(bytes);
        self.ends.push(self.data.len() as u32);
    }

    fn end(&self) -> usize {
        self.first + self.ends.len()
    }
}

struct Sealed {
    first: usize,
    block: Arc<ArchiveBlock>,
}

#[derive(Default)]
pub(super) struct History {
    sealed: Vec<Sealed>,
    tail: Arc<Page>,
    hot: VecDeque<Arc<Page>>,
}

pub(super) struct Window {
    pages: Vec<Arc<Page>>,
    range: Range<usize>,
}

impl History {
    pub fn len(&self) -> usize {
        self.tail.end()
    }

    fn remember(&mut self, page: Arc<Page>) {
        if self.hot.len() == HOT {
            self.hot.pop_front();
        }
        self.hot.push_back(page);
    }

    pub fn push(&mut self, bytes: &[u8]) {
        let tail = &self.tail;
        if tail.ends.len() == BATCHES
            || tail.data.len() + bytes.len() + 2 * (tail.ends.len() + 1) > ArchiveBlock::MAX_RAW
        {
            let end = tail.end();
            let block = ArchiveBlock::seal((tail.first..end).map(|i| tail.get(i)))
                .expect("bounded validated wire batches");
            self.sealed.push(Sealed {
                first: tail.first,
                block: Arc::new(block),
            });
            let finished = std::mem::replace(
                &mut self.tail,
                Arc::new(Page {
                    first: end,
                    ..Page::default()
                }),
            );
            self.remember(finished);
        }
        Arc::make_mut(&mut self.tail).push(bytes);
    }

    fn containing(&mut self, offset: usize) -> Arc<Page> {
        if offset >= self.tail.first {
            return self.tail.clone();
        }
        if let Some(hit) = self
            .hot
            .iter()
            .rev()
            .find(|p| (p.first..p.end()).contains(&offset))
        {
            return hit.clone();
        }
        let index = self.sealed.partition_point(|p| p.first <= offset) - 1;
        let source = &self.sealed[index];
        let mut page = Page {
            first: source.first,
            ..Page::default()
        };
        source
            .block
            .visit(|bytes| page.push(bytes))
            .expect("internally sealed page");
        let page = Arc::new(page);
        self.remember(page.clone());
        page
    }

    // Looking back for the latest strokes needs at most one sealed page
    // and the unsealed tail, even when individual edits are very large.
    pub fn recent(&mut self, limit: usize) -> Window {
        let floor = self.sealed.last().map_or(0, |page| page.first);
        let start = floor.max(self.len().saturating_sub(limit));
        self.window(start..self.len())
    }

    pub fn window(&mut self, range: Range<usize>) -> Window {
        assert!(range.start <= range.end && range.end <= self.len());
        let mut pages = Vec::new();
        let mut cursor = range.start;
        while cursor < range.end {
            let page = self.containing(cursor);
            cursor = page.end();
            pages.push(page);
        }
        Window { pages, range }
    }

    // A checkpoint need not end on a page boundary. Pin only its last
    // incomplete page for compression on the snapshot worker.
    pub fn prefix(&mut self, end: usize) -> (Vec<Arc<ArchiveBlock>>, Window) {
        let n = self
            .sealed
            .partition_point(|p| p.first + p.block.count() <= end);
        let start = self.sealed.get(n).map_or(self.tail.first, |p| p.first);
        let blocks = self.sealed[..n].iter().map(|p| p.block.clone()).collect();
        (blocks, self.window(start..end))
    }
}

impl Window {
    pub fn iter(&self) -> impl ExactSizeIterator<Item = &[u8]> + DoubleEndedIterator + Clone {
        self.range.clone().map(|offset| {
            let index = self.pages.partition_point(|page| page.first <= offset) - 1;
            self.pages[index].get(offset)
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use drawpile_web::{
        drawing::Sample,
        session::{Batch, Command},
        wire,
    };

    #[test]
    fn cold_reads_and_snapshot_tail_restore_identical_wire_bytes() {
        let mut log = History::default();
        let mut rows = Vec::new();
        for i in 0..9000 {
            let client = i % 128 + 1;
            let commands = match i % 71 {
                0 => vec![Command::Rename(client, "paint".into()), Command::Undo],
                1 => vec![Command::End],
                _ => vec![
                    Command::LayerPoint(
                        client,
                        Default::default(),
                        Sample {
                            x: i as f32 * 0.125,
                            y: -0.,
                            pressure: f32::from_bits(i as u32)
                        }
                    );
                    6
                ],
            };
            let row = wire::encode_batch(&Batch {
                client,
                id: i / 128 + 1,
                commands,
            });
            log.push(&row);
            rows.push(row);
        }
        let edge = log.sealed[1].first;
        let (blocks, tail) = log.prefix(edge + 13);
        assert!(Arc::ptr_eq(&blocks[0], &log.sealed[0].block));
        assert!(
            tail.iter()
                .eq(rows[edge..edge + 13].iter().map(Vec::as_slice))
        );
        for start in (0..rows.len()).rev().step_by(191) {
            let end = (start + wire::REPLAY_LIMIT).min(rows.len());
            assert!(
                log.window(start..end)
                    .iter()
                    .eq(rows[start..end].iter().map(Vec::as_slice))
            );
        }
    }

    #[test]
    fn arbitrary_cursors_share_pages_and_survive_later_appends() {
        let mut log = History::default();
        let rows: Vec<_> = (0..BATCHES * 4)
            .map(|i| {
                let mut row = vec![
                    i as u8;
                    if i == BATCHES {
                        u16::MAX as usize
                    } else {
                        17 + i % 113
                    }
                ];
                row[16] = 0;
                row
            })
            .collect();
        let split = BATCHES * 3 + 1;
        for row in &rows[..split] {
            log.push(row);
        }
        let pinned = log.window(BATCHES - 1..split);
        let open = pinned.pages.last().unwrap().clone();
        for row in &rows[split..] {
            log.push(row);
        }
        assert!(!Arc::ptr_eq(&open, &log.tail));
        assert!(log.sealed.len() > HOT);
        assert!(
            pinned
                .iter()
                .eq(rows[BATCHES - 1..split].iter().map(Vec::as_slice))
        );
        for start in [0, 1, BATCHES - 1, BATCHES, BATCHES + 1, split, rows.len()] {
            for end in [start, (start + 1).min(rows.len()), rows.len()] {
                let window = log.window(start..end);
                assert_eq!(window.iter().len(), end - start);
                assert!(window.iter().eq(rows[start..end].iter().map(Vec::as_slice)));
                assert!(log.hot.len() <= HOT);
            }
        }
        for end in [1, BATCHES, BATCHES + 1, split, rows.len()] {
            let (blocks, tail) = log.prefix(end);
            let mut restored = Vec::new();
            for block in blocks {
                block.visit(|bytes| restored.push(bytes.to_vec())).unwrap();
            }
            restored.extend(tail.iter().map(<[u8]>::to_vec));
            assert_eq!(restored, rows[..end]);
        }
    }
}
