//! One solid cut out of another, added to it, or kept where both are. Manifold works it out (`manifold/`); here our faces become its
//! triangles, and its triangles faces again.
use crate::models::{Face, Join, Part, Wrong};
use crate::vector::double::{v, V};
use manifold_rust::manifold::Manifold;
use manifold_rust::types::{BooleanEngine, Error, MeshGLP, OpType};
use std::collections::HashMap;

/// What each triangle is a piece of, by number: a plane of one paint, or one bent face. 0: what only holds a sheet up.
#[derive(Default)]
struct Kinds {
    paints: Vec<u32>,
    planes: HashMap<(u32, [i64; 4]), u32>,
}

impl Kinds {
    fn bent(&mut self, paint: u32) -> u32 {
        self.paints.push(paint);
        self.paints.len() as u32
    }

    fn plane(&mut self, paint: u32, n: V, far: f64) -> u32 {
        let key = (paint, [n.x, n.y, n.z, far].map(|x| (x * 1e4).round() as i64));
        if let Some(kind) = self.planes.get(&key) {
            return *kind;
        }
        let kind = self.bent(paint);
        self.planes.insert(key, kind);
        kind
    }
}

impl Part {
    /// Gives what went wrong, if anything did.
    pub fn join(&mut self, other: &Part, how: Join) -> Option<Wrong> {
        self.try_join(other, how).err()
    }

    fn try_join(&mut self, other: &Part, how: Join) -> Result<(), Wrong> {
        let mut other = other.clone();
        other.line_up(self);
        let (a, b) = (self.bounds(), other.bounds());
        let deep = 2.0 * (a.1.max(b.1) - a.0.min(b.0)).len();
        let mut kinds = Kinds::default();
        let (a, sheet) = self.solid(deep, &mut kinds)?;
        let (b, other_sheet) = other.solid(deep, &mut kinds)?;
        let how = match how {
            Join::Cut => OpType::Subtract,
            Join::Add => OpType::Add,
            Join::Keep => OpType::Intersect,
        };
        let made = a.boolean_with_engine(&b, how, BooleanEngine::Auto);
        if made.status() != Error::NoError {
            return Err(Wrong::Refused);
        }
        let mesh: MeshGLP<f64, u32> = made.get_mesh_glp(-1);
        let all: Vec<V> = mesh.vert_properties.chunks(3).map(|p| v(p[0], p[1], p[2])).collect();
        let mut pieces: Vec<(Vec<u32>, u32)> = mesh.tri_verts.chunks(3).zip(&mesh.face_id).filter(|(_, kind)| **kind > 0).map(|(at, kind)| (at.to_vec(), *kind)).collect();
        // only the points still used
        let (mut points, mut now) = (Vec::new(), vec![u32::MAX; all.len()]);
        for i in pieces.iter_mut().flat_map(|(at, _)| at) {
            let new = &mut now[*i as usize];
            if *new == u32::MAX {
                *new = points.len() as u32;
                points.push(all[*i as usize]);
            }
            *i = *new;
        }
        let faces = whole(pieces, points.len()).into_iter().map(|(at, kind)| Face { at, paint: kinds.paints[kind as usize - 1] }).collect();
        let sheet = sheet || other_sheet;
        *self = Part { points, faces, clean: !sheet, ..Part::default() };
        if sheet || self.closed() { Ok(()) } else { Err(Wrong::Holes) }
    }

    /// Where it all but touches what it is joined to, it touches: places come as rounded numbers.
    fn line_up(&mut self, to: &Part) {
        let [x, y, z] = [0, 1, 2].map(|k| {
            let mut row: Vec<f64> = to.points.iter().map(|p| p.get(k)).collect();
            row.sort_unstable_by(f64::total_cmp);
            move |at: f64| {
                let i = row.partition_point(|x| *x < at - 1e-6);
                let end = i + row[i..].partition_point(|x| *x <= at + 1e-6);
                row[i..end].iter().copied().min_by(|a, b| (a - at).abs().total_cmp(&(b - at).abs())).unwrap_or(at)
            }
        });
        self.points.iter_mut().for_each(|p| *p = v(x(p.x), y(p.y), z(p.z)));
    }

    /// For Manifold. A sheet, which has no inside, is taken as the top of something `deep`; true if it is one.
    fn solid(&self, deep: f64, kinds: &mut Kinds) -> Result<(Manifold, bool), Wrong> {
        let mut corners: Vec<[u32; 3]> = Vec::new();
        let mut kind = Vec::new();
        for face in &self.faces {
            let n = self.normal(face);
            let o = self.points[face.at[0] as usize];
            let bent = face.at.iter().any(|i| (self.points[*i as usize] - o).dot(n).abs() > 1e-5);
            let is = if bent { kinds.bent(face.paint) } else { kinds.plane(face.paint, n, n.dot(o)) };
            for row in self.triangles(face, n) {
                corners.push(row.map(|i| face.at[i]));
                kind.push(is);
            }
        }
        let mut rim = rim(&corners);
        if !rim.is_empty() {
            // faces that only lie together, with corners of their own
            let mut mesh: MeshGLP<f64, u32> = MeshGLP {
                num_prop: 3,
                vert_properties: self.points.iter().flat_map(|p| [p.x, p.y, p.z]).collect(),
                tri_verts: corners.concat(),
                tolerance: 1e-6,
                ..MeshGLP::default()
            };
            mesh.merge();
            let one: HashMap<u32, u32> = mesh.merge_from_vert.into_iter().zip(mesh.merge_to_vert).collect();
            corners.iter_mut().flatten().for_each(|i| *i = *one.get(i).unwrap_or(i));
            (corners, kind) = corners.into_iter().zip(kind).filter(|([a, b, c], _)| a != b && b != c && c != a).unzip();
            rim = self::rim(&corners);
        }
        let mut points = self.points.clone();
        if !rim.is_empty() {
            let at = |i: u32| self.points[i as usize];
            let up = corners.iter().fold(V::ZERO, |sum, [a, b, c]| sum + (at(*b) - at(*a)).cross(at(*c) - at(*a)));
            let (low, high) = self.bounds();
            if up.len() < 1e-6 * (high - low).len2() {
                return Err(Wrong::Refused);
            }
            let up = up.unit();
            let low = points.len() as u32;
            points.extend(self.points.iter().map(|p| *p - up * deep));
            corners.extend(corners.clone().iter().map(|[a, b, c]| [a + low, c + low, b + low]));
            for ((a, b), times) in &rim {
                let (a, b) = if *times > 0 { (a, b) } else { (b, a) };
                for _ in 0..times.abs() {
                    corners.extend([[*b, *a, a + low], [*b, a + low, b + low]]);
                }
            }
            kind.resize(corners.len(), 0);
        }
        let mesh: MeshGLP<f64, u32> = MeshGLP {
            num_prop: 3,
            vert_properties: points.iter().flat_map(|p| [p.x, p.y, p.z]).collect(),
            tri_verts: corners.concat(),
            face_id: kind,
            ..MeshGLP::default()
        };
        let made = Manifold::from_mesh_glp_robust(&mesh);
        if self.clean {
            made.is_clean();
        }
        if made.status() == Error::NoError { Ok((made, !rim.is_empty())) } else { Err(Wrong::Refused) }
    }
}

/// The edges that more faces run along one way than the other, and how many more.
fn rim(corners: &[[u32; 3]]) -> Vec<((u32, u32), i32)> {
    let mut edges: HashMap<(u32, u32), i32> = HashMap::new();
    for [a, b, c] in corners {
        for (a, b) in [(a, b), (b, c), (c, a)] {
            *edges.entry((*a.min(b), *a.max(b))).or_default() += if a < b { 1 } else { -1 };
        }
    }
    let mut rim: Vec<_> = edges.into_iter().filter(|(_, times)| *times != 0).collect();
    rim.sort_unstable();
    rim
}

/// Pieces of one kind that share an edge, made one face again.
fn whole(mut pieces: Vec<(Vec<u32>, u32)>, points: usize) -> Vec<(Vec<u32>, u32)> {
    let mut edges: HashMap<(u32, u32), usize> = HashMap::new();
    for (i, (at, _)) in pieces.iter().enumerate() {
        for k in 0..3 {
            edges.insert((at[k], at[(k + 1) % 3]), i);
        }
    }
    let mut inner: Vec<_> = edges.iter().filter(|((a, b), _)| a < b).filter_map(|(edge, i)| Some((*edge, *i, *edges.get(&(edge.1, edge.0))?)))
        .filter(|(_, i, j)| pieces[*i].1 == pieces[*j].1).collect();
    inner.sort_unstable();
    let mut now: Vec<usize> = (0..pieces.len()).collect();
    let (mut met, mut time) = (vec![0; points], 0);
    loop {
        let left = inner.len();
        inner.retain(|(edge, i, j)| {
            let [i, j] = [*i, *j].map(|mut i| {
                while now[i] != i {
                    i = now[i];
                }
                i
            });
            if i == j {
                return false;
            }
            time += 1;
            let Some(one) = joined(&pieces[i].0, &pieces[j].0, *edge, &mut met, time) else { return true };
            pieces[i].0 = one;
            now[j] = i;
            false
        });
        if inner.len() == left {
            break;
        }
    }
    pieces.into_iter().enumerate().filter(|(i, _)| now[*i] == *i).map(|(_, piece)| piece).collect()
}

/// Two faces made one across the single run of edges they share, of which `p` to `q` in `a` is one; None if they share more. `met` and
/// `time`: when each point was last met.
fn joined(a: &[u32], b: &[u32], (p, q): (u32, u32), met: &mut [usize], time: usize) -> Option<Vec<u32>> {
    let (n, m) = (a.len(), b.len());
    let mut start = (0..n).find(|i| a[*i] == p && a[(i + 1) % n] == q)?;
    let mut in_b = (0..m).find(|i| b[*i] == p && b[(i + m - 1) % m] == q)?;
    let mut run = 2;
    let most = n.min(m);
    while run < most && a[(start + n - 1) % n] == b[(in_b + 1) % m] {
        (start, in_b, run) = ((start + n - 1) % n, (in_b + 1) % m, run + 1);
    }
    while run < most && a[(start + run) % n] == b[(in_b + m - run) % m] {
        run += 1;
    }
    // everything they share must be in the run
    b.iter().for_each(|i| met[*i as usize] = time);
    if a.iter().filter(|i| met[**i as usize] == time).count() != run {
        return None;
    }
    let mut one: Vec<u32> = (0..n - run + 2).map(|i| a[(start + run - 1 + i) % n]).collect();
    one.extend((1..m - run + 1).map(|i| b[(in_b + i) % m]));
    (one.len() > 2).then_some(one)
}
