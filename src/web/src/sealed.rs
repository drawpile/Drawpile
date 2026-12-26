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

#[cfg(target_arch = "wasm32")]
pub(crate) use browser::SealedBytes;

#[cfg(target_arch = "wasm32")]
mod browser {
    use super::Cow;
    use js_sys::Uint8Array;
    use std::{cell::Cell, rc::Rc};
    use wasm_bindgen::prelude::*;

    thread_local! {
        static RETAINED: Cell<usize> = const { Cell::new(0) };
    }

    // This counter measures payloads, not GC overhead or the whole JS heap.
    #[wasm_bindgen]
    pub fn history_buffer_bytes() -> usize {
        RETAINED.get()
    }

    #[derive(Clone)]
    pub(crate) struct SealedBytes(Rc<Buffer>);
    struct Buffer {
        data: Uint8Array,
    }

    impl Drop for Buffer {
        fn drop(&mut self) {
            RETAINED.set(RETAINED.get() - self.data.length() as usize);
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
            RETAINED.set(RETAINED.get() + data.length() as usize);
            Self(Rc::new(Buffer { data }))
        }

        pub fn range(&self, range: std::ops::Range<usize>) -> Cow<'_, [u8]> {
            Cow::Owned(
                self.0
                    .data
                    .subarray(range.start as u32, range.end as u32)
                    .to_vec(),
            )
        }

        pub fn read(&self) -> Cow<'_, [u8]> {
            Cow::Owned(self.0.data.to_vec())
        }

        pub fn len(&self) -> usize {
            self.0.data.length() as usize
        }
    }
}
