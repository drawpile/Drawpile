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
            let batches = state.history.window(0..if part == 0 { offset } else { 0 });
            (state.epoch, batches)
        };
        let data = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            checkpoint::encode_part(epoch, &document, batches.iter(), offset, part, capacity)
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
    let mut prefix_bytes = 0;
    let mut meter = checkpoint::ArchiveMeter::default();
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
        let (previous, batches, skip, history_bytes, next_offset) = {
            let room = state.lock().await;
            let previous = room
                .snapshot
                .as_ref()
                .map(|s| s.document.clone())
                .or_else(|| document.take());
            let first = if previous.is_none() { 0 } else { offset };
            if first == 0 {
                meter = checkpoint::ArchiveMeter::default();
            }
            // Bound rebuilds after a restart as well as during live bursts.
            // A room that no longer fits can still use an earlier prefix.
            let end = (first + REFRESH).min(room.history.len());
            let bytes = if end == room.history.len() {
                room.history_bytes
            } else {
                (if first == 0 { 0 } else { prefix_bytes })
                    + room
                        .history
                        .iter(first..end)
                        .map(|b| b.len() + 2)
                        .sum::<usize>()
            };
            // Keep the decoder's uncompressed-size bound independent of the
            // actual transfer budget. Fall back to the last usable snapshot.
            if bytes > checkpoint::MAX_BYTES {
                return;
            }
            (
                previous,
                room.history.window(meter.first()..end),
                first - meter.first(),
                bytes,
                end,
            )
        };
        let result = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            let mut doc = previous.map(Arc::unwrap_or_clone).unwrap_or_default();
            let mut dirty = BTreeSet::new();
            for bytes in batches.iter().skip(skip) {
                let batch = wire::decode_batch(bytes)?;
                for command in batch.commands {
                    command.apply(&mut doc, batch.client, &mut dirty);
                }
            }
            let capacity = checkpoint::prepare(&mut doc, meter.measure(batches.iter())?);
            Some((Arc::new(doc), capacity, meter))
        })
        .await;
        let Ok(Some((next, capacity, updated_meter))) = result else {
            return;
        };
        offset = next_offset;
        prefix_bytes = history_bytes;
        meter = updated_meter;
        // Never discard the last complete prefix just because the next
        // one exceeds the per-checkpoint budget. Subsequent operations
        // already stream from the log, including edits to older strokes.
        // Stop speculative rasterization once this room hits the bound.
        let Some(sizes) = capacity else { return };
        let mut room = state.lock().await;
        room.snapshot = None;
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
                workers: budget.workers.clone(),
                _space: space,
            }));
            continue;
        }
        // If the cache is full, keep no extra image in an idle room.
        drop(room);
        if matches!(
            tokio::time::timeout(Duration::from_secs(1), updates.wait_for(|&n| n > offset)).await,
            Ok(Ok(_))
        ) {
            document = Some(next);
        }
    }
}

#[tokio::test]
async fn oversized_refresh_keeps_an_installable_prefix_and_a_replayable_tail() {
    use drawpile_web::session::{Batch, Command, Replica};
    let mut room = Room::new();
    for id in 1..=REFRESH + 1 {
        assert!(room.append(Batch {
            client: 1,
            id: id as u64,
            commands: vec![Command::End]
        }));
    }
    // Simulate a final group whose encoded history exceeds the capacity,
    // without allocating a giant fixture.
    room.history_bytes = 128 * 1024 * 1024;
    room.updated.send_replace(room.history.len());
    let state = Arc::new(Mutex::new(room));
    let budget = Budget {
        workers: Arc::new(Semaphore::new(1)),
        memory: Arc::new(Semaphore::new(128)),
    };
    tokio::time::timeout(Duration::from_secs(5), build(state.clone(), budget))
        .await
        .unwrap();
    let snapshot = state.lock().await.snapshot.clone().unwrap();
    assert_eq!(snapshot.offset, REFRESH);
    let first = snapshot.payload(&state, 0).await.unwrap();
    let mut incoming = checkpoint::Incoming::start(&first).unwrap();
    for part in 1..snapshot.parts() {
        incoming
            .push(&snapshot.payload(&state, part).await.unwrap())
            .unwrap();
    }
    let mut replica = Replica::new(99);
    let mut dirty = BTreeSet::new();
    incoming.install(&mut replica, &mut dirty).unwrap();
    let (_, bytes) = state.lock().await.frame(replica.offset);
    replica
        .receive(wire::decode_sync(&bytes).unwrap(), &mut dirty)
        .unwrap();
    assert_eq!(replica.offset, REFRESH + 1);
}
