// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Published, Room};
use drawpile_web::{session::Batch, wire};
use lz4_flex::block;
use redb::{Database, ReadableDatabase, ReadableTable, TableDefinition};
use std::{io, path::Path, sync::Arc};

const LOG: TableDefinition<(&str, u64), &[u8]> = TableDefinition::new("room_log");
const BINARY: u8 = 1;
// A normal (uncompressed) sync frame, keyed by the first edit's index.
const FRAME: u8 = 2;
const LZ4_FRAME: u8 = 3;
// Header, lengths and payload of one live frame.
const MAX_FRAME_BYTES: usize = 13 + 2 * wire::SYNC_LIMIT + Published::LIVE_BYTES;

fn pack(frame: &[u8]) -> Option<Vec<u8>> {
    if frame.len() < 512 {
        return None;
    }
    let packed = block::compress_prepend_size(frame);
    (packed.len() + 64 <= frame.len()).then_some(packed)
}

pub struct Saved {
    pub published: Published,
    pub commit: std::time::Instant,
    pub insert_us: u128,
    pub records: usize,
}

fn restore(room: &mut Room, index: u64, value: &[u8]) -> io::Result<()> {
    let invalid = || io::Error::new(io::ErrorKind::InvalidData, "invalid room log");
    let offset = room.history.len();
    if index != offset as u64 + 1 {
        return Err(invalid());
    }
    let decoded;
    if matches!(value.first(), Some(&FRAME | &LZ4_FRAME)) {
        let mut data = &value[1..];
        if data.len() > MAX_FRAME_BYTES {
            return Err(invalid());
        }
        if value[0] == LZ4_FRAME {
            let (size, _) = block::uncompressed_size(data).map_err(|_| invalid())?;
            if size > MAX_FRAME_BYTES {
                return Err(invalid());
            }
            decoded = block::decompress_size_prepended(data).map_err(|_| invalid())?;
            if decoded.len() != size {
                return Err(invalid());
            }
            data = &decoded;
        }
        // Keep disk decoding independent of replay compression. An empty
        // frame or a repeated edit would leave a hole in the persisted log.
        if !matches!(data.get(12), Some(0 | 1)) {
            return Err(invalid());
        }
        let sync = wire::decode_sync(data).ok_or_else(invalid)?;
        let count = sync.batches.len();
        if sync.epoch != room.epoch
            || sync.offset != offset
            || count == 0
            || !sync.batches.into_iter().all(|batch| room.append(batch))
            || room.history.len() != offset + count
        {
            return Err(invalid());
        }
    } else if !room.append(decode_record(value)?) || room.history.len() != offset + 1 {
        return Err(invalid());
    }
    Ok(())
}

fn decode_record(value: &[u8]) -> io::Result<Batch> {
    if let Some(data) = value.strip_prefix(&[BINARY]) {
        return wire::decode_batch(data).ok_or_else(|| {
            io::Error::new(io::ErrorKind::InvalidData, "invalid binary room record")
        });
    }
    // Rooms created before binary storage contain JSON records.
    Ok(serde_json::from_slice(value)?)
}

pub fn open(path: &Path) -> io::Result<Arc<Database>> {
    if let Some(parent) = path.parent() {
        std::fs::create_dir_all(parent)?;
    }
    // Live room histories are already in memory. Keep the database page cache
    // bounded independently of the snapshot cache on small deployments.
    let db = Database::builder()
        .set_cache_size(32 * 1024 * 1024)
        .create(path)
        .map_err(io::Error::other)?;
    let write = db.begin_write().map_err(io::Error::other)?;
    write.open_table(LOG).map_err(io::Error::other)?;
    write.commit().map_err(io::Error::other)?;
    Ok(Arc::new(db))
}

#[test]
fn legacy_json_and_binary_records_preserve_the_same_stroke() {
    let batch = Batch {
        client: 7,
        id: 3,
        commands: vec![drawpile_web::session::Command::End],
    };
    let encoded = wire::encode_batch(&batch);
    let mut record = vec![BINARY];
    record.extend_from_slice(&encoded);
    for data in [serde_json::to_vec(&batch).unwrap(), record] {
        assert_eq!(wire::encode_batch(&decode_record(&data).unwrap()), encoded);
    }
    assert!(decode_record(&[BINARY]).is_err());
}

#[derive(Clone)]
pub struct RoomLog {
    pub name: String,
    pub db: Arc<Database>,
}

#[cfg(test)]
mod tests {
    use super::*;
    use drawpile_web::session::Command;

    // File sizes alone include redb's unused capacity. Inspect completed
    // benchmark databases offline without acquiring a writer or logging edits.
    #[test]
    #[ignore = "requires DRAWPILE_BENCH_DBS with completed load runs"]
    fn room_log_stats() -> Result<(), Box<dyn std::error::Error>> {
        use redb::{ReadableTableMetadata, StorageBackend, backends::InMemoryBackend};
        let paths = std::env::var_os("DRAWPILE_BENCH_DBS").ok_or("missing DRAWPILE_BENCH_DBS")?;
        for path in std::env::split_paths(&paths) {
            // The harness stops the server process after the last commit.
            // Let redb recover its allocator on a private copy if needed.
            let backend = InMemoryBackend::new();
            let bytes = std::fs::read(&path)?;
            backend.set_len(bytes.len() as u64)?;
            backend.write(0, &bytes)?;
            drop(bytes);
            let db = Database::builder().create_with_backend(backend)?;
            let read = db.begin_read()?;
            let table = read.open_table(LOG)?;
            let stats = table.stats()?;
            let mut packed = 0u64;
            let mut saved = 0u64;
            for item in table.iter()? {
                let (_, value) = item?;
                if let Some(bytes) = value.value().strip_prefix(&[LZ4_FRAME]) {
                    let (size, _) = block::uncompressed_size(bytes)?;
                    packed += 1;
                    saved += size.checked_sub(bytes.len()).ok_or("oversized block")? as u64;
                }
            }
            println!(
                "{} rows={} stored={} metadata={} fragmentation={} packed={packed} saved={saved}",
                path.display(),
                table.len()?,
                stats.stored_bytes(),
                stats.metadata_bytes(),
                stats.fragmented_bytes()
            );
        }
        Ok(())
    }

    fn batch(id: u64) -> Batch {
        Batch {
            client: 7,
            id,
            commands: vec![Command::End],
        }
    }

    #[test]
    fn mixed_log_keeps_indexes_across_frames_and_restart() {
        let log = RoomLog {
            name: "mixed".into(),
            db: Arc::new(
                Database::builder()
                    .create_with_backend(redb::backends::InMemoryBackend::new())
                    .unwrap(),
            ),
        };
        let write = log.db.begin_write().unwrap();
        {
            let mut table = write.open_table(LOG).unwrap();
            table.insert(("mixed", 0), b"[42,7]".as_slice()).unwrap();
            table
                .insert(
                    ("mixed", 1),
                    serde_json::to_vec(&batch(1)).unwrap().as_slice(),
                )
                .unwrap();
        }
        write.commit().unwrap();
        let edits: Vec<_> = (2..=68).map(|id| wire::encode_batch(&batch(id))).collect();
        assert_eq!(log.save(42, 7, 1, &edits[..1]).unwrap().records, 1);
        assert_eq!(log.save(42, 7, 2, &edits[1..66]).unwrap().records, 3);
        {
            let read = log.db.begin_read().unwrap();
            let table = read.open_table(LOG).unwrap();
            for (key, tag) in [(2, BINARY), (3, LZ4_FRAME), (35, LZ4_FRAME), (67, FRAME)] {
                assert_eq!(table.get(("mixed", key)).unwrap().unwrap().value()[0], tag);
            }
        }
        let room = log.load().unwrap();
        assert_eq!(
            (room.epoch, room.base_owner, room.history.len()),
            (42, 7, 67)
        );
        log.save(
            room.epoch,
            room.base_owner,
            room.history.len(),
            &edits[66..],
        )
        .unwrap();
        let mut restored = log.load().unwrap();
        assert_eq!(restored.last_id[&7], 68);
        for (i, bytes) in restored.history.window(0..68).iter().enumerate() {
            assert_eq!(bytes, wire::encode_batch(&batch(i as u64 + 1)));
        }
    }

    #[test]
    fn invalid_frame_never_restores_as_a_partial_room() {
        let mut room = Room::new();
        let edit = wire::encode_batch(&batch(1));
        let frame = |epoch, offset, count| {
            let mut bytes = vec![FRAME];
            bytes.extend(wire::encode_sync(
                epoch,
                offset,
                true,
                std::iter::repeat_n(edit.as_slice(), count),
            ));
            bytes
        };
        let epoch = room.epoch;
        let valid = frame(epoch, 0, 1);
        assert!(restore(&mut room, 2, &valid).is_err());
        assert!(restore(&mut room, 1, &frame(epoch + 1, 0, 1)).is_err());
        assert!(restore(&mut room, 1, &frame(epoch, 1, 1)).is_err());
        assert!(restore(&mut room, 1, &frame(epoch, 0, 0)).is_err());
        assert!(restore(&mut room, 1, &valid[..valid.len() - 1]).is_err());
        assert!(restore(&mut room, 1, &[LZ4_FRAME, 255, 255, 255, 255]).is_err());
        assert!(restore(&mut room, 1, &[LZ4_FRAME, 20, 0, 0, 0, 10]).is_err());
        assert!(restore(&mut room, 1, &frame(epoch, 0, 2)).is_err());
    }
}

impl RoomLog {
    pub fn load(&self) -> io::Result<Room> {
        let mut room = Room::new();
        let read = self.db.begin_read().map_err(io::Error::other)?;
        let table = read.open_table(LOG).map_err(io::Error::other)?;
        let name = self.name.as_str();
        for item in table
            .range((name, 0)..=(name, u64::MAX))
            .map_err(io::Error::other)?
        {
            let (key, value) = item.map_err(io::Error::other)?;
            let index = key.value().1;
            if index == 0 {
                if let Ok((epoch, owner)) = serde_json::from_slice::<(u64, u64)>(value.value()) {
                    room.epoch = epoch;
                    room.base_owner = owner;
                } else {
                    // Legacy anonymous rooms have no authenticated owner.
                    room.epoch = serde_json::from_slice(value.value())?;
                }
                continue;
            }
            restore(&mut room, index, value.value())?;
        }
        Ok(room)
    }

    pub fn save(
        &self,
        epoch: u64,
        base_owner: u64,
        offset: usize,
        batches: &[Vec<u8>],
    ) -> io::Result<Saved> {
        let published = Published::live(epoch, offset, batches);
        let grouped = batches.len() > 1 && !published.frames.is_empty();
        // Compression must not hold redb's single writer across rooms.
        let packed: Vec<_> = if grouped {
            published.frames.iter().map(|frame| pack(frame)).collect()
        } else {
            Vec::new()
        };
        let records = if grouped {
            published.frames.len()
        } else {
            batches.len()
        };
        let write = self.db.begin_write().map_err(io::Error::other)?;
        let opened = super::profile_ack().then(std::time::Instant::now);
        {
            let mut table = write.open_table(LOG).map_err(io::Error::other)?;
            let name = self.name.as_str();
            if offset == 0 {
                table
                    .insert(
                        (name, 0),
                        serde_json::to_vec(&(epoch, base_owner))?.as_slice(),
                    )
                    .map_err(io::Error::other)?;
            }
            // Reuse the exact broadcast bytes. Single edits and oversize
            // groups retain the old binary representation.
            for i in 0..records {
                let (index, tag, data) = if grouped {
                    let (tag, bytes) = match packed[i].as_deref() {
                        Some(bytes) => (LZ4_FRAME, bytes),
                        None => (FRAME, published.frames[i].as_ref()),
                    };
                    (i * wire::SYNC_LIMIT, tag, bytes)
                } else {
                    (i, BINARY, batches[i].as_slice())
                };
                let mut slot = table
                    .insert_reserve((name, (offset + index + 1) as u64), 1 + data.len())
                    .map_err(io::Error::other)?;
                let bytes = slot.as_mut();
                bytes[0] = tag;
                bytes[1..].copy_from_slice(data);
            }
        }
        let commit = std::time::Instant::now();
        write.commit().map_err(io::Error::other)?;
        Ok(Saved {
            published,
            commit,
            insert_us: opened.map_or(0, |t| (commit - t).as_micros()),
            records,
        })
    }
}
