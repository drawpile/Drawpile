// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Bytes, Room};
use drawpile_web::{checkpoint, document::Document, wire};
use std::{
    collections::BTreeSet,
    sync::{Arc, Weak},
    time::Duration,
};
use tokio::sync::{Mutex, OwnedSemaphorePermit, Semaphore};

const THRESHOLD: usize = 1024;
const REFRESH: usize = 4096;

#[derive(Clone)]
pub struct Budget {
    pub workers: Arc<Semaphore>,
    // Each permit reserves a MiB of encoded, cached data.
    pub memory: Arc<Semaphore>,
}

pub struct Snapshot {
    pub offset: usize,
    document: Arc<Document>,
    history_bytes: usize,
    sending: Vec<Part>,
    workers: Arc<Semaphore>,
    _space: OwnedSemaphorePermit,
}

struct Part {
    capacity: usize,
    buffer: Mutex<Weak<Vec<u8>>>,
}

struct SendBuffer(Arc<Vec<u8>>);

impl AsRef<[u8]> for SendBuffer {
    fn as_ref(&self) -> &[u8] {
        &self.0
    }
}

impl Snapshot {
    // Serialize only on demand. Concurrent sends share one allocation,
    // which is released as soon as the last socket finishes with it.
    pub fn parts(&self) -> usize {
        self.sending.len()
    }

    pub async fn payload(&self, room: &Mutex<Room>, part: usize) -> Option<Bytes> {
        let packet = self.sending.get(part)?;
        let capacity = packet.capacity;
        let mut sending = packet.buffer.lock().await;
        if let Some(data) = sending.upgrade() {
            return Some(Bytes::from_owner(SendBuffer(data)));
        }
        let worker = self.workers.clone().acquire_owned().await.ok()?;
        let document = self.document.clone();
        let offset = self.offset;
        let (epoch, batches) = {
            let state = room.lock().await;
            let batches = if part == 0 {
                state.history[..offset].to_vec()
            } else {
                Vec::new()
            };
            (state.epoch, batches)
        };
        let data = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            checkpoint::encode_part(epoch, &document, &batches, offset, part, capacity)
        })
        .await
        .ok()??;
        let data = Arc::new(data);
        *sending = Arc::downgrade(&data);
        Some(Bytes::from_owner(SendBuffer(data)))
    }
}

// Consume only committed batches. A burst is rebuilt incrementally and
// published after a pause, or periodically if the room stays busy.
pub async fn build(state: Arc<Mutex<Room>>, budget: Budget) {
    let mut updates = state.lock().await.updated.subscribe();
    let mut offset = 0;
    let mut document = None;
    loop {
        if updates
            .wait_for(|&n| n >= THRESHOLD && n > offset)
            .await
            .is_err()
        {
            return;
        }
        while *updates.borrow_and_update() < offset + REFRESH {
            if tokio::time::timeout(Duration::from_millis(160), updates.changed())
                .await
                .is_err()
            {
                break;
            }
        }
        if *updates.borrow() == usize::MAX {
            return;
        }
        let Ok(worker) = budget.workers.clone().acquire_owned().await else {
            return;
        };
        let (previous, batches, history_bytes, next_offset) = {
            let room = state.lock().await;
            let previous = room
                .snapshot
                .as_ref()
                .map(|s| s.document.clone())
                .or_else(|| document.take());
            let first = if previous.is_none() { 0 } else { offset };
            let bytes = room.snapshot.as_ref().map_or(0, |s| s.history_bytes)
                + room.history[if room.snapshot.is_some() { first } else { 0 }..]
                    .iter()
                    .map(|b| b.len() + 2)
                    .sum::<usize>();
            (
                previous,
                room.history[first..].to_vec(),
                bytes,
                room.history.len(),
            )
        };
        let result = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            let mut doc = previous.map(Arc::unwrap_or_clone).unwrap_or_default();
            let mut dirty = BTreeSet::new();
            for bytes in batches {
                let batch = wire::decode_batch(&bytes)?;
                for command in batch.commands {
                    command.apply(&mut doc, batch.client, &mut dirty);
                }
            }
            let capacity = checkpoint::prepare(&mut doc, history_bytes);
            Some((Arc::new(doc), capacity))
        })
        .await;
        let Ok(Some((next, capacity))) = result else {
            return;
        };
        offset = next_offset;
        let mut room = state.lock().await;
        room.snapshot = None;
        if let Some(sizes) = capacity {
            let size = sizes.iter().sum::<usize>().div_ceil(1024 * 1024) as u32;
            if let Ok(space) = budget.memory.clone().try_acquire_many_owned(size) {
                room.snapshot = Some(Arc::new(Snapshot {
                    offset,
                    sending: sizes
                        .into_iter()
                        .map(|capacity| Part {
                            capacity,
                            buffer: Mutex::new(Weak::new()),
                        })
                        .collect(),
                    document: next,
                    history_bytes,
                    workers: budget.workers.clone(),
                    _space: space,
                }));
                continue;
            }
        }
        // If the cache is full, keep no extra image in an idle room.
        drop(room);
        if tokio::time::timeout(Duration::from_secs(1), updates.wait_for(|&n| n > offset))
            .await
            .is_ok()
        {
            document = Some(next);
        }
    }
}
