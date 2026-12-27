// SPDX-License-Identifier: GPL-3.0-or-later
//! Keep one checkpoint per origin. A new room replaces the previous entry.
use crate::checkpoint::{Incoming, MAX_BYTES};
use js_sys::{Array, Date, Uint8Array};
use wasm_bindgen::{JsCast, JsValue, closure::Closure};
use wasm_bindgen_futures::JsFuture;
use web_sys::{Cache, ReadableStream, ReadableStreamDefaultController, Response, UnderlyingSource};

#[wasm_bindgen::prelude::wasm_bindgen]
extern "C" {
    #[wasm_bindgen(js_namespace = window, js_name = drawpileExpireCheckpoint)]
    fn expire_checkpoint(cache: &Cache, key: &str, saved: f64, ttl: f64);
    #[wasm_bindgen(js_namespace = window, js_name = drawpilePutCheckpoint)]
    fn put_checkpoint(cache: &Cache, key: &str, response: Response) -> js_sys::Promise;
    #[wasm_bindgen(catch, js_namespace = window, js_name = drawpileCheckpointResponse)]
    fn checkpoint_response(stream: ReadableStream) -> Result<Response, JsValue>;
    #[wasm_bindgen(js_namespace = window, js_name = drawpileReadCheckpoint)]
    fn read_checkpoint(
        response: Response,
        lengths: &Array,
        accept: &js_sys::Function,
    ) -> js_sys::Promise;
}

const CACHE: &str = "drawpile-checkpoint-v18";
const ENTRY: &str = "/.drawpile/last-checkpoint";
const MAX_AGE_MS: f64 = 15. * 60. * 1000.;

async fn open() -> Result<Cache, JsValue> {
    let caches = web_sys::window().unwrap().caches()?;
    JsFuture::from(caches.open(CACHE)).await?.dyn_into()
}

pub async fn load(room: &str) -> Option<Incoming> {
    let cache = open().await.ok()?;
    let response = JsFuture::from(cache.match_with_str(ENTRY))
        .await
        .ok()?
        .dyn_into::<Response>()
        .ok()?;
    let headers = response.headers();
    let time: f64 = headers.get("x-drawpile-time").ok()??.parse().ok()?;
    expire_checkpoint(&cache, ENTRY, time, MAX_AGE_MS);
    if !(0.0..MAX_AGE_MS).contains(&(Date::now() - time)) {
        return None;
    }
    if headers.get("x-drawpile-room").ok()?? != room {
        return None;
    }
    let lengths = headers.get("x-drawpile-parts").ok()??;
    let sizes = Array::new();
    let mut remaining = MAX_BYTES;
    for length in lengths.split(',') {
        let size = length.parse::<u32>().ok()?;
        if size == 0 || sizes.length() as usize > crate::document::MAX_LAYERS {
            return None;
        }
        remaining = remaining.checked_sub(size as usize)?;
        sizes.push(&size.into());
    }
    // Decode one packet at a time. The archive may keep the first packet,
    // but it must not keep the decompressed pixels of every layer alive.
    let incoming = std::rc::Rc::new(std::cell::RefCell::new(None::<Incoming>));
    let state = incoming.clone();
    let accept = Closure::<dyn FnMut(Uint8Array) -> bool>::new(move |bytes: Uint8Array| {
        let mut current = state.borrow_mut();
        if let Some(value) = current.as_mut() {
            value.push_array(&bytes).is_some()
        } else {
            *current = Incoming::start_array(&bytes);
            current.is_some()
        }
    });
    JsFuture::from(read_checkpoint(
        response,
        &sizes,
        accept.as_ref().unchecked_ref(),
    ))
    .await
    .ok()?;
    incoming.take().filter(Incoming::complete)
}

pub async fn save(room: String, parts: Array) -> Result<(), JsValue> {
    let cache = open().await?;
    let lengths = parts
        .iter()
        .map(|part| Uint8Array::new(&part).length().to_string())
        .collect::<Vec<_>>()
        .join(",");
    // Blob construction copies all WebSocket buffers synchronously, just as
    // the joining tab starts painting. Queue immutable views instead. Cache
    // Storage consumes them in order and can release each backing buffer.
    let source = UnderlyingSource::new();
    let start = Closure::once(
        move |sink: ReadableStreamDefaultController| -> Result<(), JsValue> {
            // Limit the work of a single synchronous deflate step.
            const CHUNK: u32 = 64 * 1024;
            for part in parts.iter() {
                let bytes = Uint8Array::new(&part);
                for offset in (0..bytes.length()).step_by(CHUNK as usize) {
                    sink.enqueue_with_chunk(&bytes.subarray(offset, offset + CHUNK))?;
                }
            }
            sink.close()
        },
    );
    source.set_start(start.as_ref().unchecked_ref());
    // The constructor invokes start synchronously. No callback survives it.
    let stream = ReadableStream::new_with_underlying_source(&source)?;
    let response = checkpoint_response(stream)?;
    let headers = response.headers();
    headers.set("x-drawpile-parts", &lengths)?;
    headers.set("x-drawpile-room", &room)?;
    let saved = Date::now();
    headers.set("x-drawpile-time", &saved.to_string())?;
    JsFuture::from(put_checkpoint(&cache, ENTRY, response)).await?;
    expire_checkpoint(&cache, ENTRY, saved, MAX_AGE_MS);
    // A successful v18 save supersedes prior formats on this origin.
    if let Ok(caches) = web_sys::window().unwrap().caches() {
        for stale in ["drawpile-checkpoint-v16", "drawpile-checkpoint-v17"] {
            let _ = JsFuture::from(caches.delete(stale)).await;
        }
    }
    Ok(())
}
