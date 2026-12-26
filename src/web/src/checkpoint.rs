// SPDX-License-Identifier: GPL-3.0-or-later
//! A checkpoint is an optional acceleration of an already committed log prefix.
use crate::{
    document::Document,
    drawing::{SIDE, TILE, Tile, TileId},
    session::Replica,
    wire,
};
use bincode::Options;
use serde::{Deserialize, Serialize};
use std::{
    collections::{BTreeMap, BTreeSet, HashMap},
    sync::Arc,
};

const MAX_BYTES: usize = 64 * 1024 * 1024;
pub const TAG: u8 = 11;
const HEADER: usize = 15;

fn codec() -> impl Options {
    bincode::DefaultOptions::new()
        .with_limit(MAX_BYTES as u64)
        .reject_trailing_bytes()
}

pub fn prepare(document: &mut Document, history_bytes: usize) -> Option<Vec<usize>> {
    document.pack_tiles();
    let mut sizes = Vec::with_capacity(document.layers.len() + 1);
    sizes.push(codec().serialized_size(document).ok()? as usize + history_bytes + HEADER + 4);
    for layer in &document.layers {
        sizes.push(HEADER + codec().serialized_size(layer).ok()? as usize);
    }
    (sizes.iter().sum::<usize>() <= MAX_BYTES).then_some(sizes)
}

// The first packet contains the archive and metadata. Each following packet
// owns just one layer, so the sender and receiver can release it independently.
pub fn encode_part(
    epoch: u64,
    document: &Document,
    batches: &[Arc<[u8]>],
    offset: usize,
    part: usize,
    capacity: usize,
) -> Option<Vec<u8>> {
    let mut bytes = Vec::with_capacity(capacity);
    bytes.extend(epoch.to_le_bytes());
    bytes.extend(u32::try_from(offset).ok()?.to_le_bytes());
    bytes.extend([TAG, part as u8, document.layers.len() as u8]);
    let codec = bincode::DefaultOptions::new();
    if part == 0 {
        let mut history = Vec::with_capacity(batches.iter().map(|b| b.len() + 2).sum());
        for batch in batches {
            history.extend(u16::try_from(batch.len()).ok()?.to_le_bytes());
            history.extend_from_slice(batch);
        }
        let compressed = lz4_flex::block::compress_prepend_size(&history);
        bytes.extend((compressed.len() as u32).to_le_bytes());
        bytes.extend(compressed);
        codec.serialize_into(&mut bytes, document).ok()?;
    } else {
        let layer = document.layers.get(part - 1)?;
        codec.serialize_into(&mut bytes, layer).ok()?;
    }
    Some(bytes)
}

pub struct Incoming {
    epoch: u64,
    offset: usize,
    count: usize,
    bytes: usize,
    document: Document,
    archive: Archive,
}

impl Incoming {
    pub fn start(bytes: &[u8]) -> Option<Self> {
        let (epoch, offset, part, count) = header(bytes)?;
        if part != 0
            || epoch == 0
            || offset == 0
            || offset > wire::MAX_BATCHES
            || bytes.len() > MAX_BYTES
        {
            return None;
        }
        let length = u32::from_le_bytes(bytes.get(HEADER..HEADER + 4)?.try_into().ok()?) as usize;
        let (compressed, body) = bytes[HEADER + 4..].split_at_checked(length)?;
        let (size, _) = lz4_flex::block::uncompressed_size(compressed).ok()?;
        if size > MAX_BYTES || offset * 19 > size {
            return None;
        }
        Some(Self {
            epoch,
            offset,
            count,
            bytes: bytes.len(),
            document: codec().deserialize(body).ok()?,
            archive: Archive {
                count: offset,
                compressed: compressed.to_vec(),
            },
        })
    }

    pub fn push(&mut self, bytes: &[u8]) -> Option<()> {
        let (epoch, offset, part, count) = header(bytes)?;
        if epoch != self.epoch
            || offset != self.offset
            || count != self.count
            || part != self.document.layers.len() + 1
            || part > count
        {
            return None;
        }
        self.bytes = self.bytes.checked_add(bytes.len())?;
        if self.bytes > MAX_BYTES {
            return None;
        }
        self.document
            .layers
            .push(codec().deserialize(&bytes[HEADER..]).ok()?);
        Some(())
    }

    pub fn complete(&self) -> bool {
        self.document.layers.len() == self.count
    }

    pub fn install(self, replica: &mut Replica, dirty: &mut BTreeSet<TileId>) -> Option<()> {
        if replica.offset != 0 || !self.complete() {
            return None;
        }
        replica.install_checkpoint(self.epoch, self.offset, self.document, self.archive, dirty);
        Some(())
    }
}

fn header(bytes: &[u8]) -> Option<(u64, usize, usize, usize)> {
    let header = bytes.first_chunk::<HEADER>()?;
    let count = header[14] as usize;
    if header[12] != TAG || count == 0 || count > crate::document::MAX_LAYERS {
        return None;
    }
    let epoch = u64::from_le_bytes(header[..8].try_into().ok()?);
    let offset = u32::from_le_bytes(header[8..12].try_into().ok()?) as usize;
    Some((epoch, offset, header[13] as usize, count))
}

// Undo uses the document's per-layer mark log. Only project export needs
// the complete ordered command stream from before the checkpoint.
pub(crate) struct Archive {
    count: usize,
    compressed: Vec<u8>,
}

impl Archive {
    pub(crate) fn write<S: serde::ser::SerializeSeq>(&self, seq: &mut S) -> Result<(), S::Error> {
        use serde::ser::Error;
        let raw = lz4_flex::block::decompress_size_prepended(&self.compressed)
            .map_err(S::Error::custom)?;
        let mut rest = raw.as_slice();
        for _ in 0..self.count {
            let Some((&len, data)) = rest.split_first_chunk::<2>() else {
                return Err(S::Error::custom("truncated archived batch"));
            };
            let (bytes, next) = data
                .split_at_checked(u16::from_le_bytes(len) as usize)
                .ok_or_else(|| S::Error::custom("invalid archived batch size"))?;
            let batch = wire::decode_batch(bytes)
                .ok_or_else(|| S::Error::custom("invalid archived batch"))?;
            for command in batch.commands {
                seq.serialize_element(&(batch.client, command))?;
            }
            rest = next;
        }
        if !rest.is_empty() {
            return Err(S::Error::custom("unexpected archived data"));
        }
        Ok(())
    }
}

pub(crate) mod tiles {
    use super::*;
    use serde::{Deserializer, Serializer, de::Error};

    type Tiles = BTreeMap<TileId, Arc<Tile>>;
    type Index = Vec<(TileId, u16)>;

    // A full-canvas fill shares one tile across the entire layer. Preserve
    // that sharing in the wire representation and after decoding.
    pub fn serialize<S: Serializer>(tiles: &Tiles, serializer: S) -> Result<S::Ok, S::Error> {
        let mut offsets = HashMap::new();
        let mut index = Vec::with_capacity(tiles.len());
        let mut data = Vec::new();
        for (&id, tile) in tiles {
            let key = Arc::as_ptr(tile);
            let slot = offsets.entry(key).or_insert_with(|| {
                let slot = data.len() as u16;
                let Tile::Packed(bytes) = tile.as_ref() else {
                    unreachable!("unpacked checkpoint")
                };
                data.push(serde_bytes::Bytes::new(bytes));
                slot
            });
            index.push((id, *slot));
        }
        (index, data).serialize(serializer)
    }

    pub fn deserialize<'de, D: Deserializer<'de>>(deserializer: D) -> Result<Tiles, D::Error> {
        let (index, data) = <(Index, Vec<&serde_bytes::Bytes>)>::deserialize(deserializer)?;
        let count = (SIDE / TILE).pow(2) as usize;
        if index.len() > count || data.len() > count {
            return Err(D::Error::custom("too many tiles"));
        }
        let mut decoded = Vec::with_capacity(data.len());
        for compressed in data {
            let mut tile =
                Tile::unpack(compressed).ok_or_else(|| D::Error::custom("invalid tile"))?;
            decoded.push(Arc::new(if cfg!(target_arch = "wasm32") {
                if index.len() > 16 {
                    tile.compact();
                }
                tile
            } else {
                Tile::Packed(compressed.to_vec())
            }));
        }
        let mut tiles = Tiles::new();
        for ((x, y), slot) in index {
            if x >= SIDE / TILE || y >= SIDE / TILE {
                return Err(D::Error::custom("invalid tile position"));
            }
            let tile = decoded
                .get(slot as usize)
                .ok_or_else(|| D::Error::custom("invalid tile reference"))?;
            tiles.insert((x, y), tile.clone());
        }
        Ok(tiles)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        drawing::{Brush, Sample},
        raster::{Raster, Rect},
        session::{Batch, Command, Sync},
    };

    fn sync(offset: usize, commands: Vec<Command>) -> Sync {
        Sync {
            epoch: 73,
            offset,
            ready: true,
            batches: vec![Batch {
                client: 1,
                id: offset as u64 + 1,
                commands,
            }],
        }
    }

    #[test]
    fn checkpoint_preserves_inflight_strokes_clipboard_and_history() {
        let mut live = Replica::new(2);
        let mut dirty = BTreeSet::new();
        let point = |x| {
            Command::LayerPoint(
                1,
                Brush::default(),
                Sample {
                    x,
                    y: 20.,
                    pressure: 0.6,
                },
            )
        };
        let rect = Rect {
            x: 0,
            y: 0,
            w: 64,
            h: 64,
        };
        let commands = vec![
            Command::Raster(
                0,
                Raster::Fill {
                    x: 0,
                    y: 0,
                    color: [45, 23, 55],
                },
            ),
            Command::Copy(0, rect),
            Command::AddLayer(1),
            point(4.),
            point(54.),
        ];
        // Cross the 256-mark page boundary while the stroke is still active.
        let mut batches: Vec<Arc<[u8]>> = Vec::new();
        for offset in 0..=5 {
            let mut setup = if offset == 0 {
                sync(offset, commands.clone())
            } else if offset == 5 {
                sync(offset, vec![point(1600.), Command::End])
            } else {
                sync(offset, vec![point(54.); 64])
            };
            if offset == 5 {
                setup.batches[0].client = 3;
            }
            batches.push(wire::encode_batch(&setup.batches[0]).into());
            live.receive(setup, &mut dirty).unwrap();
        }
        let history_bytes = batches.iter().map(|batch| batch.len() + 2).sum();
        let sizes = prepare(&mut live.drawing, history_bytes).unwrap();
        let packets: Vec<_> = sizes
            .iter()
            .enumerate()
            .map(|(part, &capacity)| {
                encode_part(
                    live.epoch,
                    &live.drawing,
                    &batches,
                    batches.len(),
                    part,
                    capacity,
                )
                .unwrap()
            })
            .collect();
        assert!(packets.iter().map(Vec::len).sum::<usize>() <= sizes.iter().sum());
        assert!(sizes.iter().sum::<usize>() < 32 * 1024);
        let mut joined = Replica::new(2);
        let mut incoming = Incoming::start(&packets[0]).unwrap();
        assert!(incoming.push(&packets[2]).is_none());
        let mut incoming = Incoming::start(&packets[0]).unwrap();
        incoming.push(&packets[1]).unwrap();
        assert!(incoming.install(&mut joined, &mut dirty).is_none());
        assert_eq!(joined.offset, 0);
        let mut incoming = Incoming::start(&packets[0]).unwrap();
        assert!(incoming.push(&packets[1][..packets[1].len() - 1]).is_none());
        let mut incoming = Incoming::start(&packets[0]).unwrap();
        for packet in &packets[1..] {
            incoming.push(packet).unwrap();
        }
        incoming.install(&mut joined, &mut dirty).unwrap();
        assert_eq!(joined.offset, batches.len());
        for (i, tail) in [
            vec![point(76.), Command::End],
            vec![Command::Undo],
            vec![Command::Redo],
            vec![Command::Paste(1, rect)],
        ]
        .into_iter()
        .enumerate()
        {
            let offset = i + batches.len();
            live.receive(sync(offset, tail.clone()), &mut dirty)
                .unwrap();
            dirty.clear();
            joined.receive(sync(offset, tail), &mut dirty).unwrap();
            if i == 1 || i == 2 {
                assert_eq!(dirty, BTreeSet::from([(0, 0), (1, 0)]));
                assert_eq!(
                    live.drawing.composite((25, 0)),
                    joined.drawing.composite((25, 0))
                );
            }
            assert_eq!(
                live.drawing.composite((0, 0)),
                joined.drawing.composite((0, 0))
            );
            assert_eq!(
                live.drawing.composite((1, 0)),
                joined.drawing.composite((1, 0))
            );
        }
        assert_eq!(live.project().unwrap(), joined.project().unwrap());
    }
}
