// SPDX-License-Identifier: GPL-3.0-or-later
//! WebSocket frames use little-endian integers and exact f32 samples.
//! A stroke batch carries one layer and brush, followed by up to 64 samples.
use crate::{
    drawing::{Brush, Sample},
    session::{Batch, Command, MAX_COMMANDS, Sync},
};

const END: u8 = 0x80;
const JSON: u8 = 0;

// Inspect a committed batch without allocating or decoding its samples.
// Mixed edits do not have a brush header.
pub fn pen_header(data: &[u8]) -> Option<(u64, bool, bool)> {
    let tag = *data.get(16)?;
    let author = u64::from_le_bytes(*data.first_chunk()?);
    (tag != JSON).then_some((author, tag & !END != 0, tag & END != 0))
}

// Only brush-only batches have a trailing sequence of fixed-size samples.
// This also works on a checkpoint header before the samples are restored.
pub(crate) const SAMPLE_BYTES: usize = 12;
pub(crate) fn sample_tail(tag: u8) -> usize {
    (tag & !END) as usize * SAMPLE_BYTES
}

pub fn encode_batch(batch: &Batch) -> Vec<u8> {
    let mut data = Vec::with_capacity(32 + 12 * batch.commands.len());
    data.extend(batch.client.to_le_bytes());
    data.extend(batch.id.to_le_bytes());
    let mut points = batch.commands.as_slice();
    let end = if let Some((Command::End, rest)) = points.split_last() {
        points = rest;
        END
    } else {
        0
    };
    if points.is_empty() && end != 0 {
        data.push(END);
        return data;
    }
    if let Some(Command::LayerPoint(layer, brush, _)) = points.first()
        && points.iter().all(|cmd| matches!(cmd, Command::LayerPoint(id, b, _)
            if id == layer && b.color == brush.color && b.diameter == brush.diameter && b.erase == brush.erase))
    {
        data.push(end | points.len() as u8);
        data.extend(layer.to_le_bytes());
        data.extend(brush.diameter.to_le_bytes());
        data.extend(brush.color);
        data.push(brush.erase as u8);
        for cmd in points {
            let Command::LayerPoint(_, _, sample) = cmd else { unreachable!() };
            data.extend(sample.x.to_le_bytes());
            data.extend(sample.y.to_le_bytes());
            data.extend(sample.pressure.to_le_bytes());
        }
    } else {
        // Keep the existing command representation for infrequent edits and mixed batches.
        data.push(JSON);
        serde_json::to_writer(&mut data, &batch.commands).unwrap();
    }
    data
}

fn take<const N: usize>(data: &mut &[u8]) -> Option<[u8; N]> {
    let (head, rest) = data.split_first_chunk::<N>()?;
    *data = rest;
    Some(*head)
}

pub fn decode_batch(mut data: &[u8]) -> Option<Batch> {
    let client = u64::from_le_bytes(take(&mut data)?);
    let id = u64::from_le_bytes(take(&mut data)?);
    let [tag] = take(&mut data)?;
    let commands = if tag == JSON {
        serde_json::from_slice(data).ok()?
    } else {
        let count = (tag & !END) as usize;
        let end = tag & END != 0;
        if count + usize::from(end) > MAX_COMMANDS {
            return None;
        }
        let mut commands = Vec::with_capacity(count + usize::from(end));
        if count > 0 {
            let layer = u64::from_le_bytes(take(&mut data)?);
            let brush = Brush {
                diameter: f32::from_le_bytes(take(&mut data)?),
                color: take(&mut data)?,
                erase: match take(&mut data)? {
                    [0] => false,
                    [1] => true,
                    _ => return None,
                },
            };
            for _ in 0..count {
                commands.push(Command::LayerPoint(
                    layer,
                    brush,
                    Sample {
                        x: f32::from_le_bytes(take(&mut data)?),
                        y: f32::from_le_bytes(take(&mut data)?),
                        pressure: f32::from_le_bytes(take(&mut data)?),
                    },
                ));
            }
        }
        if !data.is_empty() {
            return None;
        }
        if end {
            commands.push(Command::End);
        }
        commands
    };
    let batch = Batch {
        client,
        id,
        commands,
    };
    batch.valid().then_some(batch)
}

pub const SYNC_LIMIT: usize = 32;
pub const REPLAY_LIMIT: usize = 192;
pub(crate) const REPLAY_BYTES: usize = 32 * 1024;
const PACKED: u8 = 2;
pub const MAX_BATCHES: usize = 1 << 20;
// Room history counts each wire batch plus its two-byte length. This is
// also the cumulative decode budget of a paged project archive. It is
// never the allocation limit for one page, file or network packet.
pub const MAX_LOG_BYTES: usize = 128 * 1024 * 1024;

// Stop immediately before an edit, instead of discarding a whole page of
// eligible pen input just because it is followed by an undo or transform.
pub fn replay_prefix<'a>(batches: impl Iterator<Item = &'a [u8]>) -> usize {
    let mut bytes = 0;
    batches
        .take(REPLAY_LIMIT)
        .take_while(|b| {
            bytes += b.len() + 2;
            bytes <= REPLAY_BYTES && b.get(16).is_some_and(|tag| *tag != JSON)
        })
        .count()
}

// Leave expensive raster and layer commands in ordinary small frames.
// Only the initial backlog uses this negotiated representation.
pub fn encode_replay<'a>(
    epoch: u64,
    offset: usize,
    batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone,
) -> Option<Vec<u8>> {
    if batches.len() == 0
        || batches.len() > REPLAY_LIMIT
        || offset.checked_add(batches.len())? > MAX_BATCHES
    {
        return None;
    }
    if replay_prefix(batches.clone()) != batches.len() {
        return None;
    }
    let raw = batches.clone().map(|batch| batch.len() + 2).sum::<usize>();
    let mut data = Vec::with_capacity(raw + 15);
    data.extend(epoch.to_le_bytes());
    data.extend((offset as u32).to_le_bytes());
    data.push(PACKED);
    data.extend((batches.len() as u16).to_le_bytes());
    crate::checkpoint::archive::encode(batches, &mut data)?;
    (data.len() < raw + 13).then_some(data)
}

pub fn encode_sync<'a>(
    epoch: u64,
    offset: usize,
    ready: bool,
    batches: impl Iterator<Item = &'a [u8]> + Clone,
) -> Vec<u8> {
    let size = 13 + batches.clone().map(|batch| 2 + batch.len()).sum::<usize>();
    let mut data = Vec::with_capacity(size);
    data.extend(epoch.to_le_bytes());
    data.extend((offset as u32).to_le_bytes());
    data.push(ready as u8);
    for batch in batches {
        data.extend((batch.len() as u16).to_le_bytes());
        data.extend_from_slice(batch);
    }
    data
}

pub fn decode_sync(mut data: &[u8]) -> Option<Sync> {
    let epoch = u64::from_le_bytes(take(&mut data)?);
    let offset = u32::from_le_bytes(take(&mut data)?) as usize;
    let ready = match take(&mut data)? {
        [0] => false,
        [1] => true,
        [PACKED] => {
            let count = u16::from_le_bytes(take(&mut data)?) as usize;
            if data.len() > REPLAY_BYTES || offset.checked_add(count)? > MAX_BATCHES {
                return None;
            }
            return Some(Sync {
                epoch,
                offset,
                ready: false,
                batches: crate::checkpoint::archive::replay(data, count)?,
            });
        }
        _ => return None,
    };
    let mut batches = Vec::new();
    while !data.is_empty() {
        if batches.len() == SYNC_LIMIT {
            return None;
        }
        let len = u16::from_le_bytes(take(&mut data)?) as usize;
        let (batch, rest) = data.split_at_checked(len)?;
        batches.push(decode_batch(batch)?);
        data = rest;
    }
    Some(Sync {
        epoch,
        offset,
        batches,
        ready,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn packed_replay_keeps_order_and_rejects_invalid_lengths() {
        let batches: Vec<std::sync::Arc<[u8]>> = (1..=REPLAY_LIMIT)
            .map(|i| {
                let sample = Sample {
                    x: i as f32 + 0.25,
                    y: 25.,
                    pressure: 0.815,
                };
                let mut commands = vec![Command::LayerPoint(5, Brush::default(), sample); 6];
                if i % 4 == 0 {
                    commands.push(Command::End);
                }
                encode_batch(&Batch {
                    client: 7,
                    id: i as u64,
                    commands,
                })
                .into()
            })
            .collect();
        let frame = encode_replay(4, 987, batches.iter().map(AsRef::as_ref)).unwrap();
        let sync = decode_sync(&frame).unwrap();
        assert_eq!((sync.epoch, sync.offset, sync.ready), (4, 987, false));
        assert_eq!(sync.batches.len(), batches.len());
        for (expected, actual) in batches.iter().zip(&sync.batches) {
            assert_eq!(expected.as_ref(), encode_batch(actual));
        }
        assert!(decode_sync(&frame[..frame.len() - 1]).is_none());
        for count in [0, 1, REPLAY_LIMIT + 1] {
            let mut broken = frame.clone();
            broken[13..15].copy_from_slice(&(count as u16).to_le_bytes());
            assert!(decode_sync(&broken).is_none());
        }
        let mut broken = frame;
        broken[19..23].copy_from_slice(&u32::MAX.to_le_bytes());
        assert!(decode_sync(&broken).is_none());
        let mixed = encode_batch(&Batch {
            client: 1,
            id: 1,
            commands: vec![Command::Undo],
        });
        let mut prefix = batches[..110].to_vec();
        prefix.push(mixed.into());
        assert_eq!(replay_prefix(prefix.iter().map(AsRef::as_ref)), 110);
        assert!(encode_replay(1, 0, prefix.iter().map(AsRef::as_ref)).is_none());
        assert_eq!(replay_prefix(std::iter::once(&[1; REPLAY_BYTES][..])), 0);
    }

    #[test]
    fn exact_strokes_and_mixed_edits_round_trip() {
        let point = Command::LayerPoint(
            u64::MAX,
            Brush {
                erase: true,
                ..Brush::default()
            },
            Sample {
                x: 10.12345,
                y: 100.5,
                pressure: 0.123456,
            },
        );
        let mut batches: Vec<std::sync::Arc<[u8]>> = Vec::new();
        for commands in [
            vec![point.clone(); 64],
            vec![point.clone(), Command::End],
            vec![Command::End],
            vec![Command::Rename(2, "線".into()), point],
        ] {
            let batch = Batch {
                client: u64::MAX,
                id: 7,
                commands,
            };
            let bytes = encode_batch(&batch);
            for len in 0..bytes.len() {
                assert!(decode_batch(&bytes[..len]).is_none());
            }
            let decoded = decode_batch(&bytes).unwrap();
            assert_eq!(
                serde_json::to_vec(&decoded).unwrap(),
                serde_json::to_vec(&batch).unwrap()
            );
            batches.push(bytes.into());
        }
        assert_eq!(batches[0].len(), 33 + 64 * 12);
        let bytes = encode_sync(42, 19, true, batches.iter().map(AsRef::as_ref));
        let sync = decode_sync(&bytes).unwrap();
        assert_eq!(
            (sync.epoch, sync.offset, sync.ready, sync.batches.len()),
            (42, 19, true, 4)
        );
        assert!(decode_sync(&bytes[..bytes.len() - 1]).is_none());
        let mut malformed = batches[0].to_vec();
        malformed[33..37].copy_from_slice(&f32::NAN.to_le_bytes());
        assert!(decode_batch(&malformed).is_none());
    }
}
