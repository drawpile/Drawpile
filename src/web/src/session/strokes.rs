// SPDX-License-Identifier: GPL-3.0-or-later
//! Save one brush header per contiguous run of points on the same layer.
//! Transpose the header and sample bytes separately to preserve all float bits
//! while allowing LZ4 to match similar coordinates and repeating brush values.
use super::{Brush, Command, ProjectLog, Sample};
use lz4_flex::block;

const PAGE: usize = ProjectLog::PAGE;
const HEADER: usize = 26; // count/end flag, client, layer, brush
const SAMPLE: usize = 12;
const END: u16 = 1 << 15;

fn planes<const N: usize>(out: &mut Vec<u8>, rows: &[[u8; N]]) {
    for i in 0..N {
        out.extend(rows.iter().map(|r| r[i]));
    }
}

fn row<const N: usize>(data: &[u8], index: usize) -> [u8; N] {
    let width = data.len() / N;
    std::array::from_fn(|i| data[i * width + index])
}

pub(super) fn pack(commands: &[(u64, Command)]) -> Option<Vec<u8>> {
    if commands.len() != PAGE
        || commands
            .iter()
            .any(|(_, c)| !matches!(c, Command::LayerPoint(..) | Command::End))
    {
        return None;
    }
    let mut headers = Vec::new();
    let mut samples = Vec::with_capacity(PAGE);
    let mut rest = commands;
    while let Some((client, cmd)) = rest.first() {
        // Use the general column codec for fragmented pages.
        if headers.len() >= PAGE / 2 {
            return None;
        }
        let (layer, brush) = match *cmd {
            Command::LayerPoint(layer, brush, _) => (layer, brush),
            Command::End => (0, Brush::default()),
            _ => return None,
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
    let mut raw = Vec::with_capacity(2 + headers.len() * HEADER + samples.len() * SAMPLE);
    raw.extend((headers.len() as u16).to_le_bytes());
    planes(&mut raw, &headers);
    planes(&mut raw, &samples);
    Some(block::compress_prepend_size(&raw))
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
    if !points.len().is_multiple_of(SAMPLE) {
        return None;
    }
    let width = points.len() / SAMPLE;
    let mut pos = 0;
    let mut result = Vec::with_capacity(PAGE);
    for i in 0..n {
        let (tag, client, layer, brush): (u16, u64, u64, Brush) =
            bincode::deserialize(&row::<HEADER>(headers, i)).ok()?;
        let count = (tag & !END) as usize;
        let end = tag & END != 0;
        if tag == 0 || pos + count > width || result.len() + count + usize::from(end) > PAGE {
            return None;
        }
        for j in pos..pos + count {
            let point: Sample = bincode::deserialize(&row::<SAMPLE>(points, j)).ok()?;
            result.push((client, Command::LayerPoint(layer, brush, point)));
        }
        pos += count;
        if end {
            result.push((client, Command::End));
        }
    }
    (pos == width && result.len() == PAGE).then_some(result)
}

#[cfg(test)]
mod tests {
    use super::*;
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
        let data = pack(&entries).unwrap();
        let decoded = unpack(&data).unwrap();
        assert_eq!(
            bincode::serialize(&entries).unwrap(),
            bincode::serialize(&decoded).unwrap()
        );
        entries[99].1 = Command::Undo;
        assert!(pack(&entries).is_none());
        let mut raw = block::decompress_size_prepended(&data).unwrap();
        raw[2] = 0;
        let n = u16::from_le_bytes([raw[0], raw[1]]) as usize;
        raw[2 + n] = 0;
        assert!(unpack(&block::compress_prepend_size(&raw)).is_none());
        assert!(unpack(&u32::MAX.to_le_bytes()).is_none());
    }
}
