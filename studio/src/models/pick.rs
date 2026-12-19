//! Some of a part's faces, to be changed by themselves; and new edges to pick between.
use crate::models::{Face, Part};
use crate::vector::double::V;
use std::collections::HashMap;

impl Part {
    /// Picks the faces whose middle is between two corners and, unless `way` is nothing, that look that way. Gives how many.
    pub fn pick(&mut self, low: V, high: V, way: V) -> usize {
        self.held = None;
        let any = way.len() < 1e-9;
        let way = way.unit();
        let inside = |p: V| p.x >= low.x && p.x <= high.x && p.y >= low.y && p.y <= high.y && p.z >= low.z && p.z <= high.z;
        let found: Vec<usize> = (0..self.faces.len()).filter(|i| {
            let face = &self.faces[*i];
            inside(self.middle(face)) && (any || self.normal(face).dot(way) > 0.7)
        }).collect();
        let many = found.len();
        self.picked = (many > 0).then_some(found);
        many
    }

    /// All of it again.
    pub fn unpick(&mut self) {
        self.picked = None;
    }

    pub fn has_picked(&self) -> bool {
        self.picked.is_some()
    }

    /// Changes the places of the picked faces' corners, given from the middle of them all.
    pub fn map_picked(&mut self, change: impl Fn(V) -> V) {
        let Some(picked) = &self.picked else { return };
        let mut corners: Vec<u32> = picked.iter().flat_map(|i| self.faces[*i].at.iter().copied()).collect();
        corners.sort_unstable();
        corners.dedup();
        let middle = corners.iter().fold(V::ZERO, |sum, i| sum + self.points[*i as usize]) * (1.0 / corners.len().max(1) as f64);
        for i in corners {
            let p = &mut self.points[i as usize];
            *p = middle + change(*p - middle);
        }
        self.clean = false;
    }

    /// The picked faces, or all, in a paint.
    pub fn dye(&mut self, paint: u32) {
        match &self.picked {
            Some(picked) => picked.iter().for_each(|i| self.faces[*i].paint = paint),
            None => self.faces.iter_mut().for_each(|face| face.paint = paint),
        }
    }

    /// New edges all round where a plane goes through: `way` from the model's middle by `far`. Its shape stays.
    pub fn slice(&mut self, way: V, far: f64) {
        let way = way.unit();
        let near = 1e-6;
        let side: Vec<f64> = self.points.iter().map(|p| {
            let s = p.dot(way) - far;
            if s.abs() < near { 0.0 } else { s }
        }).collect();
        let mut new: HashMap<(u32, u32), u32> = HashMap::new();
        let mut made: Vec<Face> = Vec::new();
        for face in std::mem::take(&mut self.faces) {
            let n = face.at.len();
            let mut at: Vec<u32> = Vec::with_capacity(n + 2);
            let mut on: Vec<usize> = Vec::new(); // where in `at` the plane's points are
            for k in 0..n {
                let (a, b) = (face.at[k], face.at[(k + 1) % n]);
                let (s, t) = (side[a as usize], side[b as usize]);
                at.push(a);
                if s == 0.0 {
                    on.push(at.len() - 1);
                }
                if s * t < 0.0 {
                    let key = (a.min(b), a.max(b));
                    let i = *new.entry(key).or_insert_with(|| {
                        let (p, q) = (self.points[key.0 as usize], self.points[key.1 as usize]);
                        let (s, t) = (side[key.0 as usize], side[key.1 as usize]);
                        self.points.push(p + (q - p) * (s / (s - t)));
                        self.points.len() as u32 - 1
                    });
                    at.push(i);
                    on.push(at.len() - 1);
                }
            }
            // crossed once, and not only along an edge of it: two faces
            match on[..] {
                [i, j] if j - i > 1 && j - i < at.len() - 1 => {
                    let rest = at[j..].iter().chain(&at[..=i]).copied().collect();
                    made.push(Face { at: at[i..=j].to_vec(), paint: face.paint });
                    made.push(Face { at: rest, paint: face.paint });
                }
                _ => made.push(Face { at, paint: face.paint }),
            }
        }
        self.faces = made;
        self.held = None;
        self.picked = None;
    }
}

#[cfg(test)]
mod tests {
    use crate::models::Part;
    use crate::vector::double::v;

    #[test]
    fn a_window_is_sliced_picked_and_pushed_in() {
        let mut part = Part::block(v(2.0, 2.0, 2.0));
        for far in [-0.5, 0.5] {
            part.slice(v(1.0, 0.0, 0.0), far);
            part.slice(v(0.0, 1.0, 0.0), far);
        }
        assert!(part.closed() && (part.volume() - 8.0).abs() < 1e-9);
        // the middle of the front
        assert_eq!(part.pick(v(-0.4, -0.4, 0.9), v(0.4, 0.4, 1.1), v(0.0, 0.0, 1.0)), 1);
        part.pull(v(0.0, 0.0, 1.0), -0.5, 1.0);
        assert!(part.closed());
        assert!((part.volume() - 7.5).abs() < 1e-9, "{}", part.volume());
        // still picked: pushed on by itself
        part.map_picked(|p| p + v(0.0, 0.0, -0.5));
        assert!((part.volume() - 7.0).abs() < 1e-9, "{}", part.volume());
        part.dye(7);
        assert_eq!(part.faces.iter().filter(|face| face.paint == 7).count(), 1);
        assert_eq!(part.pick(v(5.0, 5.0, 5.0), v(6.0, 6.0, 6.0), v(0.0, 0.0, 0.0)), 0);
        assert!(!part.has_picked());
    }

    #[test]
    fn only_picked_edges_are_bevelled() {
        let mut part = Part::block(v(2.0, 2.0, 2.0));
        part.pick(v(-9.0, 0.9, -9.0), v(9.0, 9.0, 9.0), v(0.0, 1.0, 0.0));
        part.bevel(0.2, 1);
        let (low, high) = part.bounds();
        let wide = |y: f64| part.points.iter().filter(|p| (p.y - y).abs() < 1e-6).map(|p| p.x).fold(-9.0, f64::max);
        assert!(part.closed());
        assert!((wide(low.y) - 1.0).abs() < 1e-6 && (wide(high.y) - 0.8).abs() < 1e-6);
    }
}
