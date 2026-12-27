// SPDX-License-Identifier: GPL-3.0-or-later
//! Immutable, individually addressable history pages. The browser's linear
//! memory cannot shrink. Keep cold buffers outside it and materialize at most
//! one page at a time on replay. Native codecs borrow their original bytes.
use std::borrow::Cow;

#[cfg(not(target_arch = "wasm32"))]
#[derive(Clone)]
pub(crate) struct SealedBytes(Vec<u8>);

#[cfg(not(target_arch = "wasm32"))]
impl SealedBytes {
    pub fn read(&self) -> Cow<'_, [u8]> {
        Cow::Borrowed(&self.0)
    }

    pub fn len(&self) -> usize {
        self.0.len()
    }

    pub fn range(&self, range: std::ops::Range<usize>) -> Cow<'_, [u8]> {
        Cow::Borrowed(&self.0[range])
    }
}

#[cfg(not(target_arch = "wasm32"))]
impl From<Vec<u8>> for SealedBytes {
    fn from(bytes: Vec<u8>) -> Self {
        Self(bytes)
    }
}

#[cfg(not(target_arch = "wasm32"))]
#[derive(Default, Clone)]
pub(crate) struct PageStore;

#[cfg(not(target_arch = "wasm32"))]
impl PageStore {
    pub fn seal(&mut self, data: Vec<u8>) -> SealedBytes {
        data.into()
    }
}

#[cfg(target_arch = "wasm32")]
pub(crate) use browser::{PageStore, SealedBytes};

#[cfg(target_arch = "wasm32")]
mod browser {
    use super::Cow;
    use js_sys::Uint8Array;
    use std::{
        cell::Cell,
        rc::{Rc, Weak},
    };
    use wasm_bindgen::prelude::*;

    thread_local! {
        static RETAINED: Cell<usize> = const { Cell::new(0) };
        static ALLOCATED: Cell<usize> = const { Cell::new(0) };
    }

    // This counter measures payloads, not GC overhead or the whole JS heap.
    #[wasm_bindgen]
    pub fn history_buffer_bytes() -> usize {
        RETAINED.get()
    }

    #[wasm_bindgen]
    pub fn history_allocated_bytes() -> usize {
        ALLOCATED.get()
    }

    // Each undo log owns its own append cursor. Removing a layer cannot
    // pin unrelated pages. A cursor never keeps the last block alive.
    #[derive(Default, Clone)]
    pub(crate) struct PageStore(Weak<Block>);

    struct Block {
        data: Uint8Array,
        used: Cell<u32>,
        capacity: usize,
    }

    impl Block {
        fn new(data: Uint8Array) -> Rc<Self> {
            let capacity = data.buffer().byte_length() as usize;
            ALLOCATED.set(ALLOCATED.get() + capacity);
            Rc::new(Self {
                data,
                used: Cell::new(0),
                capacity,
            })
        }
    }

    impl Drop for Block {
        fn drop(&mut self) {
            ALLOCATED.set(ALLOCATED.get() - self.capacity);
        }
    }

    impl PageStore {
        pub fn seal(&mut self, bytes: Vec<u8>) -> SealedBytes {
            self.copy(&bytes)
        }

        pub fn copy(&mut self, bytes: &[u8]) -> SealedBytes {
            const BLOCK: u32 = 16 * 1024;
            let len = bytes.len() as u32;
            if len > BLOCK / 4 {
                return SealedBytes::from_array(Uint8Array::from(bytes));
            }
            let block = self
                .0
                .upgrade()
                .filter(|b| b.used.get() + len <= BLOCK)
                .unwrap_or_else(|| {
                    let block = Block::new(Uint8Array::new_with_length(BLOCK));
                    self.0 = Rc::downgrade(&block);
                    block
                });
            let start = block.used.get();
            block.data.subarray(start, start + len).copy_from(bytes);
            SealedBytes::new(block, start, len)
        }
    }

    #[derive(Clone)]
    pub(crate) struct SealedBytes(Rc<Buffer>);
    struct Buffer {
        block: Rc<Block>,
        start: u32,
        len: u32,
    }

    impl Drop for Buffer {
        fn drop(&mut self) {
            RETAINED.set(RETAINED.get() - self.len as usize);
            // A speculative stroke can be dropped during a rebase. Only
            // reclaim a suffix when no later allocation could overlap it.
            if self.block.used.get() == self.start + self.len {
                self.block.used.set(self.start);
            }
        }
    }

    impl From<Vec<u8>> for SealedBytes {
        fn from(bytes: Vec<u8>) -> Self {
            // Copy, never retain a view into growable WebAssembly memory.
            let data = Uint8Array::from(bytes.as_slice());
            Self::from_array(data)
        }
    }

    impl SealedBytes {
        pub fn from_array(data: Uint8Array) -> Self {
            let len = data.length();
            Self::new(Block::new(data), 0, len)
        }

        fn new(block: Rc<Block>, start: u32, len: u32) -> Self {
            block.used.set(start + len);
            RETAINED.set(RETAINED.get() + len as usize);
            Self(Rc::new(Buffer { block, start, len }))
        }

        pub fn range(&self, range: std::ops::Range<usize>) -> Cow<'_, [u8]> {
            assert!(range.start <= range.end && range.end <= self.len());
            let base = self.0.start;
            Cow::Owned(
                self.0
                    .block
                    .data
                    .subarray(base + range.start as u32, base + range.end as u32)
                    .to_vec(),
            )
        }

        pub fn read(&self) -> Cow<'_, [u8]> {
            self.range(0..self.len())
        }

        pub fn len(&self) -> usize {
            self.0.len as usize
        }
    }
}
