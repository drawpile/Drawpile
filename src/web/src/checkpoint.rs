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
    borrow::Cow,
    collections::{BTreeMap, BTreeSet, HashMap},
    ops::Range,
    sync::Arc,
};

pub const MAX_BYTES: usize = 64 * 1024 * 1024;
pub const TAG: u8 = 18;
pub(crate) mod archive;
pub(crate) use archive::Archive;
pub use archive::{ArchiveBlock, ArchiveMeter};
const HEADER: usize = 15;

fn codec() -> impl Options {
    bincode::DefaultOptions::new()
        .with_limit(MAX_BYTES as u64)
        .reject_trailing_bytes()
}

pub fn prepare(document: &mut Document, archive_bytes: usize) -> Option<Vec<usize>> {
    if archive_bytes > MAX_BYTES {
        return None;
    }
    document.pack_tiles();
    let mut sizes = Vec::with_capacity(document.layers.len() + 1);
    sizes.push(codec().serialized_size(document).ok()? as usize + archive_bytes + HEADER + 4);
    for layer in &document.layers {
        sizes.push(HEADER + codec().serialized_size(layer).ok()? as usize);
    }
    (sizes.iter().sum::<usize>() <= MAX_BYTES).then_some(sizes)
}

// The first packet contains the archive and metadata. Each following packet
// owns just one layer, so the sender and receiver can release it independently.
pub fn encode_part<'a>(
    epoch: u64,
    document: &Document,
    batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone,
    offset: usize,
    part: usize,
    capacity: usize,
) -> Option<Vec<u8>> {
    encode_with(epoch, document, offset, part, capacity, |bytes| {
        if batches.len() != offset {
            return None;
        }
        archive::encode(batches, bytes)
    })
}

pub fn encode_cached_part(
    epoch: u64,
    document: &Document,
    blocks: &[Arc<ArchiveBlock>],
    offset: usize,
    part: usize,
    capacity: usize,
) -> Option<Vec<u8>> {
    encode_with(epoch, document, offset, part, capacity, |bytes| {
        let mut count = 0usize;
        for block in blocks {
            count = count.checked_add(block.count())?;
            if bytes.len().checked_add(block.bytes().len())? > capacity.min(MAX_BYTES) {
                return None;
            }
            bytes.extend_from_slice(block.bytes());
        }
        (count == offset).then_some(())
    })
}

fn encode_with(
    epoch: u64,
    document: &Document,
    offset: usize,
    part: usize,
    capacity: usize,
    write_archive: impl FnOnce(&mut Vec<u8>) -> Option<()>,
) -> Option<Vec<u8>> {
    if capacity > MAX_BYTES {
        return None;
    }
    let mut bytes = Vec::with_capacity(capacity);
    bytes.extend(epoch.to_le_bytes());
    bytes.extend(u32::try_from(offset).ok()?.to_le_bytes());
    bytes.extend([TAG, part as u8, document.layers.len() as u8]);
    let codec = bincode::DefaultOptions::new();
    if part == 0 {
        bytes.extend(0u32.to_le_bytes());
        write_archive(&mut bytes)?;
        let length = u32::try_from(bytes.len() - HEADER - 4).ok()?;
        bytes[HEADER..HEADER + 4].copy_from_slice(&length.to_le_bytes());
        codec.serialize_into(&mut bytes, document).ok()?;
    } else {
        let layer = document.layers.get(part - 1)?;
        codec.serialize_into(&mut bytes, layer).ok()?;
    }
    // Decline a mismatched archive before sending any parts so the server can replay.
    (bytes.len() <= capacity).then_some(bytes)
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
        Self::start_split(bytes, bytes.len(), |range| Cow::Borrowed(&bytes[range]))
    }

    // The incoming packet is owned by the socket/cache callback. Keep the
    // archive in browser memory and only copy document metadata and headers.
    #[cfg(target_arch = "wasm32")]
    pub(crate) fn start_array(bytes: &js_sys::Uint8Array) -> Option<Self> {
        let len = bytes.length() as usize;
        let prefix = bytes.subarray(0, (HEADER + 4) as u32).to_vec();
        let (epoch, offset, count, split) = Self::layout(&prefix, len)?;
        let document = codec()
            .deserialize(&bytes.subarray(split as u32, len as u32).to_vec())
            .ok()?;
        let compressed = crate::sealed::SealedBytes::from_array(
            bytes.subarray((HEADER + 4) as u32, split as u32),
        );
        Some(Self {
            epoch,
            offset,
            count,
            bytes: len,
            document,
            archive: Archive::from_buffer(offset, compressed)?,
        })
    }

    #[cfg(target_arch = "wasm32")]
    pub(crate) fn push_array(&mut self, bytes: &js_sys::Uint8Array) -> Option<()> {
        if bytes.length() as usize > MAX_BYTES - self.bytes {
            return None;
        }
        self.push(&bytes.to_vec())
    }

    fn layout(prefix: &[u8], len: usize) -> Option<(u64, usize, usize, usize)> {
        let (epoch, offset, part, count) = header(prefix)?;
        if part != 0 || epoch == 0 || offset == 0 || offset > wire::MAX_BATCHES || len > MAX_BYTES {
            return None;
        }
        let length = u32::from_le_bytes(prefix.get(HEADER..HEADER + 4)?.try_into().ok()?) as usize;
        let split = (HEADER + 4).checked_add(length)?;
        if length == 0 || split >= len {
            return None;
        }
        Some((epoch, offset, count, split))
    }

    fn start_split<'a>(
        prefix: &[u8],
        len: usize,
        mut read: impl FnMut(Range<usize>) -> Cow<'a, [u8]>,
    ) -> Option<Self> {
        let (epoch, offset, count, split) = Self::layout(prefix, len)?;
        let document = codec().deserialize(&read(split..len)).ok()?;
        let compressed = read(HEADER + 4..split).into_owned();
        Some(Self {
            epoch,
            offset,
            count,
            bytes: len,
            document,
            archive: Archive::from_owned(offset, compressed)?,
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
        #[cfg(target_arch = "wasm32")]
        let layer = Arc::new(crate::document::Layer::decode_checkpoint(|| {
            codec().deserialize(&bytes[HEADER..]).ok()
        })?);
        #[cfg(not(target_arch = "wasm32"))]
        let layer = codec().deserialize(&bytes[HEADER..]).ok()?;
        self.document.layers.push(layer);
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
            decoded.push(Arc::new(
                if cfg!(target_arch = "wasm32") || matches!(tile, Tile::Gradient(..)) {
                    if index.len() > 16 {
                        tile.compact();
                    }
                    tile
                } else {
                    Tile::Packed(compressed.to_vec())
                },
            ));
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
    fn split_packet_moves_archive_without_copying_or_reading_past_end() {
        let mut doc = Document::default();
        let batch = wire::encode_batch(&sync(0, vec![Command::End]).batches[0]);
        let batches = std::iter::repeat_n(batch.as_slice(), 1024);
        let size = ArchiveMeter::default().measure(batches.clone()).unwrap();
        let capacity = prepare(&mut doc, size).unwrap()[0];
        let packet = encode_part(73, &doc, batches, 1024, 0, capacity).unwrap();
        let start = HEADER + 4;
        let mut prefix = packet[..start].to_vec();
        let mut ranges = Vec::new();
        let mut source = None;
        let incoming = Incoming::start_split(&prefix, packet.len(), |range| {
            ranges.push(range.clone());
            let owned = packet[range].to_vec();
            source = Some(owned.as_ptr());
            Cow::Owned(owned)
        })
        .unwrap();
        assert_eq!(ranges, [start + size..packet.len(), start..start + size]);
        assert_eq!(source, Some(incoming.archive.parts().1.read().as_ptr()));
        assert_eq!(incoming.bytes, capacity);
        let reject = |_| panic!("read invalid packet");
        assert!(Incoming::start_split(&prefix, MAX_BYTES + 1, reject).is_none());
        prefix[HEADER..].copy_from_slice(&u32::MAX.to_le_bytes());
        assert!(Incoming::start_split(&prefix, packet.len(), reject).is_none());
    }

    #[test]
    #[ignore = "release timing for 128 separate full-canvas gradient layers"]
    fn gradient_layer_cost() {
        use crate::raster::{Gradient, Spread};
        use std::time::Instant;
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        let mut log = Vec::new();
        let start = Instant::now();
        for client in 1..=128u64 {
            let batch = Batch {
                client,
                id: 1,
                commands: vec![
                    Command::AddLayer(client),
                    Command::Raster(
                        client,
                        Raster::Gradient {
                            rect: Rect {
                                x: 0,
                                y: 0,
                                w: SIDE,
                                h: SIDE,
                            },
                            gradient: Gradient {
                                start: (300, 400),
                                end: (1777, 1234),
                                colors: [[client as u8, 0, 0], [0, 255, 255]],
                                radial: client % 2 == 0,
                                spread: Spread::Reflect,
                            },
                        },
                    ),
                ],
            };
            log.push(wire::encode_batch(&batch));
            for command in batch.commands {
                command.apply(&mut doc, client, &mut dirty);
            }
        }
        let apply = start.elapsed();
        let start = Instant::now();
        for &id in &dirty {
            std::hint::black_box(doc.composite(id));
        }
        let composite = start.elapsed();
        let start = Instant::now();
        for client in 1..=128u64 {
            doc.undo(client, false, &mut dirty);
            doc.undo(client, true, &mut dirty);
        }
        let undo_redo = start.elapsed();
        assert_eq!(doc.color(300, 400), [128, 0, 0]);
        let start = Instant::now();
        let archive = ArchiveMeter::default()
            .measure(log.iter().map(Vec::as_slice))
            .unwrap();
        let sizes = prepare(&mut doc, archive).unwrap();
        let prep = start.elapsed();
        let mut total = 0;
        for (part, capacity) in sizes.iter().enumerate() {
            total += encode_part(
                1,
                &doc,
                log.iter().map(Vec::as_slice),
                log.len(),
                part,
                *capacity,
            )
            .unwrap()
            .len();
        }
        assert_eq!(sizes.iter().sum::<usize>(), total);
        println!(
            "gradient: apply={apply:?} composite={composite:?} undo_redo={undo_redo:?} prepare={prep:?} bytes={total}"
        );
    }

    #[test]
    fn gradient_checkpoint_keeps_tile_recipes_and_preserves_undo_after_paint() {
        use crate::raster::{Gradient, Spread};
        let command = Command::Raster(
            0,
            Raster::Gradient {
                rect: Rect {
                    x: 0,
                    y: 0,
                    w: SIDE,
                    h: SIDE,
                },
                gradient: Gradient {
                    start: (0, 0),
                    end: (300, 400),
                    colors: [[0, 0, 0], [255, 0, 0]],
                    radial: true,
                    spread: Spread::Pad,
                },
            },
        );
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        command.apply(&mut doc, 1, &mut dirty);
        let batches = [wire::encode_batch(&sync(0, vec![command]).batches[0])];
        let archive = ArchiveMeter::default()
            .measure(batches.iter().map(Vec::as_slice))
            .unwrap();
        let sizes = prepare(&mut doc, archive).unwrap();
        assert!(sizes.iter().sum::<usize>() < 64 * 1024);
        let packet = |part| {
            encode_part(
                73,
                &doc,
                batches.iter().map(Vec::as_slice),
                1,
                part,
                sizes[part],
            )
            .unwrap()
        };
        let mut incoming = Incoming::start(&packet(0)).unwrap();
        incoming.push(&packet(1)).unwrap();
        let mut joined = Replica::new(2);
        incoming.install(&mut joined, &mut dirty).unwrap();
        let drawing = &mut joined.drawing;
        assert_eq!(drawing.color(150, 200), [128, 0, 0]);
        drawing.point(
            1,
            0,
            Brush::default(),
            Sample {
                x: 150.5,
                y: 200.5,
                pressure: 1.,
            },
            &mut dirty,
        );
        drawing.end(1);
        assert_eq!(drawing.color(150, 200), [0; 3]);
        drawing.undo(1, false, &mut dirty);
        assert_eq!(drawing.color(150, 200), [128, 0, 0]);
        drawing.undo(1, false, &mut dirty);
        assert_eq!(drawing.color(150, 200), [255; 3]);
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
        let history_bytes = ArchiveMeter::default()
            .measure(batches.iter().map(AsRef::as_ref))
            .unwrap();
        let sizes = prepare(&mut live.drawing, history_bytes).unwrap();
        let packets: Vec<_> = sizes
            .iter()
            .enumerate()
            .map(|(part, &capacity)| {
                encode_part(
                    live.epoch,
                    &live.drawing,
                    batches.iter().map(AsRef::as_ref),
                    batches.len(),
                    part,
                    capacity,
                )
                .unwrap()
            })
            .collect();
        assert_eq!(packets.iter().map(Vec::len).collect::<Vec<_>>(), sizes);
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
