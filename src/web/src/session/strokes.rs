// SPDX-License-Identifier: GPL-3.0-or-later
//! Save one brush header per contiguous run of points on the same layer.
//! Transpose the header and sample bytes separately to preserve all float bits
//! while allowing LZ4 to match similar coordinates and repeating brush values.
use super::{Brush, Command, ProjectLog, Sample};
use crate::columns::{planes, row};
use bincode::Options;
use lz4_flex::block;
use std::collections::HashMap;

const PAGE: usize = ProjectLog::PAGE;
const HEADER: usize = 26; // count/end flag, client, layer, brush
const SAMPLE: usize = 12;
const END: u16 = 1 << 15;
const LITERAL: u16 = 1 << 14;
const MAX_EDITS: usize = 32;
type Style = [u8; HEADER - 2];

// A slot identifies an exact (author, layer, brush) byte string. The FIFO
// only advances for literals on tag-3 pages. Mixed/legacy pages leave it
// alone so switching codecs never requires replaying a drawing to save it.
#[derive(Default, Clone)]
pub(super) struct Writers {
    index: HashMap<Style, u8>,
    slots: Vec<(Style, Predictor)>,
    next: u8,
}

impl Writers {
    fn insert(&mut self, style: Style) -> u8 {
        let slot = self.next;
        self.next = slot.wrapping_add(1);
        let entry = (style, Predictor::default());
        if let Some(old) = self.slots.get_mut(slot as usize) {
            self.index.remove(&old.0);
            *old = entry;
        } else {
            self.slots.push(entry);
        }
        self.index.insert(style, slot);
        slot
    }
}

// Predict the next coordinate in IEEE bit space using the last step.
// Modulo arithmetic and zigzag coding are reversible even for -0 and
// subnormal inputs. Leave the pressure bytes in their original planes.
#[derive(Default, Clone)]
struct Predictor {
    last: [u32; 2],
    step: [u32; 2],
}

impl Predictor {
    fn transform<const DECODE: bool>(&mut self, sample: &mut [u8; SAMPLE]) {
        for (i, bytes) in sample[..8].chunks_exact_mut(4).enumerate() {
            let input = u32::from_le_bytes(bytes.try_into().unwrap());
            let predicted = self.last[i].wrapping_add(self.step[i]);
            let (original, output) = if DECODE {
                let diff = (input >> 1) ^ (0u32.wrapping_sub(input & 1));
                let value = predicted.wrapping_add(diff);
                (value, value)
            } else {
                let diff = input.wrapping_sub(predicted);
                (input, (diff << 1) ^ ((diff as i32 >> 31) as u32))
            };
            self.step[i] = original.wrapping_sub(self.last[i]);
            self.last[i] = original;
            bytes.copy_from_slice(&output.to_le_bytes());
        }
    }
}

struct Runs {
    headers: Vec<[u8; HEADER]>,
    samples: Vec<[u8; SAMPLE]>,
    edits: Vec<u8>,
}

fn runs(commands: &[(u64, Command)]) -> Option<Runs> {
    if commands.len() != PAGE {
        return None;
    }
    let mut headers = Vec::new();
    let mut samples = Vec::with_capacity(PAGE);
    let mut edits = Vec::new();
    let mut edit_count = 0;
    let mut rest = commands;
    while let Some((client, cmd)) = rest.first() {
        // Use the general column codec for fragmented pages.
        if headers.len() >= PAGE / 2 {
            return None;
        }
        let (layer, brush) = match *cmd {
            Command::LayerPoint(layer, brush, _) => (layer, brush),
            Command::End => (0, Brush::default()),
            _ => {
                // A lone Undo, layer change or transform must not force a
                // whole page of unrelated pen runs into the generic codec.
                edit_count += 1;
                if edit_count > MAX_EDITS {
                    return None;
                }
                let start = edits.len();
                bincode::serialize_into(&mut edits, &(client, cmd)).ok()?;
                let mut header = [0; HEADER];
                header[2] = (edits.len() - start).try_into().ok()?;
                headers.push(header);
                rest = &rest[1..];
                continue;
            }
        };
        let mut count = 0u16;
        while let Some((id, op)) = rest.first() {
            if id != client {
                break;
            }
            match *op {
                Command::LayerPoint(l, b, sample)
                    if l == layer
                        && b.color == brush.color
                        && b.diameter.to_bits() == brush.diameter.to_bits()
                        && b.erase == brush.erase =>
                {
                    let mut bytes = [0; SAMPLE];
                    bincode::serialize_into(&mut bytes[..], &sample).ok()?;
                    samples.push(bytes);
                    count += 1;
                    rest = &rest[1..];
                }
                Command::End => {
                    count |= END;
                    rest = &rest[1..];
                    break;
                }
                _ => break,
            }
        }
        let mut header = [0; HEADER];
        bincode::serialize_into(&mut header[..], &(count, client, layer, brush)).ok()?;
        headers.push(header);
    }
    Some(Runs {
        headers,
        samples,
        edits,
    })
}

pub(super) fn pack(commands: &[(u64, Command)], writers: &mut Writers) -> Option<Vec<u8>> {
    // Finish all fallible work before changing the dictionary.
    let Runs {
        headers,
        mut samples,
        edits,
    } = runs(commands)?;
    let mut tags = Vec::with_capacity(headers.len());
    let mut literals = Vec::new();
    let mut pos = 0;
    for header in headers {
        let mut tag = u16::from_le_bytes([header[0], header[1]]);
        if tag == 0 {
            tags.push([0, 0, header[2]]);
            continue;
        }
        let count = (tag & !END) as usize;
        let style: Style = header[2..].try_into().unwrap();
        let slot = match writers.index.get(&style) {
            Some(&slot) => slot,
            None => {
                tag |= LITERAL;
                literals.push(style);
                writers.insert(style)
            }
        };
        let [lo, hi] = tag.to_le_bytes();
        tags.push([lo, hi, slot]);
        let predictor = &mut writers.slots[slot as usize].1;
        for sample in &mut samples[pos..pos + count] {
            predictor.transform::<false>(sample);
        }
        pos += count;
    }
    let mut raw = Vec::with_capacity(
        4 + tags.len() * 3 + literals.len() * (HEADER - 2) + edits.len() + samples.len() * SAMPLE,
    );
    raw.extend((tags.len() as u16).to_le_bytes());
    raw.extend((literals.len() as u16).to_le_bytes());
    planes(&mut raw, &tags);
    planes(&mut raw, &literals);
    raw.extend_from_slice(&edits);
    planes(&mut raw, &samples);
    Some(block::compress_prepend_size(&raw))
}

pub(super) fn unpack_predicted(data: &[u8], writers: &mut Writers) -> Option<Vec<(u64, Command)>> {
    let (len, _) = block::uncompressed_size(data).ok()?;
    if len > 4 + PAGE / 2 * (HEADER + 1) + MAX_EDITS * 255 + PAGE * SAMPLE {
        return None;
    }
    let raw = block::decompress_size_prepended(data).ok()?;
    let (prefix, data) = raw.split_first_chunk::<4>()?;
    let n = u16::from_le_bytes([prefix[0], prefix[1]]) as usize;
    let styles = u16::from_le_bytes([prefix[2], prefix[3]]) as usize;
    if n == 0 || n > PAGE / 2 || styles > n || raw.len() != len {
        return None;
    }
    let (tags, data) = data.split_at_checked(n * 3)?;
    let (literals, data) = data.split_at_checked(styles * (HEADER - 2))?;
    let mut edit_count = 0;
    let mut edit_bytes = 0;
    for i in 0..n {
        if let [0, 0, size] = row::<3>(tags, i) {
            edit_count += 1;
            if edit_count > MAX_EDITS || size == 0 {
                return None;
            }
            edit_bytes += size as usize;
        }
    }
    let (mut edits, points) = data.split_at_checked(edit_bytes)?;
    let mut next = 0;
    let mut decoded = Decoder::new(points)?;
    for i in 0..n {
        let [lo, hi, slot] = row::<3>(tags, i);
        let tag = u16::from_le_bytes([lo, hi]);
        if tag == 0 {
            let (bytes, remaining) = edits.split_at_checked(slot as usize)?;
            edits = remaining;
            let entry = bincode::DefaultOptions::new()
                .with_fixint_encoding()
                .with_limit(bytes.len() as u64)
                .reject_trailing_bytes()
                .deserialize(bytes)
                .ok()?;
            if decoded.result.len() >= PAGE {
                return None;
            }
            decoded.result.push(entry);
            continue;
        }
        if tag & LITERAL != 0 {
            if next >= styles || slot != writers.next {
                return None;
            }
            let style = row::<{ HEADER - 2 }>(literals, next);
            if writers.index.contains_key(&style) {
                return None;
            }
            writers.insert(style);
            next += 1;
        }
        let (style, pred) = writers.slots.get_mut(slot as usize)?;
        let (client, layer, brush) = bincode::deserialize(style).ok()?;
        decoded.expand((tag & !LITERAL, client, layer, brush), Some(pred))?;
    }
    if next != styles {
        return None;
    }
    decoded.finish()
}

pub(super) fn unpack(data: &[u8]) -> Option<Vec<(u64, Command)>> {
    let (len, _) = block::uncompressed_size(data).ok()?;
    if len > 2 + PAGE / 2 * HEADER + PAGE * SAMPLE {
        return None;
    }
    let raw = block::decompress_size_prepended(data).ok()?;
    let (n, data) = raw.split_first_chunk::<2>()?;
    let n = u16::from_le_bytes(*n) as usize;
    if n == 0 || n > PAGE / 2 {
        return None;
    }
    let (headers, points) = data.split_at_checked(n * HEADER)?;
    let mut decoded = Decoder::new(points)?;
    for i in 0..n {
        decoded.expand(bincode::deserialize(&row::<HEADER>(headers, i)).ok()?, None)?;
    }
    decoded.finish()
}

struct Decoder<'a> {
    points: &'a [u8],
    pos: usize,
    result: Vec<(u64, Command)>,
}

impl<'a> Decoder<'a> {
    fn new(points: &'a [u8]) -> Option<Self> {
        if !points.len().is_multiple_of(SAMPLE) || points.len() > PAGE * SAMPLE {
            return None;
        }
        Some(Self {
            points,
            pos: 0,
            result: Vec::with_capacity(PAGE),
        })
    }

    fn expand(
        &mut self,
        (tag, client, layer, brush): (u16, u64, u64, Brush),
        mut predictor: Option<&mut Predictor>,
    ) -> Option<()> {
        let count = (tag & !END) as usize;
        let end = tag & END != 0;
        if tag == 0
            || self.pos + count > self.points.len() / SAMPLE
            || self.result.len() + count + usize::from(end) > PAGE
        {
            return None;
        }
        for j in self.pos..self.pos + count {
            let mut bytes = row::<SAMPLE>(self.points, j);
            if let Some(pred) = predictor.as_mut() {
                pred.transform::<true>(&mut bytes);
            }
            let point: Sample = bincode::deserialize(&bytes).ok()?;
            self.result
                .push((client, Command::LayerPoint(layer, brush, point)));
        }
        self.pos += count;
        if end {
            self.result.push((client, Command::End));
        }
        Some(())
    }

    fn finish(self) -> Option<Vec<(u64, Command)>> {
        (self.pos * SAMPLE == self.points.len() && self.result.len() == PAGE).then_some(self.result)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn predicted_pages_require_exact_slots_and_retain_fifo_order_after_eviction() {
        let mut encoder = Writers::default();
        let mut decoder = Writers::default();
        for base in [0, 0, 128, 256, 128, 0] {
            let entries: Vec<_> = (0..PAGE)
                .map(|i| {
                    let author = base + (i / 8) as u64;
                    let sample = Sample {
                        x: f32::from_bits((author as u32) << 5 | i as u32),
                        y: if i % 5 == 0 { -0. } else { 0.5 },
                        pressure: 0.5,
                    };
                    (
                        author,
                        Command::LayerPoint(author, Brush::default(), sample),
                    )
                })
                .collect();
            let data = pack(&entries, &mut encoder).unwrap();
            let raw = block::decompress_size_prepended(&data).unwrap();
            if raw[2..4] == [0, 0] {
                assert!(unpack_predicted(&data, &mut Writers::default()).is_none());
            } else {
                let mut invalid = raw.clone();
                invalid[4 + 2 * 128] ^= 1;
                assert!(
                    unpack_predicted(
                        &block::compress_prepend_size(&invalid),
                        &mut decoder.clone()
                    )
                    .is_none()
                );
            }
            for len in [0, 3, 4, 4 + 3 * 128, raw.len() - 1] {
                assert!(
                    unpack_predicted(
                        &block::compress_prepend_size(&raw[..len]),
                        &mut decoder.clone()
                    )
                    .is_none()
                );
            }
            let decoded = unpack_predicted(&data, &mut decoder).unwrap();
            assert_eq!(
                bincode::serialize(&entries).unwrap(),
                bincode::serialize(&decoded).unwrap()
            );
            assert_eq!(encoder.index, decoder.index);
            assert!(encoder.index.len() <= 256);
        }
    }

    #[test]
    fn strokes_preserve_authors_brush_changes_end_only_and_float_bits() {
        let mut entries = Vec::new();
        for i in 0..PAGE {
            let brush = Brush {
                erase: i % 32 < 16,
                diameter: 1. + (i / 100) as f32,
                ..Brush::default()
            };
            let sample = Sample {
                x: -0.,
                y: i as f32 + 0.25,
                pressure: f32::from_bits(i as u32),
            };
            let cmd = if i % 29 < 2 {
                Command::End
            } else {
                Command::LayerPoint((i / 33) as u64, brush, sample)
            };
            entries.push((u64::MAX - (i / 6) as u64, cmd));
        }
        let Runs {
            headers, samples, ..
        } = runs(&entries).unwrap();
        let mut legacy = (headers.len() as u16).to_le_bytes().to_vec();
        planes(&mut legacy, &headers);
        planes(&mut legacy, &samples);
        let data = block::compress_prepend_size(&legacy);
        let decoded = unpack(&data).unwrap();
        assert_eq!(
            bincode::serialize(&entries).unwrap(),
            bincode::serialize(&decoded).unwrap()
        );
        let mut encoder = Writers::default();
        let mut decoder = Writers::default();
        for _ in 0..3 {
            let data = pack(&entries, &mut encoder).unwrap();
            let decoded = unpack_predicted(&data, &mut decoder).unwrap();
            assert_eq!(
                bincode::serialize(&entries).unwrap(),
                bincode::serialize(&decoded).unwrap()
            );
            assert!(encoder.slots.len() <= 256);
        }
        entries[99].1 = Command::Undo;
        entries[0].1 = Command::Rename(0, "レイヤー1".to_string());
        entries[PAGE - 1].1 = Command::Redo;
        let mixed = pack(&entries, &mut encoder).unwrap();
        let decoded = unpack_predicted(&mixed, &mut decoder).unwrap();
        assert_eq!(
            bincode::serialize(&entries).unwrap(),
            bincode::serialize(&decoded).unwrap()
        );
        entries[..=MAX_EDITS].fill((1, Command::Undo));
        assert!(pack(&entries, &mut encoder).is_none());
        let mut raw = block::decompress_size_prepended(&data).unwrap();
        raw[2] = 0;
        let n = u16::from_le_bytes([raw[0], raw[1]]) as usize;
        raw[2 + n] = 0;
        assert!(unpack(&block::compress_prepend_size(&raw)).is_none());
        assert!(unpack(&u32::MAX.to_le_bytes()).is_none());
    }
}
