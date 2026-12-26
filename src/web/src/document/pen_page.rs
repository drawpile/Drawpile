// SPDX-License-Identifier: GPL-3.0-or-later
//! A continuous pen run already contains the previous sample in the preceding
//! row. Keep the initial sample for runs crossing pages and save the exact
//! fractional distance to the next dab and affected tile bounds for each row.
use super::{Brush, Mark, MarkKind, MarkLog, SIDE, Sample, Segment, TILE};
use crate::{
    columns::{Predictor, planes, row},
    session::Command,
};
use lz4_flex::block;

// Impossible as the little-endian uncompressed length of a legacy page.
pub(super) const TAG: &[u8] = b"INK2";
const PAGE: usize = MarkLog::PAGE_SIZE;
const RUNS: usize = PAGE / 4;
const HEADER: usize = 38; // flags/count, client, stroke, brush, prior sample
const POINT: usize = 20; // sample, spacing, first/last tiles
const END: u16 = 1 << 15;
const CONTINUED: u16 = 1 << 14;

fn bits(p: Sample) -> [u32; 3] {
    [p.x.to_bits(), p.y.to_bits(), p.pressure.to_bits()]
}

fn valid(brush: Brush, sample: Sample, s: Segment) -> bool {
    let Segment { first, last, pen } = s;
    let limit = (SIDE / TILE) as u8;
    Command::Point(brush, sample).valid()
        && pen.is_none_or(|(_, spacing)| (0.0..=128.).contains(&spacing))
        && ((first == (255, 255) && last == (0, 0))
            || (first.0 <= last.0 && first.1 <= last.1 && last.0 < limit && last.1 < limit))
}

pub(super) fn pack(mut marks: &[Mark]) -> Option<Vec<u8>> {
    if marks.len() != PAGE {
        return None;
    }
    let mut headers = Vec::new();
    let mut points = Vec::with_capacity(PAGE);
    // Each undo page must remain decodable in isolation.
    let mut predictor = Predictor::default();
    while let Some(first) = marks.first() {
        if headers.len() >= RUNS {
            return None;
        }
        let (client, stroke) = (first.client, first.stroke);
        let (brush, initial) = match first.kind {
            MarkKind::Point(b, _, s) => (b, s.pen.map(|p| p.0)),
            MarkKind::End => (Brush::default(), None),
            _ => return None,
        };
        let mut previous = initial;
        if initial.is_some_and(|p| !Command::Point(brush, p).valid()) {
            return None;
        }
        let mut tag = if initial.is_some() { CONTINUED } else { 0 };
        while let Some((m, rest)) = marks.split_first() {
            if (client, stroke) != (m.client, m.stroke) {
                break;
            }
            match m.kind {
                MarkKind::Point(b, sample, s)
                    if b.diameter.to_bits() == brush.diameter.to_bits()
                        && b.erase == brush.erase
                        && b.color == brush.color
                        && s.pen.map(|p| bits(p.0)) == previous.map(bits) =>
                {
                    if !valid(brush, sample, s) {
                        return None;
                    }
                    let spacing = s.pen.map_or(0., |p| p.1);
                    let mut point = [0u8; POINT];
                    bincode::serialize_into(&mut point[..], &(sample, spacing, s.first, s.last))
                        .ok()?;
                    predictor.transform::<false>(&mut point);
                    points.push(point);
                    previous = Some(sample);
                    tag += 1;
                    marks = rest;
                }
                MarkKind::End => {
                    tag |= END;
                    marks = rest;
                    break;
                }
                _ => break,
            }
        }
        let mut header = [0u8; HEADER];
        let seed = initial.unwrap_or(Sample {
            x: 0.,
            y: 0.,
            pressure: 0.,
        });
        bincode::serialize_into(&mut header[..], &(tag, client, stroke, brush, seed)).ok()?;
        headers.push(header);
    }
    let mut raw = Vec::with_capacity(1 + headers.len() * HEADER + points.len() * POINT);
    raw.push(headers.len() as u8);
    planes(&mut raw, &headers);
    planes(&mut raw, &points);
    let mut encoded = TAG.to_vec();
    encoded.extend(block::compress_prepend_size(&raw));
    Some(encoded)
}

pub(super) fn unpack(bytes: &[u8]) -> Option<Vec<Mark>> {
    let (size, _) = block::uncompressed_size(bytes).ok()?;
    if size > 1 + RUNS * HEADER + PAGE * POINT {
        return None;
    }
    let raw = block::decompress_size_prepended(bytes).ok()?;
    let (&n, data) = raw.split_first()?;
    let n = n as usize;
    if n == 0 || n > RUNS || size != raw.len() {
        return None;
    }
    let (headers, points) = data.split_at_checked(n * HEADER)?;
    if !points.len().is_multiple_of(POINT) {
        return None;
    }
    let width = points.len() / POINT;
    let mut marks = Vec::with_capacity(PAGE);
    let mut predictor = Predictor::default();
    let mut pos = 0;
    for i in 0..n {
        let (tag, client, stroke, brush, seed): (u16, u64, u64, Brush, Sample) =
            bincode::deserialize(&row::<HEADER>(headers, i)).ok()?;
        let count = (tag & !(END | CONTINUED)) as usize;
        let end = tag & END != 0;
        if (count == 0 && tag != END)
            || pos + count > width
            || marks.len() + count + usize::from(end) > PAGE
            || !Command::Point(brush, seed).valid()
        {
            return None;
        }
        let mut previous = (tag & CONTINUED != 0).then_some(seed);
        for j in pos..pos + count {
            let mut point = row::<POINT>(points, j);
            predictor.transform::<true>(&mut point);
            let (sample, spacing, first, last): (Sample, f32, (u8, u8), (u8, u8)) =
                bincode::deserialize(&point).ok()?;
            let segment = Segment {
                pen: previous.map(|p| (p, spacing)),
                first,
                last,
            };
            if !valid(brush, sample, segment) {
                return None;
            }
            marks.push(Mark {
                client,
                stroke,
                kind: MarkKind::Point(brush, sample, segment),
            });
            previous = Some(sample);
        }
        pos += count;
        if end {
            marks.push(Mark {
                client,
                stroke,
                kind: MarkKind::End,
            });
        }
    }
    (marks.len() == PAGE && pos == width).then_some(marks)
}

#[cfg(test)]
mod tests {
    use super::super::sealed_marks;
    use super::*;

    #[test]
    fn legacy_pages_and_fragmented_strokes_keep_the_general_codec() {
        let mut marks = vec![
            Mark {
                client: 1,
                stroke: 1,
                kind: MarkKind::End
            };
            PAGE
        ];
        assert!(pack(&marks).is_none());
        let legacy = crate::columns::pack::<_, PAGE>(&marks).unwrap();
        assert_eq!(sealed_marks::encode(&marks).unwrap(), legacy);
        assert_eq!(sealed_marks::decode(&legacy).unwrap().len(), PAGE);

        let sample = Sample {
            x: 0.,
            y: 2.,
            pressure: 0.8,
        };
        let mut segment = Segment {
            pen: None,
            first: (255, 255),
            last: (0, 0),
        };
        for m in &mut marks {
            m.kind = MarkKind::Point(Brush::default(), sample, segment);
            segment.pen = Some((sample, 0.5));
        }
        let packed = sealed_marks::encode(&marks).unwrap();
        assert!(packed.starts_with(TAG));
        let legacy = crate::columns::pack::<_, PAGE>(&marks).unwrap();
        assert_eq!(
            bincode::serialize(&sealed_marks::decode(&packed).unwrap()).unwrap(),
            bincode::serialize(&sealed_marks::decode(&legacy).unwrap()).unwrap()
        );
        if let MarkKind::Point(_, _, s) = &mut marks[3].kind {
            s.first = (5, 5);
        }
        assert!(pack(&marks).is_none());
    }

    #[test]
    fn preserves_continuations_brush_changes_discontinuities_and_end_only() {
        let mut marks = Vec::new();
        let mut pen = Some((
            Sample {
                x: 1.,
                y: -0.,
                pressure: 0.25,
            },
            0.75,
        ));
        for i in 0..PAGE {
            let kind = if i % 40 >= 38 {
                pen = None;
                MarkKind::End
            } else {
                let brush = Brush {
                    erase: i % 19 == 0,
                    ..Brush::default()
                };
                let sample = Sample {
                    x: i as f32,
                    y: -0.,
                    pressure: f32::from_bits(i as u32),
                };
                if i == 14 {
                    pen.as_mut().unwrap().0.y = 0.;
                }
                let segment = Segment {
                    pen,
                    first: (1, 2),
                    last: (2, 3),
                };
                pen = Some((sample, 0.123456));
                MarkKind::Point(brush, sample, segment)
            };
            marks.push(Mark {
                client: u64::MAX,
                stroke: (i / 40) as u64,
                kind,
            });
        }
        let packed = pack(&marks).unwrap();
        let data = packed.strip_prefix(TAG).unwrap();
        let decoded = unpack(data).unwrap();
        assert_eq!(
            bincode::serialize(&decoded).unwrap(),
            bincode::serialize(&marks).unwrap()
        );
        assert!(unpack(&u32::MAX.to_le_bytes()).is_none());
        let mut raw = block::decompress_size_prepended(data).unwrap();
        raw[1] = 255;
        assert!(unpack(&block::compress_prepend_size(&raw)).is_none());
        raw[0] = 0;
        assert!(unpack(&block::compress_prepend_size(&raw)).is_none());
    }
}
