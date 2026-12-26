// SPDX-License-Identifier: GPL-3.0-or-later
//! Cost of repainting a single contested 64px tile after a layer change.
//! Keep the modes common to older revisions for A/B runs.
use drawpile_web::{
    document::{Blend, Document, LayerChange},
    drawing::{Brush, Sample},
};
use std::{collections::BTreeSet, hint::black_box, time::Instant};

fn main() {
    for (name, diameter) in [("sparse", 5.), ("dense", 76.)] {
        let mut doc = Document::default();
        let mut dirty = BTreeSet::new();
        for id in 1..=128 {
            doc.add(id);
            doc.point(
                id,
                id,
                Brush {
                    diameter,
                    color: [id as u8, (id * 89) as u8, (id * 47) as u8],
                    erase: false,
                },
                Sample {
                    x: (id * 37 % 62) as f32 + 1.,
                    y: (id * 19 % 61) as f32 + 1.,
                    pressure: 0.85,
                },
                &mut dirty,
            );
            doc.end(id);
        }
        for (mode, opacity) in [
            (Blend::Normal, 100),
            (Blend::Normal, 75),
            (Blend::Multiply, 75),
            (Blend::Screen, 75),
        ] {
            for id in 1..=128 {
                doc.change_layer(id, LayerChange::Blend(mode), &mut dirty);
                doc.change_layer(id, LayerChange::Opacity(opacity), &mut dirty);
            }
            let hash = crc32fast::hash(&doc.composite((0, 0)).unwrap());
            let steps = if name == "dense" { 8 } else { 150 };
            let mut times = [0; 9];
            for t in &mut times {
                let start = Instant::now();
                for _ in 0..steps {
                    black_box(black_box(&doc).composite((0, 0)).unwrap());
                }
                *t = start.elapsed().as_nanos() / steps;
            }
            times.sort_unstable();
            println!(
                "{name} {mode:?} {opacity}% {hash:08x} {:.2} us/tile",
                times[4] as f64 / 1000.
            );
        }
    }
}
