// SPDX-License-Identifier: GPL-3.0-or-later
//! Compare the same public Raster::Fill command across Rust revisions.
use drawpile_web::{
    drawing::{Drawing, SIDE, TILE_BYTES},
    raster::{Raster, Rect},
};
use std::{
    collections::{BTreeSet, HashSet},
    sync::Arc,
    time::Instant,
};

fn main() {
    for name in ["blank", "solid", "island", "comb"] {
        let mut input = Drawing::default();
        let mut dirty = BTreeSet::new();
        if name != "blank" {
            Raster::Fill {
                x: 0,
                y: 0,
                color: [4, 24, 69],
            }
            .apply(1, &mut input, &mut dirty);
        }
        let opening = Rect {
            x: 0,
            y: 0,
            w: 128,
            h: 128,
        };
        if name == "island" {
            Raster::Delete(opening).apply(1, &mut input, &mut dirty);
        }
        if name == "comb" {
            for x in (1..SIDE).step_by(16) {
                Raster::Delete(Rect {
                    x,
                    y: 1,
                    w: 1,
                    h: SIDE - 1,
                })
                .apply(1, &mut input, &mut dirty);
            }
        }
        let mut times = Vec::new();
        for i in 0..7 {
            let mut output = input.snapshot();
            dirty.clear();
            let start = Instant::now();
            Raster::Fill {
                x: 0,
                y: 0,
                color: [22, 44, 66],
            }
            .apply(1, &mut output, &mut dirty);
            let ms = start.elapsed().as_secs_f64() * 1000.;
            if i > 0 {
                times.push(ms);
            }
            assert_eq!(output.pixel(0, 0), [22, 44, 66, 255]);
            if name == "comb" {
                assert_eq!(output.pixel(1, SIDE - 1), [0; 4]);
                assert_eq!(output.pixel(SIDE - 1, SIDE - 1), [22, 44, 66, 255]);
            }
            if i == 6 {
                let unique = output
                    .tiles
                    .values()
                    .map(Arc::as_ptr)
                    .collect::<HashSet<_>>()
                    .len();
                times.sort_by(f64::total_cmp);
                println!(
                    "{name}: median {:.3} ms, changed {} tiles, {} unique pixel bytes",
                    (times[2] + times[3]) / 2.,
                    dirty.len(),
                    unique * TILE_BYTES
                );
            }
        }
    }
}
