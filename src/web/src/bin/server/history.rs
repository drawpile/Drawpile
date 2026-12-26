// SPDX-License-Identifier: GPL-3.0-or-later
//! Many small brush batches share a single allocation and reference count.
//! An outgoing snapshot pins only the pages it reads, never the room mutex.
use std::{ops::Range, sync::Arc};

const BATCHES: usize = 256;

#[derive(Clone, Default)]
struct Page {
    data: Vec<u8>,
    ends: Vec<u32>,
}

impl Page {
    fn get(&self, index: usize) -> &[u8] {
        let start = if index == 0 {
            0
        } else {
            self.ends[index - 1] as usize
        };
        &self.data[start..self.ends[index] as usize]
    }
}

#[derive(Default)]
pub(super) struct History {
    pages: Vec<Arc<Page>>,
    len: usize,
}

pub(super) struct Window {
    pages: Vec<Arc<Page>>,
    range: Range<usize>,
}

fn entries(
    pages: &[Arc<Page>],
    range: Range<usize>,
) -> impl ExactSizeIterator<Item = &[u8]> + Clone {
    range.map(|i| pages[i / BATCHES].get(i % BATCHES))
}

impl History {
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn push(&mut self, bytes: &[u8]) {
        if self.len.is_multiple_of(BATCHES) {
            self.pages.push(Arc::new(Page::default()));
        }
        // At most the unfinished page can be shared with an active reader.
        let page = Arc::make_mut(self.pages.last_mut().unwrap());
        page.data.extend_from_slice(bytes);
        // Each wire batch is limited to u16::MAX bytes.
        page.ends.push(u32::try_from(page.data.len()).unwrap());
        self.len += 1;
        if page.ends.len() == BATCHES {
            page.data.shrink_to_fit();
        }
    }

    pub fn iter(&self, range: Range<usize>) -> impl ExactSizeIterator<Item = &[u8]> + Clone {
        entries(&self.pages, range)
    }

    pub fn window(&self, range: Range<usize>) -> Window {
        assert!(range.start <= range.end && range.end <= self.len);
        let start = range.start / BATCHES;
        let end = if range.is_empty() {
            start
        } else {
            range.end.div_ceil(BATCHES)
        };
        let first = range.start % BATCHES;
        Window {
            pages: self.pages[start..end].to_vec(),
            range: first..first + range.len(),
        }
    }
}

impl Window {
    pub fn iter(&self) -> impl ExactSizeIterator<Item = &[u8]> + Clone {
        entries(&self.pages, self.range.clone())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn arbitrary_cursors_share_pages_and_survive_later_appends() {
        let mut log = History::default();
        let rows: Vec<_> = (0..BATCHES * 4)
            .map(|i| {
                vec![
                    i as u8;
                    if i == BATCHES {
                        u16::MAX as usize
                    } else {
                        17 + i % 113
                    }
                ]
            })
            .collect();
        let split = BATCHES * 3 + 1;
        for row in &rows[..split] {
            log.push(row);
        }
        let pinned = log.window(BATCHES - 1..split);
        assert_eq!(pinned.pages.len(), 4);
        for row in &rows[split..] {
            log.push(row);
        }
        assert!(Arc::ptr_eq(&pinned.pages[2], &log.pages[2]));
        assert!(!Arc::ptr_eq(&pinned.pages[3], &log.pages[3]));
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
                assert!(log.iter(start..end).eq(window.iter()));
            }
        }
    }
}
