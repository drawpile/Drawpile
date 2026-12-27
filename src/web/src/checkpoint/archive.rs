// SPDX-License-Identifier: GPL-3.0-or-later
//! The pre-checkpoint log is needed only when exporting a project. Compress it
//! in bounded pages directly into the outgoing packet. Keep headers in order
//! and group the bytes of x, y and pressure into twelve separate planes.
use super::{MAX_BYTES, wire};
use crate::columns::Predictor;
use std::collections::HashMap;
use wire::SAMPLE_BYTES;

const PAGE: usize = 128 * 1024;
// Signalled outside the compressed block so older readers reject the
// checkpoint immediately instead of accepting an unreadable project log.
const REFERENCES: u32 = 1 << 31;
const COORDINATES: u32 = 1 << 30;
const LINEAR: u32 = REFERENCES | COORDINATES;
const PREDICTED: u32 = LINEAR | (1 << 29);
const COMPACT: u32 = PREDICTED | (1 << 28);
mod headers;

// Predictor state belongs to a single archive block. Only the author's
// own preceding points contribute, regardless of interleaved edits.
#[derive(Default)]
struct Coordinates(HashMap<u64, Predictor>);

impl Coordinates {
    fn transform<const DECODE: bool>(&mut self, author: u64, points: &mut [u8], adaptive: bool) {
        let predictor = self.0.entry(author).or_default();
        for point in points.chunks_exact_mut(SAMPLE_BYTES) {
            predictor.transform::<DECODE>(point, adaptive);
        }
    }
}

/// A sealed group of original wire batches. The server can retain the
/// compressed bytes once and pass them straight through to a checkpoint.
/// Only cursors reading individual batches need to expand them again.
pub struct ArchiveBlock {
    encoded: Box<[u8]>,
    count: usize,
}

impl ArchiveBlock {
    pub const MAX_RAW: usize = PAGE;

    pub fn seal<'a>(batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone) -> Option<Self> {
        let count = batches.len();
        if count == 0 || count > PAGE / 19 {
            return None;
        }
        let mut total = 0;
        for b in batches.clone() {
            if b.len() < 17 || b.len() > u16::MAX as usize {
                return None;
            }
            total += b.len() + 2;
            if total > PAGE {
                return None;
            }
        }
        let mut encoded = Vec::new();
        encode(batches, &mut encoded)?;
        Some(Self {
            encoded: encoded.into_boxed_slice(),
            count,
        })
    }

    pub fn bytes(&self) -> &[u8] {
        &self.encoded
    }

    pub fn count(&self) -> usize {
        self.count
    }

    pub fn visit(&self, mut consume: impl FnMut(&[u8])) -> Option<()> {
        let mut input = self.bytes();
        let mut remaining = self.count;
        read_wire_page(&mut input, &mut remaining, |bytes| {
            consume(bytes);
            Some(())
        })?;
        (input.is_empty() && remaining == 0).then_some(())
    }
}

pub(crate) fn encode<'a>(
    batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone,
    out: &mut Vec<u8>,
) -> Option<()> {
    encode_pages(batches, |block, _, _, flag| {
        out.extend((block.len() as u32 | flag).to_le_bytes());
        out.extend_from_slice(block);
        (out.len() <= MAX_BYTES).then_some(())
    })
}

// Page boundaries depend only on the immutable prefix. Count sealed pages
// once and remeasure just the last page together with the new batches.
#[derive(Default, Clone, Copy)]
pub struct ArchiveMeter {
    first: usize,
    bytes: usize,
}

impl ArchiveMeter {
    pub fn first(&self) -> usize {
        self.first
    }

    pub fn measure<'a>(
        &mut self,
        batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone,
    ) -> Option<usize> {
        let mut total = self.bytes;
        encode_pages(batches, |block, count, last, _| {
            total = total.checked_add(4 + block.len())?;
            if !last {
                self.first += count;
                self.bytes = total;
            }
            (total <= MAX_BYTES).then_some(())
        })?;
        Some(total)
    }
}

fn encode_pages<'a>(
    batches: impl ExactSizeIterator<Item = &'a [u8]> + Clone,
    mut emit: impl FnMut(&[u8], usize, bool, u32) -> Option<()>,
) -> Option<()> {
    let capacity = if batches.len() <= wire::REPLAY_LIMIT {
        batches
            .clone()
            .map(|b| b.len() + 2)
            .sum::<usize>()
            .min(PAGE)
    } else {
        PAGE
    };
    let mut raw = Vec::with_capacity(capacity + 4);
    let mut samples = Vec::with_capacity(capacity);
    let mut batches = batches.peekable();
    while batches.len() != 0 {
        let start = batches.len();
        let original = batches.clone();
        raw.clear();
        samples.clear();
        while let Some(&batch) = batches.peek() {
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
            batches.next();
        }
        // Short replay frames retain their original representation.
        let count = start - batches.len();
        let references = count > wire::REPLAY_LIMIT && headers::predict(&mut raw)?;
        if references {
            let mut coordinates = Coordinates::default();
            let mut points = samples.as_mut_slice();
            for batch in original.take(count) {
                let n = wire::sample_tail(batch[16]);
                if n != 0 {
                    let (current, rest) = points.split_at_mut_checked(n)?;
                    coordinates.transform::<false>(
                        u64::from_le_bytes(*batch.first_chunk()?),
                        current,
                        true,
                    );
                    points = rest;
                }
            }
        }
        let split = raw.len() as u32;
        for byte in 0..SAMPLE_BYTES {
            raw.extend(samples.chunks_exact(SAMPLE_BYTES).map(|p| p[byte]));
        }
        raw.extend(split.to_le_bytes());
        let mut block = lz4_flex::block::compress_prepend_size(&raw);
        let mut flag = if references { PREDICTED } else { 0 };
        // Repeated straight strokes can be smaller in ordinary LZ4 planes.
        // Compare once at seal time, not for every joining client.
        let start = split as usize;
        let width = samples.len() / SAMPLE_BYTES;
        if references && crate::columns::pack_coordinates(&mut raw[start..start + width * 8]) {
            let packed = lz4_flex::block::compress_prepend_size(&raw);
            if packed.len() < block.len() {
                flag = COMPACT;
                block = packed;
            }
        }
        emit(&block, count, batches.len() == 0, flag)?;
    }
    Some(())
}

fn page_header(bytes: &[u8]) -> Option<(usize, u32)> {
    let (len, _) = bytes.split_first_chunk::<4>()?;
    let len = u32::from_le_bytes(*len);
    let flags = len & COMPACT;
    if !matches!(flags, 0 | REFERENCES | LINEAR | PREDICTED | COMPACT) {
        return None;
    }
    Some(((len & !COMPACT) as usize, flags))
}

fn page(bytes: &[u8]) -> Option<(&[u8], &[u8], u32)> {
    let (len, flags) = page_header(bytes)?;
    let (block, rest) = bytes[4..].split_at_checked(len)?;
    Some((block, rest, flags))
}

// A network catch-up frame contains exactly one bounded archive page.
pub(crate) fn replay(bytes: &[u8], count: usize) -> Option<Vec<crate::session::Batch>> {
    let (block, rest, 0) = page(bytes)? else {
        return None;
    };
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

#[derive(Clone)]
pub(crate) struct Archive {
    count: usize,
    compressed: crate::sealed::SealedBytes,
}

impl Archive {
    #[cfg(test)]
    pub(crate) fn parse(count: usize, bytes: &[u8]) -> Option<Self> {
        Self::from_owned(count, bytes.to_vec())
    }

    pub(crate) fn from_owned(count: usize, compressed: Vec<u8>) -> Option<Self> {
        Self::from_buffer(count, compressed.into())
    }

    pub(crate) fn from_buffer(
        count: usize,
        compressed: crate::sealed::SealedBytes,
    ) -> Option<Self> {
        if count == 0 || count > wire::MAX_BATCHES || compressed.len() > MAX_BYTES {
            return None;
        }
        let mut offset = 0;
        let mut size = 0usize;
        let mut pages = 0;
        while offset < compressed.len() {
            // Validate framing and decompressed limits without staging the
            // archive in linear memory. The page reader verifies the payload.
            let head = compressed.range(offset..(offset + 8).min(compressed.len()));
            let (stored, _) = page_header(&head)?;
            let len = u32::from_le_bytes(head[4..].try_into().ok()?) as usize;
            if stored < 4
                || stored > lz4_flex::block::get_maximum_output_size(PAGE + 4) + 4
                || stored > compressed.len() - offset - 4
            {
                return None;
            }
            if !(19 + 4..=PAGE + 4).contains(&len) {
                return None;
            }
            size = size.checked_add(len - 4)?;
            // Only the current page is ever expanded. Validate the total
            // against the same history budget as a room before any replay.
            pages += 1;
            if size > wire::MAX_LOG_BYTES || pages > count {
                return None;
            }
            offset += stored + 4;
        }
        if count > size / 19 {
            return None;
        }
        Some(Self { count, compressed })
    }

    pub(crate) fn parts(&self) -> (usize, &crate::sealed::SealedBytes) {
        (self.count, &self.compressed)
    }

    pub(crate) fn next_page(
        &self,
        left: &mut usize,
        batches: &mut usize,
    ) -> Option<Vec<crate::session::Batch>> {
        let start = self.compressed.len().checked_sub(*left)?;
        if *left < 8 {
            return None;
        }
        let (stored, _) = page_header(&self.compressed.range(start..start + 4))?;
        let len = stored + 4;
        if len > *left {
            return None;
        }
        let data = self.compressed.range(start..start + len);
        let mut pending = data.as_ref();
        let result = Self::read_page(&mut pending, batches)?;
        if !pending.is_empty() {
            return None;
        }
        *left -= len;
        Some(result)
    }

    pub(crate) fn write<S: serde::ser::SerializeSeq>(&self, seq: &mut S) -> Result<(), S::Error> {
        use serde::ser::Error;
        let mut left = self.compressed.len();
        let mut remaining = self.count;
        while left != 0 {
            let batches = self
                .next_page(&mut left, &mut remaining)
                .ok_or_else(|| S::Error::custom("invalid archive page"))?;
            for batch in batches {
                for command in batch.commands {
                    seq.serialize_element(&(batch.client, command))?;
                }
            }
        }
        if remaining != 0 {
            return Err(S::Error::custom("incomplete archive"));
        }
        Ok(())
    }

    // Archive::from_owned checks every decompressed size in advance.
    pub(crate) fn read_page(
        input: &mut &[u8],
        remaining: &mut usize,
    ) -> Option<Vec<crate::session::Batch>> {
        let mut batches = Vec::new();
        read_wire_page(input, remaining, |bytes| {
            batches.push(wire::decode_batch(bytes)?);
            Some(())
        })?;
        Some(batches)
    }
}

fn read_wire_page(
    input: &mut &[u8],
    remaining: &mut usize,
    mut consume: impl FnMut(&[u8]) -> Option<()>,
) -> Option<()> {
    let (block, next, flags) = page(input)?;
    let (size, _) = lz4_flex::block::uncompressed_size(block).ok()?;
    if size > PAGE + 4 {
        return None;
    }
    let mut raw = lz4_flex::block::decompress_size_prepended(block).ok()?;
    if flags & REFERENCES != 0 {
        let (data, split) = raw.split_last_chunk_mut::<4>()?;
        let (headers, samples) = data.split_at_mut_checked(u32::from_le_bytes(*split) as usize)?;
        headers::restore(headers)?;
        if flags == COMPACT {
            let width = samples.len() / SAMPLE_BYTES;
            crate::columns::unpack_coordinates(&mut samples[..width * 8])?;
        }
    }
    let mut reader = PageReader::new(&raw)?;
    let mut buf = Vec::new();
    let mut coordinates = Coordinates::default();
    while !reader.headers.is_empty() {
        *remaining = remaining.checked_sub(1)?;
        reader.read(&mut buf)?;
        if flags & COORDINATES != 0 {
            let n = wire::sample_tail(buf[16]);
            if n != 0 {
                let start = buf.len().checked_sub(n)?;
                let author = u64::from_le_bytes(*buf.first_chunk()?);
                coordinates.transform::<true>(author, &mut buf[start..], flags != LINEAR);
            }
        }
        consume(&buf)?;
    }
    *input = next;
    (reader.index == reader.width).then_some(())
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
    fn reject_unknown_prediction_flags_and_oversized_compressed_pages() {
        for flags in [0, REFERENCES, LINEAR, PREDICTED, COMPACT] {
            assert_eq!(page_header(&(flags | 42).to_le_bytes()), Some((42, flags)));
        }
        for flags in [COORDINATES, 1 << 29, REFERENCES | (1 << 29), 1 << 28] {
            assert!(page_header(&flags.to_le_bytes()).is_none());
        }
        let mut bytes = vec![0; PAGE * 2 + 4];
        bytes[..4].copy_from_slice(&((PAGE * 2) as u32).to_le_bytes());
        bytes[4..8].copy_from_slice(&23u32.to_le_bytes());
        assert!(Archive::from_owned(1, bytes).is_none());
    }

    #[test]
    fn paged_history_can_reach_the_room_budget_but_not_exceed_it() {
        let point = Command::LayerPoint(
            1,
            Brush::default(),
            Sample {
                x: 1.5,
                y: 2.75,
                pressure: 0.5,
            },
        );
        let batches: Vec<_> = (1..=128)
            .map(|id| {
                wire::encode_batch(&Batch {
                    client: 1,
                    id,
                    commands: vec![point.clone(); 64],
                })
            })
            .collect();
        let block = ArchiveBlock::seal(batches.iter().map(Vec::as_slice)).unwrap();
        let raw = batches.iter().map(|b| b.len() + 2).sum::<usize>();
        let pages = wire::MAX_LOG_BYTES / raw;
        assert!(pages * raw > MAX_BYTES);
        // Repeat one real page so the regression test does not need a
        // 128 MiB fixture or a separate slow server process.
        let bytes = block.bytes().repeat(pages);
        let count = block.count() * pages;
        assert!(Archive::parse(pages - 1, &bytes).is_none());
        assert!(Archive::parse(wire::MAX_BATCHES + 1, &bytes).is_none());
        let archive = Archive::from_owned(count, bytes).unwrap();
        let data = archive.parts().1.read();
        let mut last = &data[(pages - 1) * block.bytes().len()..];
        let mut left = block.count();
        let decoded = Archive::read_page(&mut last, &mut left).unwrap();
        assert_eq!(
            wire::encode_batch(decoded.last().unwrap()),
            *batches.last().unwrap()
        );
        assert!(last.is_empty() && left == 0);
        let mut over = archive.compressed.read().into_owned();
        over.extend_from_slice(block.bytes());
        assert!(Archive::from_owned(count + block.count(), over).is_none());
    }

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
            batches.push(wire::encode_batch(&Batch {
                client,
                id: 1 + id / 37,
                commands,
            }));
        }
        let mut encoded = Vec::new();
        encode(batches.iter().map(Vec::as_slice), &mut encoded).unwrap();
        let mut meter = ArchiveMeter::default();
        for end in [1, 37, 1024, 1900, 3401, batches.len()] {
            let mut full = Vec::new();
            encode(batches[..end].iter().map(Vec::as_slice), &mut full).unwrap();
            let first = meter.first();
            assert_eq!(
                meter.measure(batches[first..end].iter().map(Vec::as_slice)),
                Some(full.len())
            );
            assert!(meter.first() >= first && meter.first() < end);
        }
        assert!(meter.first() > 0);
        assert!(matches!(page(&encoded).unwrap().2, PREDICTED | COMPACT));
        let mut cursor = encoded.as_slice();
        let mut remaining = batches.len();
        while !cursor.is_empty() {
            let start = batches.len() - remaining;
            let decoded = Archive::read_page(&mut cursor, &mut remaining).unwrap();
            for (original, batch) in batches[start..].iter().zip(decoded) {
                assert_eq!(original, &wire::encode_batch(&batch));
            }
        }
        assert_eq!(remaining, 0);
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
    fn restores_reference_only_pages_and_rejects_unknown_combinations() {
        // A previous DPR3 page reused the first header but left coordinates
        // absolute. Build the two runs without invoking the current encoder.
        let mut expected = Vec::new();
        let mut headers = Vec::new();
        let mut samples = Vec::new();
        for id in 1..=2 {
            let batch = Batch {
                client: 45,
                id,
                commands: vec![Command::LayerPoint(
                    12,
                    Brush::default(),
                    Sample {
                        x: 32.5 + id as f32,
                        y: -0.,
                        pressure: 0.25,
                    },
                )],
            };
            let wire = wire::encode_batch(&batch);
            headers.extend((wire.len() as u16).to_le_bytes());
            headers.extend(&wire[..33]);
            samples.push(*wire[33..].first_chunk::<SAMPLE_BYTES>().unwrap());
            expected.push(wire);
        }
        assert!(headers::predict(&mut headers).unwrap());
        let split = headers.len() as u32;
        crate::columns::planes(&mut headers, &samples);
        headers.extend(split.to_le_bytes());
        let block = lz4_flex::block::compress_prepend_size(&headers);
        let mut payload = (block.len() as u32 | REFERENCES).to_le_bytes().to_vec();
        payload.extend_from_slice(&block);
        let mut input = payload.as_slice();
        let mut count = 2;
        let restored = Archive::read_page(&mut input, &mut count).unwrap();
        assert_eq!(
            restored.iter().map(wire::encode_batch).collect::<Vec<_>>(),
            expected
        );
        assert!(input.is_empty() && count == 0);
        payload[..4].copy_from_slice(&(block.len() as u32 | COORDINATES).to_le_bytes());
        assert!(Archive::parse(2, &payload).is_none());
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
