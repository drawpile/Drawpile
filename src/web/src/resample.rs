// SPDX-License-Identifier: GPL-3.0-or-later
use crate::drawing::TILE;

// The same separable triangle filter is used for every tile at a given zoom.
const SIDE: usize = TILE as usize;
const STRIDE: usize = SIDE * 4;

#[derive(Default)]
pub struct TileFilter {
    weights: Vec<(usize, Vec<f32>)>,
    scratch: Vec<f32>,
}

impl TileFilter {
    pub fn resize(&mut self, width: u32) {
        let size = width.min(TILE) as usize;
        self.weights.clear();
        if size == SIDE {
            return;
        }
        let ratio = SIDE as f32 / size as f32;
        for i in 0..size {
            let center = (i as f32 + 0.5) * ratio;
            let left = (center - ratio).floor() as usize;
            let right = ((center + ratio).ceil() as usize).min(SIDE);
            let mut weights: Vec<_> = (left..right)
                .map(|x| (1. - ((x as f32 - (center - 0.5)) / ratio).abs()).max(0.))
                .collect();
            let sum: f32 = weights.iter().sum();
            for weight in &mut weights {
                *weight /= sum;
            }
            self.weights.push((left, weights));
        }
        self.scratch.resize(size * STRIDE, 0.);
    }

    // Input is an opaque RGBA composite. Write into the BGRA upload block.
    pub fn write(&mut self, rgba: &[u8], output: &mut [u8], stride: usize) {
        let size = if self.weights.is_empty() {
            SIDE
        } else {
            self.weights.len()
        };
        for row in 0..size {
            let offset = row * stride;
            let line = &mut output[offset..offset + size * 4];
            if self.weights.is_empty() {
                for (dst, src) in line
                    .chunks_exact_mut(4)
                    .zip(rgba[row * STRIDE..].chunks_exact(4))
                {
                    dst.copy_from_slice(&[src[2], src[1], src[0], 255]);
                }
            } else {
                let (first, vertical) = &self.weights[row];
                let temp = &mut self.scratch[row * STRIDE..(row + 1) * STRIDE];
                temp.fill(0.);
                for (i, weight) in vertical.iter().enumerate() {
                    let src = &rgba[(first + i) * STRIDE..][..STRIDE];
                    for (dst, &value) in temp.iter_mut().zip(src) {
                        *dst += value as f32 * weight;
                    }
                }
                for (pixel, (left, horizontal)) in line.chunks_exact_mut(4).zip(&self.weights) {
                    let mut value = [0.; 3];
                    let src = &temp[left * 4..];
                    for (p, weight) in src.chunks_exact(4).zip(horizontal) {
                        for i in 0..3 {
                            value[i] += p[i] * weight;
                        }
                    }
                    for i in 0..3 {
                        pixel[2 - i] = value[i].round() as u8;
                    }
                }
            }
        }
    }
}

pub fn pad(output: &mut [u8], stride: usize) {
    let rows = output.len() / stride;
    for line in output.chunks_exact_mut(stride).skip(1).take(rows - 2) {
        line.copy_within(4..8, 0);
        line.copy_within(stride - 8..stride - 4, stride - 4);
    }
    output.copy_within(stride..2 * stride, 0);
    output.copy_within(
        (rows - 2) * stride..(rows - 1) * stride,
        (rows - 1) * stride,
    );
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn keeps_thin_strokes_and_pads_edges_at_each_zoom() {
        let mut filter = TileFilter::default();
        let mut input = [255; STRIDE * SIDE];
        for row in input.chunks_exact_mut(STRIDE) {
            row[0] = 0;
        }
        for size in [1, 16, 22, 63, 64, 128] {
            filter.resize(size);
            let stride = (size.min(64) as usize + 2) * 4;
            let mut out = vec![255; stride * (stride / 4)];
            filter.write(&input, &mut out[stride + 4..], stride);
            pad(&mut out, stride);
            assert_eq!(&out[..stride], &out[stride..2 * stride]);
            assert_eq!(&out[..4], &out[4..8]);
            assert!(out[2] < 255);
            assert_eq!(out[0], 255);
        }
    }
}
