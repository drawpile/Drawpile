// SPDX-License-Identifier: GPL-3.0-or-later
//! The pre-checkpoint log is needed only when exporting a project. Compress it
//! in bounded pages directly into the outgoing packet. Keep headers in order
//! and group the bytes of x, y and pressure into twelve separate planes.
use super::{MAX_BYTES, wire};
use std::sync::Arc;
use wire::SAMPLE_BYTES;

const PAGE: usize = 128 * 1024;

pub(crate) fn encode(mut batches: &[Arc<[u8]>], out: &mut Vec<u8>) -> Option<()> {
    let capacity = if batches.len() <= wire::REPLAY_LIMIT {
        batches.iter().map(|b| b.len() + 2).sum::<usize>().min(PAGE)
    } else {
        PAGE
    };
    let mut raw = Vec::with_capacity(capacity + 4);
    let mut samples = Vec::with_capacity(capacity);
    while !batches.is_empty() {
        raw.clear();
        samples.clear();
        while let Some((batch, rest)) = batches.split_first() {
            let len = u16::try_from(batch.len()).ok()?;
            // A u16-sized batch always fits into an empty page.
            if raw.len() + samples.len() + batch.len() + 2 > PAGE {
                break;
            }
            let n = wire::sample_tail(*batch.get(16)?);
            let head = batch.len().checked_sub(n)?;
            if head < 17 {
                return None;
            }
            raw.extend(len.to_le_bytes());
            raw.extend_from_slice(&batch[..head]);
            samples.extend_from_slice(&batch[head..]);
            batches = rest;
        }
        let split = raw.len() as u32;
        for byte in 0..SAMPLE_BYTES {
            raw.extend(samples.chunks_exact(SAMPLE_BYTES).map(|p| p[byte]));
        }
        raw.extend(split.to_le_bytes());
        let block = lz4_flex::block::compress_prepend_size(&raw);
        out.extend((block.len() as u32).to_le_bytes());
        out.extend_from_slice(&block);
        if out.len() > MAX_BYTES {
            return None;
        }
    }
    Some(())
}

fn page(bytes: &[u8]) -> Option<(&[u8], &[u8])> {
    let (len, data) = bytes.split_first_chunk::<4>()?;
    data.split_at_checked(u32::from_le_bytes(*len) as usize)
}

// A network catch-up frame contains exactly one bounded archive page.
pub(crate) fn replay(bytes: &[u8], count: usize) -> Option<Vec<crate::session::Batch>> {
    let (block, rest) = page(bytes)?;
    if !rest.is_empty() || count == 0 || count > wire::REPLAY_LIMIT {
        return None;
    }
    let (len, _) = lz4_flex::block::uncompressed_size(block).ok()?;
    if !(count * 19 + 4..=wire::REPLAY_BYTES + 4).contains(&len) {
        return None;
    }
    let raw = lz4_flex::block::decompress_size_prepended(block).ok()?;
    let mut reader = PageReader::new(&raw)?;
    let mut batches = Vec::with_capacity(count);
    let mut buf = Vec::new();
    for _ in 0..count {
        reader.read(&mut buf)?;
        if *buf.get(16)? == 0 {
            return None;
        }
        batches.push(wire::decode_batch(&buf)?);
    }
    (reader.index == reader.width && reader.headers.is_empty()).then_some(batches)
}

pub(crate) struct Archive {
    count: usize,
    compressed: Vec<u8>,
}

impl Archive {
    pub(crate) fn parse(count: usize, bytes: &[u8]) -> Option<Self> {
        let mut remaining = bytes;
        let mut size = 0usize;
        while !remaining.is_empty() {
            let (block, next) = page(remaining)?;
            let (len, _) = lz4_flex::block::uncompressed_size(block).ok()?;
            if !(19 + 4..=PAGE + 4).contains(&len) {
                return None;
            }
            size = size.checked_add(len - 4)?;
            if size > MAX_BYTES {
                return None;
            }
            remaining = next;
        }
        if count == 0 || count > size / 19 {
            return None;
        }
        Some(Self {
            count,
            compressed: bytes.to_vec(),
        })
    }

    pub(crate) fn parts(&self) -> (usize, &[u8]) {
        (self.count, &self.compressed)
    }

    pub(crate) fn write<S: serde::ser::SerializeSeq>(&self, seq: &mut S) -> Result<(), S::Error> {
        self.visit(|batch| {
            for command in batch.commands {
                seq.serialize_element(&(batch.client, command))?;
            }
            Ok(())
        })
    }

    pub(crate) fn visit<E: serde::ser::Error>(
        &self,
        mut accept: impl FnMut(crate::session::Batch) -> Result<(), E>,
    ) -> Result<(), E> {
        let mut remaining = self.compressed.as_slice();
        let mut count = self.count;
        let mut batch = Vec::new();
        while !remaining.is_empty() {
            let (block, next) = page(remaining).ok_or_else(|| E::custom("missing archive page"))?;
            let raw = lz4_flex::block::decompress_size_prepended(block).map_err(E::custom)?;
            let mut reader =
                PageReader::new(&raw).ok_or_else(|| E::custom("invalid archive page"))?;
            while !reader.headers.is_empty() {
                count = count
                    .checked_sub(1)
                    .ok_or_else(|| E::custom("extra archived batch"))?;
                reader
                    .read(&mut batch)
                    .ok_or_else(|| E::custom("truncated archived batch"))?;
                let entry = wire::decode_batch(&batch)
                    .ok_or_else(|| E::custom("invalid archived batch"))?;
                accept(entry)?;
            }
            if reader.index != reader.width {
                return Err(E::custom("unexpected archived samples"));
            }
            remaining = next;
        }
        if count != 0 {
            return Err(E::custom("incomplete archive"));
        }
        Ok(())
    }
}

struct PageReader<'a> {
    headers: &'a [u8],
    planes: &'a [u8],
    width: usize,
    index: usize,
}

impl<'a> PageReader<'a> {
    fn new(raw: &'a [u8]) -> Option<Self> {
        let (data, split) = raw.split_last_chunk::<4>()?;
        let (headers, planes) = data.split_at_checked(u32::from_le_bytes(*split) as usize)?;
        if headers.len() < 19 || !planes.len().is_multiple_of(SAMPLE_BYTES) {
            return None;
        }
        Some(Self {
            headers,
            planes,
            width: planes.len() / SAMPLE_BYTES,
            index: 0,
        })
    }

    fn read(&mut self, buf: &mut Vec<u8>) -> Option<()> {
        let (len, data) = self.headers.split_first_chunk::<2>()?;
        let n = wire::sample_tail(*data.get(16)?);
        let header = (u16::from_le_bytes(*len) as usize).checked_sub(n)?;
        if header < 17 {
            return None;
        }
        let (head, rest) = data.split_at_checked(header)?;
        let end = self.index + n / SAMPLE_BYTES;
        if end > self.width {
            return None;
        }
        buf.clear();
        buf.extend_from_slice(head);
        for i in self.index..end {
            for plane in self.planes.chunks_exact(self.width) {
                buf.push(plane[i]);
            }
        }
        self.index = end;
        self.headers = rest;
        Some(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        drawing::{Brush, Sample},
        session::{Batch, Command},
    };
    use serde::ser::Serializer;

    #[test]
    fn pages_preserve_mixed_edits_end_only_and_exact_samples() {
        let mut batches = Vec::new();
        let mut expected = Vec::new();
        for id in 1..=3500 {
            let client = 1 + id % 37;
            let point = Command::LayerPoint(
                client,
                Brush::default(),
                Sample {
                    x: (id % 2011) as f32 + 0.875,
                    y: -0.,
                    pressure: 0.375,
                },
            );
            let commands = match id % 7 {
                0 => vec![Command::End],
                1 => vec![Command::Undo, Command::Rename(client, "名前".into())],
                _ => vec![point; 6],
            };
            expected.extend(commands.iter().cloned().map(|cmd| (client, cmd)));
            batches.push(Arc::from(wire::encode_batch(&Batch {
                client,
                id,
                commands,
            })));
        }
        let mut encoded = Vec::new();
        encode(&batches, &mut encoded).unwrap();
        assert!(!page(&encoded).unwrap().1.is_empty());
        assert!(Archive::parse(batches.len(), &encoded[..encoded.len() - 1]).is_none());
        let archive = Archive::parse(batches.len(), &encoded).unwrap();
        let mut actual = Vec::new();
        let mut ser = serde_json::Serializer::new(&mut actual);
        let mut seq = ser.serialize_seq(None).unwrap();
        archive.write(&mut seq).unwrap();
        serde::ser::SerializeSeq::end(seq).unwrap();
        assert_eq!(actual, serde_json::to_vec(&expected).unwrap());
    }

    #[test]
    fn rejects_oversized_pages_bad_splits_and_missing_samples() {
        let mut oversized = 4u32.to_le_bytes().to_vec();
        oversized.extend(u32::MAX.to_le_bytes());
        assert!(Archive::parse(1, &oversized).is_none());
        assert!(PageReader::new(&[255; 24]).is_none());
        let mut raw = vec![0; 19];
        raw[..2].copy_from_slice(&45u16.to_le_bytes());
        raw[18] = 1;
        raw.extend(19u32.to_le_bytes());
        assert!(
            PageReader::new(&raw)
                .unwrap()
                .read(&mut Vec::new())
                .is_none()
        );
    }
}
