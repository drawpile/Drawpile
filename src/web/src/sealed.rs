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
pub(crate) use browser::{PageStore, Pages, SealedBytes, disable_spill, history_offloaded_bytes};

#[cfg(target_arch = "wasm32")]
mod browser {
    use super::Cow;
    use js_sys::Uint8Array;
    use std::{
        cell::{Cell, RefCell},
        collections::BTreeMap,
        rc::{Rc, Weak},
    };
    use wasm_bindgen::prelude::*;

    thread_local! {
        static RETAINED: Cell<usize> = const { Cell::new(0) };
        static ALLOCATED: Cell<usize> = const { Cell::new(0) };
        static OFFLOADED: Cell<usize> = const { Cell::new(0) };
        static NEXT: Cell<u32> = const { Cell::new(0) };
        static DISABLED: Cell<bool> = const { Cell::new(false) };
        static RESTORED: Cell<u32> = const { Cell::new(0) };
        static SWEEP: Cell<u32> = const { Cell::new(0) };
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

    #[wasm_bindgen]
    pub fn history_offloaded_bytes() -> usize {
        OFFLOADED.get()
    }

    #[wasm_bindgen]
    pub fn history_restored_blocks() -> u32 {
        RESTORED.get()
    }

    pub fn disable_spill() {
        DISABLED.set(true);
    }

    #[wasm_bindgen]
    extern "C" {
        #[wasm_bindgen(js_namespace = window, js_name = drawpileStorePages)]
        fn store_pages(ids: &js_sys::Array, data: &js_sys::Array) -> js_sys::Promise;
        #[wasm_bindgen(js_namespace = window, js_name = drawpileLoadPages)]
        fn load_pages(ids: &js_sys::Array) -> js_sys::Promise;
        #[wasm_bindgen(js_namespace = window, js_name = drawpileDropPage)]
        fn discard(id: u32);
    }

    // Each undo log owns its own append cursor. Removing a layer cannot
    // pin unrelated pages. A cursor never keeps the last block alive.
    #[derive(Default, Clone)]
    pub(crate) struct PageStore(Weak<Block>);

    struct Block {
        data: RefCell<Option<Uint8Array>>,
        used: Cell<u32>,
        capacity: usize,
        key: u32,
        keep_until: Cell<u32>,
        stored: Cell<Option<u32>>,
    }

    impl Block {
        fn new(data: Uint8Array) -> Rc<Self> {
            let capacity = data.buffer().byte_length() as usize;
            ALLOCATED.set(ALLOCATED.get() + capacity);
            Rc::new(Self {
                data: RefCell::new(Some(data)),
                key: {
                    NEXT.set(NEXT.get() + 1);
                    NEXT.get()
                },
                keep_until: Cell::new(0),
                stored: Cell::new(None),
                used: Cell::new(0),
                capacity,
            })
        }

        fn release_stored(&self) {
            if self.stored.get().is_some() && self.data.take().is_some() {
                ALLOCATED.set(ALLOCATED.get() - self.capacity);
                OFFLOADED.set(OFFLOADED.get() + self.capacity);
            }
        }
    }

    impl Drop for Block {
        fn drop(&mut self) {
            if self.data.get_mut().is_some() {
                ALLOCATED.set(ALLOCATED.get() - self.capacity);
            } else {
                OFFLOADED.set(OFFLOADED.get() - self.capacity);
            }
            if self.stored.get().is_some() {
                discard(self.key);
            }
        }
    }

    // A page store may have many views into one buffer. Transact each
    // immutable backing block once, even across optimistic document clones.
    #[derive(Default)]
    pub(crate) struct Pages {
        blocks: BTreeMap<u32, Rc<Block>>,
        size: usize,
    }

    impl Pages {
        pub fn next_sweep() {
            SWEEP.set(SWEEP.get() + 1);
        }

        pub fn full(&self) -> bool {
            self.size >= 512 * 1024 || DISABLED.get()
        }

        pub fn add(&mut self, bytes: &SealedBytes, spill: bool) {
            let block = &bytes.0.block;
            // A weak cursor means this slab can still be filled. Never
            // seal its slack early. Recently read blocks stay warm for a
            // minute so rapid Undo/Redo does not hit storage on every sweep.
            if spill && (Rc::weak_count(block) != 0 || SWEEP.get() < block.keep_until.get()) {
                return;
            }
            if spill == block.data.borrow().is_some()
                && (!spill || !self.full())
                && self.blocks.insert(block.key, block.clone()).is_none()
            {
                self.size += block.capacity;
            }
        }

        pub fn empty(&self) -> bool {
            self.blocks.is_empty()
        }

        pub async fn spill(self) {
            let ids = js_sys::Array::new();
            let arrays = js_sys::Array::new();
            let mut pending = Vec::new();
            for block in self.blocks.values() {
                if block.stored.get().is_none() {
                    let data = block.data.borrow();
                    let data = data.as_ref().unwrap();
                    ids.push(&block.key.into());
                    arrays.push(data);
                    pending.push((block, crc32fast::hash(&data.to_vec())));
                }
            }
            if !pending.is_empty() {
                let result = wasm_bindgen_futures::JsFuture::from(store_pages(&ids, &arrays)).await;
                if result.ok().and_then(|v| v.as_bool()) != Some(true) {
                    DISABLED.set(true);
                    return;
                }
                for (block, crc) in pending {
                    block.stored.set(Some(crc));
                }
            }
            // Do not drop the only in-memory copy until transaction.oncomplete.
            for block in self.blocks.values() {
                block.release_stored();
            }
        }

        pub async fn restore(self) -> Option<()> {
            let blocks: Vec<_> = self.blocks.into_values().collect();
            for group in blocks.chunks(64) {
                let ids = js_sys::Array::new();
                for block in group {
                    ids.push(&block.key.into());
                }
                let values = wasm_bindgen_futures::JsFuture::from(load_pages(&ids))
                    .await
                    .ok()?;
                let values = values.dyn_into::<js_sys::Array>().ok()?;
                for (index, block) in group.iter().enumerate() {
                    let data = values.get(index as u32).dyn_into::<Uint8Array>().ok()?;
                    if data.length() as usize != block.capacity
                        || crc32fast::hash(&data.to_vec()) != block.stored.get()?
                    {
                        return None;
                    }
                    if block.data.replace(Some(data)).is_none() {
                        block.keep_until.set(SWEEP.get() + 6);
                        ALLOCATED.set(ALLOCATED.get() + block.capacity);
                        OFFLOADED.set(OFFLOADED.get() - block.capacity);
                        RESTORED.set(RESTORED.get() + 1);
                    }
                }
            }
            Some(())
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
            block
                .data
                .borrow()
                .as_ref()
                .unwrap()
                .subarray(start, start + len)
                .copy_from(bytes);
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
        pub fn release_stored(&self) {
            self.0.block.release_stored();
        }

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
                    .borrow()
                    .as_ref()
                    .expect("restore history before synchronous replay")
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
