// SPDX-License-Identifier: GPL-3.0-or-later
//! Keep equal byte positions together before compressing a page of strokes.
//! IDs, brush settings and the high bytes of nearby samples repeat, even when
//! each floating point coordinate is different. Never quantize input samples.
use bincode::Options;
use serde::{Serialize, de::DeserializeOwned};

// Work on the IEEE bit patterns. Predict each axis using the order (2..=5)
// with the smallest absolute residual at the preceding point. Smooth curves
// can have tiny high-order differences, abrupt changes favor lower orders.
// Everything wraps identically on both sides. Old pages always use order 2.
#[derive(Default, Clone)]
pub(crate) struct Predictor {
    axes: [Axis; 2],
}

#[derive(Default, Clone)]
struct Axis {
    differences: [u32; 5],
    extra: u8,
}

impl Predictor {
    pub(crate) fn transform<const DECODE: bool>(&mut self, sample: &mut [u8], adaptive: bool) {
        for (axis, bytes) in self.axes.iter_mut().zip(sample.chunks_exact_mut(4)) {
            let input = u32::from_le_bytes(bytes.try_into().unwrap());
            let order = if adaptive { 2 + axis.extra as usize } else { 2 };
            let predicted = axis.differences[..order]
                .iter()
                .copied()
                .fold(0u32, u32::wrapping_add);
            let (original, output) = if DECODE {
                let diff = (input >> 1) ^ (0u32.wrapping_sub(input & 1));
                let value = predicted.wrapping_add(diff);
                (value, value)
            } else {
                let diff = input.wrapping_sub(predicted);
                (input, (diff << 1) ^ ((diff as i32 >> 31) as u32))
            };
            // Train on reconstructed inputs, including when importing an old
            // project and appending new pages to the same writer dictionary.
            let mut diff = original;
            let mut best = u32::MAX;
            for (index, previous) in axis.differences.iter_mut().enumerate() {
                diff = diff.wrapping_sub(std::mem::replace(previous, diff));
                let error = (diff as i32).unsigned_abs();
                if index > 0 && error < best {
                    best = error;
                    axis.extra = (index - 1) as u8;
                }
            }
            bytes.copy_from_slice(&output.to_le_bytes());
        }
    }
}

pub(crate) fn planes<const N: usize>(out: &mut Vec<u8>, rows: &[[u8; N]]) {
    for i in 0..N {
        out.extend(rows.iter().map(|r| r[i]));
    }
}

pub(crate) fn row<const N: usize>(data: &[u8], index: usize) -> [u8; N] {
    let width = data.len() / N;
    std::array::from_fn(|i| data[i * width + index])
}

// Eight transposed byte planes hold the two zigzag residuals of each
// point. On smooth strokes most fit in five bits. Store four widths per
// control byte and leave the unused suffix zero for LZ4. This keeps every
// existing page bound intact, even for hostile lengths on decode.
const WIDTHS: [usize; 4] = [5, 8, 16, 32];

pub(crate) fn pack_coordinates(planes: &mut [u8]) -> bool {
    let count = planes.len() / 8;
    if count < 32 || !planes.len().is_multiple_of(8) {
        return false;
    }
    // Large, noisy residuals are better left in the ordinary byte planes.
    let small = (0..count)
        .flat_map(|i| [i, i + 4 * count])
        .filter(|&i| {
            planes[i] < 32 && planes[i + count] | planes[i + 2 * count] | planes[i + 3 * count] == 0
        })
        .count();
    if small < count {
        return false;
    }
    let mut packed = vec![0; planes.len()];
    let (codes, payload) = packed.split_at_mut(count.div_ceil(2));
    let mut pos = 0;
    let mut bits = 0u64;
    let mut filled = 0;
    for i in 0..count {
        for axis in 0..2 {
            let value =
                u32::from_le_bytes(std::array::from_fn(|j| planes[(axis * 4 + j) * count + i]));
            let code = match value {
                0..=31 => 0,
                32..=255 => 1,
                256..=65535 => 2,
                _ => 3,
            };
            codes[i / 2] |= (code as u8) << (4 * (i % 2) + 2 * axis);
            bits |= (value as u64) << filled;
            filled += WIDTHS[code];
            while filled >= 8 {
                payload[pos] = bits as u8;
                bits >>= 8;
                filled -= 8;
                pos += 1;
            }
        }
    }
    if filled > 0 {
        payload[pos] = bits as u8;
    }
    planes.copy_from_slice(&packed);
    true
}

pub(crate) fn unpack_coordinates(planes: &mut [u8]) -> Option<()> {
    let count = planes.len() / 8;
    if count < 32 || !planes.len().is_multiple_of(8) {
        return None;
    }
    let (codes, payload) = planes.split_at(count.div_ceil(2));
    if count % 2 != 0 && codes.last()? & 0xf0 != 0 {
        return None;
    }
    let mut output = vec![0; planes.len()];
    let mut pos = 0;
    let mut bits = 0u64;
    let mut filled = 0;
    for i in 0..count {
        for axis in 0..2 {
            let code = (codes[i / 2] >> (4 * (i % 2) + 2 * axis)) & 3;
            let width = WIDTHS[code as usize];
            while filled < width {
                bits |= (*payload.get(pos)? as u64) << filled;
                pos += 1;
                filled += 8;
            }
            let value = (bits & ((1u64 << width) - 1)) as u32;
            for (j, b) in value.to_le_bytes().into_iter().enumerate() {
                output[(axis * 4 + j) * count + i] = b;
            }
            bits >>= width;
            filled -= width;
        }
    }
    if bits != 0 || payload[pos..].iter().any(|&b| b != 0) {
        return None;
    }
    planes.copy_from_slice(&output);
    Some(())
}

pub fn pack<T: Serialize, const N: usize>(entries: &[T]) -> Option<Vec<u8>> {
    if entries.len() != N {
        return None;
    }
    let mut row = Vec::with_capacity(80);
    let mut planes = vec![0u8; N];
    for (index, entry) in entries.iter().enumerate() {
        row.clear();
        bincode::serialize_into(&mut row, entry).ok()?;
        planes[index] = row.len().try_into().ok()?;
        let needed = N * (row.len() + 1);
        if planes.len() < needed {
            planes.resize(needed, 0);
        }
        for (plane, &value) in planes[N..].chunks_exact_mut(N).zip(&row) {
            plane[index] = value;
        }
    }
    Some(lz4_flex::block::compress_prepend_size(&planes))
}

pub fn unpack<T: DeserializeOwned, const N: usize>(data: &[u8]) -> Option<Vec<T>> {
    let (size, _) = lz4_flex::block::uncompressed_size(data).ok()?;
    if !(2 * N..=256 * N).contains(&size) || !size.is_multiple_of(N) {
        return None;
    }
    let planes = lz4_flex::block::decompress_size_prepended(data).ok()?;
    if planes.len() != size {
        return None;
    }
    let (lengths, payload) = planes.split_at(N);
    let mut result = Vec::with_capacity(N);
    let mut row = [0u8; 255];
    for (index, &len) in lengths.iter().enumerate() {
        let len = len as usize;
        let record = &mut row[..len];
        for (byte, plane) in record
            .iter_mut()
            .zip(payload.get(..len * N)?.chunks_exact(N))
        {
            *byte = plane[index];
        }
        let entry = bincode::DefaultOptions::new()
            .with_fixint_encoding()
            .with_limit(len as u64)
            .reject_trailing_bytes()
            .deserialize(record)
            .ok()?;
        result.push(entry);
    }
    Some(result)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn packed_coordinates_keep_every_bit_and_reject_truncation_and_padding() {
        for count in [32, 33, 256, 1024] {
            let mut xy = vec![0; count * 8];
            for i in 0..count {
                xy[i] = (i % 32) as u8;
                let value = [0u32, 31, 32, 255, 256, 65535, 65536, u32::MAX][i % 8];
                for (j, b) in value.to_le_bytes().into_iter().enumerate() {
                    xy[(4 + j) * count + i] = b;
                }
            }
            let original = xy.clone();
            assert!(pack_coordinates(&mut xy));
            let mut corrupt = xy.clone();
            *corrupt.last_mut().unwrap() = 1;
            assert!(unpack_coordinates(&mut corrupt).is_none());
            unpack_coordinates(&mut xy).unwrap();
            assert_eq!(xy, original);
        }
        let mut noisy = vec![255; 256 * 8];
        assert!(!pack_coordinates(&mut noisy));
        assert!(unpack_coordinates(&mut noisy).is_none());
        assert!(unpack_coordinates(&mut noisy[1..]).is_none());
    }

    #[test]
    fn legacy_steps_and_adaptive_curves_share_exact_writer_state() {
        let mut encoder = Predictor::default();
        let mut decoder = Predictor::default();
        let mut last = [0u32; 2];
        let mut step = [0u32; 2];
        for i in 0..4096u32 {
            // Include sign changes, negative zero, subnormals and overflow.
            let coords = [i.wrapping_mul(0x80000001), i.wrapping_pow(4)];
            let mut bytes = [0x7b; 12];
            for (word, value) in bytes.chunks_exact_mut(4).zip(coords) {
                word.copy_from_slice(&value.to_le_bytes());
            }
            let original = bytes;
            let adaptive = i / 256 % 3 != 0;
            encoder.transform::<false>(&mut bytes, adaptive);
            for axis in 0..2 {
                let delta = coords[axis].wrapping_sub(last[axis]);
                if !adaptive {
                    let residual = delta.wrapping_sub(step[axis]);
                    let code = (residual << 1) ^ ((residual as i32 >> 31) as u32);
                    assert_eq!(bytes[4 * axis..4 * axis + 4], code.to_le_bytes());
                }
                last[axis] = coords[axis];
                step[axis] = delta;
            }
            assert_eq!(bytes[8..], original[8..]);
            decoder.transform::<true>(&mut bytes, adaptive);
            assert_eq!(bytes, original);
        }
    }

    #[test]
    fn lossless_floats_lengths_and_corrupt_pages() {
        let rows = vec![
            (99u64, Some(-0.0f32)),
            (u64::MAX, None),
            (0, Some(f32::from_bits(1))),
        ];
        let data = pack::<_, 3>(&rows).unwrap();
        let decoded: Vec<(u64, Option<f32>)> = unpack::<_, 3>(&data).unwrap();
        assert_eq!(
            bincode::serialize(&decoded).unwrap(),
            bincode::serialize(&rows).unwrap()
        );
        assert!(unpack::<u64, 3>(&data).is_none());
        assert!(unpack::<u64, 3>(&[255; 20]).is_none());
        let bad = lz4_flex::block::compress_prepend_size(&[255, 1, 1, 0, 0, 0]);
        assert!(unpack::<u64, 3>(&bad).is_none());
        assert!(pack::<_, 1>(&["x".repeat(256)]).is_none());
    }
}
