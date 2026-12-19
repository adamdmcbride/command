//! A model broken into pieces: each is what is nearest to one of some places inside it.
use crate::models::{Face, Join, Part, Wrong};
use crate::noise::chance;
use crate::vector::double::{v, V};
use std::collections::HashMap;

pub struct Piece {
    pub part: Part,
    /// Its middle by weight, and what it holds in cubic metres (a sheet: next to nothing).
    pub middle: V,
    pub volume: f64,
}

impl Part {
    /// Each solid by itself: faces that share corners.
    fn solids(&self) -> Vec<Part> {
        let mut above: Vec<u32> = (0..self.points.len() as u32).collect();
        fn top(above: &mut [u32], mut i: u32) -> u32 {
            while above[i as usize] != i {
                above[i as usize] = above[above[i as usize] as usize];
                i = above[i as usize];
            }
            i
        }
        for face in &self.faces {
            for pair in face.at.windows(2) {
                let (a, b) = (top(&mut above, pair[0]), top(&mut above, pair[1]));
                above[a.max(b) as usize] = a.min(b);
            }
        }
        let mut number: HashMap<u32, usize> = HashMap::new();
        let mut made: Vec<Part> = Vec::new();
        let mut to: HashMap<u32, u32> = HashMap::new();
        for face in &self.faces {
            let i = *number.entry(top(&mut above, face.at[0])).or_insert_with(|| {
                made.push(Part::default());
                made.len() - 1
            });
            let solid = &mut made[i];
            let at = face.at.iter().map(|k| *to.entry(*k).or_insert_with(|| {
                solid.points.push(self.points[*k as usize]);
                solid.points.len() as u32 - 1
            })).collect();
            solid.faces.push(Face { at, paint: face.paint });
        }
        made
    }

    /// Whether a place is inside a solid: a line straight up from it goes out of the solid once more than in.
    fn holds(&self, p: V) -> bool {
        let mut out = 0.0;
        for face in &self.faces {
            for i in 1..face.at.len() - 1 {
                let [a, b, c] = [0, i, i + 1].map(|k| self.points[face.at[k] as usize] - p);
                let side = |p: V, q: V| p.x * q.z - p.z * q.x;
                let (x, y, z) = (side(a, b), side(b, c), side(c, a));
                if (x >= 0.0 && y >= 0.0 && z >= 0.0 || x <= 0.0 && y <= 0.0 && z <= 0.0) && x + y + z != 0.0 {
                    let high = (a.y * y + b.y * z + c.y * x) / (x + y + z);
                    if high > 0.0 {
                        out += (x + y + z).signum();
                    }
                }
            }
        }
        out != 0.0
    }

    fn weight(&self) -> (V, f64) {
        let o = self.points.iter().fold(V::ZERO, |sum, p| sum + *p) * (1.0 / self.points.len().max(1) as f64);
        let (mut sum, mut all) = (V::ZERO, 0.0);
        for face in &self.faces {
            for i in 1..face.at.len() - 1 {
                let [a, b, c] = [0, i, i + 1].map(|k| self.points[face.at[k] as usize] - o);
                let six = a.dot(b.cross(c));
                sum += (a + b + c) * (six / 4.0);
                all += six;
            }
        }
        if all > 1e-9 { (o + sum * (1.0 / all), all / 6.0) } else { (o, 0.0) }
    }

    /// Cut by a plane: only what is behind it is kept, if this has no hollows.
    fn behind(&mut self, n: V, far: f64) {
        let (mut faces, mut points): (Vec<Face>, Vec<V>) = (Vec::new(), Vec::new());
        let mut rim: Vec<V> = Vec::new();
        for face in &self.faces {
            let mut kept = Vec::new();
            for i in 0..face.at.len() {
                let (p, q) = (self.points[face.at[i] as usize], self.points[face.at[(i + 1) % face.at.len()] as usize]);
                let (d, e) = (n.dot(p) - far, n.dot(q) - far);
                if d <= 0.0 {
                    kept.push(p);
                }
                if d * e < 0.0 {
                    let m = p.mix(q, d / (d - e));
                    kept.push(m);
                    rim.push(m);
                }
            }
            if kept.len() > 2 {
                let first = points.len() as u32;
                faces.push(Face { at: (first..first + kept.len() as u32).collect(), paint: face.paint });
                points.extend(kept);
            }
        }
        if rim.len() > 2 {
            let middle = rim.iter().fold(V::ZERO, |sum, p| sum + *p) * (1.0 / rim.len() as f64);
            let side = if n.x.abs() < 0.7 { v(1.0, 0.0, 0.0) } else { v(0.0, 1.0, 0.0) }.cross(n).unit();
            let other = n.cross(side);
            // round the middle, by an angle that needs no trigonometry
            let around = |p: &V| {
                let (x, y) = ((*p - middle).dot(side), (*p - middle).dot(other));
                let part = x / (x.abs() + y.abs()).max(1e-300);
                if y < 0.0 { part - 1.0 } else { 1.0 - part }
            };
            rim.sort_by(|a, b| around(a).total_cmp(&around(b)));
            rim.dedup_by(|a, b| (*a - *b).len() < 1e-9);
            if rim.len() > 2 {
                let first = points.len() as u32;
                faces.push(Face { at: (first..first + rim.len() as u32).collect(), paint: 0 });
                points.extend(rim);
            }
        }
        (self.faces, self.points) = (faces, points);
    }
}

/// Gives also the worst that went wrong in a cut, if anything did.
pub fn broken(parts: &[Part], count: usize, seed: u64) -> (Vec<Piece>, Option<Wrong>) {
    let solids: Vec<(Part, bool)> = parts.iter().flat_map(|part| part.solids()).map(|solid| {
        let whole = solid.closed() && solid.volume() > 1e-9;
        (solid, whole)
    }).collect();
    let mut all = Part::default();
    solids.iter().for_each(|(solid, _)| all.append(solid));
    if all.points.is_empty() {
        return (Vec::new(), None);
    }
    let (low, high) = all.bounds();
    let size = high - low;
    let mut state = seed.wrapping_mul(0x9e37_79b9_7f4a_7c15) ^ 0x51;
    // places inside it, each as far as may be from the others
    let mut places: Vec<V> = Vec::new();
    let mut tried: Vec<V> = Vec::new();
    for _ in 0..count * 60 {
        let p = low + v(size.x * chance(&mut state), size.y * chance(&mut state), size.z * chance(&mut state));
        if solids.iter().any(|(solid, whole)| *whole && solid.holds(p)) {
            tried.push(p);
        }
        if tried.len() >= count * 8 {
            break;
        }
    }
    for i in 0..count {
        if tried.is_empty() {
            places.push(low + v(size.x * chance(&mut state), size.y * chance(&mut state), size.z * chance(&mut state)));
            continue;
        }
        // of eight by chance, the furthest: even, but not a pattern
        let Some(best) = (0..8).map(|k| tried[(i * 8 + k) % tried.len()]).max_by(|a, b| {
            let near = |p: &V| places.iter().map(|q| (*q - *p).len2()).fold(f64::MAX, f64::min);
            near(a).total_cmp(&near(b))
        }) else { break };
        places.push(best);
    }
    let margin = size * 0.01 + v(0.01, 0.01, 0.01);
    let (mut pieces, mut wrong) = (Vec::new(), None);
    for (i, place) in places.iter().enumerate() {
        let walls: Vec<(V, f64)> = places.iter().enumerate().filter(|(j, other)| *j != i && (**other - *place).len() > 1e-6).map(|(_, other)| {
            let n = (*other - *place).unit();
            (n, n.dot((*place + *other) * 0.5))
        }).collect();
        let mut cell = Part::block(size + margin * 2.0);
        cell.map(|p| p + (low + high) * 0.5);
        walls.iter().for_each(|(n, far)| cell.behind(*n, *far));
        if cell.faces.len() < 4 {
            continue;
        }
        let (cell_low, cell_high) = cell.bounds();
        let mut part = Part::default();
        let mut solid_part = Part::default();
        for (solid, whole) in &solids {
            let (a, b) = solid.bounds();
            if a.x > cell_high.x || a.y > cell_high.y || a.z > cell_high.z || b.x < cell_low.x || b.y < cell_low.y || b.z < cell_low.z {
                continue;
            }
            let inside = |p: &V| walls.iter().all(|(n, far)| n.dot(*p) <= *far);
            // the faces of it that are in here, not cut
            let skin = || {
                let mut some = solid.clone();
                some.faces.retain(|face| inside(&solid.middle(face)));
                some
            };
            if solid.points.iter().all(inside) {
                if *whole { solid_part.append(solid) } else { part.append(solid) }
            } else if *whole {
                let mut area: HashMap<u32, f64> = HashMap::new();
                for face in &solid.faces {
                    let o = solid.points[face.at[0] as usize];
                    *area.entry(face.paint).or_default() += (1..face.at.len() - 1).fold(V::ZERO, |sum, i| sum + (solid.points[face.at[i] as usize] - o).cross(solid.points[face.at[i + 1] as usize] - o)).len();
                }
                // inside it is of what it is mostly made of
                let paint = area.iter().max_by(|a, b| a.1.total_cmp(b.1).then(b.0.cmp(a.0))).map_or(0, |(paint, _)| *paint);
                let mut tool = cell.clone();
                tool.faces.iter_mut().for_each(|face| face.paint = paint);
                let mut cut = solid.clone();
                let one = cut.join(&tool, Join::Keep);
                if one == Some(Wrong::Refused) { part.append(&skin()) } else { solid_part.append(&cut) }
                if wrong != Some(Wrong::Refused) {
                    wrong = one.or(wrong);
                }
            } else {
                part.append(&skin());
            }
        }
        let (mut middle, volume) = solid_part.weight();
        solid_part.append(&part);
        if solid_part.faces.is_empty() {
            continue;
        }
        if volume == 0.0 {
            let (a, b) = solid_part.bounds();
            middle = (a + b) * 0.5;
        }
        pieces.push(Piece { part: solid_part, middle, volume });
    }
    (pieces, wrong)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn check(part: Part, count: usize) -> Vec<Piece> {
        let whole: f64 = part.solids().iter().map(|solid| solid.volume()).sum();
        let (pieces, wrong) = broken(&[part], count, 3);
        assert_eq!(wrong, None);
        let all: f64 = pieces.iter().map(|piece| piece.volume).sum();
        assert!((all - whole).abs() < whole * 1e-3, "{all} of {whole}, in {}", pieces.len());
        for piece in &pieces {
            assert!(piece.volume > 0.0);
            for solid in piece.part.solids() {
                assert!(solid.closed(), "a piece of {} faces has a hole", solid.faces.len());
            }
        }
        pieces
    }

    #[test]
    fn pieces_are_the_whole() {
        assert_eq!(check(Part::block(v(1.0, 1.0, 1.0)), 12).len(), 12);
        check(Part::ball(1.0, 16), 20);
        check(Part::ring(2.0, 0.4, 16), 16);
        let mut holed = Part::block(v(4.0, 3.0, 0.3));
        let mut hole = Part::block(v(1.0, 1.0, 1.0));
        hole.map(|p| p + v(0.5, 0.2, 0.0));
        assert_eq!(holed.join(&hole, Join::Cut), None);
        assert_eq!(check(holed.clone(), 30).len(), 30);
        // of two apart, every piece
        hole.map(|p| p + v(6.0, 0.0, 0.0));
        holed.append(&hole);
        check(holed, 10);
        assert_eq!(check(Part::cone(1.0, 0.0, 2.0, 12), 1).len(), 1);
    }

    #[test]
    fn the_same_every_time() {
        let (a, b) = (broken(&[Part::ball(1.0, 12)], 9, 5).0, broken(&[Part::ball(1.0, 12)], 9, 5).0);
        assert!(a.iter().zip(&b).all(|(p, q)| p.part.draw(30.0) == q.part.draw(30.0)));
        assert!(broken(&[Part::sheet(2.0, 2.0, 8, 8)], 6, 1).0.iter().map(|piece| piece.part.faces.len()).sum::<usize>() == 64);
    }
}
