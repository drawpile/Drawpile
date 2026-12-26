// SPDX-License-Identifier: GPL-3.0-or-later
//! WebSocket frames use little-endian integers and exact f32 samples.
//! A stroke batch carries one layer and brush, followed by up to 64 samples.
use crate::{
    drawing::{Brush, Sample},
    session::{Batch, Command, MAX_COMMANDS, Sync},
};

const END: u8 = 0x80;
const JSON: u8 = 0;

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
pub const MAX_BATCHES: usize = 1 << 20;

pub fn encode_sync(
    epoch: u64,
    offset: usize,
    ready: bool,
    batches: &[std::sync::Arc<[u8]>],
) -> Vec<u8> {
    let size = 13 + batches.iter().map(|batch| 2 + batch.len()).sum::<usize>();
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
        let bytes = encode_sync(42, 19, true, &batches);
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
