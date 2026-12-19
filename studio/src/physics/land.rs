//! Ground from a grid of heights. Solid below: what sinks in comes up (World::lift).
use crate::physics::math::{v, V};

#[derive(Clone, Debug)]
pub struct Land {
    /// Heights along x and along z.
    pub wide: usize,
    pub deep: usize,
    pub cell: f32,
    pub heights: Vec<f32>,
    /// Its lowest and highest.
    span: [f32; 2],
}

impl Land {
    /// None for a grid that is no ground.
    pub fn new(wide: usize, deep: usize, cell: f32, heights: Vec<f32>) -> Option<Land> {
        (wide >= 2 && deep >= 2 && cell > 0.0 && heights.len() == wide * deep && heights.iter().all(|h| h.is_finite()))
            .then(|| Land { wide, deep, cell, span: [heights.iter().copied().fold(f32::MAX, f32::min), heights.iter().copied().fold(f32::MIN, f32::max)], heights })
    }

    /// Half its size, and its middle above or below its place.
    pub fn bounds(&self) -> (V, f32) {
        let [low, high] = self.span;
        (v((self.wide - 1) as f32 * self.cell * 0.5, (high - low) * 0.5, (self.deep - 1) as f32 * self.cell * 0.5), (high + low) * 0.5)
    }

    fn corner(&self, i: usize, j: usize) -> V {
        v((i as f32 - (self.wide - 1) as f32 * 0.5) * self.cell, self.heights[j * self.wide + i], (j as f32 - (self.deep - 1) as f32 * 0.5) * self.cell)
    }

    fn triangles(&self, i: usize, j: usize) -> [[V; 3]; 2] {
        let (a, b, c, d) = (self.corner(i, j), self.corner(i + 1, j), self.corner(i, j + 1), self.corner(i + 1, j + 1));
        [[a, c, d], [a, d, b]]
    }

    /// The cells from a place less `r` to it plus `r`: first and last along x and z, or None off the land.
    fn cells(&self, p: V, r: f32) -> Option<[usize; 4]> {
        let span = |x: f32, count: usize| {
            let x = x / self.cell + (count - 1) as f32 * 0.5;
            let (low, high) = ((x - r / self.cell).floor(), (x + r / self.cell).floor());
            (high >= 0.0 && low <= (count - 2) as f32).then(|| (low.max(0.0) as usize, (high as usize).min(count - 2)))
        };
        let (x, z) = (span(p.x, self.wide)?, span(p.z, self.deep)?);
        Some([x.0, x.1, z.0, z.1])
    }

    /// The ground's height and direction at a place on it.
    pub fn under(&self, p: V) -> Option<(f32, V)> {
        let [i, _, j, _] = self.cells(p, 0.0)?;
        let a = self.corner(i, j);
        let (x, z) = (p.x - a.x, p.z - a.z);
        if x > self.cell || z > self.cell {
            return None;
        }
        let [p0, p1, p2] = self.triangles(i, j)[usize::from(x > z)];
        let n = (p1 - p0).cross(p2 - p0).unit_or(v(0.0, 1.0, 0.0));
        Some((p0.y - (n.x * (p.x - p0.x) + n.z * (p.z - p0.z)) / n.y, n))
    }
}
