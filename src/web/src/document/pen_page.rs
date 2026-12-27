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
pub(super) const TAG: &[u8] = b"INK4";
const PAGE: usize = MarkLog::PAGE_SIZE;
const ADAPTIVE: u8 = 1 << 7;
const RUNS: usize = PAGE / 4;
const HEADER: usize = 38; // flags/count, client, stroke, brush, prior sample
const POINT: usize = 20; // sample, spacing, first/last tiles
const END: u16 = 1 << 15;
const CONTINUED: u16 = 1 << 14;

fn bits(p: Sample) -> [u32; 3] {
    [p.x.to_bits(), p.y.to_bits(), p.pressure.to_bits()]
}

// Most segments stay inside the tiles containing their two endpoints,
// possibly extending one tile to either side. Code four small residuals
// in one byte. The other planes then contain long runs of zeroes for LZ4.
fn tiles(previous: Option<Sample>, sample: Sample) -> [u8; 4] {
    let prior = previous.unwrap_or(sample);
    let tile = |p: f32| (p / TILE as f32) as u8;
    let (x, y) = (tile(sample.x), tile(sample.y));
    let (px, py) = (tile(prior.x), tile(prior.y));
    [x.min(px), y.min(py), x.max(px), y.max(py)]
}

fn encode_bounds(estimate: [u8; 4], s: Segment) -> [u8; 4] {
    let bounds = [s.first.0, s.first.1, s.last.0, s.last.1];
    if s.first.0 == 255 {
        return [255, 0, 0, 0];
    }
    let mut code = 0;
    for (i, value) in bounds.into_iter().enumerate() {
        let digit = match value.wrapping_sub(estimate[i]) {
            0 => 0,
            1 => 1,
            255 => 2,
            _ => return [192 + bounds[0], bounds[1], bounds[2], bounds[3]],
        };
        code |= digit << (2 * i);
    }
    [code, 0, 0, 0]
}

fn decode_bounds(mut estimate: [u8; 4], code: [u8; 4]) -> Option<[u8; 4]> {
    match code[0] {
        255 if code[1..] == [0; 3] => Some([255, 255, 0, 0]),
        192..=223 => Some([code[0] - 192, code[1], code[2], code[3]]),
        0..=170 if code[1..] == [0; 3] => {
            for (i, value) in estimate.iter_mut().enumerate() {
                *value = match (code[0] >> (2 * i)) & 3 {
                    0 => *value,
                    1 => value.checked_add(1)?,
                    2 => value.checked_sub(1)?,
                    _ => return None,
                };
            }
            Some(estimate)
        }
        _ => None,
    }
}

// For small brushes each dab advances by one pixel. Mirror the f32
// additions in Drawing::draw (adding N at once can round differently).
// Keep prediction work bounded on long jumps. The residual always carries
// the exact original bits, including after a page or brush change.
fn next_spacing(brush: Brush, previous: Option<Sample>, sample: Sample, mut spacing: f32) -> u32 {
    if brush.diameter > 20. {
        return 0;
    }
    let Some(from) = previous else {
        return 1f32.to_bits();
    };
    let dx = sample.x - from.x;
    let dy = sample.y - from.y;
    let distance = (dx * dx + dy * dy).sqrt();
    if distance > 16. {
        return 0;
    }
    while spacing <= distance {
        spacing += 1.;
    }
    (spacing - distance).to_bits()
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
        let mut predicted = 0;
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
                    let residual = spacing.to_bits() ^ predicted;
                    let bounds = encode_bounds(tiles(previous, sample), s);
                    bincode::serialize_into(&mut point[..], &(sample, residual, bounds)).ok()?;
                    predicted = next_spacing(brush, previous, sample, spacing);
                    predictor.transform::<false>(&mut point, true);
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
    raw.push(headers.len() as u8 | ADAPTIVE);
    planes(&mut raw, &headers);
    let offset = raw.len();
    planes(&mut raw, &points);
    // Values 65..127 indicate 1..63 runs with packed XY planes.
    if headers.len() < RUNS
        && crate::columns::pack_coordinates(&mut raw[offset..offset + points.len() * 8])
    {
        raw[0] += RUNS as u8;
    }
    let mut encoded = TAG.to_vec();
    encoded.extend(block::compress_prepend_size(&raw));
    Some(encoded)
}

pub(super) fn unpack(bytes: &[u8]) -> Option<Vec<Mark>> {
    let mut marks = Vec::with_capacity(PAGE);
    visit(bytes, |mark| {
        marks.push(mark);
        Some(())
    })?;
    Some(marks)
}

pub(super) fn visit(bytes: &[u8], mut emit: impl FnMut(Mark) -> Option<()>) -> Option<()> {
    let (size, _) = block::uncompressed_size(bytes).ok()?;
    if size > 1 + RUNS * HEADER + PAGE * POINT {
        return None;
    }
    let mut raw = block::decompress_size_prepended(bytes).ok()?;
    if size != raw.len() {
        return None;
    }
    let (flags, data) = raw.split_first_mut()?;
    let n = *flags;
    let adaptive = n & ADAPTIVE != 0;
    let n = (n & !ADAPTIVE) as usize;
    let compact = n > RUNS;
    let n = if compact { n - RUNS } else { n };
    if n == 0 || (compact && !adaptive) {
        return None;
    }
    let (headers, points) = data.split_at_mut_checked(n * HEADER)?;
    if !points.len().is_multiple_of(POINT) {
        return None;
    }
    let width = points.len() / POINT;
    if compact {
        crate::columns::unpack_coordinates(&mut points[..width * 8])?;
    }
    let mut entries = 0;
    let mut predictor = Predictor::default();
    let mut pos = 0;
    for i in 0..n {
        let (tag, client, stroke, brush, seed): (u16, u64, u64, Brush, Sample) =
            bincode::deserialize(&row::<HEADER>(headers, i)).ok()?;
        let count = (tag & !(END | CONTINUED)) as usize;
        let end = tag & END != 0;
        if (count == 0 && tag != END)
            || pos + count > width
            || entries + count + usize::from(end) > PAGE
            || !Command::Point(brush, seed).valid()
        {
            return None;
        }
        entries += count + usize::from(end);
        let mut previous = (tag & CONTINUED != 0).then_some(seed);
        let mut predicted = 0;
        for j in pos..pos + count {
            let mut point = row::<POINT>(points, j);
            predictor.transform::<true>(&mut point, adaptive);
            let (sample, residual, bounds): (Sample, u32, [u8; 4]) =
                bincode::deserialize(&point).ok()?;
            let [x, y, right, bottom] = decode_bounds(tiles(previous, sample), bounds)?;
            let spacing = f32::from_bits(residual ^ predicted);
            if previous.is_none() && residual != 0 {
                return None;
            }
            let segment = Segment {
                pen: previous.map(|p| (p, spacing)),
                first: (x, y),
                last: (right, bottom),
            };
            if !valid(brush, sample, segment) {
                return None;
            }
            predicted = next_spacing(brush, previous, sample, spacing);
            emit(Mark {
                client,
                stroke,
                kind: MarkKind::Point(brush, sample, segment),
            })?;
            previous = Some(sample);
        }
        pos += count;
        if end {
            emit(Mark {
                client,
                stroke,
                kind: MarkKind::End,
            })?;
        }
    }
    (entries == PAGE && pos == width).then_some(())
}

#[cfg(test)]
mod tests {
    use super::super::sealed_marks;
    use super::*;

    #[test]
    fn tile_codes_cover_small_large_and_empty_segments_and_reject_malformed_data() {
        for estimate in [[0; 4], [4, 7, 4, 8], [31; 4], [32; 4]] {
            for x in 0..32 {
                for y in 0..32 {
                    for end in [(x, y), (31, 31)] {
                        let bounds = Segment {
                            first: (x, y),
                            last: end,
                            pen: None,
                        };
                        let code = encode_bounds(estimate, bounds);
                        assert_eq!(decode_bounds(estimate, code), Some([x, y, end.0, end.1]));
                    }
                }
            }
            assert_eq!(
                decode_bounds(estimate, [255, 0, 0, 0]),
                Some([255, 255, 0, 0])
            );
            for code in [[3, 0, 0, 0], [224, 0, 0, 0], [0, 0, 1, 0], [255, 1, 0, 0]] {
                assert!(decode_bounds(estimate, code).is_none());
            }
        }
        assert!(decode_bounds([0; 4], [2, 0, 0, 0]).is_none());
    }

    #[test]
    #[ignore = "measure encoded undo pages from the 128-writer sketch fixture"]
    fn sketch_page_bytes() {
        let mut total = 0;
        for writer in 0..128u32 {
            let mut drawing = crate::drawing::Drawing::default();
            let client = 1 + u64::from(writer);
            let brush = Brush {
                diameter: (4 + writer % 8) as f32,
                color: [71, 53, 17].map(|n| ((writer * n) % 255) as u8),
                erase: false,
            };
            let mut marks = Vec::with_capacity(PAGE);
            for i in 0..PAGE * 4 {
                let line = i / 31;
                let t = i % 31;
                let kind = if t == 30 {
                    drawing.end_stroke(client);
                    MarkKind::End
                } else {
                    let phase = line as f64 * 0.73 + f64::from(writer);
                    let sample = Sample {
                        x: (f64::from(writer % 16 * 128 + 64)
                            + 54. * (t as f64 / 11. + phase).sin())
                            as f32,
                        y: (f64::from(writer / 16 * 256 + 128)
                            + 110. * (t as f64 / 19. - phase).cos())
                            as f32,
                        pressure: (0.4 + (t % 6) as f64 / 10.) as f32,
                    };
                    let mut s = Segment {
                        pen: drawing.pen(client),
                        first: (255, 255),
                        last: (0, 0),
                    };
                    drawing.draw(client, brush, sample, |id| s.record(id));
                    MarkKind::Point(brush, sample, s)
                };
                marks.push(Mark {
                    client,
                    stroke: 1 + line as u64,
                    kind,
                });
                if marks.len() == PAGE {
                    let bytes = pack(&marks).unwrap();
                    total += bytes.len();
                    let back = sealed_marks::decode(&bytes).unwrap();
                    assert_eq!(
                        bincode::serialize(&back).unwrap(),
                        bincode::serialize(&marks).unwrap()
                    );
                    marks.clear();
                }
            }
        }
        println!("512 sketch pages, {total} bytes");
    }

    #[test]
    fn predicts_the_dab_state_only_for_short_fine_brush_segments() {
        let mut brush = Brush {
            diameter: 20.,
            ..Brush::default()
        };
        let start = Sample {
            x: 1.,
            y: 2.,
            pressure: 0.1,
        };
        let mut drawing = crate::drawing::Drawing::default();
        for delta in [0., 0.025, 1.75, 4., 0., 16., 2.25, 2.5, 8.5] {
            let prior = drawing.pen(1);
            let mut sample = prior.map_or(start, |p| p.0);
            sample.x += delta;
            sample.pressure = 1. - sample.pressure;
            let predicted =
                next_spacing(brush, prior.map(|p| p.0), sample, prior.map_or(0., |p| p.1));
            drawing.draw(1, brush, sample, |_| {});
            assert_eq!(predicted, drawing.pen(1).unwrap().1.to_bits());
        }
        let end = Sample { x: 18., ..start };
        assert_eq!(next_spacing(brush, Some(start), end, 0.25), 0);
        brush.diameter = 21.;
        assert_eq!(next_spacing(brush, Some(start), start, 0.25), 0);
    }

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
