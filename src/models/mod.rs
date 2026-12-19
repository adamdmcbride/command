//! Modelling: shapes, and what is done to them. The same calls make the same model.
mod blend;
pub mod broken;
mod c;
mod cut;
mod meshes;
mod pick;
mod round;
mod shapes;

use std::collections::HashMap;
use crate::vector::double::{v, V};

#[derive(Clone, Debug, Default)]
pub struct Face {
    /// Corners, anticlockwise seen from outside.
    pub at: Vec<u32>,
    pub paint: u32,
}

/// A solid or a sheet, of flat faces of any number of corners.
#[derive(Clone, Debug, Default)]
pub struct Part {
    pub points: Vec<V>,
    pub faces: Vec<Face>,
    /// The faces last pulled, and which way: pulled again, they go on.
    held: Option<(V, Vec<usize>)>,
    /// The faces picked, if not all: what is done is done to them.
    picked: Option<Vec<usize>>,
    /// Known not to pass through itself, which takes long to find out.
    clean: bool,
}

/// One paint's triangles, ready to draw.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Drawn {
    pub paint: u32,
    pub points: Vec<[f32; 3]>,
    pub normals: Vec<[f32; 3]>,
    pub uvs: Vec<[f32; 2]>,
    pub corners: Vec<i32>,
}

#[derive(Clone, Copy, PartialEq)]
pub enum Join {
    Cut,
    Add,
    Keep,
}

/// Why a join is not as asked.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Wrong {
    /// It has no inside to join by: nothing was done.
    Refused = 1,
    /// It was done, and the result has cracks.
    Holes,
}

impl Part {
    pub fn normal(&self, face: &Face) -> V {
        // Newell's: right for any flat face, near enough for a bent one
        let mut sum = V::ZERO;
        for i in 0..face.at.len() {
            let (p, q) = (self.points[face.at[i] as usize], self.points[face.at[(i + 1) % face.at.len()] as usize]);
            sum += p.cross(q);
        }
        sum.unit()
    }

    pub fn middle(&self, face: &Face) -> V {
        face.at.iter().fold(V::ZERO, |sum, i| sum + self.points[*i as usize]) * (1.0 / face.at.len().max(1) as f64)
    }

    pub fn bounds(&self) -> (V, V) {
        let far = f64::MAX;
        self.points.iter().fold((v(far, far, far), v(-far, -far, -far)), |(low, high), p| (low.min(*p), high.max(*p)))
    }

    /// What it holds; below 0 if it is inside out.
    pub fn volume(&self) -> f64 {
        self.faces.iter().map(|face| {
            let o = self.points[face.at[0] as usize];
            (1..face.at.len() - 1).map(|i| o.dot(self.points[face.at[i] as usize].cross(self.points[face.at[i + 1] as usize])) / 6.0).sum::<f64>()
        }).sum()
    }

    /// Whether every edge has just two faces, which run along it opposite ways.
    pub fn closed(&self) -> bool {
        let mut edges: HashMap<(u32, u32), i32> = HashMap::new();
        for face in &self.faces {
            for i in 0..face.at.len() {
                *edges.entry((face.at[i], face.at[(i + 1) % face.at.len()])).or_default() += 1;
            }
        }
        edges.iter().all(|((a, b), count)| *count == 1 && edges.get(&(*b, *a)) == Some(&1))
    }

    pub fn map(&mut self, change: impl Fn(V) -> V) {
        self.clean = false;
        let was = self.volume();
        self.points.iter_mut().for_each(|p| *p = change(*p));
        // a mirror turns it inside out
        if was * self.volume() < 0.0 {
            self.faces.iter_mut().for_each(|face| face.at.reverse());
        }
    }

    pub fn append(&mut self, other: &Part) {
        self.clean = false;
        let first = self.points.len() as u32;
        self.points.extend_from_slice(&other.points);
        self.faces.extend(other.faces.iter().map(|face| Face { at: face.at.iter().map(|i| i + first).collect(), paint: face.paint }));
    }

    /// Points in one place become one; faces that come to nothing go.
    pub fn weld(&mut self, near: f64) {
        self.held = None;
        self.picked = None;
        let key = |p: V| [(p.x / near).round() as i64, (p.y / near).round() as i64, (p.z / near).round() as i64];
        let mut known: HashMap<[i64; 3], u32> = HashMap::new();
        let mut points: Vec<V> = Vec::new();
        let to: Vec<u32> = self.points.iter().map(|p| {
            let here = key(*p);
            // a neighbour too: two near points can round apart
            for n in 0..27_i64 {
                let place = [here[0] + (n % 3 + 1) % 3 - 1, here[1] + (n / 3 % 3 + 1) % 3 - 1, here[2] + (n / 9 + 1) % 3 - 1];
                if let Some(i) = known.get(&place) {
                    if (points[*i as usize] - *p).len() <= near {
                        return *i;
                    }
                }
            }
            points.push(*p);
            *known.entry(here).or_insert(points.len() as u32 - 1)
        }).collect();
        self.points = points;
        for face in &mut self.faces {
            face.at.iter_mut().for_each(|i| *i = to[*i as usize]);
            face.at.dedup();
            while face.at.len() > 1 && face.at.first() == face.at.last() {
                face.at.pop();
            }
        }
        self.faces.retain(|face| face.at.len() > 2);
    }

    /// Repeats it: each time through `step` once more.
    pub fn repeat(&mut self, count: usize, step: impl Fn(V, usize) -> V) {
        let first = self.clone();
        for i in 1..count {
            let mut next = first.clone();
            next.map(|p| step(p, i));
            self.append(&next);
        }
    }

    /// The faces that look one way are drawn out along it, and made smaller or larger by `size`.
    pub fn pull(&mut self, way: V, far: f64, size: f64) {
        self.clean = false;
        let way = way.unit();
        let picked = self.picked.clone();
        let chosen = match picked.map(|faces| (way, faces)).or_else(|| self.held.take()) {
            Some((last, faces)) if last.dot(way) > 0.99 => faces,
            _ => (0..self.faces.len()).filter(|i| self.normal(&self.faces[*i]).dot(way) > 0.7).collect(),
        };
        // neighbours move as one; only their rim grows walls
        let mut edges: HashMap<(u32, u32), usize> = HashMap::new();
        let mut moved: HashMap<u32, u32> = HashMap::new();
        for i in &chosen {
            let at = &self.faces[*i].at;
            for k in 0..at.len() {
                edges.insert((at[k], at[(k + 1) % at.len()]), *i);
            }
        }
        let corners = chosen.iter().flat_map(|i| self.faces[*i].at.iter().copied());
        let (sum, count) = corners.clone().fold((V::ZERO, 0usize), |(sum, n), i| (sum + self.points[i as usize], n + 1));
        let middle = sum * (1.0 / count.max(1) as f64);
        for i in corners {
            if let std::collections::hash_map::Entry::Vacant(slot) = moved.entry(i) {
                let p = self.points[i as usize] - middle;
                let along = way * p.dot(way);
                self.points.push(middle + along + (p - along) * size + way * far);
                slot.insert(self.points.len() as u32 - 1);
            }
        }
        let mut rim: Vec<_> = edges.iter().filter(|((a, b), _)| !edges.contains_key(&(*b, *a))).map(|(edge, face)| (*edge, *face)).collect();
        rim.sort_unstable();
        for ((a, b), face) in rim {
            let paint = self.faces[face].paint;
            self.faces.push(Face { at: vec![a, b, moved[&b], moved[&a]], paint });
        }
        for i in &chosen {
            self.faces[*i].at.iter_mut().for_each(|k| *k = moved[k]);
        }
        self.held = Some((way, chosen));
    }

    /// Smooth over edges that turn less than `angle` degrees, sharp over the rest.
    pub fn draw(&self, angle: f64) -> Vec<Drawn> {
        let sharp = crate::numbers::sin_cos(angle.to_radians()).1;
        let mut around: Vec<Vec<u32>> = vec![Vec::new(); self.points.len()];
        let normals: Vec<V> = self.faces.iter().map(|face| self.normal(face)).collect();
        let areas: Vec<f64> = self.faces.iter().map(|face| {
            let o = self.points[face.at[0] as usize];
            (1..face.at.len() - 1).fold(V::ZERO, |sum, i| sum + (self.points[face.at[i] as usize] - o).cross(self.points[face.at[i + 1] as usize] - o)).len()
        }).collect();
        for (i, face) in self.faces.iter().enumerate() {
            face.at.iter().for_each(|k| around[*k as usize].push(i as u32));
        }
        let mut made: Vec<Drawn> = Vec::new();
        let mut order: Vec<usize> = (0..self.faces.len()).collect();
        order.sort_by_key(|i| self.faces[*i].paint);
        let mut known: HashMap<(u32, [i32; 3], [i32; 2]), i32> = HashMap::new();
        for i in order {
            let face = &self.faces[i];
            if made.last().is_none_or(|last| last.paint != face.paint) {
                made.push(Drawn { paint: face.paint, ..Drawn::default() });
                known.clear();
            }
            let drawn = made.last_mut().unwrap();
            let n = normals[i];
            let mut row = Vec::new();
            for k in &face.at {
                let p = self.points[*k as usize];
                let smooth = around[*k as usize].iter().filter(|j| normals[**j as usize].dot(n) >= sharp - 1e-9)
                    .fold(V::ZERO, |sum, j| sum + normals[*j as usize] * areas[*j as usize]).unit();
                let smooth = if smooth.len() > 0.5 { smooth } else { n };
                // a picture a metre wide, laid on from whichever side the face looks to most
                let (a, b, c) = (n.x.abs(), n.y.abs(), n.z.abs());
                let uv = if a >= b && a >= c { [-p.z * n.x.signum(), -p.y] } else if b >= c { [p.x, p.z * n.y.signum()] } else { [p.x * n.z.signum(), -p.y] };
                let key = (*k, [smooth.x, smooth.y, smooth.z].map(|x| (x * 1e4) as i32), uv.map(|x| (x * 1e4) as i32));
                let next = drawn.points.len() as i32;
                let corner = *known.entry(key).or_insert(next);
                if corner == next {
                    drawn.points.push(p.f32());
                    drawn.normals.push(smooth.f32());
                    drawn.uvs.push(uv.map(|x| x as f32));
                }
                row.push(corner);
            }
            for [a, b, c] in self.triangles(face, n) {
                // the engine's front is clockwise
                drawn.corners.extend([row[a], row[c], row[b]]);
            }
        }
        made
    }

    /// A face's triangles, as places in its corners.
    fn triangles(&self, face: &Face, n: V) -> Vec<[usize; 3]> {
        use manifold_rust::{face_op::get_axis_aligned_projection, linalg::Vec3, polygon::triangulate_idx, types::PolyVert};
        if face.at.len() == 3 {
            return vec![[0, 1, 2]];
        }
        let flat = get_axis_aligned_projection(Vec3::new(n.x, n.y, n.z));
        let outline = face.at.iter().zip(0..).map(|(i, idx)| {
            let p = self.points[*i as usize];
            PolyVert { pos: flat.apply(Vec3::new(p.x, p.y, p.z)), idx }
        }).collect();
        triangulate_idx(&vec![outline], -1.0, true).into_iter().map(|row| [row.x, row.y, row.z].map(|i| i as usize)).collect()
    }
}
