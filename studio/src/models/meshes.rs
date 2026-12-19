//! A part from triangles, and a part's triangles.
use super::{Face, Part};
use crate::vector::double::V;
use std::collections::HashMap;

impl Part {
    /// Triangles' corners in order.
    pub fn corners(&self) -> Vec<u32> {
        self.faces.iter().flat_map(|face| self.triangles(face, self.normal(face)).into_iter().flatten().map(|i| face.at[i])).collect()
    }

    /// Points a millionth of its size apart become one, as a drawn mesh has a point for each side of a sharp edge.
    pub fn of_triangles(points: Vec<V>, corners: &[u32], paints: &[u32]) -> Part {
        let faces = corners.chunks_exact(3).zip(paints).map(|(at, paint)| Face { at: at.to_vec(), paint: *paint }).collect();
        let mut part = Part { points, faces, ..Part::default() };
        let (low, high) = part.bounds();
        part.weld(((high - low).len() * 1e-6).max(1e-9));
        part
    }

    /// The same, of other faces; each takes the paint of what was there.
    pub fn remade(&self, points: Vec<V>, faces: Vec<Vec<u32>>) -> Part {
        let mut part = Part { points, faces: faces.into_iter().map(|at| Face { at, paint: 0 }).collect(), ..Part::default() };
        let first = self.faces.first().map_or(0, |face| face.paint);
        if self.faces.iter().all(|face| face.paint == first) {
            part.faces.iter_mut().for_each(|face| face.paint = first);
            return part;
        }
        let (low, high) = self.bounds();
        let cell = ((high - low).len() / 64.0).max(1e-9);
        let key = |p: V| [(p.x / cell).floor() as i32, (p.y / cell).floor() as i32, (p.z / cell).floor() as i32];
        let mut near: HashMap<[i32; 3], Vec<(V, u32)>> = HashMap::new();
        for face in &self.faces {
            let p = self.middle(face);
            near.entry(key(p)).or_default().push((p, face.paint));
            for i in &face.at {
                let p = (p + self.points[*i as usize]) * 0.5;
                near.entry(key(p)).or_default().push((p, face.paint));
            }
        }
        let places: Vec<V> = part.faces.iter().map(|face| part.middle(face)).collect();
        for (face, p) in part.faces.iter_mut().zip(places) {
            let here = key(p);
            // all there is, if there is none close by
            let close = (1..5).find_map(|far: i32| {
                let mut best: Option<(f64, u32)> = None;
                for x in -far..=far {
                    for y in -far..=far {
                        for z in -far..=far {
                            for (q, paint) in near.get(&[here[0] + x, here[1] + y, here[2] + z]).into_iter().flatten() {
                                let d = (*q - p).len();
                                if best.is_none_or(|(least, _)| d < least) {
                                    best = Some((d, *paint));
                                }
                            }
                        }
                    }
                }
                best
            });
            face.paint = close.map_or(first, |(_, paint)| paint);
        }
        part
    }
}
