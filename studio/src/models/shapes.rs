//! Shapes to start from, each about its middle.
use crate::vector::double::{v, V};
use crate::models::{Face, Part};
use crate::numbers::sine_cosine;

impl Part {
    fn of(points: Vec<V>, faces: Vec<Vec<u32>>) -> Part {
        let mut part = Part { points, faces: faces.into_iter().map(|at| Face { at, paint: 0 }).collect(), ..Part::default() };
        part.weld(1e-7);
        if part.volume() < 0.0 {
            part.faces.iter_mut().for_each(|face| face.at.reverse());
        }
        part
    }

    pub fn block(size: V) -> Part {
        let h = size * 0.5;
        Part::prism(&[[-h.x, -h.z], [-h.x, h.z], [h.x, h.z], [h.x, -h.z]], size.y)
    }

    /// An outline in x and z, standing `height` along y.
    pub fn prism(outline: &[[f64; 2]], height: f64) -> Part {
        let n = outline.len() as u32;
        let points = [-0.5, 0.5].iter().flat_map(|y| outline.iter().map(move |p| v(p[0], y * height, p[1]))).collect();
        let mut faces: Vec<Vec<u32>> = (0..n).map(|i| vec![i, (i + 1) % n, (i + 1) % n + n, i + n]).collect();
        faces.push((0..n).rev().collect());
        faces.push((n..2 * n).collect());
        Part::of(points, faces)
    }

    /// Turned on a lathe about y: the outline is [radius, height] from one end to the other.
    pub fn lathe(outline: &[[f64; 2]], sides: usize) -> Part {
        let (sides, rows) = (sides.max(3), outline.len());
        let points = outline.iter().flat_map(|p| (0..sides).map(move |i| {
            let (sin, cos) = sine_cosine(i as f64 / sides as f64);
            v(p[0] * cos, p[1], p[0] * sin)
        })).collect();
        let id = |row: usize, side: usize| (row * sides + side % sides) as u32;
        let mut faces: Vec<Vec<u32>> = (0..rows - 1).flat_map(|row| (0..sides).map(move |i| vec![id(row, i), id(row, i + 1), id(row + 1, i + 1), id(row + 1, i)])).collect();
        // flat ends; an end on the axis comes to a point and needs none
        if outline[0][0] > 1e-9 {
            faces.push((0..sides).rev().map(|i| id(0, i)).collect());
        }
        if outline[rows - 1][0] > 1e-9 {
            faces.push((0..sides).map(|i| id(rows - 1, i)).collect());
        }
        Part::of(points, faces)
    }

    pub fn cone(low: f64, high: f64, height: f64, sides: usize) -> Part {
        Part::lathe(&[[low, -height * 0.5], [high, height * 0.5]], sides)
    }

    pub fn ball(radius: f64, sides: usize) -> Part {
        let rows = (sides / 2).max(2);
        let outline: Vec<[f64; 2]> = (0..=rows).map(|i| {
            let (sin, cos) = sine_cosine(0.5 * i as f64 / rows as f64);
            [if i == 0 || i == rows { 0.0 } else { radius * sin }, -radius * cos]
        }).collect();
        Part::lathe(&outline, sides)
    }

    pub fn ring(radius: f64, thick: f64, sides: usize) -> Part {
        let inner = (sides / 2).max(3);
        Part::pipe(&(0..sides.max(3)).map(|i| {
            let (sin, cos) = sine_cosine(i as f64 / sides.max(3) as f64);
            (v(radius * cos, 0.0, radius * sin), thick)
        }).collect::<Vec<_>>(), inner, true)
    }

    /// A round pipe along places, as thick at each as it says.
    pub fn pipe(path: &[(V, f64)], sides: usize, round: bool) -> Part {
        let (n, sides) = (path.len(), sides.max(3));
        let way = |i: usize| {
            let (a, b) = if round { (path[(i + n - 1) % n].0, path[(i + 1) % n].0) } else { (path[i.saturating_sub(1)].0, path[(i + 1).min(n - 1)].0) };
            (b - a).unit()
        };
        let first = way(0);
        let mut side = if first.y.abs() < 0.9 { first.cross(v(0.0, 1.0, 0.0)) } else { first.cross(v(1.0, 0.0, 0.0)) }.unit();
        let mut points = Vec::new();
        for (i, (at, thick)) in path.iter().enumerate() {
            let along = way(i);
            side = (side - along * side.dot(along)).unit();
            let up = along.cross(side);
            points.extend((0..sides).map(|k| {
                let (sin, cos) = sine_cosine(k as f64 / sides as f64);
                *at + (side * cos + up * sin) * *thick
            }));
        }
        let id = |row: usize, k: usize| (row % n * sides + k % sides) as u32;
        let rows = if round { n } else { n - 1 };
        let mut faces: Vec<Vec<u32>> = (0..rows).flat_map(|row| (0..sides).map(move |k| vec![id(row, k), id(row, k + 1), id(row + 1, k + 1), id(row + 1, k)])).collect();
        if !round {
            faces.push((0..sides).rev().map(|k| id(0, k)).collect());
            faces.push((0..sides).map(|k| id(n - 1, k)).collect());
        }
        Part::of(points, faces)
    }

    /// A flat sheet of so many squares each way, looking up.
    pub fn sheet(wide: f64, deep: f64, across: usize, along: usize) -> Part {
        let (across, along) = (across.max(1), along.max(1));
        let points = (0..=along).flat_map(|j| (0..=across).map(move |i| v(wide * (i as f64 / across as f64 - 0.5), 0.0, deep * (j as f64 / along as f64 - 0.5)))).collect();
        let id = |i: usize, j: usize| (j * (across + 1) + i) as u32;
        let faces = (0..along).flat_map(|j| (0..across).map(move |i| vec![id(i, j), id(i, j + 1), id(i + 1, j + 1), id(i + 1, j)])).collect::<Vec<Vec<u32>>>();
        Part { points, faces: faces.into_iter().map(|at| Face { at, paint: 0 }).collect(), ..Part::default() }
    }
}
