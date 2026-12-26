// SPDX-License-Identifier: GPL-3.0-or-later
//! Freehand input is filtered once, on the originating client. The wire,
//! project history and local optimistic drawing all get the same samples.
use crate::drawing::{Brush, Sample};

const MAX_WINDOW: usize = 16;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub(crate) enum Mode {
    #[default]
    Off,
    Average,
    Timed,
}

#[derive(Clone, Copy)]
pub(crate) struct Settings {
    pub mode: Mode,
    pub window: usize,
    pub lag_ms: u32,
    pub adaptive: bool,
    pub finish: bool,
    pub pressure: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            mode: Mode::Off,
            window: 4,
            lag_ms: 24,
            adaptive: false,
            finish: true,
            pressure: true,
        }
    }
}

impl Settings {
    pub fn adjust(&mut self, increase: bool) {
        let delta = if increase { 1 } else { -1 };
        match self.mode {
            Mode::Off => {}
            Mode::Average => {
                self.window = self
                    .window
                    .saturating_add_signed(delta)
                    .clamp(2, MAX_WINDOW)
            }
            Mode::Timed => {
                self.lag_ms = self
                    .lag_ms
                    .saturating_add_signed(delta as i32 * 4)
                    .clamp(4, 128)
            }
        }
    }
}

#[derive(Default)]
pub(crate) struct Input {
    pub settings: Settings,
    stroke: Option<Stroke>,
}

struct Stroke {
    settings: Settings,
    layer: u64,
    brush: Brush,
    raw: Sample,
    output: Sample,
    time: f64,
    // Pre-fill with the starting point. Updating the running sums costs
    // the same at every strength and never needs a per-event allocation.
    ring: [Sample; MAX_WINDOW],
    next: usize,
    sums: [f64; 3],
}

fn components(p: Sample) -> [f32; 3] {
    [p.x, p.y, p.pressure]
}

impl Stroke {
    fn average(&mut self, point: Sample) -> Sample {
        let n = self.settings.window;
        let old = self.ring[self.next];
        self.ring[self.next] = point;
        self.next = (self.next + 1) % n;
        for ((sum, input), previous) in self
            .sums
            .iter_mut()
            .zip(components(point))
            .zip(components(old))
        {
            *sum += f64::from(input) - f64::from(previous);
        }
        let [x, y, pressure] = self.sums.map(|v| (v / n as f64) as f32);
        Sample { x, y, pressure }
    }

    fn timed(&self, p: Sample, time: f64) -> Sample {
        // Exponential damping uses elapsed milliseconds rather than the
        // number of events delivered in one browser frame.
        let dt = (time - self.time).clamp(0.25, 1000.) as f32;
        let mut lag = self.settings.lag_ms as f32;
        if self.settings.adaptive {
            let dx = p.x - self.raw.x;
            let dy = p.y - self.raw.y;
            let speed = (dx * dx + dy * dy).sqrt() / dt;
            lag /= 1. + speed.min(4.);
        }
        let fraction = -libm::expm1f(-dt / lag);
        let mix = |a: f32, b: f32| (a + (b - a) * fraction).clamp(a.min(b), a.max(b));
        Sample {
            x: mix(self.output.x, p.x),
            y: mix(self.output.y, p.y),
            pressure: mix(self.output.pressure, p.pressure),
        }
    }
}

impl Input {
    pub fn tip(&self) -> Option<(Sample, f32)> {
        let s = self.stroke.as_ref()?;
        if s.settings.mode == Mode::Off && !s.brush.erase {
            return None;
        }
        Some((s.output, s.brush.tip_size(s.output)))
    }

    pub fn push(
        &mut self,
        layer: u64,
        brush: Brush,
        mut point: Sample,
        time: f64,
    ) -> Option<Sample> {
        if !point.x.is_finite()
            || !point.y.is_finite()
            || !point.pressure.is_finite()
            || !time.is_finite()
        {
            return None;
        }
        let settings = self.stroke.as_ref().map_or(self.settings, |s| s.settings);
        point.pressure = if settings.pressure {
            point.pressure.clamp(0., 1.)
        } else {
            1.
        };
        let Some(s) = &mut self.stroke else {
            self.stroke = Some(Stroke {
                settings,
                layer,
                brush,
                raw: point,
                output: point,
                time,
                ring: [point; MAX_WINDOW],
                next: 0,
                sums: components(point).map(|v| f64::from(v) * settings.window as f64),
            });
            return Some(point);
        };
        let output = match settings.mode {
            Mode::Off => point,
            Mode::Average => s.average(point),
            Mode::Timed => s.timed(point, time),
        };
        // Repeated stationary events would create zero-length segments,
        // history entries and WebSocket traffic without changing any pixels.
        let unchanged = components(output) == components(s.output)
            && s.layer == layer
            && s.brush.erase == brush.erase
            && s.brush.color == brush.color
            && s.brush.diameter == brush.diameter;
        s.layer = layer;
        s.brush = brush;
        s.time = time.max(s.time);
        s.raw = point;
        s.output = output;
        (!unchanged).then_some(output)
    }

    pub fn end(&mut self, released: bool, mut emit: impl FnMut(u64, Brush, Sample)) {
        let Some(mut s) = self.stroke.take() else {
            return;
        };
        if !released || !s.settings.finish || s.settings.mode == Mode::Off {
            return;
        }
        // Drain the moving average towards the last contact, never the
        // zero-pressure release event. Cancelled strokes stop where drawn.
        let target = s.raw;
        if s.settings.mode == Mode::Average {
            for _ in 0..s.settings.window - 2 {
                let point = s.average(target);
                if components(point) != components(s.output) {
                    emit(s.layer, s.brush, point);
                    s.output = point;
                }
            }
        }
        if components(target) != components(s.output) {
            emit(s.layer, s.brush, target);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample(x: f32, pressure: f32) -> Sample {
        Sample {
            x,
            y: 2048. - x,
            pressure,
        }
    }

    #[test]
    fn repeated_positions_only_skip_identical_inputs_in_the_same_stroke() {
        let mut input = Input::default();
        let mut brush = Brush::default();
        let p = sample(12.5, 0.75);
        assert!(input.push(8, brush, p, 0.).is_some());
        for time in 1..=500 {
            assert!(input.push(8, brush, p, time as f64).is_none());
        }
        brush.erase = true;
        assert!(input.push(8, brush, p, 501.).is_some());
        assert!(input.push(8, brush, sample(12.5, 0.25), 502.).is_some());
        input.end(true, |_, _, _| panic!("raw stroke has no tail"));
        assert!(input.push(8, brush, p, 503.).is_some());
    }

    #[test]
    fn moving_average_wraps_and_finishes_at_last_pressure() {
        let mut input = Input::default();
        input.settings.mode = Mode::Average;
        for i in 0..100 {
            let x = 10. + i as f32;
            let point = input
                .push(7, Brush::default(), sample(x, i as f32 / 128.), i as f64)
                .unwrap();
            if i >= 3 {
                assert_eq!(point.x, x - 1.5);
                assert_eq!(point.pressure, (i as f32 - 1.5) / 128.);
            }
        }
        let mut tail = Vec::new();
        let (tip, size) = input.tip().unwrap();
        assert_eq!(tip.x, 107.5);
        assert!((1.0..4.0).contains(&size));
        input.end(true, |layer, _, p| {
            assert_eq!(layer, 7);
            tail.push(components(p));
        });
        assert!(input.tip().is_none());
        assert_eq!(tail.len(), 3);
        assert_eq!(tail.last(), Some(&components(sample(109., 99. / 128.))));
        assert!(tail.windows(2).all(|w| w[1][0] > w[0][0]));
    }

    #[test]
    fn short_strokes_finish_without_stale_points_or_cross_stroke_blending() {
        let mut input = Input::default();
        input.settings.mode = Mode::Average;
        input.settings.pressure = false;
        for _ in 0..100 {
            input.settings.adjust(true);
        }
        assert_eq!(input.settings.window, MAX_WINDOW);
        for (released, finish) in [(true, true), (false, true), (true, false)] {
            input.settings.finish = finish;
            let mut tail = Vec::new();
            for (x, time) in [(0., 0.), (16., 1.)] {
                let p = input
                    .push(1, Brush::default(), sample(x, 0.2), time)
                    .unwrap();
                assert_eq!(p.x, x / 16.);
                assert_eq!(p.pressure, 1.);
            }
            input.end(released, |_, _, p| tail.push(p.x));
            if released && finish {
                assert_eq!(tail.last(), Some(&16.));
            } else {
                assert!(tail.is_empty());
            }
        }
    }

    #[test]
    fn elapsed_time_is_stable_across_sampling_rates_and_velocity_reduces_lag() {
        let response = |interval: usize, adaptive: bool| {
            let mut input = Input::default();
            input.settings.mode = Mode::Timed;
            input.settings.adaptive = adaptive;
            input.push(2, Brush::default(), sample(0., 0.), 0.).unwrap();
            for t in (interval..=24).step_by(interval) {
                input.push(2, Brush::default(), sample(100., 1.), t as f64);
            }
            let out = input.stroke.as_ref().unwrap().output;
            input.end(true, |_, _, point| assert_eq!(point.x, 100.));
            out.x
        };
        assert!((response(1, false) - response(8, false)).abs() < 0.0001);
        assert!((response(4, false) - 63.212).abs() < 0.001);
        assert!(response(8, true) > response(8, false));
    }
}
