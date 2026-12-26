// SPDX-License-Identifier: GPL-3.0-or-later
//! Replay a long layer history when no recent brush boundary is available.
//! Compare the same example on the parent and current revisions.
use drawpile_web::{
    document::Document,
    drawing::{Brush, Sample},
};
use std::{collections::BTreeSet, hint::black_box, time::Instant};

fn main() {
    for tiles in [1, 64] {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        // A non-owner in the standalone document model disables the optional
        // recent boundary, as after restoring a layer from a checkpoint.
        for i in 0..1200 {
            let tile = i * tiles / 1200;
            let brush = Brush {
                color: [(i * 17) as u8, (i * 5) as u8, 192],
                ..Brush::default()
            };
            for t in 0..30 {
                doc.point(
                    1,
                    0,
                    brush,
                    Sample {
                        x: ((tile % 8) * 64 + 7 + t) as f32,
                        y: ((tile / 8) * 64 + 6 + i % 52) as f32,
                        pressure: 0.65,
                    },
                    &mut dirty,
                );
            }
            doc.end(1);
        }
        assert_eq!(dirty.len(), tiles);
        let last = ((tiles as u32 - 1) % 8, (tiles as u32 - 1) / 8);
        let before = doc.composite(last).unwrap();
        let mut times = [0; 9];
        let mut undone = 0;
        for us in &mut times {
            dirty.clear();
            let start = Instant::now();
            black_box(&mut doc).undo(1, false, &mut dirty);
            *us = start.elapsed().as_micros();
            assert_eq!(dirty, BTreeSet::from([last]));
            undone = crc32fast::hash(&doc.composite(last).unwrap());
            assert_ne!(undone, crc32fast::hash(&before));
            doc.undo(1, true, &mut dirty);
            assert_eq!(before, doc.composite(last).unwrap());
        }
        times.sort_unstable();
        println!(
            "tiles={tiles} undo={undone:08x} redo={:08x} median={} us",
            crc32fast::hash(&before),
            times[4]
        );
    }
}
