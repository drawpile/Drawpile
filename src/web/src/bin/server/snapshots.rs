// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Bytes, Room};
use drawpile_web::{checkpoint, document::Document, wire};
use std::{
    collections::{BTreeSet, HashMap},
    sync::{Arc, Weak},
    time::Duration,
};
use tokio::sync::{Mutex, OwnedSemaphorePermit, Semaphore};

const THRESHOLD: usize = 1024;
const REFRESH: usize = 4096;

// A restored layer has no speculative undo boundary. Replay the most
// recent complete pen stroke per active author to build it locally. Keep
// the extra work small even for noisy rooms and expensive mixed edits.
const LOOKBACK: usize = 2048;

fn undo_tail<'a>(newest_first: impl Iterator<Item = &'a [u8]>) -> usize {
    let mut writers = HashMap::new();
    let mut bytes = 0;
    let mut edits = 0;
    let mut keep = 0;
    for (i, data) in newest_first.take(LOOKBACK).enumerate() {
        bytes += data.len() + 2;
        if bytes > checkpoint::ArchiveBlock::MAX_RAW {
            break;
        }
        let Some((author, points, end)) = wire::pen_header(data) else {
            edits += 1;
            if edits > 4 {
                break;
            }
            continue;
        };
        // Work backwards. Once a second End is reached, the earliest
        // point seen between the two Ends starts a complete stroke.
        let (ends, first) = writers.entry(author).or_insert((0, None));
        if end {
            *ends += 1;
            if *ends == 2
                && let Some(start) = *first
            {
                keep = keep.max(start);
            }
        }
        if *ends == 1 && points {
            *first = Some(i + 1);
        }
    }
    keep
}

#[derive(Clone)]
pub struct Budget {
    pub workers: Arc<Semaphore>,
    // Each permit reserves a MiB of encoded, cached data.
    pub memory: Arc<Semaphore>,
}

pub struct Snapshot {
    pub offset: usize,
    epoch: u64,
    archive: Arc<[Arc<checkpoint::ArchiveBlock>]>,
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

    pub async fn payload(&self, part: usize) -> Option<Bytes> {
        let packet = self.sending.get(part)?;
        let capacity = packet.capacity;
        let mut sending = packet.buffer.lock().await;
        if let Some(data) = sending.upgrade() {
            return Some(Bytes::from_owner(SendBuffer(data)));
        }
        let worker = self.workers.clone().acquire_owned().await.ok()?;
        let document = self.document.clone();
        let offset = self.offset;
        let epoch = self.epoch;
        let blocks = self.archive.clone();
        let data = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            checkpoint::encode_cached_part(epoch, &document, &blocks, offset, part, capacity)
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
    let mut observed = 0;
    let mut prefix_bytes = 0;
    let mut document = None;
    loop {
        if updates
            .wait_for(|n| n.end >= THRESHOLD && n.end > observed)
            .await
            .is_err()
        {
            return;
        }
        while updates.borrow_and_update().end < offset + REFRESH {
            if tokio::time::timeout(Duration::from_millis(160), updates.changed())
                .await
                .is_err()
            {
                break;
            }
        }
        if updates.borrow().end == usize::MAX {
            return;
        }
        let Ok(worker) = budget.workers.clone().acquire_owned().await else {
            return;
        };
        let (previous, batches, (mut blocks, tail), history_bytes, next_offset) = {
            let mut room = state.lock().await;
            let total = room.history.len();
            let limit = if total >= REFRESH * 2 && total <= offset + REFRESH + LOOKBACK {
                let tail = room.history.recent(LOOKBACK);
                total - undo_tail(tail.iter().rev())
            } else {
                total
            };
            // Wait for genuinely new work once only the intentional tail
            // remains. Never roll an already published cursor backwards.
            if limit <= offset {
                observed = total;
                continue;
            }
            let previous = room
                .snapshot
                .as_ref()
                .map(|s| s.document.clone())
                .or_else(|| document.take());
            let first = if previous.is_none() { 0 } else { offset };
            // Bound rebuilds after a restart as well as during live bursts.
            // A room that no longer fits can still use an earlier prefix.
            let end = (first + REFRESH).min(limit);
            observed = if end == limit { total } else { end };
            let batches = room.history.window(first..end);
            let bytes = if end == room.history.len() {
                room.history_bytes
            } else {
                (if first == 0 { 0 } else { prefix_bytes })
                    + batches.iter().map(|b| b.len() + 2).sum::<usize>()
            };
            // Keep the decoder's uncompressed-size bound independent of the
            // actual transfer budget. Fall back to the last usable snapshot.
            if bytes > wire::MAX_LOG_BYTES {
                return;
            }
            (previous, batches, room.history.prefix(end), bytes, end)
        };
        let result = tokio::task::spawn_blocking(move || {
            let _worker = worker;
            let mut doc = previous.map(Arc::unwrap_or_clone).unwrap_or_default();
            let mut dirty = BTreeSet::new();
            for bytes in batches.iter() {
                let batch = wire::decode_batch(bytes)?;
                for command in batch.commands {
                    command.apply(&mut doc, batch.client, &mut dirty);
                }
            }
            if tail.iter().len() != 0 {
                blocks.push(Arc::new(checkpoint::ArchiveBlock::seal(tail.iter())?));
            }
            let bytes = blocks.iter().map(|block| block.bytes().len()).sum();
            let capacity = checkpoint::prepare(&mut doc, bytes);
            Some((Arc::new(doc), capacity, blocks))
        })
        .await;
        let Ok(Some((next, capacity, blocks))) = result else {
            return;
        };
        offset = next_offset;
        prefix_bytes = history_bytes;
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
                epoch: room.epoch,
                archive: blocks.into(),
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
            tokio::time::timeout(Duration::from_secs(1), updates.wait_for(|n| n.end > offset))
                .await,
            Ok(Ok(_))
        ) {
            document = Some(next);
        }
    }
}

#[test]
fn tail_covers_only_the_latest_complete_interleaved_strokes() {
    use drawpile_web::{
        drawing::{Brush, Sample},
        session::{Batch, Command},
    };
    let pen = |client, points, end| {
        let mut commands = Vec::new();
        if points {
            commands.push(Command::LayerPoint(
                client,
                Brush::default(),
                Sample {
                    x: 5.,
                    y: 14.,
                    pressure: 0.75,
                },
            ));
        }
        if end {
            commands.push(Command::End);
        }
        wire::encode_batch(&Batch {
            client,
            id: 1,
            commands,
        })
    };
    let a = pen(1, true, true);
    let b = pen(2, true, true);
    let start = pen(1, true, false);
    let end = pen(1, false, true);
    let history = [&a, &a, &b, &a, &start, &b, &end, &start];
    assert_eq!(undo_tail(history.into_iter().rev().map(Vec::as_slice)), 4);
    assert_eq!(
        undo_tail(history[4..].iter().rev().map(|b| b.as_slice())),
        0
    );
    assert_eq!(undo_tail(std::iter::repeat(a.as_slice())), 1);
    let edit = wire::encode_batch(&Batch {
        client: 3,
        id: 1,
        commands: vec![Command::Undo],
    });
    let recent = [&a, &a, &edit, &edit, &edit, &edit, &edit];
    assert_eq!(undo_tail(recent.into_iter().rev().map(Vec::as_slice)), 0);
    let large = vec![0; checkpoint::ArchiveBlock::MAX_RAW];
    assert_eq!(
        undo_tail([&a, &a, &large].into_iter().rev().map(Vec::as_slice)),
        0
    );
}

#[tokio::test]
async fn snapshot_cursor_leaves_a_stroke_and_advances_after_idle() {
    use drawpile_web::{
        drawing::{Brush, Sample},
        session::{Batch, Command},
    };
    const TOTAL: usize = REFRESH * 2;
    let batch = |id| Batch {
        client: 1,
        id: id as u64,
        commands: vec![
            Command::LayerPoint(
                0,
                Brush::default(),
                Sample {
                    x: 5.,
                    y: 3.,
                    pressure: 0.6,
                },
            ),
            Command::End,
        ],
    };
    let mut room = Room::new();
    for id in 1..=TOTAL {
        assert!(room.append(batch(id)));
    }
    room.updated.send_replace(super::Published::cursor(TOTAL));
    let state = Arc::new(Mutex::new(room));
    let worker = tokio::spawn(build(
        state.clone(),
        Budget {
            workers: Arc::new(Semaphore::new(1)),
            memory: Arc::new(Semaphore::new(128)),
        },
    ));
    for expected in [TOTAL - 1, TOTAL] {
        tokio::time::timeout(Duration::from_secs(5), async {
            loop {
                if let Some(snapshot) = &state.lock().await.snapshot
                    && snapshot.offset >= expected
                {
                    assert_eq!(snapshot.offset, expected);
                    break;
                }
                tokio::time::sleep(Duration::from_millis(10)).await;
            }
        })
        .await
        .unwrap();
        let mut room = state.lock().await;
        if expected < TOTAL {
            assert!(room.append(batch(TOTAL + 1)));
            room.updated
                .send_replace(super::Published::cursor(TOTAL + 1));
        } else {
            room.updated
                .send_replace(super::Published::cursor(usize::MAX));
        }
    }
    tokio::time::timeout(Duration::from_secs(2), worker)
        .await
        .unwrap()
        .unwrap();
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
    room.history_bytes = wire::MAX_LOG_BYTES + 1;
    room.updated
        .send_replace(super::Published::cursor(room.history.len()));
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
    let first = snapshot.payload(0).await.unwrap();
    let mut incoming = checkpoint::Incoming::start(&first).unwrap();
    for part in 1..snapshot.parts() {
        incoming
            .push(&snapshot.payload(part).await.unwrap())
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
