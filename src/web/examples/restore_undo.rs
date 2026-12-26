// SPDX-License-Identifier: GPL-3.0-or-later
//! Measure first undo after loading a long personal layer, with or without
//! a few recent brush batches arriving after the checkpoint.
use drawpile_web::{
    checkpoint::{self, ArchiveMeter, Incoming},
    document::Document,
    drawing::{Brush, Sample},
    session::{Batch, Command, Replica, Sync},
    wire,
};
use std::{collections::BTreeSet, time::Instant};

fn sketch(strokes: usize) -> Vec<Vec<u8>> {
    let mut log = Vec::new();
    let mut send = |commands| {
        log.push(wire::encode_batch(&Batch {
            client: 7,
            id: log.len() as u64 + 1,
            commands,
        }));
    };
    send(vec![Command::AddLayer(10)]);
    for line in 0..strokes {
        let phase = line as f64 * 0.73;
        let brush = Brush {
            color: if line + 1 == strokes {
                [0, 100, 230]
            } else {
                [200, 80, 45]
            },
            diameter: 6.,
            erase: false,
        };
        for step in 0..5 {
            let mut commands = Vec::new();
            for i in 0..6 {
                let t = (step * 6 + i) as f64;
                commands.push(Command::LayerPoint(
                    10,
                    brush,
                    Sample {
                        x: (64. + 54. * (t / 11. + phase).sin()) as f32,
                        y: (128. + 110. * (t / 19. - phase).cos()) as f32,
                        pressure: 0.4 + i as f32 / 10.,
                    },
                ));
            }
            if step == 4 {
                commands.push(Command::End);
            }
            send(commands);
        }
    }
    log
}

fn checkpoint(prefix: &[Vec<u8>]) -> Vec<Vec<u8>> {
    let mut drawing = Document::default();
    let mut dirty = BTreeSet::new();
    for bytes in prefix {
        let batch = wire::decode_batch(bytes).unwrap();
        for command in batch.commands {
            command.apply(&mut drawing, batch.client, &mut dirty);
        }
    }
    let batches = prefix.iter().map(Vec::as_slice);
    let size = ArchiveMeter::default().measure(batches.clone()).unwrap();
    let sizes = checkpoint::prepare(&mut drawing, size).unwrap();
    sizes
        .into_iter()
        .enumerate()
        .map(|(i, size)| {
            checkpoint::encode_part(1, &drawing, batches.clone(), prefix.len(), i, size).unwrap()
        })
        .collect()
}

fn main() {
    let log = sketch(1200);
    let mut expected = None;
    for tail in [0, 4, 5, 12] {
        let (prefix, recent) = log.split_at(log.len() - tail);
        let packets = checkpoint(prefix);
        let mut samples = [Vec::new(), Vec::new(), Vec::new()];
        for trial in 0..8 {
            let mut incoming = Incoming::start(&packets[0]).unwrap();
            for packet in &packets[1..] {
                incoming.push(packet).unwrap();
            }
            let mut replica = Replica::new(2);
            let mut dirty = BTreeSet::new();
            incoming.install(&mut replica, &mut dirty).unwrap();
            let start = Instant::now();
            replica
                .receive(
                    Sync {
                        epoch: 1,
                        offset: prefix.len(),
                        batches: recent
                            .iter()
                            .map(|data| wire::decode_batch(data).unwrap())
                            .collect(),
                        ready: true,
                    },
                    &mut dirty,
                )
                .unwrap();
            let mut timings = [start.elapsed(), Default::default(), Default::default()];
            assert_eq!(replica.offset, log.len());
            let pixels = |doc: &Document| {
                (0..8)
                    .map(|i| doc.composite((i % 2, i / 2)))
                    .collect::<Vec<_>>()
            };
            let original = pixels(&replica.drawing);
            dirty.clear();
            let start = Instant::now();
            replica.drawing.undo(7, false, &mut dirty);
            timings[1] = start.elapsed();
            let undone = pixels(&replica.drawing);
            assert_ne!(original, undone);
            dirty.clear();
            let start = Instant::now();
            replica.drawing.undo(7, true, &mut dirty);
            timings[2] = start.elapsed();
            assert_eq!(original, pixels(&replica.drawing));
            let pair = (original, undone);
            assert_eq!(&pair, expected.get_or_insert_with(|| pair.clone()));
            if trial > 0 {
                for (times, elapsed) in samples.iter_mut().zip(timings) {
                    times.push(elapsed.as_secs_f64() * 1000.);
                }
            }
        }
        let [replay, undo, redo] = samples.map(|mut times| {
            times.sort_by(f64::total_cmp);
            times[times.len() / 2]
        });
        println!("tail={tail} apply={replay:.3} ms, undo={undo:.3} ms, redo={redo:.3} ms");
    }
}
