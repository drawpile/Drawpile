// SPDX-License-Identifier: GPL-3.0-or-later
#[derive(Clone, Copy, Default)]
pub struct Hsv {
    pub hue: f32,
    pub saturation: f32,
    pub value: f32,
}

impl Hsv {
    pub fn from_rgb(rgb: [u8; 3], previous: Self) -> Self {
        let [r, g, b] = rgb.map(|channel| channel as f32 / 255.);
        let value = r.max(g).max(b);
        let chroma = value - r.min(g).min(b);
        if chroma == 0. {
            // Keep the hue when sampling a neutral color, and the saturation at black.
            return Self {
                hue: previous.hue,
                saturation: if value == 0. { previous.saturation } else { 0. },
                value,
            };
        }
        let sector = if value == r {
            (g - b) / chroma
        } else if value == g {
            2. + (b - r) / chroma
        } else {
            4. + (r - g) / chroma
        };
        Self {
            hue: (sector / 6.).rem_euclid(1.),
            saturation: chroma / value,
            value,
        }
    }

    pub fn rgb(self) -> [u8; 3] {
        let sector = self.hue * 6.;
        let chroma = self.value * self.saturation;
        let low = self.value - chroma;
        let middle = low + chroma * (1. - (sector % 2. - 1.).abs());
        let high = self.value;
        let rgb = match sector as u8 % 6 {
            0 => [high, middle, low],
            1 => [middle, high, low],
            2 => [low, high, middle],
            3 => [low, middle, high],
            4 => [middle, low, high],
            _ => [high, low, middle],
        };
        rgb.map(|channel| (channel * 255.).round() as u8)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_rgb_and_preserve_hue_at_black() {
        let mut hsv = Hsv::default();
        for rgb in [
            [255, 0, 0],
            [255, 255, 0],
            [0, 255, 0],
            [0, 255, 255],
            [0, 0, 255],
            [255, 0, 255],
            [245, 25, 73],
            [40, 112, 223],
        ] {
            hsv = Hsv::from_rgb(rgb, hsv);
            assert_eq!(hsv.rgb(), rgb);
        }
        let mut black = Hsv::from_rgb([0; 3], hsv);
        assert_eq!(black.rgb(), [0; 3]);
        black.value = hsv.value;
        assert_eq!(black.rgb(), hsv.rgb());
        assert_eq!(Hsv::from_rgb([128; 3], hsv).rgb(), [128; 3]);
        assert_eq!(
            Hsv {
                hue: 1.,
                saturation: 1.,
                value: 1.
            }
            .rgb(),
            [255, 0, 0]
        );
    }
}
