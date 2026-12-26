// SPDX-License-Identifier: GPL-3.0-or-later
//! Keep equal byte positions together before compressing a page of strokes.
//! IDs, brush settings and the high bytes of nearby samples repeat, even when
//! each floating point coordinate is different. Never quantize input samples.
use bincode::Options;
use serde::{Serialize, de::DeserializeOwned};

// Predict the next coordinate in IEEE bit space using the last step.
// Modulo arithmetic and zigzag coding are reversible even for -0 and
// subnormal inputs. Leave the pressure bytes in their original planes.
#[derive(Default, Clone)]
pub(crate) struct Predictor {
    last: [u32; 2],
    step: [u32; 2],
}

impl Predictor {
    pub(crate) fn transform<const DECODE: bool>(&mut self, sample: &mut [u8]) {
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

pub(crate) fn planes<const N: usize>(out: &mut Vec<u8>, rows: &[[u8; N]]) {
    for i in 0..N {
        out.extend(rows.iter().map(|r| r[i]));
    }
}

pub(crate) fn row<const N: usize>(data: &[u8], index: usize) -> [u8; N] {
    let width = data.len() / N;
    std::array::from_fn(|i| data[i * width + index])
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
