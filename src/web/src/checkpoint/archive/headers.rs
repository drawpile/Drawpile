// SPDX-License-Identifier: GPL-3.0-or-later
//! A writer typically sends the same layer and brush for hundreds of batches.
//! Replace a predictable header by a local slot and a run of zeroes for LZ4.
//! Keep its original size so all pre-decompression byte limits still apply.
use super::wire;
use std::collections::HashMap;

// u16 wire length, u64 author, u64 sequence, u8 sample count/end, layer and brush.
const POINT: usize = 35;

fn header_size(data: &[u8]) -> Option<usize> {
    let len = u16::from_le_bytes(*data.first_chunk::<2>()?) as usize;
    let n = wire::sample_tail(*data.get(18)?);
    let size = (len + 2).checked_sub(n)?;
    (size >= 19 && (n == 0 || size == POINT)).then_some(size)
}

fn id(header: &[u8]) -> u64 {
    u64::from_le_bytes(header[10..18].try_into().unwrap())
}

pub(super) fn predict(bytes: &mut [u8]) -> Option<bool> {
    let mut writers = HashMap::<u64, (u16, u64, [u8; 16])>::new();
    let mut next = 0u16;
    let (mut read, mut write) = (0, 0);
    while read < bytes.len() {
        let size = header_size(&bytes[read..])?;
        let head = bytes.get(read..read + size)?;
        if wire::sample_tail(head[18]) != 0 {
            let author = u64::from_le_bytes(head[2..10].try_into().ok()?);
            let seq = id(head);
            let style: [u8; 16] = head[19..].try_into().ok()?;
            if let Some((slot, previous, old)) = writers.get_mut(&author)
                && previous.checked_add(1) == Some(seq)
                && *old == style
            {
                *previous = seq;
                let [lo, hi] = slot.to_le_bytes();
                let marker = [0, 0, lo, hi, head[18]];
                bytes[write..write + 5].copy_from_slice(&marker);
                write += 5;
                read += size;
                continue;
            }
            writers.insert(author, (next, seq, style));
            next = next.checked_add(1)?;
        }
        if read != write {
            bytes.copy_within(read..read + size, write);
        }
        write += size;
        read += size;
    }
    bytes[write..].fill(0);
    Some(write != read)
}

pub(super) fn restore(mut bytes: &mut [u8]) -> Option<()> {
    let mut slots = Vec::<[u8; POINT]>::new();
    // Only the header part of one bounded page needs a temporary copy.
    let input = bytes.to_vec();
    let mut packed = input.as_slice();
    while !bytes.is_empty() {
        if packed.starts_with(&[0, 0]) {
            let (marker, tail) = packed.split_first_chunk::<5>()?;
            let (head, rest) = bytes.split_first_chunk_mut::<POINT>()?;
            let index = u16::from_le_bytes([marker[2], marker[3]]) as usize;
            let tag = marker[4];
            let n = wire::sample_tail(tag);
            if n == 0 {
                return None;
            }
            let source = slots.get_mut(index)?;
            let seq = id(source).checked_add(1)?;
            source[10..18].copy_from_slice(&seq.to_le_bytes());
            *head = *source;
            head[18] = tag;
            head[..2].copy_from_slice(&((POINT - 2 + n) as u16).to_le_bytes());
            bytes = rest;
            packed = tail;
        } else {
            let size = header_size(packed)?;
            let (literal, tail) = packed.split_at_checked(size)?;
            let (head, rest) = bytes.split_at_mut_checked(size)?;
            head.copy_from_slice(literal);
            if wire::sample_tail(head[18]) != 0 {
                slots.push(literal.try_into().ok()?);
            }
            bytes = rest;
            packed = tail;
        }
    }
    packed.iter().all(|&v| v == 0).then_some(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn interleaved_authors_gaps_brush_changes_and_malformed_slots() {
        let mut data = Vec::new();
        for i in 0u64..1000 {
            let n = 1 + (i % 8) as u8;
            data.extend((33 + n as u16 * 12).to_le_bytes());
            data.extend((i % 23).to_le_bytes());
            data.extend((i / 23 + i / 250).to_le_bytes());
            data.push(if i % 3 == 0 { n | 128 } else { n });
            data.extend([1 + (i / 200) as u8; 16]);
        }
        let expected = data.clone();
        assert_eq!(predict(&mut data), Some(true));
        assert!(restore(&mut data[23 * POINT..24 * POINT]).is_none());
        let mut short = data[..24 * POINT - 1].to_vec();
        assert!(restore(&mut short).is_none());
        restore(&mut data).unwrap();
        assert_eq!(data, expected);
    }
}
