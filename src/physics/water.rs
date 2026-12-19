//! Water: a sea with waves, and water that flows over ground; and what floats in either.
//! The flow is the "local inertial" form of the shallow-water equations (Bates and others 2010, as in LISFLOOD-FP): each cell of the
//! ground has a depth, and each side between two cells a flow that the difference of their levels speeds up and the bed slows down.
use super::box3d::{self, v3};
use super::land::Land;
use super::math::{v, Turn, V};
use super::save::{Reader, Writer};
use super::touch::{self, Placed, Shape};
use super::{Body, World};
use crate::numbers::sine_cosine;
use std::sync::Arc;

/// Waves (Command's): the way they go (degrees), their length and height in metres, and how sharp.
pub const BANDS: [[f32; 4]; 6] = [[22.0, 77.5, 0.75, 0.55], [-14.0, 51.25, 0.525, 0.6], [48.0, 32.5, 0.325, 0.65], [8.0, 20.0, 0.1875, 0.7], [70.0, 12.0, 0.10625, 0.7], [-38.0, 7.25, 0.05625, 0.7]];
/// All of them together.
pub const HIGHEST: f32 = 1.95;
/// Cells along a side of what flows or sleeps together.
const TILE: usize = 16;
/// The most cells a flow has: wider ground has wider ones.
const MOST: usize = 512 * 512;
/// Kilograms a cubic metre; and how many times its own weight a light thing is held up by at the most.
const HEAVY: f32 = 1000.0;
const LIFT: f32 = 2.5;
/// Below this it dries up, so much a second.
const FILM: f32 = 0.01;
const SOAK: f32 = 0.0005;
const THIN: f32 = 1e-4;
const DRAG: f32 = 0.008;

#[derive(Clone, Copy, PartialEq)]
pub struct Sea {
    pub level: f32,
    /// How high its highest wave goes, and how many units make a metre.
    pub high: f32,
    pub metre: f32,
    /// What the waves count their places from.
    pub x: f32,
    pub z: f32,
}

/// The sine and cosine of a number of turns, near enough for waves, the same on every machine.
fn round(turns: f64) -> (f32, f32) {
    let quarter = (turns * 4.0).round();
    let x = ((turns * 4.0 - quarter) * std::f64::consts::FRAC_PI_2) as f32;
    let y = x * x;
    let sin = x * (1.0 - y * (1.0 / 6.0 - y * (1.0 / 120.0 - y / 5040.0)));
    let cos = 1.0 - y * (0.5 - y * (1.0 / 24.0 - y * (1.0 / 720.0 - y / 40320.0)));
    match quarter as i64 & 3 {
        0 => (sin, cos),
        1 => (cos, -sin),
        2 => (-sin, -cos),
        _ => (-cos, sin),
    }
}

struct Wave {
    /// Turns a unit along x and z, and how many it has made by now.
    turns: [f64; 2],
    on: f64,
    way: [f32; 2],
    tall: f32,
    sharp: f32,
    quick: f32,
}

/// The waves at one time.
pub struct Waves([Wave; 6]);
impl Waves {
    pub fn new(time: f64, high: f32, metre: f32) -> Waves {
        Waves(BANDS.map(|[way, long, tall, sharp]| {
            let (sin, cos) = sine_cosine(f64::from(way) / 360.0);
            let k = std::f64::consts::TAU / f64::from(long);
            let quick = (4.5 * k).sqrt();
            let length = f64::from(long * metre);
            Wave {
                turns: [cos / length, sin / length],
                on: quick * time / std::f64::consts::TAU,
                way: [cos as f32, sin as f32],
                tall: tall * high / HIGHEST,
                sharp: sharp / (k as f32 * tall * 6.0),
                quick: quick as f32,
            }
        }))
    }
    /// The waves' top above the sea's level, and how fast the water goes. `much`: 0 to 1, less where it is shallow.
    pub fn at(&self, x: f32, z: f32, much: f32) -> (f32, V) {
        let (mut rest, mut up, mut speed) = ([x, z], 0.0, V::ZERO);
        // waves push the water along too: look for the bit of it that is now at this place
        for _ in 0..3 {
            let mut along = [0.0, 0.0];
            (up, speed) = (0.0, V::ZERO);
            for Wave { turns, on, way, tall, sharp, quick } in &self.0 {
                let (sin, cos) = round(turns[0] * f64::from(rest[0]) + turns[1] * f64::from(rest[1]) - on);
                let (sin, cos) = (sin * tall * much, cos * tall * much);
                along = [along[0] + way[0] * sharp * cos, along[1] + way[1] * sharp * cos];
                up += sin;
                speed += v(way[0] * sharp * sin, -cos, way[1] * sharp * sin) * *quick;
            }
            rest = [x - along[0], z - along[1]];
        }
        (up, speed)
    }
}

/// Where the sea is, the water is as high as the sea.
fn hold(depth: &mut [f32], bed: &[f32], sea: f32, cells: std::ops::Range<usize>) {
    for (depth, bed) in depth[cells.clone()].iter_mut().zip(&bed[cells]) {
        if *bed < sea {
            *depth = sea - bed;
        }
    }
}

/// Water over ground. A cell is round each of the ground's points.
pub struct Flow {
    /// The ground's body, or u32::MAX for ground that is none.
    pub body: u32,
    pub wide: usize,
    pub deep: usize,
    pub cell: f32,
    /// Where its first cell's middle is.
    pub x: f32,
    pub z: f32,
    ground: Arc<Vec<f32>>,
    /// What the water runs over: the ground, or what stands on it.
    bed: Arc<Vec<f32>>,
    /// How deep the water is.
    depth: Vec<f32>,
    /// What flows in through a cell's side of lower x, and of lower z: square metres a second.
    in_x: Vec<f32>,
    in_z: Vec<f32>,
    /// A tile's steps until it sleeps.
    awake: Vec<u8>,
    /// What stands on it, as one number; None: to be looked for again.
    blocks: Option<u64>,
    /// So much of a cell's water can flow: no more goes out than there is.
    share: Vec<f32>,
    /// Each tile's water as `keep` had it last; None: it has changed since.
    kept: Vec<Option<Arc<[[f32; 3]]>>>,
}

/// A flow as it was.
struct Was {
    body: u32,
    wide: usize,
    deep: usize,
    cell: f32,
    x: f32,
    z: f32,
    ground: Arc<Vec<f32>>,
    bed: Arc<Vec<f32>>,
    awake: Vec<u8>,
    blocks: Option<u64>,
    /// Each cell's depth, and what flows into it.
    tiles: Vec<Arc<[[f32; 3]]>>,
}
/// All water as it was.
pub(super) struct Moment {
    sea: Option<Sea>,
    time: f64,
    flows: Vec<Was>,
    passed: Vec<u32>,
    splashes: Vec<(V, f32)>,
    floating: Vec<(V, V, f32)>,
}

struct Row<'a> {
    bed: [&'a [f32]; 2],
    depth: [&'a [f32]; 2],
    flow: &'a mut [f32],
}

/// The flow between two rows of cells, the second on the side of higher x or z.
fn speed_up(row: Row, pull: f32, dt: f32, most: f32) {
    let n = row.flow.len();
    let ([bed_a, bed_b], [depth_a, depth_b]) = (row.bed.map(|x| &x[..n]), row.depth.map(|x| &x[..n]));
    for i in 0..n {
        let (a, b) = (bed_a[i] + depth_a[i], bed_b[i] + depth_b[i]);
        let h = a.max(b) - bed_a[i].max(bed_b[i]);
        let wet = h.max(THIN);
        let q = row.flow[i];
        let q = (q + pull * wet * (a - b)) / (1.0 + dt * (DRAG * q.abs() / (wet * wet) + 0.03));
        let top = wet * (wet * most).sqrt();
        let q = q.min(top).max(-top);
        row.flow[i] = if h > THIN { q } else { 0.0 };
    }
}

fn even(before: f32, q: f32, after: f32) -> f32 {
    let there = |other: f32| if other == 0.0 { q } else { other };
    if q == 0.0 { 0.0 } else { q * 0.7 + (there(before) + there(after)) * 0.15 }
}

/// How fast water goes, of which so much goes through where it is so deep.
fn through(flow: V, depth: f32) -> V {
    let speed = flow * (1.0 / depth.max(0.1));
    let most = (60.0 * depth).sqrt(); // no faster than it goes between cells
    speed * (most / speed.len().max(most))
}

impl Flow {
    pub fn new(body: u32, land: &Land, at: V) -> Flow {
        let mut every = 1;
        while land.wide.div_ceil(every) * land.deep.div_ceil(every) > MOST {
            every += 1;
        }
        let (wide, deep) = (land.wide.div_ceil(every), land.deep.div_ceil(every));
        let half = land.bounds().0;
        let count = wide * deep;
        let mut flow = Flow {
            body, wide, deep, cell: land.cell * every as f32, x: at.x - half.x, z: at.z - half.z, ground: Arc::default(), bed: Arc::default(), depth: vec![0.0; count],
            in_x: vec![0.0; count + 1], in_z: vec![0.0; count + wide], awake: vec![0; wide.div_ceil(TILE) * deep.div_ceil(TILE)], blocks: None, share: vec![1.0; count],
            kept: vec![],
        };
        flow.take(land, at.y);
        flow
    }
    /// Ground of another shape, as large.
    pub fn take(&mut self, land: &Land, y: f32) {
        let every = (self.cell / land.cell).round() as usize;
        self.ground = Arc::new((0..self.wide * self.deep).map(|i| y + land.heights[i / self.wide * every * land.wide + i % self.wide * every]).collect());
        self.blocks = None;
    }
    fn tiles(&self) -> (usize, usize) {
        (self.wide.div_ceil(TILE), self.deep.div_ceil(TILE))
    }
    fn wake(&mut self, cell: usize) {
        let across = self.tiles().0;
        let tile = cell / self.wide / TILE * across + cell % self.wide / TILE;
        self.awake[tile] = 60;
        self.change(tile);
    }
    /// The cell a place is over.
    fn over(&self, x: f32, z: f32) -> Option<usize> {
        let (i, j) = (((x - self.x) / self.cell + 0.5).floor(), ((z - self.z) / self.cell + 0.5).floor());
        (i >= 0.0 && j >= 0.0 && i < self.wide as f32 && j < self.deep as f32).then_some(j as usize * self.wide + i as usize)
    }
    /// The cells round a place, and how far each is.
    fn round(&self, x: f32, z: f32, radius: f32) -> Vec<(usize, f32)> {
        let span = |x: f32, count: usize| {
            let (low, high) = (((x - radius) / self.cell).ceil().max(0.0), ((x + radius) / self.cell).floor().min(count as f32 - 1.0));
            if high >= low { low as usize..high as usize + 1 } else { 0..0 }
        };
        let (x, z) = (x - self.x, z - self.z);
        let across = span(x, self.wide);
        span(z, self.deep).flat_map(|j| across.clone().map(move |i| (i, j))).filter_map(|(i, j)| {
            let (dx, dz) = (i as f32 * self.cell - x, j as f32 * self.cell - z);
            let far = (dx * dx + dz * dz).sqrt();
            (far <= radius).then_some((j * self.wide + i, far))
        }).collect()
    }

    /// So much more water, or less, at a place.
    pub fn pour(&mut self, at: V, amount: f32) {
        let radius = (amount.abs().sqrt().sqrt() * 1.5).max(self.cell * 1.5);
        let cells = self.round(at.x, at.z, radius);
        let all: f32 = cells.iter().map(|(_, far)| 1.0 - far / (radius + self.cell)).sum();
        for (i, far) in cells {
            let part = (1.0 - far / (radius + self.cell)) / all;
            self.depth[i] = (self.depth[i] + amount * part / (self.cell * self.cell)).max(0.0);
            self.wake(i);
        }
    }
    /// So deep all over.
    pub fn rain(&mut self, deep: f32) {
        self.depth.iter_mut().for_each(|depth| *depth = (*depth + deep).max(0.0));
        self.awake.fill(60);
        self.kept.clear();
    }
    /// The hollow at a place, up to a height. False if the ground there is higher.
    pub fn fill(&mut self, at: V) -> bool {
        let Some(first) = self.over(at.x, at.z).filter(|i| self.bed[*i] < at.y) else { return false };
        let mut seen = vec![false; self.depth.len()];
        let mut next = vec![first];
        seen[first] = true;
        while let Some(i) = next.pop() {
            self.depth[i] = self.depth[i].max(at.y - self.bed[i]);
            self.wake(i);
            let (x, z) = (i % self.wide, i / self.wide);
            let round = [(x > 0).then(|| i - 1), (x + 1 < self.wide).then_some(i + 1), (z > 0).then(|| i - self.wide), (z + 1 < self.deep).then_some(i + self.wide)];
            for k in round.into_iter().flatten().filter(|k| self.bed[*k] < at.y) {
                if !std::mem::replace(&mut seen[k], true) {
                    next.push(k);
                }
            }
        }
        true
    }
    /// A ball dug out of the ground, or put on it.
    pub fn dig(&mut self, at: V, radius: f32, fill: bool) {
        for (i, far) in self.round(at.x, at.z, radius) {
            let half = (radius * radius - far * far).sqrt();
            let (low, high) = (at.y - half, at.y + half);
            let ground = &mut Arc::make_mut(&mut self.ground)[i];
            if fill && low <= *ground {
                *ground = ground.max(high);
            } else if !fill && high >= *ground {
                *ground = ground.min(low);
            }
        }
        self.blocks = None;
    }

    /// The water's top, how deep it is and how fast it goes; None where it is dry.
    fn top(&self, x: f32, z: f32) -> Option<(f32, f32, V)> {
        self.over(x, z).filter(|i| self.depth[*i] > 0.02)?;
        let (fx, fz) = (((x - self.x) / self.cell).clamp(0.0, (self.wide - 1) as f32), ((z - self.z) / self.cell).clamp(0.0, (self.deep - 1) as f32));
        let (i, j) = ((fx as usize).min(self.wide.max(2) - 2), (fz as usize).min(self.deep.max(2) - 2));
        let (fx, fz) = (fx - i as f32, fz - j as f32);
        let (mut all, mut top, mut deep, mut speed) = (0.0, 0.0, 0.0, V::ZERO);
        for (c, share) in [(0, (1.0 - fx) * (1.0 - fz)), (1, fx * (1.0 - fz)), (self.wide, (1.0 - fx) * fz), (self.wide + 1, fx * fz)] {
            let c = j * self.wide + i + c;
            let depth = self.depth[c];
            if depth > 0.02 && share > 0.0 {
                all += share;
                top += (self.bed[c] + depth) * share;
                deep += depth * share;
                let through = v(self.in_x[c] + self.in_x[c + 1], 0.0, self.in_z[c] + self.in_z[c + self.wide]);
                speed += through * (0.5 * share);
            }
        }
        (all > 0.0).then(|| (top / all, deep / all, through(speed * (1.0 / all), deep / all)))
    }

    pub fn step(&mut self, g: f32, seconds: f32, sea: Option<f32>) {
        let (across, down) = self.tiles();
        let wide = self.wide;
        let live: Vec<bool> = (0..across * down).map(|t| {
            let (x, z) = (t % across, t / across);
            (z.saturating_sub(1)..(z + 2).min(down)).any(|z| (x.saturating_sub(1)..(x + 2).min(across)).any(|x| self.awake[z * across + x] > 0))
        }).collect();
        // rows of tiles side by side that are live: cells along x, and along z
        let mut runs = Vec::new();
        for z in 0..down {
            let mut x = 0;
            while x < across {
                let from = x;
                while x < across && live[z * across + x] {
                    x += 1;
                }
                if x > from {
                    runs.push((from * TILE..(x * TILE).min(wide), z * TILE..((z + 1) * TILE).min(self.deep)));
                }
                x += 1;
            }
        }
        if runs.is_empty() {
            return;
        }
        for (tile, _) in live.iter().enumerate().filter(|(_, live)| **live) {
            self.change(tile);
        }
        let deepest = runs.iter().flat_map(|(x, z)| z.clone().map(|j| j * wide + x.start..j * wide + x.end)).fold(0.0_f32, |most, row| self.depth[row].iter().copied().fold(most, f32::max));
        let parts = ((seconds * (g * deepest).sqrt() * 1.7 / self.cell).ceil()).clamp(1.0, 8.0);
        let dt = seconds / parts;
        let (pull, k) = (g * dt / self.cell, dt / self.cell);
        for _ in 0..parts as u32 {
            for (xs, zs) in &runs {
                for j in zs.clone() {
                    let (from, to) = (j * wide + xs.start, j * wide + xs.end);
                    speed_up(Row { bed: [&self.bed[from..to - 1], &self.bed[from + 1..to]], depth: [&self.depth[from..to - 1], &self.depth[from + 1..to]], flow: &mut self.in_x[from + 1..to] }, pull, dt, g * 6.0);
                    if j > zs.start {
                        speed_up(Row { bed: [&self.bed[from - wide..to - wide], &self.bed[from..to]], depth: [&self.depth[from - wide..to - wide], &self.depth[from..to]], flow: &mut self.in_z[from..to] }, pull, dt, g * 6.0);
                    } else if j > 0 {
                        for t in xs.start / TILE..xs.end.div_ceil(TILE) {
                            if live[(j / TILE - 1) * across + t] {
                                let (from, to) = (j * wide + t * TILE, (j * wide + t * TILE + TILE).min(to));
                                speed_up(Row { bed: [&self.bed[from - wide..to - wide], &self.bed[from..to]], depth: [&self.depth[from - wide..to - wide], &self.depth[from..to]], flow: &mut self.in_z[from..to] }, pull, dt, g * 6.0);
                            }
                        }
                    }
                }
            }
            let rows = || runs.iter().flat_map(|(x, z)| z.clone().map(|j| (j * wide + x.start, x.end - x.start)));
            // water shares its speed with the water before and behind it (de Almeida), or it would stand up in spikes where it runs fast
            for (from, n) in rows() {
                let mut last = 0.0;
                for i in from + 1..from + n {
                    let q = self.in_x[i];
                    self.in_x[i] = even(last, q, if i + 1 < from + n { self.in_x[i + 1] } else { 0.0 });
                    last = q;
                }
                if from >= wide {
                    let (before, rest) = self.in_z.split_at_mut(from);
                    let (now, after) = rest.split_at_mut(wide);
                    for ((before, now), after) in before[from - wide..from - wide + n].iter().zip(&mut now[..n]).zip(&after[..n]) {
                        *now = even(*before, *now, *after);
                    }
                }
            }
            for (from, n) in rows() {
                let (depth, share) = (&self.depth[from..from + n], &mut self.share[from..from + n]);
                let (x, x_out, z, z_out) = (&self.in_x[from..from + n], &self.in_x[from + 1..from + 1 + n], &self.in_z[from..from + n], &self.in_z[from + wide..from + wide + n]);
                for i in 0..n {
                    let out = k * ((-x[i]).max(0.0) + x_out[i].max(0.0) + (-z[i]).max(0.0) + z_out[i].max(0.0));
                    share[i] = if out > depth[i] { depth[i] / out } else { 1.0 };
                }
            }
            for (from, n) in rows() {
                let share = &self.share[from..from + n];
                let flow = &mut self.in_x[from + 1..from + n];
                for i in 0..n - 1 {
                    flow[i] *= if flow[i] > 0.0 { share[i] } else { share[i + 1] };
                }
                if from >= wide {
                    let (above, flow) = (&self.share[from - wide..from - wide + n], &mut self.in_z[from..from + n]);
                    for i in 0..n {
                        flow[i] *= if flow[i] > 0.0 { above[i] } else { share[i] };
                    }
                }
            }
            for (from, n) in rows() {
                let depth = &mut self.depth[from..from + n];
                let (x, x_out, z, z_out) = (&self.in_x[from..from + n], &self.in_x[from + 1..from + 1 + n], &self.in_z[from..from + n], &self.in_z[from + wide..from + wide + n]);
                for i in 0..n {
                    depth[i] = (depth[i] + k * (x[i] - x_out[i] + z[i] - z_out[i])).max(0.0);
                }
            }
            if let Some(sea) = sea {
                rows().for_each(|(from, n)| hold(&mut self.depth, &self.bed, sea, from..from + n));
            }
            // what reaches the ground's edge runs off it
            for (from, n) in rows() {
                let (x, z) = (from % wide, from / wide);
                let off = |depth: &mut f32| *depth *= (1.0 - k * (g * *depth).sqrt()).max(0.0);
                if z == 0 || z + 1 == self.deep {
                    self.depth[from..from + n].iter_mut().for_each(off);
                }
                if x == 0 {
                    off(&mut self.depth[from]);
                }
                if x + n == wide {
                    off(&mut self.depth[from + n - 1]);
                }
            }
        }
        for (xs, zs) in &runs {
            for tile in xs.clone().step_by(TILE) {
                let mut moves = false;
                for j in zs.clone() {
                    let (from, to) = (j * wide + tile, j * wide + (tile + TILE).min(xs.end));
                    for depth in &mut self.depth[from..to] {
                        if *depth < FILM {
                            *depth = (*depth - SOAK * seconds).max(0.0);
                        }
                    }
                    let most = |list: &[f32]| list.iter().fold(0.0_f32, |most, q| most.max(q.abs()));
                    moves |= most(&self.in_x[from..to]) > 0.003 || most(&self.in_z[from..to]) > 0.003;
                }
                let t = zs.start / TILE * across + tile / TILE;
                self.awake[t] = if moves { 60 } else { self.awake[t].saturating_sub(1) };
            }
        }
        // what sleeps now is still
        for (t, live) in live.into_iter().enumerate() {
            let (x, z) = (t % across, t / across);
            let near = || (z.saturating_sub(1)..(z + 2).min(down)).any(|z| (x.saturating_sub(1)..(x + 2).min(across)).any(|x| self.awake[z * across + x] > 0));
            if live && !near() {
                for j in z * TILE..((z + 1) * TILE).min(self.deep) {
                    let (from, to) = (j * wide + x * TILE, j * wide + ((x + 1) * TILE).min(wide));
                    self.in_x[from..to].fill(0.0);
                    self.in_z[from..to].fill(0.0);
                    self.share[from..to].fill(1.0); // the tiles beside it look
                }
            }
        }
    }

    /// The bed, from the ground and what stands on it: for each, the box it is in, and its lowest and highest over a place.
    fn lay(&mut self, stands: &[Stands], sea: Option<f32>) {
        let mut bed = self.ground.to_vec();
        for one in stands {
            let half = self.cell * 0.5;
            let span = |low: f32, high: f32, from: f32, count: usize| {
                let (low, high) = (((low - from - half) / self.cell).ceil().max(0.0), ((high - from + half) / self.cell).floor().min(count as f32 - 1.0));
                if high >= low { low as usize..high as usize + 1 } else { 0..0 }
            };
            for j in span(one.low.z, one.high.z, self.z, self.deep) {
                for i in span(one.low.x, one.high.x, self.x, self.wide) {
                    let (x, z) = (self.x + i as f32 * self.cell, self.z + j as f32 * self.cell);
                    let third = self.cell / 3.0;
                    let mut span: Option<(f32, f32)> = None;
                    for (a, b) in (0..9).map(|k| ((k % 3) as f32 - 1.0, (k / 3) as f32 - 1.0)) {
                        if let Some((low, high)) = one.over(x + a * third, z + b * third) {
                            span = Some(span.map_or((low, high), |had| (had.0.min(low), had.1.max(high))));
                        }
                    }
                    let bed = &mut bed[j * self.wide + i];
                    // water goes under a bridge
                    if let Some((_, high)) = span.filter(|(low, _)| *low <= *bed + 0.25) {
                        *bed = bed.max(high);
                    }
                }
            }
        }
        if self.bed.len() == bed.len() {
            for (i, high) in bed.iter().enumerate() {
                if *high != self.bed[i] {
                    self.wake(i);
                }
            }
        }
        self.bed = Arc::new(bed);
        if let Some(sea) = sea {
            let all = 0..self.depth.len();
            hold(&mut self.depth, &self.bed, sea, all);
            self.kept.clear();
        }
    }

    /// What is drawn. For each cell: how high its water's top is, how deep it is (below 0: how far the ground is above the water beside
    /// it; DRY: nothing there), and how fast it goes along x and z. For each tile: whether there is water in it.
    pub fn read(&self, sea: Option<f32>, out: &mut [f32], tiles: &mut [u8]) {
        const DRY: f32 = -50.0;
        let (wide, deep, across) = (self.wide, self.deep, self.tiles().0);
        let of_sea = |i: usize| sea.is_some_and(|sea| self.bed[i] < sea);
        let level = |i: usize| if of_sea(i) { sea.unwrap_or(0.0) - 0.05 } else { self.bed[i] + self.depth[i] };
        let wet = |i: usize| self.depth[i] > 0.01;
        let some: Vec<bool> = (0..self.awake.len()).map(|t| self.cells(t).any(wet)).collect();
        tiles.fill(0);
        for (i, out) in out.chunks_exact_mut(4).enumerate().take(wide * deep) {
            let (x, z) = (i % wide, i / wide);
            out.copy_from_slice(&[self.ground[i] - 1.0, DRY, 0.0, 0.0]);
            let spans = (x.saturating_sub(1)..(x + 2).min(wide), z.saturating_sub(1)..(z + 2).min(deep));
            let (xs, zs) = (spans.0.start / TILE..(spans.0.end - 1) / TILE + 1, spans.1.start / TILE..(spans.1.end - 1) / TILE + 1);
            if !zs.into_iter().any(|z| xs.clone().any(|x| some[z * across + x])) {
                continue;
            }
            let round = || spans.1.clone().flat_map(|z| spans.0.clone().map(move |x| z * wide + x)).filter(|k| wet(*k));
            if wet(i) && !of_sea(i) {
                let speed = through(v(self.in_x[i] + self.in_x[i + 1], 0.0, self.in_z[i] + self.in_z[i + wide]) * 0.5, self.depth[i]);
                let (sum, many) = round().fold((level(i), 1.0), |(sum, many), k| (sum + level(k), many + 1.0));
                out.copy_from_slice(&[(sum / many).max(self.bed[i] + 0.02), self.depth[i], speed.x, speed.z]);
            } else if round().any(|k| !of_sea(k)) {
                let (sum, many) = if wet(i) { (level(i), 1.0) } else { round().fold((0.0, 0.0), |(sum, many), k| (sum + level(k), many + 1.0)) };
                let top = sum / many;
                (out[0], out[1]) = (top, if wet(i) { self.depth[i] } else { (top - self.ground[i]).max(DRY) });
            } else {
                continue;
            }
            for (x, z) in [(x, z), (x.saturating_sub(1), z), (x, z.saturating_sub(1)), (x.saturating_sub(1), z.saturating_sub(1))] {
                tiles[z / TILE * across + x / TILE] = 1;
            }
        }
    }
    /// A tile's water is about to be otherwise.
    fn change(&mut self, tile: usize) {
        if let Some(kept) = self.kept.get_mut(tile) {
            *kept = None;
        }
    }
    /// All of it as it is now. What has not changed since the last time is not copied.
    fn keep(&mut self) -> Was {
        let mut kept = std::mem::take(&mut self.kept);
        kept.resize(self.awake.len(), None);
        let tiles = kept.iter_mut().enumerate().map(|(t, tile)| {
            tile.get_or_insert_with(|| self.cells(t).map(|i| [self.depth[i], self.in_x[i], self.in_z[i]]).collect()).clone()
        }).collect();
        self.kept = kept;
        let (wide, deep, ground, bed) = (self.wide, self.deep, self.ground.clone(), self.bed.clone());
        Was { body: self.body, wide, deep, cell: self.cell, x: self.x, z: self.z, ground, bed, awake: self.awake.clone(), blocks: self.blocks, tiles }
    }
    fn go_back(&mut self, to: &Was) {
        self.kept.resize(to.tiles.len(), None);
        for (t, tile) in to.tiles.iter().enumerate() {
            if self.kept[t].as_ref().is_some_and(|kept| Arc::ptr_eq(kept, tile)) {
                continue;
            }
            for (i, was) in self.cells(t).zip(tile.iter()) {
                [self.depth[i], self.in_x[i], self.in_z[i]] = *was;
                self.share[i] = 1.0;
            }
            self.kept[t] = Some(tile.clone());
        }
        (self.ground, self.bed, self.blocks) = (to.ground.clone(), to.bed.clone(), to.blocks);
        self.awake.clone_from(&to.awake);
    }
    /// One like it, but dry.
    fn like(to: &Was) -> Flow {
        let count = to.wide * to.deep;
        Flow {
            body: to.body, wide: to.wide, deep: to.deep, cell: to.cell, x: to.x, z: to.z, ground: Arc::default(), bed: Arc::default(), depth: vec![0.0; count],
            in_x: vec![0.0; count + 1], in_z: vec![0.0; count + to.wide], awake: vec![], blocks: None, share: vec![1.0; count], kept: vec![],
        }
    }
    pub fn moving(&self) -> bool {
        self.awake.iter().any(|steps| *steps > 0)
    }
    pub fn amount(&self) -> f32 {
        self.depth.iter().sum::<f32>() * self.cell * self.cell
    }
    fn bits(&self) -> impl Iterator<Item = u64> + '_ {
        [&self.depth, &self.in_x, &self.in_z].into_iter().flatten().map(|x| u64::from(x.to_bits()))
    }

    fn write(&self, out: &mut Writer) {
        out.words(&[self.body, self.wide as u32, self.deep as u32]);
        out.numbers(&[self.cell, self.x, self.z]);
        out.all(self.ground.as_slice(), |out, x| out.numbers(&[*x]));
        out.all(self.bed.as_slice(), |out, x| out.numbers(&[*x]));
        out.all(&self.awake, |out, x| out.words(&[u32::from(*x)]));
        // most ground is dry: only tiles with water
        let wet = |t: usize| self.cells(t).any(|i| self.depth[i] != 0.0 || self.in_x[i] != 0.0 || self.in_z[i] != 0.0);
        let tiles: Vec<usize> = (0..self.awake.len()).filter(|t| wet(*t)).collect();
        out.all(&tiles, |out, t| {
            out.words(&[*t as u32]);
            self.cells(*t).for_each(|i| out.numbers(&[self.depth[i], self.in_x[i], self.in_z[i]]));
        });
        out.words(&[u32::from(self.blocks.is_some()), self.blocks.unwrap_or(0) as u32, (self.blocks.unwrap_or(0) >> 32) as u32]);
    }
    fn cells(&self, tile: usize) -> impl Iterator<Item = usize> {
        let (across, wide, deep) = (self.tiles().0, self.wide, self.deep);
        let (x, z) = (tile % across * TILE, tile / across * TILE);
        (z..(z + TILE).min(deep)).flat_map(move |j| (x..(x + TILE).min(wide)).map(move |i| j * wide + i))
    }
    fn read_saved(from: &mut Reader) -> Option<Flow> {
        let (body, wide, deep) = (from.word()?, from.word()? as usize, from.word()? as usize);
        let [cell, x, z] = [from.number()?, from.number()?, from.number()?];
        let (ground, bed) = (from.all(Reader::number)?, from.all(Reader::number)?);
        let awake = from.all(|from| Some(from.word()? as u8))?;
        let count = ground.len();
        let mut flow = Flow { body, wide, deep, cell, x, z, ground: Arc::new(ground), bed: Arc::new(bed), depth: vec![0.0; count], in_x: vec![0.0; count + 1], in_z: vec![0.0; count + wide], awake, blocks: None, share: vec![1.0; count], kept: vec![] };
        from.all(|from| {
            let tile = from.word()? as usize;
            for i in flow.cells(tile) {
                (flow.depth[i], flow.in_x[i], flow.in_z[i]) = (from.number()?, from.number()?, from.number()?);
            }
            Some(())
        })?;
        let (some, low, high) = (from.word()?, from.word()?, from.word()?);
        flow.blocks = (some == 1).then_some(u64::from(low) | u64::from(high) << 32);
        Some(flow)
    }
}

/// A body that holds water back.
struct Stands {
    shape: Shape,
    at: V,
    turn: Turn,
    native: u64,
    low: V,
    high: V,
}
impl Stands {
    fn over(&self, x: f32, z: f32) -> Option<(f32, f32)> {
        let (top, bottom) = (v(x, self.high.y + 1.0, z), v(x, self.low.y - 1.0, z));
        let far = top.y - bottom.y;
        if matches!(self.shape, Shape::Hull | Shape::Mesh) {
            let (mut low, mut high) = (0.0, 0.0);
            // Safe: the body is alive.
            return unsafe { box3d::pb_over(self.native, &v3(top), far, &mut low, &mut high) }.then_some((low, high));
        }
        let placed = Placed { shape: self.shape, at: self.at, axes: self.turn.axes() };
        let down = touch::ray(&placed, top, v(0.0, -far, 0.0))?.0;
        let up = touch::ray(&placed, bottom, v(0.0, far, 0.0)).map_or(1.0 - down, |hit| hit.0);
        Some((bottom.y + up * far, top.y - down * far))
    }
}

/// What floats, as a box: its middle from the body's centre of mass, half its size, and how much water it takes the place of.
struct Bulk {
    heart: V,
    middle: V,
    half: V,
    volume: f32,
}

#[derive(Default)]
pub struct Water {
    pub sea: Option<Sea>,
    /// Seconds, for the waves.
    pub time: f64,
    waves: Option<Waves>,
    pub flows: Vec<Flow>,
    /// Bodies that are ground of a flow's already, so do not hold it back.
    pub passed: Vec<u32>,
    /// Where something fell in during the last step, and how hard.
    pub splashes: Vec<(V, f32)>,
    /// What is at the water's top: where, how fast, and how wide it is.
    pub floating: Vec<(V, V, f32)>,
}
impl Water {
    fn roll(&mut self) {
        self.waves = self.sea.filter(|sea| sea.high > 0.0).map(|sea| Waves::new(self.time, sea.high, sea.metre));
    }
    pub(super) fn moment(&mut self) -> Moment {
        let flows = self.flows.iter_mut().map(Flow::keep).collect();
        Moment { sea: self.sea, time: self.time, flows, passed: self.passed.clone(), splashes: self.splashes.clone(), floating: self.floating.clone() }
    }
    pub(super) fn go_back(&mut self, to: &Moment) {
        let mut now = std::mem::take(&mut self.flows);
        self.flows = to.flows.iter().map(|was| {
            let same = now.iter().position(|flow| (flow.body, flow.wide, flow.deep, flow.cell, flow.x, flow.z) == (was.body, was.wide, was.deep, was.cell, was.x, was.z));
            let mut flow = same.map_or_else(|| Flow::like(was), |i| now.swap_remove(i));
            flow.go_back(was);
            flow
        }).collect();
        (self.sea, self.time) = (to.sea, to.time);
        self.passed.clone_from(&to.passed);
        self.splashes.clone_from(&to.splashes);
        self.floating.clone_from(&to.floating);
        self.roll();
    }
    pub(super) fn write(&self, out: &mut Writer) {
        out.all(self.sea.as_slice(), |out, sea| out.numbers(&[sea.level, sea.high, sea.metre, sea.x, sea.z]));
        out.words(&[self.time.to_bits() as u32, (self.time.to_bits() >> 32) as u32]);
        out.all(&self.passed, |out, id| out.words(&[*id]));
        out.all(&self.flows, |out, flow| flow.write(out));
    }
    pub(super) fn read(from: &mut Reader) -> Option<Water> {
        let sea = from.all(|from| Some(Sea { level: from.number()?, high: from.number()?, metre: from.number()?, x: from.number()?, z: from.number()? }))?.pop();
        let time = f64::from_bits(u64::from(from.word()?) | u64::from(from.word()?) << 32);
        let mut water = Water { sea, time, waves: None, passed: from.all(Reader::word)?, flows: from.all(Flow::read_saved)?, splashes: vec![], floating: vec![] };
        water.roll();
        Some(water)
    }
    pub(super) fn bits(&self) -> impl Iterator<Item = u64> + '_ {
        self.flows.iter().flat_map(Flow::bits)
    }
}

impl World {
    /// The water of the ground at a place; made when first asked for.
    fn flow_at(&mut self, at: V) -> Option<&mut Flow> {
        if let Some(i) = self.water.flows.iter().position(|flow| flow.over(at.x, at.z).is_some()) {
            return self.water.flows.get_mut(i);
        }
        let id = (0..self.bodies.len()).find(|id| {
            let body = &self.bodies[*id];
            matches!(body.shape, Shape::Land(i) if body.alive && self.lands[i as usize].under(at - body.at).is_some())
        })?;
        let Shape::Land(i) = self.bodies[id].shape else { return None };
        self.water.flows.push(Flow::new(id as u32, &self.lands[i as usize], self.bodies[id].at));
        self.block();
        self.water.flows.last_mut()
    }
    /// So many cubic metres of water, at a place on ground; below 0 takes water away. False if there is no ground.
    pub fn pour(&mut self, at: V, amount: f32) -> bool {
        (at.len2() + amount).is_finite() && self.flow_at(at).map(|flow| flow.pour(at, amount)).is_some()
    }
    /// Fills the hollow at a place with water, as high as the place. False if there is none.
    pub fn fill(&mut self, at: V) -> bool {
        at.len2().is_finite() && self.flow_at(at).is_some() && {
            self.block();
            self.flow_at(at).is_some_and(|flow| flow.fill(at))
        }
    }
    /// So many metres of rain, on all the ground.
    pub fn rain(&mut self, deep: f32) {
        for id in 0..self.bodies.len() {
            if self.bodies[id].alive && matches!(self.bodies[id].shape, Shape::Land(_)) {
                self.flow_at(self.bodies[id].at);
            }
        }
        self.water.flows.iter_mut().for_each(|flow| flow.rain(deep));
    }
    /// Ground for water that is no body's: land that can be dug.
    pub fn add_flow(&mut self, land: &Land, at: V) {
        self.water.flows.retain(|flow| flow.body != u32::MAX);
        self.water.flows.push(Flow::new(u32::MAX, land, at));
        self.block();
    }
    /// Another shape for ground, as many heights; what lies on it wakes, and its water runs over it. False if it is none.
    pub fn set_land(&mut self, id: u32, heights: Vec<f32>) -> bool {
        let Some((native, Shape::Land(i), at)) = self.body(id).map(|body| (body.native, body.shape, body.at)) else { return false };
        let old = &self.lands[i as usize];
        let Some(land) = Land::new(old.wide, old.deep, old.cell, heights) else { return false };
        let turned = Self::turned(&land);
        let mut keep = std::ptr::null_mut();
        // Safe: it is alive, and the list lives for the call.
        if !unsafe { box3d::pb_set_mesh(self.native, native, &Self::made_land(&land, &turned), &mut keep) } {
            return false;
        }
        self.lookout(id, box3d::LAND, keep);
        for flow in self.water.flows.iter_mut().filter(|flow| flow.body == id) {
            flow.take(&land, at.y);
        }
        self.lands[i as usize] = Arc::new(land);
        true
    }

    /// The water's top at a place, how deep it is, and how fast it goes.
    pub fn water_at(&self, x: f32, z: f32) -> Option<(f32, f32, V)> {
        let sea = || {
            let sea = self.water.sea.as_ref()?;
            let ground = self.bodies.iter().filter(|body| body.alive).filter_map(|body| {
                let Shape::Land(i) = body.shape else { return None };
                Some(self.lands[i as usize].under(v(x, 0.0, z) - body.at)?.0 + body.at.y)
            }).reduce(f32::max);
            let depth = ground.map_or(1e6, |ground| sea.level - ground);
            if depth <= 0.0 {
                return None;
            }
            let part = (depth / (sea.high * 2.5).max(1e-6)).min(1.0);
            let (up, speed) = self.water.waves.as_ref().map_or((0.0, V::ZERO), |waves| waves.at(x - sea.x, z - sea.z, part * part * (3.0 - 2.0 * part)));
            Some((sea.level + up, depth + up, speed))
        };
        let flow = self.water.flows.iter().filter_map(|flow| flow.top(x, z)).reduce(|a, b| if b.0 > a.0 { b } else { a });
        // what a flow has of the sea has the sea's waves
        let high = self.water.sea.map_or(f32::MIN, |sea| sea.level + 0.1);
        flow.filter(|flow| flow.0 > high).or_else(sea).or(flow)
    }

    /// The sea, or none; with what its waves count their places from.
    pub fn set_sea(&mut self, sea: Option<Sea>) {
        if sea.map(|sea| sea.level) != self.water.sea.map(|sea| sea.level) {
            self.water.flows.iter_mut().for_each(|flow| flow.blocks = None);
        }
        if sea != self.water.sea {
            self.water.sea = sea;
            self.water.roll();
        }
    }

    /// Looks again at what holds water back, if any of it has moved.
    fn block(&mut self) {
        let mut stands = Vec::new();
        let mut hash = 0xcbf2_9ce4_8422_2325_u64;
        for (id, body) in self.bodies.iter().enumerate().filter(|(_, body)| body.alive && !body.ghost && !matches!(body.shape, Shape::Land(_))) {
            // what is lighter than water goes with it
            if body.moves() && 1.0 / body.inverse_mass < HEAVY * 0.9 * self.bulk(body).volume || self.water.passed.contains(&(id as u32)) {
                continue;
            }
            let [at, turn] = [body.at, body.turn.v];
            for part in [f32::from_bits(id as u32), at.x, at.y, at.z, turn.x, turn.y, turn.z, body.turn.w] {
                hash = (hash ^ u64::from(part.to_bits())).wrapping_mul(0x0100_0000_01b3);
            }
            stands.push(body);
        }
        if self.water.flows.iter().all(|flow| flow.blocks == Some(hash)) {
            return;
        }
        let mut stands: Vec<Stands> = stands.into_iter().map(|body| {
            let (mut low, mut high) = ([0.0; 3], [0.0; 3]);
            // Safe: it is alive.
            unsafe { box3d::pb_bounds(body.native, &mut low, &mut high) };
            Stands { shape: body.shape, at: body.at, turn: body.turn, native: body.native, low: box3d::of(low), high: box3d::of(high) }
        }).collect();
        stands.sort_by(|a, b| a.low.y.total_cmp(&b.low.y));
        let sea = self.water.sea.map(|sea| sea.level);
        for flow in self.water.flows.iter_mut().filter(|flow| flow.blocks != Some(hash)) {
            flow.lay(&stands, sea);
            flow.blocks = Some(hash);
        }
    }

    fn bulk(&self, body: &Body) -> Bulk {
        let mut bulk = Bulk { heart: V::ZERO, middle: V::ZERO, half: v(0.1, 0.1, 0.1), volume: 0.001 };
        match body.shape {
            Shape::Sphere(r) => (bulk.half, bulk.volume) = (v(r, r, r), 4.19 * r * r * r),
            Shape::Capsule(r, half) => (bulk.half, bulk.volume) = (v(r, half + r, r), (4.0 / 3.0 * r + 2.0 * half) * std::f32::consts::PI * r * r),
            Shape::Box(h) => (bulk.half, bulk.volume) = (h, 8.0 * h.x * h.y * h.z),
            Shape::Hull => {
                let mut out = [0.0; 10];
                // Safe: it is alive, and a hull.
                unsafe { box3d::pb_hull(body.native, &mut out) };
                let [x, y, z, a, b, c, d, e, f, volume] = out;
                let (heart, low, high) = (v(x, y, z), v(a, b, c), v(d, e, f));
                bulk = Bulk { heart, middle: (low + high) * 0.5 - heart, half: (high - low) * 0.5, volume };
            }
            Shape::Land(_) | Shape::Mesh => {}
        }
        bulk
    }

    /// Water flows, and holds up and carries what is in it.
    pub(super) fn float(&mut self, dt: f32) {
        self.water.splashes.clear();
        self.water.floating.clear();
        if self.water.sea.is_none() && self.water.flows.is_empty() {
            return;
        }
        let g = (-self.gravity.y).max(0.0);
        self.water.time += f64::from(dt);
        self.water.roll();
        if !self.water.flows.is_empty() {
            self.block();
            let sea = self.water.sea.map(|sea| sea.level);
            self.water.flows.iter_mut().for_each(|flow| flow.step(g, dt, sea));
        }
        let highest = self.water.sea.map_or(f32::MIN, |sea| sea.level + sea.high);
        for id in 0..self.bodies.len() {
            let body = self.bodies[id];
            if !body.alive || !body.moves() || body.ghost {
                continue;
            }
            let bulk = self.bulk(&body);
            let reach = bulk.half.len();
            let heart = body.at + body.turn.apply(bulk.heart);
            let low = heart.y - reach;
            if low > highest && !self.water.flows.iter().any(|flow| flow.top(heart.x, heart.z).is_some_and(|top| top.0 > low)) {
                self.bodies[id].wet = 0.0;
                continue;
            }
            if body.wet > 0.0 && body.wet < 0.98 && !body.asleep {
                self.water.floating.push((heart, body.velocity, bulk.half.x.max(bulk.half.z.min(bulk.half.y * 3.0))));
            }
            let (force, twist, wet) = self.held_up(&body, &bulk, heart, g, dt);
            if body.asleep {
                if (wet - body.wet).abs() > 0.03 {
                    self.wake(id as u32);
                }
                continue;
            }
            if body.wet == 0.0 && wet > 0.0 && body.velocity.y < -1.5 {
                self.water.splashes.push((heart, -body.velocity.y * reach));
            }
            self.bodies[id].wet = wet;
            if wet > 0.0 {
                // Safe: it is alive.
                unsafe { box3d::pb_force(body.native, &v3(force), &v3(twist)) };
            }
        }
    }

    /// The water's push and twist on a body, and how much of it is under.
    fn held_up(&self, body: &Body, bulk: &Bulk, heart: V, g: f32, dt: f32) -> (V, V, f32) {
        let half = bulk.half;
        let axes = body.turn.axes();
        // the water round it as a slope
        let wide = |axis: fn(V) -> f32| (0..3).map(|i| axis(axes[i]).abs() * half.get(i)).sum::<f32>() + self.water.flows.first().map_or(0.0, |flow| flow.cell * 0.5);
        let (x, z) = (wide(|axis| axis.x), wide(|axis| axis.z));
        let round = [(-x, 0.0), (x, 0.0), (0.0, -z), (0.0, z)].map(|(x, z)| self.water_at(heart.x + x, heart.z + z));
        let (mut many, mut height, mut speed) = (0.0, 0.0, V::ZERO);
        for (top, _, way) in round.iter().flatten() {
            (many, height, speed) = (many + 1.0, height + top, speed + *way);
        }
        if many == 0.0 {
            return (V::ZERO, V::ZERO, 0.0);
        }
        (height, speed) = (height / many, speed * (1.0 / many));
        let slope = |a: usize, far: f32| match (round[a], round[a + 1]) {
            (Some(a), Some(b)) => ((b.0 - a.0) / (2.0 * far)).clamp(-1.0, 1.0),
            (Some(a), None) => (-a.1 / (2.0 * far)).clamp(-1.0, 0.0),
            (None, Some(b)) => (b.1 / (2.0 * far)).clamp(0.0, 1.0),
            (None, None) => 0.0,
        };
        let (lean_x, lean_z) = (slope(0, x), slope(2, z));
        // pressed by water on one side only: the slope is no one's level
        let (tilt_x, tilt_z) = (if round[0].is_some() && round[1].is_some() { lean_x } else { 0.0 }, if round[2].is_some() && round[3].is_some() { lean_z } else { 0.0 });

        let mass = 1.0 / body.inverse_mass;
        // people float with their heads out, whatever they weigh
        let lift = if body.upright { 1.18 } else { (HEAVY * bulk.volume / mass).min(LIFT) };
        let least = half.x.min(half.y).min(half.z);
        let count = if matches!(body.shape, Shape::Sphere(_)) { [1, 1, 1] } else { [half.x, half.y, half.z].map(|half| if half > 3.0 * least { 4 } else { 2 }) };
        let part = v(half.x / count[0] as f32, half.y / count[1] as f32, half.z / count[2] as f32);
        let one = mass / (count[0] * count[1] * count[2]) as f32;
        let tall = (0..3).map(|i| axes[i].y.abs() * part.get(i)).sum::<f32>().max(1e-4);
        // a long thing slips through water the long way
        let blunt: [f32; 3] = std::array::from_fn(|i| {
            let other = [half.get((i + 1) % 3), half.get((i + 2) % 3)];
            let part = other[0].max(other[1]) / half.get(i).max(1e-3);
            lift * 0.55 * (part * part).clamp(0.08, 1.0) / (2.0 * half.get(i)).max(0.05)
        });
        let (mut force, mut twist, mut wet) = (V::ZERO, V::ZERO, 0.0);
        for i in 0..count[0] * count[1] * count[2] {
            let spot = [(i % count[0], 0), (i / count[0] % count[1], 1), (i / count[0] / count[1], 2)];
            let arm = spot.into_iter().fold(body.turn.apply(bulk.middle), |sum, (k, axis)| sum + axes[axis] * (part.get(axis) * (2 * k + 1) as f32 - half.get(axis)));
            let top = height + tilt_x * arm.x + tilt_z * arm.z;
            let under = ((top - (heart.y + arm.y - tall)) / (2.0 * tall)).clamp(0.0, 1.0);
            if under == 0.0 {
                continue;
            }
            wet += under;
            let past = speed - (body.velocity + body.spin.cross(arm));
            let mut push = v(-lean_x, 1.0, -lean_z) * (one * lift * under * g);
            for (axis, blunt) in axes.iter().zip(blunt) {
                let along = past.dot(*axis);
                let rate = (blunt * along.abs() + 0.8) * under * dt;
                push += *axis * (one * along * rate / (1.0 + rate) / dt);
            }
            force += push;
            twist += arm.cross(push);
        }
        (force, twist, wet * one * body.inverse_mass)
    }

    /// Drives a body through the water it is in, as a boat: its front is -z. gas and steer: -1 to 1 (right). Call it each step.
    pub fn sail(&mut self, id: u32, gas: f32, steer: f32, speed: f32) {
        let Some(wet) = self.body(id).filter(|body| body.moves()).map(|body| body.wet.min(0.3) / 0.3) else { return };
        if wet == 0.0 || !(gas + steer + speed).is_finite() {
            return;
        }
        let dt = 1.0 / 60.0;
        let (gas, steer, speed) = (gas.clamp(-1.0, 1.0), steer.clamp(-1.0, 1.0), speed.max(0.1));
        let Some(mut body) = self.change(id) else { return };
        let [x, up, z] = body.turn.axes();
        let ahead = v(-z.x, 0.0, -z.z).unit();
        let aside = v(x.x, 0.0, x.z).unit();
        let fast = body.velocity.dot(ahead);
        if gas != 0.0 {
            let most = speed * 0.6;
            body.velocity += ahead * (((gas * speed - fast) * 2.0).clamp(-most, most) * wet * dt);
        }
        let keel = body.velocity.dot(aside);
        body.velocity += aside * (-keel * 1.5 * wet * dt);
        // the rudder needs some speed, and a boat comes upright again
        let turn = -steer * (fast / (speed * 0.3)).clamp(-1.0, 1.0) * 0.9;
        let round = (turn - body.spin.y) * 2.5;
        body.spin += (v(0.0, round, 0.0) + up.cross(v(0.0, 1.0, 0.0)) * 4.0) * (wet * dt);
    }
}
