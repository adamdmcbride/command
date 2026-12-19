//! Making land: a grid of heights, and what each place of it is painted. Metres; the middle is (0, 0).
mod c;

use crate::numbers::{arc_cosine, length};
use crate::noise::{chance, noise, rough};
use crate::vector::double::v;

#[derive(Clone, Debug, PartialEq)]
pub struct Land {
    pub wide: usize,
    pub deep: usize,
    pub cell: f64,
    /// Row by row along x.
    pub heights: Vec<f32>,
    pub paint: Vec<u8>,
}

type Place = [f64; 2];

fn coordinate(i: usize, count: usize, cell: f64) -> f64 {
    (i as f64 - (count - 1) as f64 * 0.5) * cell
}

fn ease(t: f64) -> f64 {
    let t = t.clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

impl Land {
    pub fn new(size: Place, cell: f64) -> Land {
        let cell = cell.max(0.01);
        let count = |length: f64| ((length / cell).round() as usize).clamp(2, 4096) + 1;
        let (wide, deep) = (count(size[0]), count(size[1]));
        Land { wide, deep, cell, heights: vec![0.0; wide * deep], paint: vec![0; wide * deep] }
    }

    pub fn place(&self, i: usize) -> Place {
        [coordinate(i % self.wide, self.wide, self.cell), coordinate(i / self.wide, self.deep, self.cell)]
    }

    /// Changes every height: from its place and the height there.
    fn each(&mut self, change: impl Fn(Place, f64) -> f64) {
        for i in 0..self.heights.len() {
            self.heights[i] = change(self.place(i), f64::from(self.heights[i])) as f32;
        }
    }

    /// Where a place is in the grid, and held to it: whole cells, and how far into one.
    fn spot(&self, at: Place) -> (usize, usize, f64, f64) {
        let part = |x: f64, count: usize| {
            let t = (x / self.cell + (count - 1) as f64 * 0.5).clamp(0.0, (count - 1) as f64);
            let i = (t as usize).min(count - 2);
            (i, t - i as f64)
        };
        let ((i, x), (j, z)) = (part(at[0], self.wide), part(at[1], self.deep));
        (i, j, x, z)
    }

    /// The height at a place: on the two triangles physics has.
    pub fn height(&self, at: Place) -> f64 {
        let (i, j, x, z) = self.spot(at);
        let h = |a: usize, b: usize| f64::from(self.heights[(j + b) * self.wide + i + a]);
        if z > x {
            h(0, 0) + (h(0, 1) - h(0, 0)) * z + (h(1, 1) - h(0, 1)) * x
        } else {
            h(0, 0) + (h(1, 0) - h(0, 0)) * x + (h(1, 1) - h(1, 0)) * z
        }
    }

    /// Which way is up from it at a point of the grid.
    pub fn normal(&self, i: usize) -> [f32; 3] {
        let (x, z) = (i % self.wide, i / self.wide);
        let h = |x: usize, z: usize| f64::from(self.heights[z * self.wide + x]);
        let (left, right, back, front) = (x.saturating_sub(1), (x + 1).min(self.wide - 1), z.saturating_sub(1), (z + 1).min(self.deep - 1));
        v((h(left, z) - h(right, z)) / ((right - left) as f64 * self.cell), 1.0, (h(x, back) - h(x, front)) / ((front - back) as f64 * self.cell)).unit().f32()
    }

    /// How steep, in degrees.
    pub fn slope(&self, i: usize) -> f64 {
        arc_cosine(f64::from(self.normal(i)[1])).to_degrees()
    }

    // --- shapes of the whole ---

    /// Hills up to `height` above and below, about `size` across.
    pub fn hills(&mut self, height: f64, size: f64, seed: u64) {
        self.each(|p, h| h + height * rough(v(p[0], 0.5, p[1]) * (1.0 / size.max(0.1)), seed));
    }

    /// Mountains with sharp crests, up to `height`.
    pub fn ridges(&mut self, height: f64, size: f64, seed: u64) {
        self.each(|p, h| {
            let p = v(p[0], 0.5, p[1]) * (1.0 / size.max(0.1));
            let crest: f64 = (0..5_u32).map(|i| (1.0 - noise(p * f64::from(1 << i), seed + u64::from(i)).abs()).powi(2) * 0.5_f64.powi(i as i32 + 1)).sum();
            h + height * crest
        });
    }

    /// The edges sink to `depth` under 0, over `beach` metres and a little unevenly.
    pub fn island(&mut self, beach: f64, depth: f64) {
        let half = [(self.wide - 1) as f64 * self.cell * 0.5, (self.deep - 1) as f64 * self.cell * 0.5];
        let least = half[0].min(half[1]);
        self.each(|p, h| {
            let out = length(p[0] / half[0], p[1] / half[1]);
            let inward = (1.0 - out) * least + noise(v(p[0], 0.5, p[1]) * (6.0 / least), 5) * least * 0.12;
            let land = ease(inward / beach.max(0.1));
            h * land - depth * (1.0 - land)
        });
    }

    /// Steps of land, `step` high each.
    pub fn terrace(&mut self, step: f64) {
        let step = step.max(0.01);
        self.each(|_, h| ((h / step).floor() + ease((h / step).rem_euclid(1.0) * 3.0 - 2.0)) * step);
    }

    /// Rain that carries the land down: 1 is a drop on every point.
    pub fn erode(&mut self, rain: f64, seed: u64) {
        let mut state = seed;
        let drops = (rain.clamp(0.0, 20.0) * self.heights.len() as f64) as usize;
        let (w, d) = ((self.wide - 2) as f64, (self.deep - 2) as f64);
        for _ in 0..drops {
            let (mut x, mut z) = (chance(&mut state) * w, chance(&mut state) * d);
            let (mut dx, mut dz, mut speed, mut water, mut carried) = (0.0, 0.0, 1.0_f64, 1.0_f64, 0.0_f64);
            for _ in 0..40 {
                let (i, j) = (x as usize, z as usize);
                let (u, t) = (x - i as f64, z - j as f64);
                let at = j * self.wide + i;
                let h = [at, at + 1, at + self.wide, at + self.wide + 1].map(|k| f64::from(self.heights[k]));
                let here = (h[0] * (1.0 - u) + h[1] * u) * (1.0 - t) + (h[2] * (1.0 - u) + h[3] * u) * t;
                let (gx, gz) = (((h[1] - h[0]) * (1.0 - t) + (h[3] - h[2]) * t) / self.cell, ((h[2] - h[0]) * (1.0 - u) + (h[3] - h[1]) * u) / self.cell);
                (dx, dz) = (dx * 0.1 - gx * 0.9, dz * 0.1 - gz * 0.9);
                let len = length(dx, dz);
                if len < 1e-6 {
                    break;
                }
                (dx, dz) = (dx / len, dz / len);
                let (nx, nz) = (x + dx, z + dz);
                if nx < 0.0 || nz < 0.0 || nx >= w || nz >= d {
                    break;
                }
                let next = self.height([(nx - (self.wide - 1) as f64 * 0.5) * self.cell, (nz - (self.deep - 1) as f64 * 0.5) * self.cell]);
                let fall = (next - here) / self.cell;
                let most = (-fall).max(0.01) * speed * water * 3.0;
                let give = if fall > 0.0 {
                    carried.min(fall) // fills the hollow it ran into
                } else if carried > most {
                    (carried - most) * 0.3
                } else {
                    -((most - carried) * 0.3).min(-fall * 0.5)
                };
                carried -= give;
                for (k, part) in [(at, (1.0 - u) * (1.0 - t)), (at + 1, u * (1.0 - t)), (at + self.wide, (1.0 - u) * t), (at + self.wide + 1, u * t)] {
                    self.heights[k] += (give * part * self.cell) as f32;
                }
                speed = (speed * speed - fall).max(0.0).sqrt().min(4.0);
                water *= 0.97;
                (x, z) = (nx, nz);
            }
        }
    }

    // --- touches ---

    /// The points within `far` of a place, and how far each is.
    fn near(&self, at: Place, far: f64) -> impl Iterator<Item = (usize, f64)> {
        let span = |x: f64, count: usize| {
            let middle = x / self.cell + (count - 1) as f64 * 0.5;
            let low = (middle - far / self.cell).floor().max(0.0) as usize;
            low..(((middle + far / self.cell).ceil() + 1.0).max(0.0) as usize).min(count)
        };
        let (wide, deep, cell) = (self.wide, self.deep, self.cell);
        let columns = span(at[0], wide);
        span(at[1], deep).flat_map(move |j| {
            let z = coordinate(j, deep, cell) - at[1];
            columns.clone().filter_map(move |i| {
                let away = length(coordinate(i, wide, cell) - at[0], z);
                (away <= far).then_some((j * wide + i, away))
            })
        })
    }

    /// A smooth rise (or, below 0, a hollow).
    pub fn raise(&mut self, at: Place, radius: f64, by: f64) {
        for (i, away) in self.near(at, radius) {
            self.heights[i] += (by * ease(1.0 - away / radius)) as f32;
        }
    }

    /// Level ground, easing into what is round it. Returns its height.
    pub fn flatten(&mut self, at: Place, radius: f64) -> f64 {
        let level = self.height(at);
        for (i, away) in self.near(at, radius * 1.6) {
            let part = ease((radius * 1.6 - away) / (radius * 0.6).max(1e-6));
            self.heights[i] = (f64::from(self.heights[i]) * (1.0 - part) + level * part) as f32;
        }
        level
    }

    pub fn smooth(&mut self, at: Place, radius: f64, times: usize) {
        // Stage only the brush. Every neighbour must still have its height from the previous pass.
        let mut spots: Vec<_> = self.near(at, radius).map(|(i, _)| (i, 0.0_f32)).collect();
        for _ in 0..times.min(100) {
            for (i, next) in &mut spots {
                let (x, z) = (*i % self.wide, *i / self.wide);
                let (mut sum, mut count) = (0.0, 0.0);
                for a in x.saturating_sub(1)..=(x + 1).min(self.wide - 1) {
                    for b in z.saturating_sub(1)..=(z + 1).min(self.deep - 1) {
                        sum += self.heights[b * self.wide + a];
                        count += 1.0;
                    }
                }
                *next = sum / count;
            }
            for &(i, next) in &spots {
                self.heights[i] = next;
            }
        }
    }

    /// Places along a path, close together, and how high the land is at each.
    fn along(&self, path: &[Place]) -> Vec<(Place, f64)> {
        path.windows(2).flat_map(|pair| {
            let steps = ((length(pair[1][0] - pair[0][0], pair[1][1] - pair[0][1]) / self.cell).ceil() as usize).max(1);
            (0..steps).map(move |i| {
                let t = i as f64 / steps as f64;
                [pair[0][0] + (pair[1][0] - pair[0][0]) * t, pair[0][1] + (pair[1][1] - pair[0][1]) * t]
            })
        }).chain(path.last().copied()).map(|p| (p, self.height(p))).collect()
    }

    /// Land brought to the heights along a path: all of it `flat` metres to either side, easing out over as far again.
    fn lay(&mut self, path: &[(Place, f64)], flat: f64, paint: Option<u8>, bed: impl Fn(f64) -> f64) {
        let mut best: std::collections::BTreeMap<usize, (f64, f64)> = std::collections::BTreeMap::new();
        for (at, level) in path {
            for (i, away) in self.near(*at, flat * 2.0) {
                let known = best.entry(i).or_insert((away, *level));
                if away < known.0 {
                    *known = (away, *level);
                }
            }
        }
        for (i, (away, level)) in best {
            let part = ease((flat * 2.0 - away) / flat);
            self.heights[i] = (f64::from(self.heights[i]) * (1.0 - part) + (level - bed(away / flat)) * part) as f32;
            if let Some(kind) = paint.filter(|_| away <= flat) {
                self.paint[i] = kind;
            }
        }
    }

    /// A way to walk or drive: no steeper than the land makes it, evened out along its length.
    pub fn road(&mut self, path: &[Place], width: f64, paint: Option<u8>) {
        let mut line = self.along(path);
        for _ in 0..40 {
            for i in 1..line.len().saturating_sub(1) {
                line[i].1 = (line[i - 1].1 + line[i].1 * 2.0 + line[i + 1].1) * 0.25;
            }
        }
        self.lay(&line, width.max(self.cell) * 0.5, paint, |_| 0.0);
    }

    /// A bed that only ever runs down, from the first place to the last.
    pub fn river(&mut self, path: &[Place], width: f64, depth: f64, paint: Option<u8>) {
        let mut line = self.along(path);
        for i in 1..line.len() {
            line[i].1 = line[i].1.min(line[i - 1].1);
        }
        self.lay(&line, width.max(self.cell) * 0.5, paint, |side| depth * (1.0 - side.min(1.0).powi(2)));
    }

    // --- paint ---

    pub fn paint(&mut self, at: Place, radius: f64, kind: u8) {
        for (i, _) in self.near(at, radius) {
            self.paint[i] = kind;
        }
    }

    /// Paints where the slope (degrees) and the height lie between.
    pub fn paint_where(&mut self, kind: u8, slope: Place, height: Place) {
        for i in 0..self.heights.len() {
            // an uneven edge looks made by weather
            let p = self.place(i);
            let stray = noise(v(p[0], 0.5, p[1]) * 0.35, 11);
            let (s, h) = (self.slope(i) + stray * 3.0, f64::from(self.heights[i]) + stray * 0.4);
            if s >= slope[0] && s <= slope[1] && h >= height[0] && h <= height[1] {
                self.paint[i] = kind;
            }
        }
    }

    /// Up to `count` places, `apart` metres from each other, on land of a kind (any, if None), no steeper than `steepest`, between heights.
    pub fn scatter(&self, count: usize, apart: f64, kind: Option<u8>, steepest: f64, height: Place, seed: u64) -> Vec<[f32; 3]> {
        let mut state = seed;
        let apart = apart.max(0.01);
        let mut taken: std::collections::HashMap<[i64; 2], Vec<Place>> = std::collections::HashMap::new();
        let mut found = Vec::new();
        for _ in 0..count.min(1_000_000).saturating_mul(30) {
            if found.len() >= count {
                break;
            }
            let p = [(chance(&mut state) - 0.5) * (self.wide - 1) as f64 * self.cell, (chance(&mut state) - 0.5) * (self.deep - 1) as f64 * self.cell];
            let (i, j, x, z) = self.spot(p);
            let near = (j + usize::from(z > 0.5)) * self.wide + i + usize::from(x > 0.5);
            let h = self.height(p);
            if kind.is_some_and(|kind| self.paint[near] != kind) || h < height[0] || h > height[1] || self.slope(near) > steepest {
                continue;
            }
            let cell = [(p[0] / apart).floor() as i64, (p[1] / apart).floor() as i64];
            let crowded = (0..9).any(|n| taken.get(&[cell[0] + n % 3 - 1, cell[1] + n / 3 - 1]).into_iter().flatten().any(|q| length(q[0] - p[0], q[1] - p[1]) < apart));
            if !crowded {
                taken.entry(cell).or_default().push(p);
                found.push([p[0] as f32, h as f32, p[1] as f32]);
            }
        }
        found
    }
}
