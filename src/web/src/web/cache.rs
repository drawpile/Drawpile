// SPDX-License-Identifier: GPL-3.0-or-later
//! Keep one checkpoint per origin. A new room replaces the previous entry.
use crate::checkpoint::Incoming;
use js_sys::{Array, Date, Uint8Array};
use wasm_bindgen::{JsCast, JsValue, closure::Closure};
use wasm_bindgen_futures::JsFuture;
use web_sys::{
    Blob, Cache, ReadableStream, ReadableStreamDefaultController, Response, UnderlyingSource,
};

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
    if !(0.0..MAX_AGE_MS).contains(&(Date::now() - time)) {
        let _ = JsFuture::from(cache.delete_with_str(ENTRY)).await;
        return None;
    }
    if headers.get("x-drawpile-room").ok()?? != room {
        return None;
    }
    let lengths = headers.get("x-drawpile-parts").ok()??;
    let blob: Blob = JsFuture::from(response.blob().ok()?)
        .await
        .ok()?
        .dyn_into()
        .ok()?;
    let mut start = 0.;
    let mut incoming: Option<Incoming> = None;
    for length in lengths.split(',') {
        let end = start + length.parse::<u32>().ok()? as f64;
        if end > blob.size() {
            return None;
        }
        let part = blob.slice_with_f64_and_f64(start, end).ok()?;
        let data = JsFuture::from(part.array_buffer()).await.ok()?;
        let bytes = Uint8Array::new(&data);
        if let Some(incoming) = &mut incoming {
            incoming.push_array(&bytes)?;
        } else {
            incoming = Some(Incoming::start_array(&bytes)?);
        }
        start = end;
    }
    incoming.filter(|value| value.complete() && start == blob.size())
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
            const CHUNK: u32 = 256 * 1024;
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
    let response = Response::new_with_opt_readable_stream(Some(&stream))?;
    let headers = response.headers();
    headers.set("x-drawpile-parts", &lengths)?;
    headers.set("x-drawpile-room", &room)?;
    headers.set("x-drawpile-time", &Date::now().to_string())?;
    JsFuture::from(cache.put_with_str(ENTRY, &response)).await?;
    // A successful v18 save supersedes prior formats on this origin.
    if let Ok(caches) = web_sys::window().unwrap().caches() {
        for stale in ["drawpile-checkpoint-v16", "drawpile-checkpoint-v17"] {
            let _ = JsFuture::from(caches.delete(stale)).await;
        }
    }
    Ok(())
}
