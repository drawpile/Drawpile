// SPDX-License-Identifier: GPL-3.0-or-later
// Append only: the first three variants already appear in bincode projects.
#[derive(Debug, Clone, Copy, PartialEq, serde::Serialize, serde::Deserialize)]
pub enum Blend {
    Normal,
    Multiply,
    Screen,
    Darken,
    Lighten,
    Add,
    Subtract,
    Difference,
    Overlay,
    HardLight,
    PinLight,
}

// Normal can also be used on a transparent backdrop when merging layers.
// Other modes run on the opaque canvas. Use premultiplied source values and
// keep the denominator at 255 * 100 until the single final rounding step.
#[inline(never)]
pub(super) fn blend_tile(pixels: &mut [u8], source: &[u8], opacity: u8, blend: Blend) {
    debug_assert_eq!(source.len(), pixels.len());
    debug_assert_eq!(source.len() % 32, 0);
    if opacity == 100 && blend == Blend::Normal {
        // Full opaque fills are common in a new participant's snapshot.
        // Copy them in one operation. Sparse brush spans are only 32 bytes.
        if source.len() == crate::drawing::TILE_BYTES
            && source.chunks_exact(4).all(|pixel| pixel[3] == 255)
        {
            pixels.copy_from_slice(source);
            return;
        }
        // Personal layers are often sparse. Skip whole transparent runs
        // before doing per-pixel blending across the layer stack.
        for (dst, src) in pixels.chunks_exact_mut(32).zip(source.chunks_exact(32)) {
            if src == [0; 32] {
                continue;
            }
            for (dst, src) in dst.chunks_exact_mut(4).zip(src.chunks_exact(4)) {
                if src[3] == 0 {
                    continue;
                }
                if src[3] == 255 {
                    dst.copy_from_slice(src);
                    continue;
                }
                let inverse = 255 - src[3] as u16;
                for (d, &s) in dst.iter_mut().zip(src) {
                    *d = s + ((*d as u16 * inverse + 127) / 255) as u8;
                }
            }
        }
        return;
    }
    blend_with_opacity(pixels, source, opacity.into(), blend);
}

// Keep mode dispatch separate from the common Normal/100% brush row.
#[inline(never)]
fn blend_with_opacity(pixels: &mut [u8], source: &[u8], opacity: u32, blend: Blend) {
    // Specialize once per span, not once per channel. Inputs are backdrop,
    // premultiplied source, and unscaled source alpha.
    macro_rules! apply {
        ($mix:expr) => {
            composite(pixels, source, opacity, $mix)
        };
    }
    match blend {
        Blend::Normal => apply!(|_, s, _| s * 255),
        Blend::Multiply => apply!(|d, s, _| d * s),
        Blend::Screen => apply!(|d, s, a| s * 255 + d * (a - s)),
        Blend::Darken => apply!(|d, s, a| (d * a).min(s * 255)),
        Blend::Lighten => apply!(|d, s, a| (d * a).max(s * 255)),
        Blend::Add => apply!(|d, s, a| (d * a + s * 255).min(a * 255)),
        Blend::Subtract => apply!(|d, s, a| (d * a).saturating_sub(s * 255)),
        Blend::Difference => apply!(|d, s, a| (d * a).abs_diff(s * 255)),
        Blend::Overlay => apply!(|d, s, a| contrast(d, s, a, d < 128)),
        Blend::HardLight => apply!(|d, s, a| contrast(d, s, a, s * 2 <= a)),
        Blend::PinLight => apply!(|d, s, a| if 2 * s <= a {
            (d * a).min(510 * s)
        } else {
            (d * a).max((2 * s - a) * 255)
        }),
    }
}

fn contrast(d: u32, s: u32, a: u32, low: bool) -> u32 {
    if low {
        2 * d * s
    } else {
        a * 255 - 2 * (255 - d) * (a - s)
    }
}

fn composite(pixels: &mut [u8], source: &[u8], opacity: u32, mix: impl Fn(u32, u32, u32) -> u32) {
    for (dst, src) in pixels.chunks_exact_mut(32).zip(source.chunks_exact(32)) {
        if src == [0; 32] {
            continue;
        }
        for (dst, src) in dst.chunks_exact_mut(4).zip(src.chunks_exact(4)) {
            let alpha = src[3] as u32;
            if alpha == 0 {
                continue;
            }
            let inverse = 25500 - alpha * opacity;
            for i in 0..3 {
                let d = dst[i] as u32;
                let mixed = mix(d, src[i] as u32, alpha);
                dst[i] = ((mixed * opacity + d * inverse + 12750) / 25500) as u8;
            }
            if dst[3] != 255 {
                dst[3] = ((alpha * 255 * opacity + dst[3] as u32 * inverse + 12750) / 25500) as u8;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn legacy_mode_indices_stay_stable() {
        for (index, mode) in [Blend::Normal, Blend::Multiply, Blend::Screen]
            .into_iter()
            .enumerate()
        {
            assert_eq!(
                bincode::serialize(&mode).unwrap(),
                (index as u32).to_le_bytes()
            );
        }
    }

    #[test]
    fn modes_match_straight_alpha_reference_on_opaque_backdrops() {
        use Blend::*;
        for mode in [
            Normal, Multiply, Screen, Darken, Lighten, Add, Subtract, Difference, Overlay,
            HardLight, PinLight,
        ] {
            for alpha in [1, 31, 126, 127, 128, 254, 255] {
                for value in [0, alpha / 2, alpha / 2 + 1, alpha] {
                    for opacity in [0, 33, 75, 100] {
                        let mut src = [0; 64];
                        let mut dst = [255; 64];
                        for (i, background) in
                            [0, 1, 32, 127, 128, 175, 254, 255].into_iter().enumerate()
                        {
                            src[i * 4..][..4].copy_from_slice(&[value, value, value, alpha]);
                            dst[i * 4..][..3].fill(background);
                        }
                        let old = dst;
                        blend_tile(&mut dst, &src, opacity, mode);
                        let s = f64::from(value) / f64::from(alpha);
                        let weight = f64::from(alpha) * f64::from(opacity) / 25500.;
                        let contrast = |a: f64, b: f64| {
                            if a <= 0.5 {
                                2. * a * b
                            } else {
                                1. - 2. * (1. - a) * (1. - b)
                            }
                        };
                        for i in (0..32).step_by(4) {
                            let d = f64::from(old[i]) / 255.;
                            let mix = match mode {
                                Normal => s,
                                Multiply => s * d,
                                Screen => 1. - (1. - d) * (1. - s),
                                Darken => d.min(s),
                                Lighten => d.max(s),
                                Add => (d + s).min(1.),
                                Subtract => (d - s).max(0.),
                                Difference => (d - s).abs(),
                                Overlay => contrast(d, s),
                                HardLight => contrast(s, d),
                                PinLight => {
                                    if s <= 0.5 {
                                        d.min(2. * s)
                                    } else {
                                        d.max(2. * s - 1.)
                                    }
                                }
                            };
                            let expected =
                                (((1. - weight) * d + weight * mix) * 255. + 1e-9).round() as u8;
                            assert_eq!(
                                &dst[i..i + 4],
                                &[expected, expected, expected, 255],
                                "{mode:?} {alpha} {value} {opacity}"
                            );
                        }
                        assert_eq!(dst[32..], old[32..]);
                    }
                }
            }
        }
    }

    #[test]
    fn dense_copy_requires_every_pixel_to_be_opaque() {
        let mut src = vec![255; crate::drawing::TILE_BYTES];
        let mut dst = vec![0; src.len()];
        blend_tile(&mut dst, &src, 100, Blend::Normal);
        assert_eq!(dst, src);

        let last = src.len() - 4;
        src[last..].copy_from_slice(&[0, 64, 128, 128]);
        blend_tile(&mut dst, &src, 100, Blend::Normal);
        assert_eq!(&dst[last..], &[127, 191, 255, 255]);
    }

    #[test]
    fn normal_merges_preserve_transparency() {
        let mut dst = [0; 32];
        blend_tile(&mut dst, &[32; 32], 50, Blend::Normal);
        assert_eq!(dst, [16; 32]);
        blend_tile(&mut dst, &[64; 32], 100, Blend::Normal);
        assert_eq!(dst, [76; 32]);
    }
}
