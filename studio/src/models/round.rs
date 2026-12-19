//! Bevels, smoothing, and bumps.
use crate::vector::double::V;
use crate::noise::noise;
use crate::models::{Face, Part};
use std::collections::HashMap;

impl Part {
    /// Which face runs along each edge, in that face's own direction.
    fn edges(&self) -> HashMap<(u32, u32), usize> {
        self.faces.iter().enumerate().flat_map(|(i, face)| (0..face.at.len()).map(move |k| ((face.at[k], face.at[(k + 1) % face.at.len()]), i))).collect()
    }

    /// Cuts its sharp edges (those that turn over 30 degrees) off flat, `width` in from each; more `steps` make them round.
    pub fn bevel(&mut self, width: f64, steps: usize) {
        for step in 0..steps.max(1) {
            // each step halves what the last left sharp
            let picked = self.picked.take().filter(|_| step == 0);
            let (width, angle) = if step == 0 { (width, 30.0_f64) } else { (width * 0.3 / f64::from(1 << (step - 1)), 18.0) };
            self.bevel_once(width, crate::numbers::sin_cos(angle.to_radians()).1, picked.as_deref());
        }
    }

    fn bevel_once(&mut self, width: f64, sharp: f64, picked: Option<&[usize]>) {
        let normals: Vec<V> = self.faces.iter().map(|face| self.normal(face)).collect();
        let edges = self.edges();
        let wanted = |i: usize, j: usize| picked.is_none_or(|faces| faces.contains(&i) || faces.contains(&j));
        let is_sharp = |a: u32, b: u32| match (edges.get(&(a, b)), edges.get(&(b, a))) {
            (Some(i), Some(j)) => normals[*i].dot(normals[*j]) < sharp && wanted(*i, *j),
            _ => false,
        };
        // the widest that no face is eaten up by
        let mut width = width;
        for face in &self.faces {
            for k in 0..face.at.len() {
                let (a, b) = (face.at[k], face.at[(k + 1) % face.at.len()]);
                width = width.min((self.points[a as usize] - self.points[b as usize]).len() * 0.45);
            }
        }
        let mut made = Part::default();
        let mut corner: HashMap<(usize, u32), u32> = HashMap::new();
        for (i, face) in self.faces.iter().enumerate() {
            let n = face.at.len();
            let mut at = Vec::new();
            for k in 0..n {
                let (a, b, c) = (face.at[(k + n - 1) % n], face.at[k], face.at[(k + 1) % n]);
                let p = self.points[b as usize];
                let (d, e) = ((p - self.points[a as usize]).unit(), (self.points[c as usize] - p).unit());
                let (sharp_d, sharp_e) = (is_sharp(a, b), is_sharp(b, c));
                // in from a line: the line's left in the face's plane
                let (in_d, in_e) = (normals[i].cross(d), normals[i].cross(e));
                let sin = normals[i].dot(d.cross(e));
                let moved = if sin.abs() < 0.05 {
                    if sharp_d || sharp_e { (in_d + in_e).unit() * width } else { V::ZERO }
                } else {
                    // where the two lines, each moved in or not, meet
                    (e * if sharp_d { width } else { 0.0 } - d * if sharp_e { width } else { 0.0 }) * (1.0 / sin)
                };
                made.points.push(p + moved);
                let id = made.points.len() as u32 - 1;
                corner.insert((i, b), id);
                at.push(id);
            }
            made.faces.push(Face { at, paint: face.paint });
        }
        let mut sides: Vec<_> = edges.iter().map(|(edge, face)| (*edge, *face)).collect();
        sides.sort_unstable();
        for ((a, b), i) in &sides {
            if let Some(j) = edges.get(&(*b, *a)).filter(|_| a < b) {
                made.faces.push(Face { at: vec![corner[&(*i, *b)], corner[&(*i, *a)], corner[&(*j, *a)], corner[&(*j, *b)]], paint: self.faces[*i].paint });
            }
        }
        // the hole left at each point
        let mut starts: HashMap<u32, (u32, usize)> = HashMap::new();
        for ((a, b), i) in &sides {
            starts.entry(*a).or_insert((*b, *i));
        }
        let mut starts: Vec<_> = starts.into_iter().collect();
        starts.sort_unstable();
        for (p, (mut next, first)) in starts {
            let (mut at, mut face) = (Vec::new(), first);
            let closed = loop {
                at.push(corner[&(face, p)]);
                // the next face round: across the edge from p
                let Some(over) = edges.get(&(next, p)) else { break false };
                face = *over;
                if face == first || at.len() > 64 {
                    break face == first;
                }
                let ring = &self.faces[face].at;
                let k = ring.iter().position(|i| *i == p).unwrap_or(0);
                next = ring[(k + 1) % ring.len()];
            };
            if closed && at.len() > 2 {
                at.reverse(); // it went round clockwise
                made.faces.push(Face { at, paint: self.faces[first].paint });
            }
        }
        made.weld(1e-7);
        *self = made;
    }

    /// Catmull and Clark's smoothing: each face becomes as many as it has corners, rounder each time.
    pub fn smooth(&mut self, times: usize) {
        for _ in 0..times.min(6) {
            let edges = self.edges();
            let count = self.points.len();
            let mut points = vec![V::ZERO; count];
            let middles: Vec<V> = self.faces.iter().map(|face| self.middle(face)).collect();
            let (mut sum_face, mut sum_edge) = (vec![(V::ZERO, 0.0); count], vec![(V::ZERO, 0.0); count]);
            let mut rim = vec![(V::ZERO, 0.0); count];
            let mut on_edge: HashMap<(u32, u32), u32> = HashMap::new();
            let mut sorted: Vec<_> = edges.iter().collect();
            sorted.sort_unstable();
            for ((a, b), i) in sorted {
                let other = edges.get(&(*b, *a));
                if other.is_some() && a > b {
                    continue;
                }
                let (p, q) = (self.points[*a as usize], self.points[*b as usize]);
                let half = (p + q) * 0.5;
                points.push(other.map_or(half, |j| (p + q + middles[*i] + middles[*j]) * 0.25));
                on_edge.insert((*a.min(b), *a.max(b)), points.len() as u32 - 1);
                for k in [*a as usize, *b as usize] {
                    sum_edge[k] = (sum_edge[k].0 + half, sum_edge[k].1 + 1.0);
                    if other.is_none() {
                        rim[k] = (rim[k].0 + half, rim[k].1 + 1.0);
                    }
                }
            }
            for (i, face) in self.faces.iter().enumerate() {
                for k in &face.at {
                    let k = *k as usize;
                    sum_face[k] = (sum_face[k].0 + middles[i], sum_face[k].1 + 1.0);
                }
            }
            for k in 0..count {
                let p = self.points[k];
                points[k] = if rim[k].1 > 0.0 {
                    p * 0.5 + rim[k].0 * (0.5 / rim[k].1)
                } else if sum_face[k].1 > 2.0 {
                    let n: f64 = sum_face[k].1;
                    (sum_face[k].0 * (1.0 / n) + sum_edge[k].0 * (2.0 / sum_edge[k].1) + p * (n - 3.0)) * (1.0 / n)
                } else {
                    p
                };
            }
            let mut faces = Vec::new();
            for (i, face) in self.faces.iter().enumerate() {
                points.push(middles[i]);
                let middle = points.len() as u32 - 1;
                let n = face.at.len();
                let edge = |a: u32, b: u32| on_edge[&(a.min(b), a.max(b))];
                for k in 0..n {
                    let (a, b, c) = (face.at[(k + n - 1) % n], face.at[k], face.at[(k + 1) % n]);
                    faces.push(Face { at: vec![edge(a, b), b, edge(b, c), middle], paint: face.paint });
                }
            }
            *self = Part { points, faces, ..Part::default() };
        }
    }

    /// Moves its surface in and out by up to `far`, in bumps about `size` across.
    pub fn bumps(&mut self, far: f64, size: f64, seed: u64) {
        self.clean = false;
        let mut normals = vec![V::ZERO; self.points.len()];
        for face in &self.faces {
            let n = self.normal(face);
            face.at.iter().for_each(|k| normals[*k as usize] += n);
        }
        for (p, n) in self.points.iter_mut().zip(normals) {
            *p = *p + n.unit() * (far * noise(*p * (1.0 / size.max(1e-6)), seed));
        }
    }
}
