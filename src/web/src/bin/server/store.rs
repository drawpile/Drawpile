// SPDX-License-Identifier: GPL-3.0-or-later
use super::Room;
use drawpile_web::{session::Batch, wire};
use redb::{Database, ReadableDatabase, ReadableTable, TableDefinition};
use std::{io, path::Path, sync::Arc};

const LOG: TableDefinition<(&str, u64), &[u8]> = TableDefinition::new("room_log");
const BINARY: u8 = 1;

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
            let batch = decode_record(value.value())?;
            if index != room.history.len() as u64 + 1
                || !room.append(batch)
                || room.history.len() as u64 != index
            {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    "invalid room log",
                ));
            }
        }
        Ok(room)
    }

    pub fn save(
        &self,
        epoch: u64,
        base_owner: u64,
        offset: usize,
        batches: &[Vec<u8>],
    ) -> io::Result<Option<std::time::Instant>> {
        let write = self.db.begin_write().map_err(io::Error::other)?;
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
            let mut bytes = Vec::new();
            for (index, batch) in batches.iter().enumerate() {
                bytes.clear();
                bytes.push(BINARY);
                bytes.extend_from_slice(batch);
                table
                    .insert((name, (offset + index + 1) as u64), bytes.as_slice())
                    .map_err(io::Error::other)?;
            }
        }
        let commit = super::profile_ack().then(std::time::Instant::now);
        write.commit().map_err(io::Error::other)?;
        Ok(commit)
    }
}
