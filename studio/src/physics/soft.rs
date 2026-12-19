//! Cloth, ropes and jelly: points held by links. XPBD with small steps (Macklin and others, "XPBD" 2016, "Small Steps in Physics Simulation" 2019).
//! Learnt from Jolt's soft bodies (what a point may touch is found once a step, as planes; tethers to what is pinned), PositionBasedDynamics,
//! and ZOZO's ppf-contact-solver (no cloth stretches more than so much; a touch pushes gently at first, then hard).
//! One thread, a fixed order, and no sums but add, multiply, divide and square root: the same bits on every machine.
use super::box3d::{self, list, of, v3, V3};
use super::joint::Kind as Tie;
use super::save::{Reader, Writer};
use super::math::{v, Turn, V};
use super::touch::Shape;
use super::World;
use std::collections::{BTreeMap, BTreeSet, BinaryHeap};

const STEPS: u32 = 8;
const TAU: f32 = std::f32::consts::TAU;
/// The most a link may be longer than it was made, seen at the end of a step.
const STRETCH: f32 = 1.03;
/// Metres a second: how fast what is inside a body is pushed out of it.
const OUT: f32 = 1.0;
/// Steps between looks at whether it lies still.
const WATCH: u32 = 30;
const NO_BODY: u32 = u32::MAX;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kind {
    Cloth,
    Rope,
    Jelly,
}

#[derive(Clone, Copy)]
pub(super) struct Point {
    pub at: V,
    /// One over its mass; 0 while it is pinned.
    pub light: f32,
}

#[derive(Clone, Copy)]
pub(super) struct Link {
    pub a: u32,
    pub b: u32,
    pub length: f32,
    /// How it yields: 1 / (turns a second x tau) squared; 0: not at all.
    pub give: f32,
}

/// A place and a turn that points are pinned to.
pub(super) type Place = (V, Turn);
fn put(place: &Place, p: V) -> V {
    place.0 + place.1.apply(p)
}
fn take(place: &Place, p: V) -> V {
    place.1.undo(p - place.0)
}

#[derive(Clone)]
pub(super) struct Pin {
    /// A body's number, or NO_BODY for a place that the game moves.
    pub body: u32,
    pub was: Place,
    pub now: Place,
    /// Each point, and where it is in the place.
    pub points: Vec<(u32, V)>,
}

/// A pill of its own that it does not go through: a limb of who wears it.
#[derive(Clone, Copy)]
pub(super) struct Limb {
    pub was: [V; 2],
    pub now: [V; 2],
    pub radius: f32,
}

/// What a rope is tied to.
#[derive(Clone)]
pub(super) struct Ends {
    pub bodies: [u32; 2],
    pub length: f32,
    /// The joint that carries the weight.
    pub joint: Option<u32>,
}

/// A point by a body: a plane that goes along with the body.
#[derive(Clone)]
struct Contact {
    point: u32,
    body: u32,
    normal: V,
    at: V,
    go: V,
    grip: f32,
    push: V,
}
/// A point by a jelly's face: which jelly, its three points, and how near each.
struct Touch {
    soft: usize,
    point: u32,
    jelly: usize,
    face: [u32; 3],
    share: [f32; 3],
}

#[derive(Clone)]
pub struct Soft {
    pub kind: Kind,
    pub(super) points: Vec<Point>,
    pub(super) speed: Vec<V>,
    pub(super) light: Vec<f32>,
    pub(super) rest: Vec<V>,
    pub(super) links: Vec<Link>,
    /// What keeps it from folding.
    pub(super) bends: Vec<Link>,
    pub(super) tets: Vec<([u32; 4], f32)>,
    pub(super) faces: Vec<[u32; 3]>,
    /// Which faces of a cloth, or links of a rope, are no more.
    pub(super) torn: Vec<bool>,
    /// Each drawn point: four points, and how much of each.
    pub(super) skin: Vec<([u32; 4], [f32; 4])>,
    /// The pinned point nearest each along it, and how far that is.
    pub(super) tethers: Vec<(u32, f32)>,
    pub(super) pins: Vec<Pin>,
    pub(super) limbs: Vec<Limb>,
    pub(super) ignored: Vec<u32>,
    pub(super) ends: Option<Ends>,
    /// How far from bodies it stays, and from itself (0: it may go through itself).
    pub(super) thick: f32,
    pub(super) apart: f32,
    /// 0 silk, 1 canvas.
    pub(super) stiff: f32,
    /// Tears when so many times its length; 0 never.
    pub tear: f32,
    pub(super) marks: Vec<V>,
    pub(super) steps: u32,
    pub(super) asleep: bool,
    pub(super) near: Vec<u32>,
    from: Vec<V>,
    pull: Vec<V>,
    pairs: Vec<(u32, u32)>,
    contacts: Vec<Contact>,
    momentum: V,
}

fn give(hertz: f32) -> f32 {
    1.0 / (TAU * hertz * TAU * hertz)
}

/// The nearest place of a triangle, as shares of its corners (Ericson, Real-Time Collision Detection).
fn nearest(p: V, [a, b, c]: [V; 3]) -> [f32; 3] {
    let (ab, ac, ap) = (b - a, c - a, p - a);
    let (d1, d2) = (ab.dot(ap), ac.dot(ap));
    if d1 <= 0.0 && d2 <= 0.0 {
        return [1.0, 0.0, 0.0];
    }
    let bp = p - b;
    let (d3, d4) = (ab.dot(bp), ac.dot(bp));
    if d3 >= 0.0 && d4 <= d3 {
        return [0.0, 1.0, 0.0];
    }
    let vc = d1 * d4 - d3 * d2;
    if vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0 {
        let t = d1 / (d1 - d3);
        return [1.0 - t, t, 0.0];
    }
    let cp = p - c;
    let (d5, d6) = (ab.dot(cp), ac.dot(cp));
    if d6 >= 0.0 && d5 <= d6 {
        return [0.0, 0.0, 1.0];
    }
    let vb = d5 * d2 - d1 * d6;
    if vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0 {
        let t = d2 / (d2 - d6);
        return [1.0 - t, 0.0, t];
    }
    let va = d3 * d6 - d5 * d4;
    if va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0 {
        let t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return [0.0, 1.0 - t, t];
    }
    let all = va + vb + vc;
    if all.abs() < 1e-20 {
        return [1.0, 0.0, 0.0];
    }
    [va / all, vb / all, vc / all]
}
fn shared([a, b, c]: [V; 3], share: [f32; 3]) -> V {
    a * share[0] + b * share[1] + c * share[2]
}
fn volume([a, b, c, d]: [V; 4]) -> f32 {
    (b - a).cross(c - a).dot(d - a) / 6.0
}
fn bounds(points: impl Iterator<Item = V>) -> (V, V) {
    points.fold((v(f32::MAX, f32::MAX, f32::MAX), v(f32::MIN, f32::MIN, f32::MIN)), |(low, high), p| (low.min(p), high.max(p)))
}

/// Points at one place made one. Returns them, and which each was.
fn weld(points: &[V3]) -> (Vec<V>, Vec<u32>) {
    let mut known: BTreeMap<[i64; 3], u32> = BTreeMap::new();
    let mut out = Vec::new();
    let which = points.iter().map(|p| {
        *known.entry(p.map(|x| (f64::from(x) * 5000.0).round() as i64)).or_insert_with(|| {
            out.push(of(*p));
            out.len() as u32 - 1
        })
    }).collect();
    (out, which)
}

impl Soft {
    fn new(kind: Kind, rest: Vec<V>, light: Vec<f32>) -> Soft {
        let points = rest.iter().zip(&light).map(|(at, light)| Point { at: *at, light: *light }).collect();
        let count = rest.len();
        Soft {
            kind, points, speed: vec![V::ZERO; count], light, links: vec![], bends: vec![], tets: vec![], faces: vec![], torn: vec![],
            skin: (0..count as u32).map(|i| ([i; 4], [1.0, 0.0, 0.0, 0.0])).collect(), tethers: vec![], pins: vec![], limbs: vec![], ignored: vec![],
            ends: None, thick: 0.01, apart: 0.0, stiff: 0.0, tear: 0.0, marks: rest.clone(), steps: 0, asleep: false, near: vec![], rest,
            from: vec![], pull: vec![], pairs: vec![], contacts: vec![], momentum: V::ZERO,
        }
    }

    /// Cloth of triangles, so many kilograms a square metre; stiff from 0, silk, to 1, canvas.
    fn cloth(points: &[V3], corners: &[u32], weight: f32, stiff: f32) -> Option<Soft> {
        let good = |p: &V3| of(*p).len2().is_finite();
        if corners.len() < 3 || !corners.len().is_multiple_of(3) || !points.iter().all(good) || corners.iter().any(|i| *i as usize >= points.len()) {
            return None;
        }
        let (rest, which) = weld(points);
        let faces: Vec<[u32; 3]> = corners.chunks_exact(3).map(|c| [which[c[0] as usize], which[c[1] as usize], which[c[2] as usize]]).collect();
        let mut mass = vec![0.0_f32; rest.len()];
        for face in &faces {
            let [a, b, c] = face.map(|i| rest[i as usize]);
            let each = (b - a).cross(c - a).len() * 0.5 * weight.max(0.01) / 3.0;
            face.iter().for_each(|i| mass[*i as usize] += each);
        }
        // a point in no triangle, or in thin ones, weighs a little too
        let least = (mass.iter().sum::<f32>() / mass.len() as f32 * 0.1).max(1e-6);
        let mut soft = Soft::new(Kind::Cloth, rest, mass.iter().map(|m| 1.0 / m.max(least)).collect());
        soft.skin = which.iter().map(|i| ([*i; 4], [1.0, 0.0, 0.0, 0.0])).collect();
        soft.torn = vec![false; faces.len()];
        soft.faces = faces;
        soft.stiff = if stiff.is_finite() { stiff.clamp(0.0, 1.0) } else { 0.3 };
        soft.weave();
        // a sheet that is quite flat would not know which way to fold
        let ways = [v(0.011, 0.007, 0.013), v(-0.005, 0.012, -0.009), v(0.008, -0.013, 0.004), v(-0.012, -0.006, -0.008), v(0.003, 0.009, -0.011)];
        soft.speed.iter_mut().enumerate().for_each(|(i, speed)| *speed = ways[i * 7 % 5]);
        let usual = soft.usual();
        soft.apart = usual * 0.75;
        soft.thick = 0.015 + usual * 0.15;
        Some(soft)
    }

    /// The usual length of a link.
    fn usual(&self) -> f32 {
        self.links.iter().map(|link| link.length).sum::<f32>() / self.links.len().max(1) as f32
    }

    /// A cloth's links: its triangles' sides, and across each side between two triangles.
    fn weave(&mut self) {
        self.links.clear();
        self.bends.clear();
        let hertz = 0.8 + 20.0 * self.stiff * self.stiff;
        let mut sides: BTreeMap<(u32, u32), u32> = BTreeMap::new();
        for (face, _) in self.faces.iter().zip(&self.torn).filter(|(_, torn)| !**torn) {
            for k in 0..3 {
                let (a, b, over) = (face[k], face[(k + 1) % 3], face[(k + 2) % 3]);
                if a == b {
                    continue;
                }
                let long = |i: u32, j: u32| (self.rest[i as usize] - self.rest[j as usize]).len();
                match sides.entry((a.min(b), a.max(b))) {
                    std::collections::btree_map::Entry::Vacant(new) => {
                        new.insert(over);
                        self.links.push(Link { a, b, length: long(a, b), give: 0.0 });
                    }
                    std::collections::btree_map::Entry::Occupied(old) if *old.get() != over => {
                        self.bends.push(Link { a: *old.get(), b: over, length: long(*old.get(), over), give: give(hertz) });
                    }
                    _ => {}
                }
            }
        }
    }

    /// Points in a line, hanging as slack as they are long.
    fn rope(from: V, to: V, length: f32, radius: f32, stiff: f32) -> Option<Soft> {
        let straight = (to - from).len();
        if !((from.len2() + to.len2()).is_finite() && length.is_finite() && radius > 0.0) || length < 1e-3 {
            return None;
        }
        let count = ((length / (radius * 4.0).max(0.12)) as usize).clamp(8, 40);
        let length = length.max(straight);
        // a longer one sags as a parabola of about its length; to the side it would fall from anyway
        let sag = ((length * length - straight * straight).max(0.0) * 0.375 / 2.0).sqrt();
        let rest: Vec<V> = (0..=count).map(|i| {
            let t = i as f32 / count as f32;
            from.mix(to, t) - v(0.0, sag * 4.0 * t * (1.0 - t), 0.0)
        }).collect();
        // as if of hemp
        let mass = (length * radius * radius * 3.0 * 700.0 / count as f32).max(1e-3);
        let mut soft = Soft::new(Kind::Rope, rest, vec![1.0 / mass; count + 1]);
        let each = length / count as f32;
        soft.links = (0..count as u32).map(|i| Link { a: i, b: i + 1, length: each, give: 0.0 }).collect();
        // its parts as long as each other, so that it does not jump when let go
        (soft.points[0].light, soft.points[count].light) = (0.0, 0.0);
        (0..200).for_each(|_| hold(&mut soft.points, &soft.links, 0.0, 1.0));
        (soft.points[0].light, soft.points[count].light) = (1.0 / mass, 1.0 / mass);
        if stiff > 0.0 {
            soft.bends = (0..count as u32 - 1).map(|i| Link { a: i, b: i + 2, length: each * 2.0, give: give(1.0 + 25.0 * stiff) }).collect();
        }
        soft.torn = vec![false; count];
        soft.thick = radius;
        soft.ends = Some(Ends { bodies: [NO_BODY; 2], length, joint: None });
        Some(soft)
    }

    /// Jelly in the shape of a mesh: a grid of cells in it, each of five lumps that keep their volume; the mesh goes along with them.
    fn jelly(points: &[V3], corners: &[u32], mass: f32, firm: f32) -> Option<Soft> {
        if corners.len() < 12 || !corners.len().is_multiple_of(3) || corners.iter().any(|i| *i as usize >= points.len()) || points.iter().any(|p| !of(*p).len2().is_finite()) {
            return None;
        }
        let drawn: Vec<V> = points.iter().map(|p| of(*p)).collect();
        let faces: Vec<[V; 3]> = corners.chunks_exact(3).map(|c| [drawn[c[0] as usize], drawn[c[1] as usize], drawn[c[2] as usize]]).collect();
        let (low, high) = bounds(drawn.iter().copied());
        let size = high - low;
        let longest = size.x.max(size.y).max(size.z);
        if size.x.min(size.y).min(size.z) < longest * 0.01 {
            return None;
        }
        // about 64 cells in its box, however long it is
        let mut cell = longest / 4.0;
        let many = |cell: f32| [size.x, size.y, size.z].map(|s| ((s / cell + 0.5) as usize).max(1));
        while many(cell).iter().product::<usize>() > 80 {
            cell *= 1.05;
        }
        while many(cell).iter().product::<usize>() < 40 {
            cell *= 0.95;
        }
        let n = many(cell);
        let one = v(size.x / n[0] as f32, size.y / n[1] as f32, size.z / n[2] as f32);
        let spot = |x: usize, y: usize, z: usize| low + v(one.x * x as f32, one.y * y as f32, one.z * z as f32);
        // whether a place is in it: how many faces are above, seen a little aslant
        let way = v(0.013, 1.0, 0.0071).unit();
        let inside = |p: V| faces.iter().filter(|[a, b, c]| {
            let (ab, ac) = (*b - *a, *c - *a);
            let h = way.cross(ac);
            let det = ab.dot(h);
            if det.abs() < 1e-12 {
                return false;
            }
            let s = p - *a;
            let (u, q) = (s.dot(h) / det, s.cross(ab));
            let w = way.dot(q) / det;
            u >= 0.0 && w >= 0.0 && u + w <= 1.0 && ac.dot(q) / det > 0.0
        }).count() % 2 == 1;
        let cell_of = |p: V| {
            let at = |x: f32, low: f32, one: f32, n: usize| (((x - low) / one) as usize).min(n - 1);
            [at(p.x, low.x, one.x, n[0]), at(p.y, low.y, one.y, n[1]), at(p.z, low.z, one.z, n[2])]
        };
        let mut cells: BTreeSet<[usize; 3]> = drawn.iter().map(|p| cell_of(*p)).collect();
        for x in 0..n[0] {
            for y in 0..n[1] {
                for z in 0..n[2] {
                    if inside(spot(x, y, z) + one * 0.5) {
                        cells.insert([x, y, z]);
                    }
                }
            }
        }
        let mut number: BTreeMap<[usize; 3], u32> = BTreeMap::new();
        let mut rest = Vec::new();
        let mut tets = Vec::new();
        let mut links: BTreeMap<(u32, u32), ()> = BTreeMap::new();
        for at in &cells {
            let mut corner = |i: usize| {
                let here = [at[0] + (i & 1), at[1] + (i >> 1 & 1), at[2] + (i >> 2)];
                *number.entry(here).or_insert_with(|| {
                    let p = spot(here[0], here[1], here[2]);
                    // one outside comes to a little off the surface: the mesh must lie within the lumps, or neighbours in it come apart
                    let on = faces.iter().map(|face| shared(*face, nearest(p, *face))).min_by(|a, b| (*a - p).len2().total_cmp(&(*b - p).len2())).unwrap_or(p);
                    let off = p - on;
                    let room = one.x.min(one.y).min(one.z) * 0.12;
                    rest.push(if inside(p) || off.len() < room { p } else { on + off.unit() * room });
                    rest.len() as u32 - 1
                })
            };
            let five: [[usize; 4]; 5] = if (at[0] + at[1] + at[2]).is_multiple_of(2) {
                [[0, 3, 5, 6], [1, 0, 3, 5], [2, 0, 3, 6], [4, 0, 5, 6], [7, 3, 5, 6]]
            } else {
                [[1, 2, 4, 7], [0, 1, 2, 4], [3, 1, 2, 7], [5, 1, 4, 7], [6, 2, 4, 7]]
            };
            for tet in five {
                let tet = tet.map(&mut corner);
                for (i, k) in [(0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (2, 3)] {
                    links.insert((tet[i].min(tet[k]), tet[i].max(tet[k])), ());
                }
                tets.push(tet);
            }
        }
        let least = one.x * one.y * one.z * 0.004;
        let place = |tet: [u32; 4]| tet.map(|i| rest[i as usize]);
        let tets: Vec<([u32; 4], f32)> = tets.into_iter().filter_map(|tet| {
            let much = volume(place(tet));
            let tet = if much < 0.0 { [tet[0], tet[2], tet[1], tet[3]] } else { tet };
            (much.abs() > least).then_some((tet, much.abs()))
        }).collect();
        if tets.is_empty() {
            return None;
        }
        // faces that only one lump has are its outside
        let mut outer: BTreeMap<[u32; 3], Option<[u32; 3]>> = BTreeMap::new();
        for ([a, b, c, d], _) in &tets {
            for face in [[*a, *c, *b], [*a, *b, *d], [*a, *d, *c], [*b, *c, *d]] {
                let mut key = face;
                key.sort_unstable();
                outer.entry(key).and_modify(|one| *one = None).or_insert(Some(face));
            }
        }
        let skin = drawn.iter().map(|p| {
            let shares = |tet: [u32; 4]| {
                let [a, b, c, d] = place(tet);
                let all = volume([a, b, c, d]);
                [volume([*p, b, c, d]) / all, volume([a, *p, c, d]) / all, volume([a, b, *p, d]) / all, volume([a, b, c, *p]) / all]
            };
            let best = tets.iter().map(|(tet, _)| (*tet, shares(*tet))).max_by(|a, b| {
                let worst = |shares: &[f32; 4]| shares.iter().copied().fold(f32::MAX, f32::min);
                worst(&a.1).total_cmp(&worst(&b.1))
            });
            best.unwrap_or(([0; 4], [1.0, 0.0, 0.0, 0.0]))
        }).collect();
        let light = rest.len() as f32 / mass.max(0.01);
        let firm = if firm.is_finite() { firm.clamp(0.0, 1.0) } else { 0.5 };
        let yields = give(5.0 + 14.0 * firm);
        let long = |a: u32, b: u32| (rest[a as usize] - rest[b as usize]).len();
        let links = links.keys().map(|(a, b)| Link { a: *a, b: *b, length: long(*a, *b), give: yields }).filter(|link| link.length > 1e-5).collect();
        let count = rest.len();
        let mut soft = Soft::new(Kind::Jelly, rest, vec![light; count]);
        (soft.links, soft.tets, soft.skin) = (links, tets, skin);
        soft.faces = outer.into_values().flatten().collect();
        soft.torn = vec![false; soft.faces.len()];
        soft.stiff = firm;
        Some(soft)
    }

    fn wake(&mut self) {
        self.asleep = false;
        self.steps = 0;
        self.marks = self.points.iter().map(|p| p.at).collect();
    }

    /// Which pinned point each hangs on, along the links: no point gets farther from it, however heavy the rest. Links nearer to one come
    /// first, so a pull runs through all of them in one go.
    fn tether(&mut self) {
        self.tethers.clear();
        self.wake();
        let count = self.points.len();
        if self.kind == Kind::Jelly || self.points.iter().all(|p| p.light > 0.0) {
            return;
        }
        let mut beside: Vec<Vec<(u32, f32)>> = vec![vec![]; count];
        for link in &self.links {
            beside[link.a as usize].push((link.b, link.length));
            beside[link.b as usize].push((link.a, link.length));
        }
        let mut far = vec![f32::MAX; count];
        let mut on: Vec<u32> = (0..count as u32).collect();
        // (distance's bits, in the order of numbers above 0; the point)
        let mut next: BinaryHeap<std::cmp::Reverse<(u32, u32)>> = BinaryHeap::new();
        for i in (0..count).filter(|i| self.points[*i].light == 0.0) {
            far[i] = 0.0;
            next.push(std::cmp::Reverse((0, i as u32)));
        }
        while let Some(std::cmp::Reverse((bits, i))) = next.pop() {
            let so_far = f32::from_bits(bits);
            if so_far > far[i as usize] {
                continue;
            }
            for (other, length) in &beside[i as usize] {
                let there = so_far + length;
                if there < far[*other as usize] {
                    far[*other as usize] = there;
                    on[*other as usize] = on[i as usize];
                    next.push(std::cmp::Reverse((there.to_bits(), *other)));
                }
            }
        }
        for list in [&mut self.links, &mut self.bends] {
            list.sort_by(|p, q| {
                let key = |link: &Link| far[link.a as usize].min(far[link.b as usize]);
                key(p).total_cmp(&key(q))
            });
        }
        self.tethers = on.into_iter().zip(far).map(|(on, far)| (on, far * 1.01)).collect();
    }

    /// The wind's push on its triangles, as a speed gained each second, and more wind here than there.
    fn blow(&mut self, wind: V, gone: f64, dt: f32) {
        self.pull.clear();
        self.pull.resize(self.points.len(), V::ZERO);
        if self.kind != Kind::Cloth {
            return;
        }
        let strength = wind.len();
        let way = wind.unit();
        let side = way.cross(v(0.0, 1.0, 0.0));
        let gust = |p: V| {
            if strength < 0.01 {
                return V::ZERO;
            }
            let along = f64::from(p.dot(way)) - gone;
            let a = crate::numbers::sine(along * 0.31 + f64::from(p.y) * 0.17) as f32;
            let b = crate::numbers::sine(along * 0.83 - f64::from(p.dot(side)) * 0.4 + f64::from(p.y) * 0.23) as f32;
            let c = crate::numbers::sine(along * 0.047) as f32;
            wind * (0.85 + 0.2 * a + 0.25 * c) + (side * (a * 0.22 + b * 0.18) + v(0.0, 0.12 * b, 0.0)) * strength
        };
        let air: Vec<V> = self.points.iter().zip(&self.speed).map(|(p, speed)| gust(p.at) - *speed).collect();
        for (face, _) in self.faces.iter().zip(&self.torn).filter(|(_, torn)| !**torn) {
            let [a, b, c] = face.map(|i| i as usize);
            let (pa, pb, pc) = (self.points[a].at, self.points[b].at, self.points[c].at);
            let cross = (pb - pa).cross(pc - pa);
            let twice = cross.len();
            if twice < 1e-9 {
                continue;
            }
            let normal = cross * (1.0 / twice);
            let flow = (air[a] + air[b] + air[c]) * (1.0 / 3.0);
            let through = flow.dot(normal);
            // half of air's density, and how a sheet stops it; along it, air rubs
            let push = (normal * (through * through.abs() * 0.75) + (flow - normal * through) * (0.04 * flow.len())) * (twice / 6.0);
            for i in [a, b, c] {
                let light = self.points[i].light;
                // never more in a step than makes it go as fast as the air
                self.pull[i] += push * (light / (1.0 + through.abs() * 0.75 * twice / 6.0 * light * dt * 2.0));
            }
        }
    }

    /// Pairs of points that may come too near each other in this step.
    fn pair(&mut self, dt: f32) {
        self.pairs.clear();
        if self.apart <= 0.0 {
            return;
        }
        // as far as two can come nearer in a step
        let mean = self.speed.iter().fold(V::ZERO, |sum, speed| sum + *speed) * (1.0 / self.speed.len() as f32);
        let most = self.speed.iter().map(|speed| (*speed - mean).len2()).fold(0.0, f32::max).sqrt();
        let reach = self.apart + (most * dt * 2.0).clamp(self.apart * 0.2, self.apart * 2.0);
        let beside = self.apart * self.apart * 4.4; // neighbours in the cloth
        let cell = 1.0 / (reach * 2.0);
        let count = self.points.len();
        let size = (count * 2).next_power_of_two();
        let whole = |x: f32| (x * cell).floor() as i32;
        let hash = |x: i32, y: i32, z: i32| ((x.wrapping_mul(73_856_093) ^ y.wrapping_mul(19_349_663) ^ z.wrapping_mul(83_492_791)) as u32 as usize) & (size - 1);
        // Count into contiguous buckets, then fill backwards for ascending point order.
        let mut buckets = vec![(0_u32, 0_u32); size];
        let homes: Vec<_> = self.points.iter().map(|p| hash(whole(p.at.x), whole(p.at.y), whole(p.at.z))).collect();
        for &home in &homes {
            buckets[home].0 += 1;
        }
        let mut sum = 0;
        for range in &mut buckets {
            sum += range.0;
            *range = (sum, sum);
        }
        let mut lists = vec![0_u32; count];
        for i in (0..count).rev() {
            let (start, _) = &mut buckets[homes[i]];
            *start -= 1;
            lists[*start as usize] = i as u32;
        }
        for (i, p) in self.points.iter().enumerate() {
            // This point is first in its bucket. Skip it and all previous points.
            buckets[homes[i]].0 += 1;
            let low = |x: f32| whole(x - reach);
            let (x, y, z) = (low(p.at.x), low(p.at.y), low(p.at.z));
            let (xx, yy, zz) = (whole(p.at.x + reach), whole(p.at.y + reach), whole(p.at.z + reach));
            let mut seen = [usize::MAX; 8];
            let mut k = 0;
            for cx in x..=xx {
                for cy in y..=yy {
                    for cz in z..=zz {
                        let home = hash(cx, cy, cz);
                        if k < 8 && !seen.contains(&home) {
                            seen[k] = home;
                            k += 1;
                        }
                    }
                }
            }
            for home in &seen[..k] {
                let (start, end) = buckets[*home];
                for j in &lists[start as usize..end as usize] {
                    let other = *j as usize;
                    if (self.points[other].at - p.at).len2() < reach * reach && (self.rest[other] - self.rest[i]).len2() > beside {
                        self.pairs.push((i as u32, *j));
                    }
                }
            }
        }
    }

    /// What its points may touch in this step. `was`: where bodies were before it.
    fn meet(&mut self, world: &World, was: &[Place], dt: f32) {
        self.contacts.clear();
        let most = self.speed.iter().map(|s| s.len2()).fold(0.0, f32::max).sqrt();
        let mut faces = [[0.0; 3]; 96];
        for &id in &self.near {
            let body = &world.bodies[id as usize];
            let new: Place = (body.at, body.turn);
            let old = was.get(id as usize).copied().unwrap_or(new);
            let hull: Vec<[f32; 4]> = if body.shape == Shape::Hull { list(64, |out, most| unsafe { box3d::pb_planes(body.native, out, most) }) } else { vec![] };
            // what is sure to be too far away
            let round = match body.shape {
                Shape::Sphere(r) => r,
                Shape::Capsule(r, half) => r + half,
                Shape::Box(h) => h.len(),
                Shape::Hull | Shape::Land(_) | Shape::Mesh => f32::MAX,
            };
            let fast = (body.velocity.len() + body.spin.len() * round.min(5.0) + (new.0 - old.0).len() / dt) * dt;
            for i in 0..self.points.len() {
                if self.points[i].light == 0.0 {
                    continue;
                }
                let p = self.points[i].at;
                let reach = self.thick + 0.01 + (self.speed[i].len() * dt + fast) * 1.5;
                let off = p - old.0;
                if round < f32::MAX && off.len2() > (round + reach) * (round + reach) {
                    continue;
                }
                let q = old.1.undo(off);
                let found: Option<(f32, V)> = match body.shape {
                    Shape::Sphere(r) => Some((q.len() - r, q.unit_or(v(0.0, 1.0, 0.0)))),
                    Shape::Capsule(r, half) => {
                        let d = q - v(0.0, q.y.clamp(-half, half), 0.0);
                        Some((d.len() - r, d.unit_or(v(1.0, 0.0, 0.0))))
                    }
                    Shape::Box(h) => {
                        let sides = [(q.x.abs() - h.x, v(1.0_f32.copysign(q.x), 0.0, 0.0)), (q.y.abs() - h.y, v(0.0, 1.0_f32.copysign(q.y), 0.0)), (q.z.abs() - h.z, v(0.0, 0.0, 1.0_f32.copysign(q.z)))];
                        sides.into_iter().reduce(|a, b| if b.0 > a.0 { b } else { a })
                    }
                    Shape::Hull => hull.iter().map(|[x, y, z, far]| (v(*x, *y, *z).dot(q) - far, v(*x, *y, *z))).reduce(|a, b| if b.0 > a.0 { b } else { a }),
                    Shape::Land(land) => world.lands[land as usize].under(q).map(|(height, up)| ((q.y - height) * up.y, up)),
                    Shape::Mesh => {
                        let near = v(reach, reach, reach) + v(0.1, 0.1, 0.1);
                        // The body is alive and the query writes at most the supplied capacity.
                        let count = unsafe { box3d::pb_triangles(body.native, &v3(q - near), &v3(q + near), faces.as_mut_ptr(), faces.len()) };
                        let mut best: Option<(f32, f32, V)> = None;
                        for face in faces[..count.min(faces.len())].chunks_exact(3) {
                            let face = [of(face[0]), of(face[1]), of(face[2])];
                            let d = q - shared(face, nearest(q, face));
                            let up = (face[1] - face[0]).cross(face[2] - face[0]).unit();
                            let (far, over) = (d.len(), d.dot(up));
                            // behind it only so much: the other side may be another room. Over an edge it is as near to both faces
                            if (over >= 0.0 || far < 0.1) && best.is_none_or(|best| far < best.0 - 1e-6 || (far < best.0 + 1e-6 && over.abs() > best.1.abs())) {
                                best = Some((far, over, if over > far * 0.1 { d * (1.0 / far) } else { up }));
                            }
                        }
                        best.map(|(far, over, up)| (if over < 0.0 { -far } else { far }, up))
                    }
                };
                let Some((gap, up)) = found.filter(|(gap, _)| *gap < reach) else { continue };
                let here = q - up * gap;
                let (start, end) = (put(&old, here), put(&new, here));
                let grip = body.friction.clamp(0.15, 1.0);
                self.contacts.push(Contact { point: i as u32, body: id, normal: new.1.apply(up), at: start, go: end - start, grip, push: V::ZERO });
            }
        }
        for limb in &self.limbs {
            let way = limb.was[1] - limb.was[0];
            let long = way.len2().max(1e-9);
            let fast = (limb.now[0] - limb.was[0]).len().max((limb.now[1] - limb.was[1]).len());
            for i in 0..self.points.len() {
                let p = self.points[i].at;
                let t = ((p - limb.was[0]).dot(way) / long).clamp(0.0, 1.0);
                let d = p - (limb.was[0] + way * t);
                let reach = limb.radius + self.thick + 0.01 + (most * dt + fast) * 1.5;
                if self.points[i].light > 0.0 && d.len2() < reach * reach {
                    let up = d.unit_or(v(0.0, 0.0, 1.0));
                    let gap = d.len() - limb.radius;
                    let (start, now) = (p - up * gap, limb.now[0] + (limb.now[1] - limb.now[0]) * t);
                    let end = now + up * (d.len() - gap);
                    self.contacts.push(Contact { point: i as u32, body: NO_BODY, normal: up, at: start, go: end - start, grip: 0.3, push: V::ZERO });
                }
            }
        }
    }

    fn begin(&mut self, gravity: V, h: f32, part: f32) {
        for i in 0..self.points.len() {
            let p = &mut self.points[i];
            self.from[i] = p.at;
            if p.light > 0.0 {
                let speed = self.speed[i] + (gravity + self.pull[i]) * h;
                p.at += speed * h;
            }
        }
        for pin in &self.pins {
            for (i, local) in &pin.points {
                let (a, b) = (put(&pin.was, *local), put(&pin.now, *local));
                self.points[*i as usize].at = a.mix(b, part);
            }
        }
    }

    fn solve(&mut self, h: f32, step: u32) {
        let soft = 1.0 / (h * h);
        let part = step as f32 / STEPS as f32;
        hold(&mut self.points, &self.links, soft, if self.kind == Kind::Cloth { 0.3 } else { 1.0 });
        if self.kind == Kind::Rope {
            hold_back(&mut self.points, &self.links, soft);
        }
        // folding is slow: every other one will do
        if step.is_multiple_of(2) {
            hold(&mut self.points, &self.bends, soft * 0.25, 1.0);
        }
        for (tet, much) in &self.tets {
            let p = tet.map(|i| self.points[i as usize]);
            let (a, b, c) = (p[1].at - p[0].at, p[2].at - p[0].at, p[3].at - p[0].at);
            let (gb, gc, gd) = (b.cross(c), c.cross(a), a.cross(b));
            let ga = -(gb + gc + gd);
            let sum = p[0].light * ga.len2() + p[1].light * gb.len2() + p[2].light * gc.len2() + p[3].light * gd.len2();
            if sum > 0.0 {
                let by = (much * 6.0 - a.dot(gb)) / sum;
                for (k, way) in [ga, gb, gc, gd].into_iter().enumerate() {
                    self.points[tet[k] as usize].at += way * (by * p[k].light);
                }
            }
        }
        for (i, (on, most)) in self.tethers.iter().enumerate() {
            let p = self.points[i];
            let from = self.points[*on as usize].at;
            let d = p.at - from;
            let far = d.len2();
            if p.light > 0.0 && far > most * most {
                self.points[i].at = from + d * (most / far.sqrt());
            }
        }
        let apart = self.apart;
        for (a, b) in &self.pairs {
            let (a, b) = (*a as usize, *b as usize);
            let (p, q) = (self.points[a], self.points[b]);
            let d = p.at - q.at;
            let far = d.len2();
            if far < apart * apart && far > 1e-12 && p.light + q.light > 0.0 {
                let far = far.sqrt();
                let close = (apart - far) / apart;
                // gently at first touch, and hard when nearly through
                let by = (apart - far) * (0.1 + 4.0 * close * close).min(1.0) / (far * (p.light + q.light));
                self.points[a].at += d * (by * p.light);
                self.points[b].at -= d * (by * q.light);
                // they rub
                let moved = ((self.points[a].at - self.from[a]) - (self.points[b].at - self.from[b])) * (0.1 / (p.light + q.light));
                self.points[a].at -= moved * p.light;
                self.points[b].at += moved * q.light;
            }
        }
        let each = 1.0 / STEPS as f32;
        for contact in &mut self.contacts {
            let i = contact.point as usize;
            let p = self.points[i];
            let deep = self.thick - (p.at - contact.at - contact.go * part).dot(contact.normal);
            if deep <= 0.0 || p.light == 0.0 {
                continue;
            }
            let moved = p.at - self.from[i] - contact.go * each;
            // what comes is stopped; what is inside already comes out gently
            let deep = deep.min(OUT * h - moved.dot(contact.normal).min(0.0));
            let mut by = contact.normal * deep;
            let slid = moved + by;
            let slid = slid - contact.normal * slid.dot(contact.normal);
            let long = slid.len();
            if long > 1e-9 {
                by -= slid * (contact.grip * deep / long).min(1.0);
            }
            self.points[i].at += by;
            contact.push += by * (1.0 / (p.light * h));
        }
    }

    fn end(&mut self, h: f32) {
        let drag = match self.kind {
            Kind::Cloth => 0.25,
            Kind::Rope => 0.5,
            Kind::Jelly => 0.15,
        };
        let by = (1.0 - drag * h) / h;
        for i in 0..self.points.len() {
            let speed = (self.points[i].at - self.from[i]) * by;
            // one thrown by a fault does not take the rest along
            let fast = speed.len2();
            self.speed[i] = if fast > 6400.0 { speed * (80.0 / fast.sqrt()) } else { speed };
        }
        if self.kind == Kind::Jelly {
            // what wobbles comes to rest, though what spins spins on
            let calm = (8.0 + 10.0 * self.stiff) * h;
            for link in &self.links {
                let (a, b) = (link.a as usize, link.b as usize);
                let way = self.points[a].at - self.points[b].at;
                let long = way.len2();
                let sum = self.points[a].light + self.points[b].light;
                if long > 1e-12 && sum > 0.0 {
                    let by = way * ((self.speed[a] - self.speed[b]).dot(way) * calm / (long * sum));
                    self.speed[a] -= by * self.points[a].light;
                    self.speed[b] += by * self.points[b].light;
                }
            }
        }
    }

    /// After the step: no cloth is longer than cloth gets; what is pulled too hard tears.
    fn finish(&mut self) {
        if self.tear > 1.0 && self.kind == Kind::Cloth {
            let far = |a: u32, b: u32| (self.points[a as usize].at - self.points[b as usize].at).len2() > (self.rest[a as usize] - self.rest[b as usize]).len2() * self.tear * self.tear;
            let now: Vec<usize> = (0..self.faces.len()).filter(|i| !self.torn[*i] && { let [a, b, c] = self.faces[*i]; far(a, b) || far(b, c) || far(c, a) }).collect();
            if !now.is_empty() {
                now.iter().for_each(|i| self.torn[*i] = true);
                self.weave();
                self.tether();
            }
        }
        if self.kind == Kind::Cloth {
            // what lies on something stays where it lies
            let mut free: Vec<f32> = self.points.iter().map(|p| p.light).collect();
            self.contacts.iter().filter(|contact| contact.push != V::ZERO).for_each(|contact| free[contact.point as usize] = 0.0);
            for _ in 0..2 {
                for link in &self.links {
                    let (a, b) = (link.a as usize, link.b as usize);
                    let (p, q) = (Point { light: free[a], ..self.points[a] }, Point { light: free[b], ..self.points[b] });
                    let d = p.at - q.at;
                    let most = link.length * STRETCH;
                    let sum = p.light + q.light;
                    if d.len2() > most * most && sum > 0.0 {
                        let long = d.len();
                        let by = d * ((long - most) / (long * sum));
                        self.points[link.a as usize].at -= by * p.light;
                        self.points[link.b as usize].at += by * q.light;
                    }
                }
            }
        }
        for pin in &mut self.pins {
            pin.was = pin.now;
        }
        for limb in &mut self.limbs {
            limb.was = limb.now;
        }
        self.steps += 1;
        if self.steps >= WATCH {
            let still = 0.003 + self.apart * 0.05;
            self.asleep = self.points.iter().zip(&self.marks).all(|(p, mark)| (p.at - *mark).len2() < still * still);
            self.steps = 0;
            self.marks = self.points.iter().map(|p| p.at).collect();
            if self.asleep {
                self.speed.iter_mut().for_each(|speed| *speed = V::ZERO);
            }
        }
    }

    /// A jelly's points' ways out of it.
    fn outward(&self) -> Vec<V> {
        if self.kind != Kind::Jelly {
            return vec![];
        }
        let mut out = vec![V::ZERO; self.points.len()];
        for face in &self.faces {
            let [a, b, c] = face.map(|k| self.points[k as usize].at);
            face.iter().for_each(|k| out[*k as usize] += (b - a).cross(c - a));
        }
        out.into_iter().map(V::unit).collect()
    }

    fn weight(&self) -> f32 {
        self.points.iter().filter(|p| p.light > 0.0).map(|p| 1.0 / p.light).sum::<f32>().max(1e-3)
    }

    /// A cloth's or rope's momentum.
    fn going(&self) -> V {
        self.points.iter().zip(&self.speed).filter(|(p, _)| p.light > 0.0).fold(V::ZERO, |sum, (p, speed)| sum + *speed * (1.0 / p.light))
    }

    /// Where its drawn points are.
    pub fn drawn(&self) -> impl Iterator<Item = V> + '_ {
        self.skin.iter().map(|(four, share)| {
            let at = |k: usize| self.points[four[k] as usize].at;
            if share[0] == 1.0 { at(0) } else { at(0) * share[0] + at(1) * share[1] + at(2) * share[2] + at(3) * share[3] }
        })
    }
    pub fn drawn_count(&self) -> usize {
        self.skin.len()
    }
    /// The middle of its points.
    pub fn middle(&self) -> V {
        self.points.iter().fold(V::ZERO, |sum, p| sum + p.at) * (1.0 / self.points.len() as f32)
    }
    pub fn asleep(&self) -> bool {
        self.asleep
    }
    /// Which faces of a cloth, or links of a rope, are torn.
    pub fn torn(&self) -> &[bool] {
        &self.torn
    }
    /// Every point's place and speed, for a hash.
    pub(super) fn state(&self) -> impl Iterator<Item = V> + '_ {
        self.points.iter().map(|p| p.at).chain(self.speed.iter().copied())
    }
}

/// `squeezed`: how much a link that is too short is made longer: cloth wrinkles sooner than it pushes.
fn hold_one(points: &mut [Point], link: &Link, soft: f32, squeezed: f32) {
    let (p, q) = (points[link.a as usize], points[link.b as usize]);
    let d = p.at - q.at;
    let long = d.len2().sqrt();
    let sum = (p.light + q.light) * (1.0 + link.give * soft);
    if long > 1e-9 && sum > 0.0 {
        let off = long - link.length;
        let by = d * (if off < 0.0 { off * squeezed } else { off } / (long * sum));
        points[link.a as usize].at = p.at - by * p.light;
        points[link.b as usize].at = q.at + by * q.light;
    }
}
fn hold(points: &mut [Point], links: &[Link], soft: f32, squeezed: f32) {
    links.iter().for_each(|link| hold_one(points, link, soft, squeezed));
}
fn hold_back(points: &mut [Point], links: &[Link], soft: f32) {
    links.iter().rev().for_each(|link| hold_one(points, link, soft, 1.0));
}

impl World {
    fn keep(&mut self, soft: Option<Soft>) -> Option<u32> {
        self.softs.push(Some(Box::new(soft?)));
        Some(self.softs.len() as u32 - 1)
    }
    /// Cloth of triangles where it is to be, `weight` kilograms a square metre; stiff from 0, silk, to 1, canvas. Returns its number.
    pub fn add_cloth(&mut self, points: &[V3], corners: &[u32], weight: f32, stiff: f32) -> Option<u32> {
        self.keep(Soft::cloth(points, corners, weight, stiff))
    }
    /// A soft body in the shape of a mesh, where it is.
    pub fn add_jelly(&mut self, points: &[V3], corners: &[u32], mass: f32, firm: f32) -> Option<u32> {
        self.keep(Soft::jelly(points, corners, mass, firm))
    }
    /// A rope between two places, each on a body (u32::MAX: where it is). It carries what is tied to it. stiff: 0 a chain to 1 a steel cable.
    pub fn add_line(&mut self, from: V, to: V, length: f32, radius: f32, stiff: f32, bodies: [u32; 2]) -> Option<u32> {
        let mut soft = Soft::rope(from, to, length, radius, stiff)?;
        let last = soft.points.len() as u32 - 1;
        for (end, (body, at)) in bodies.into_iter().zip([from, to]).enumerate() {
            let on = self.body(body);
            if body != NO_BODY && on.is_none() {
                return None;
            }
            let place = on.map_or((V::ZERO, Turn::NONE), |body| (body.at, body.turn));
            let point = if end == 0 { 0 } else { last };
            soft.points[point as usize].light = 0.0;
            soft.pins.push(Pin { body, was: place, now: place, points: vec![(point, take(&place, at))] });
            soft.ignored.extend(on.map(|_| body));
        }
        let ends = soft.ends.as_mut()?;
        ends.bodies = bodies;
        if bodies != [NO_BODY; 2] && bodies[0] != bodies[1] {
            let length = ends.length;
            let [a, b] = bodies.map(|body| if body == NO_BODY { self.anchor() } else { body });
            soft.ends.as_mut()?.joint = self.tie(Tie::Rope(length), a, b, from, to, V::ZERO);
        }
        soft.tether();
        self.keep(Some(soft))
    }
    /// A body that meets nothing and never moves: what ropes hang from.
    fn anchor(&mut self) -> u32 {
        if let Some(id) = self.anchor.filter(|id| self.body(*id).is_some()) {
            return id;
        }
        let id = self.add(Shape::Sphere(0.01), V::ZERO, Turn::NONE, 0.0);
        if let Some(mut body) = self.change(id) {
            (body.kind, body.meets) = (0, 0);
        }
        self.anchor = Some(id);
        id
    }

    pub fn soft(&self, id: u32) -> Option<&Soft> {
        self.softs.get(id as usize)?.as_deref()
    }
    /// To change; it wakes.
    pub fn soft_mut(&mut self, id: u32) -> Option<&mut Soft> {
        let soft = self.softs.get_mut(id as usize)?.as_deref_mut()?;
        soft.wake();
        Some(soft)
    }
    pub fn remove_soft(&mut self, id: u32) {
        let joint = self.soft(id).and_then(|soft| soft.ends.as_ref()?.joint);
        if let Some(joint) = joint {
            self.untie(joint);
        }
        if let Some(soft) = self.softs.get_mut(id as usize) {
            *soft = None;
        }
    }

    /// Holds its points within `radius` of a place (or, if none is, the nearest): to a body, or (u32::MAX) to a place and turn that
    /// `hold` moves. Returns the pin's number.
    pub fn pin(&mut self, id: u32, at: V, radius: f32, body: u32, place: Place) -> Option<u32> {
        let place = if body == NO_BODY { place } else { self.body(body).map(|body| (body.at, body.turn))? };
        if !(at.len2() + place.0.len2() + place.1.v.len2() + radius).is_finite() {
            return None;
        }
        let soft = self.soft_mut(id)?;
        let far = |i: &u32| (soft.points[*i as usize].at - at).len2();
        let mut within: Vec<u32> = (0..soft.points.len() as u32).filter(|i| far(i) <= radius * radius).collect();
        if within.is_empty() {
            within.extend((0..soft.points.len() as u32).min_by(|a, b| far(a).total_cmp(&far(b))));
        }
        // each is held by one pin
        soft.pins.iter_mut().for_each(|pin| pin.points.retain(|(i, _)| !within.contains(i)));
        let points = within.iter().map(|i| (*i, take(&place, soft.points[*i as usize].at))).collect();
        within.iter().for_each(|i| soft.points[*i as usize].light = 0.0);
        soft.pins.push(Pin { body, was: place, now: place, points });
        if body != NO_BODY && !soft.ignored.contains(&body) {
            soft.ignored.push(body);
        }
        soft.tether();
        Some(soft.pins.len() as u32 - 1)
    }
    /// Moves a pin's place.
    pub fn hold(&mut self, id: u32, pin: u32, place: Place) {
        if !(place.0.len2() + place.1.v.len2() + place.1.w).is_finite() {
            return;
        }
        let Some(soft) = self.softs.get_mut(id as usize).and_then(|soft| soft.as_deref_mut()) else { return };
        let Some(pin) = soft.pins.get_mut(pin as usize) else { return };
        let moved = place != pin.now;
        pin.now = (place.0, place.1.unit());
        if moved {
            soft.asleep = false;
        }
    }
    /// Lets go of all.
    pub fn unpin(&mut self, id: u32) {
        let joint = self.soft(id).and_then(|soft| soft.ends.as_ref()?.joint);
        if let Some(joint) = joint {
            self.untie(joint);
        }
        if let Some(soft) = self.soft_mut(id) {
            soft.ends.iter_mut().for_each(|ends| ends.joint = None);
            soft.pins.clear();
            soft.points.iter_mut().zip(&soft.light).for_each(|(p, light)| p.light = *light);
            soft.tether();
        }
    }
    /// Cuts a rope, 0 at its beginning to 1 at its end.
    pub fn cut(&mut self, id: u32, part: f32) {
        let joint = self.soft(id).and_then(|soft| soft.ends.as_ref()?.joint);
        if let Some(joint) = joint {
            self.untie(joint);
        }
        let Some(soft) = self.soft_mut(id).filter(|soft| soft.kind == Kind::Rope) else { return };
        let at = ((part.clamp(0.0, 1.0) * soft.torn.len() as f32) as usize).min(soft.torn.len() - 1) as u32;
        soft.torn[at as usize] = true;
        soft.links.retain(|link| link.a != at);
        soft.bends.retain(|bend| bend.a != at && bend.a + 1 != at);
        soft.ends.iter_mut().for_each(|ends| ends.joint = None);
        soft.tether();
    }
    /// Pills of its own that it stays out of, from a to b: limbs. Told again, they move.
    pub fn set_limb(&mut self, id: u32, limb: u32, ends: [V; 2], radius: f32) {
        let Some(soft) = self.softs.get_mut(id as usize).and_then(|soft| soft.as_deref_mut()) else { return };
        if !(ends[0].len2() + ends[1].len2() + radius).is_finite() || limb as usize > soft.limbs.len() {
            return;
        }
        if limb as usize == soft.limbs.len() {
            soft.limbs.push(Limb { was: ends, now: ends, radius });
        }
        soft.limbs[limb as usize].now = ends;
    }
    /// It goes through this body.
    pub fn ignore(&mut self, id: u32, body: u32) {
        if let Some(soft) = self.soft_mut(id) {
            soft.ignored.push(body);
        }
    }
    /// A blow, in kg m/s, shared by its points within `radius` of a place.
    pub fn push_soft(&mut self, id: u32, push: V, at: V, radius: f32) {
        let Some(soft) = self.soft_mut(id) else { return };
        let within: Vec<usize> = (0..soft.points.len()).filter(|i| soft.points[*i].light > 0.0 && (soft.points[*i].at - at).len() <= radius).collect();
        let share = 1.0 / within.len().max(1) as f32;
        if push.len2().is_finite() {
            within.iter().for_each(|i| soft.speed[*i] += push * (share * soft.points[*i].light));
        }
    }

    /// The bodies by a soft one, in order.
    fn beside(&self, soft: &Soft) -> Vec<u32> {
        let (low, high) = bounds(soft.points.iter().map(|p| p.at));
        let most = soft.speed.iter().map(|s| s.len2()).fold(0.0, f32::max).sqrt();
        let room = soft.thick + 0.1 + most * 0.04;
        let (low, high) = (low - v(room, room, room), high + v(room, room, room));
        if !(low.len2() + high.len2()).is_finite() {
            return vec![];
        }
        let found = list(32, |out, most| unsafe { box3d::pb_near(self.native, &v3(low), &v3(high), out, most) });
        let mut near: Vec<u32> = found.iter().map(|place| self.ours[*place as usize]).filter(|id| {
            let body = &self.bodies[*id as usize];
            body.alive && !body.ghost && body.meets & 1 != 0 && !soft.ignored.contains(id)
        }).collect();
        // ground is told of by its heights, which have no body where one is below them
        near.extend(self.bodies.iter().enumerate().filter(|(_, body)| body.alive && matches!(body.shape, Shape::Land(_)) && !body.ghost && body.meets & 1 != 0).map(|(id, _)| id as u32));
        near.sort_unstable();
        near.dedup();
        near
    }

    /// The soft ones' step, after the bodies'. `was`: where those were before.
    pub(super) fn soften(&mut self, dt: f32, was: &[Place]) {
        let mut softs = std::mem::take(&mut self.softs);
        let wind = self.wind + self.air;
        self.blown += f64::from(wind.len() * dt);
        let h = dt / STEPS as f32;
        for soft in softs.iter_mut().flatten() {
            self.ready(soft, wind, was, dt);
        }
        let touches = touches(&mut softs, dt);
        for step in 1..=STEPS {
            let part = step as f32 / STEPS as f32;
            for soft in softs.iter_mut().flatten().filter(|soft| !soft.asleep) {
                soft.begin(self.gravity, h, part);
                soft.solve(h, step);
            }
            touches.iter().for_each(|touch| press(&mut softs, touch, h));
            for soft in softs.iter_mut().flatten().filter(|soft| !soft.asleep) {
                soft.end(h);
            }
        }
        for soft in softs.iter_mut().flatten().filter(|soft| !soft.asleep) {
            self.carry(soft, dt);
            soft.finish();
        }
        self.softs = softs;
    }

    fn ready(&mut self, soft: &mut Soft, wind: V, was: &[Place], dt: f32) {
        let before = soft.pins.len();
        soft.pins.retain(|pin| pin.body == NO_BODY || self.body(pin.body).is_some());
        if soft.pins.len() != before {
            // what it hung on is gone
            for (p, light) in soft.points.iter_mut().zip(&soft.light) {
                p.light = *light;
            }
            let held: Vec<u32> = soft.pins.iter().flat_map(|pin| pin.points.iter().map(|(i, _)| *i)).collect();
            held.iter().for_each(|i| soft.points[*i as usize].light = 0.0);
            soft.tether();
        }
        let mut thrown = None;
        for pin in &mut soft.pins {
            if let Some(body) = self.body(pin.body) {
                pin.now = (body.at, body.turn);
            }
            let moved = pin.now.0 - pin.was.0;
            if moved.len2() > 1e-8 || (pin.now.1.v - pin.was.1.v).len2() > 1e-8 {
                soft.asleep = false;
            }
            // put elsewhere, not moved there: all of it goes along
            if moved.len() > 3.0 {
                thrown = Some(moved);
                pin.was = pin.now;
            }
        }
        if let Some(moved) = thrown {
            soft.points.iter_mut().for_each(|p| p.at += moved);
            soft.limbs.iter_mut().for_each(|limb| limb.was = limb.now);
        }
        let near = self.beside(soft);
        let moving = |id: &u32| {
            let body = &self.bodies[*id as usize];
            (body.moves() && !body.asleep || body.goes) && body.velocity.len2() + body.spin.len2() > 1e-3
        };
        if near != soft.near || near.iter().any(moving) || (soft.kind == Kind::Cloth && wind.len2() > 0.04) {
            soft.asleep = false;
        }
        soft.near = near;
        if soft.asleep {
            return;
        }
        soft.from.resize(soft.points.len(), V::ZERO);
        soft.blow(wind, self.blown, dt);
        soft.pair(dt);
        soft.meet(self, was, dt);
        soft.momentum = soft.going();
    }

    /// What a soft one does to bodies: what it lies on or is hit by, and what it hangs on, it pushes and pulls.
    fn carry(&mut self, soft: &mut Soft, dt: f32) {
        // no more than would stop a body, and less once it leaves: a push told a step late must not throw it
        let give = |world: &mut World, id: u32, push: V, at: V| {
            let Some(body) = world.body(id).filter(|body| body.moves()) else { return };
            let much = push.len();
            let nearing = -body.velocity.dot(push) / much.max(1e-9);
            let most = (nearing.max(0.0) * 0.5 + world.gravity.len() * if nearing > 0.0 { 1.6 } else { 0.6 } * dt) / body.inverse_mass;
            let push = if much > most { push * (most / much) } else { push };
            let was = body.spin;
            // what is soft does not let things roll on for ever
            let spin = body.spin * (1.0 - (much * body.inverse_mass / (world.gravity.len() * dt + 1e-6)).min(1.0) * 8.0 * dt);
            if !body.asleep || much * body.inverse_mass > 0.03 {
                world.push(id, push, at);
                if let Some(mut body) = world.change(id) {
                    body.spin = spin + body.spin - was;
                }
            }
        };
        let mut all = V::ZERO;
        for &id in &soft.near {
            let (mut push, mut at, mut much) = (V::ZERO, V::ZERO, 0.0);
            for contact in soft.contacts.iter().filter(|contact| contact.body == id) {
                let size = contact.push.len();
                push += contact.push;
                at += soft.points[contact.point as usize].at * size;
                much += size;
            }
            if much > 0.0 {
                // what is tied down pulls harder than small steps tell when a far heavier thing lies in it
                let light = self.bodies[id as usize].inverse_mass;
                let strong = if soft.pins.is_empty() || light <= 0.0 { 1.0 } else { (1.0 / (light * soft.weight())).clamp(1.0, 12.0) };
                give(self, id, push * -strong, at * (1.0 / much));
                all += push;
            }
        }
        if let Some(Ends { bodies, length, .. }) = soft.ends {
            // a rope round something: it is as long by its way there, and pulls both ends along themselves
            let last = soft.points.len() - 1;
            let at = |i: usize| soft.points[i].at;
            let long: f32 = (0..last).map(|i| (at(i + 1) - at(i)).len()).sum();
            if !soft.torn.contains(&true) && soft.pins.len() == 2 && long > length * 1.01 {
                let ways = [(at(1) - at(0)).unit(), (at(last - 1) - at(last)).unit()];
                let ends = [at(0), at(last)];
                let (mut rate, mut sum) = (0.2 * (long - length) / dt, 0.0);
                for k in 0..2 {
                    if let Some(body) = self.body(bodies[k]).filter(|body| body.moves()) {
                        rate -= body.velocity.dot(ways[k]);
                        sum += body.inverse_mass;
                    }
                }
                if rate > 0.0 && sum > 0.0 {
                    for k in 0..2 {
                        if self.body(bodies[k]).is_some_and(|body| body.moves()) {
                            self.push(bodies[k], ways[k] * (rate * 0.6 / sum), ends[k]);
                        }
                    }
                }
            }
        } else if soft.kind == Kind::Cloth {
            // what it gained that neither its weight, the wind nor a touch gave it, its pins did; they get it back
            let held: usize = soft.pins.iter().map(|pin| pin.points.len()).sum();
            let on: Vec<(u32, f32, V)> = soft.pins.iter().filter(|pin| !pin.points.is_empty() && self.body(pin.body).is_some_and(|body| body.moves())).map(|pin| {
                let middle = pin.points.iter().fold(V::ZERO, |sum, (_, p)| sum + *p) * (1.0 / pin.points.len() as f32);
                (pin.body, pin.points.len() as f32 / held as f32, put(&pin.now, middle))
            }).collect();
            if !on.is_empty() {
                let free = || soft.points.iter().zip(&soft.pull).filter(|(p, _)| p.light > 0.0);
                let given = free().fold(V::ZERO, |sum, (p, pull)| sum + (self.gravity + *pull) * (dt / p.light));
                let pulled = soft.going() - soft.momentum - given - all;
                for (body, share, at) in on {
                    give(self, body, -pulled * share, at);
                }
            }
        }
    }
}

/// Points of soft ones by the faces of jellies.
fn touches(softs: &mut [Option<Box<Soft>>], dt: f32) -> Vec<Touch> {
    let boxes: Vec<Option<(V, V)>> = softs.iter().map(|soft| soft.as_ref().map(|soft| bounds(soft.points.iter().map(|p| p.at)))).collect();
    let mut all = Vec::new();
    for (j, _) in softs.iter().enumerate().filter(|(_, soft)| soft.as_ref().is_some_and(|soft| soft.kind == Kind::Jelly)) {
        let Some((low, high)) = boxes[j] else { continue };
        for s in (0..softs.len()).filter(|s| *s != j) {
            let Some((other_low, other_high)) = boxes[s] else { continue };
            let (Some(jelly), Some(soft)) = (&softs[j], &softs[s]) else { continue };
            let fast = |soft: &Soft| soft.speed.iter().map(|speed| speed.len2()).fold(0.0, f32::max).sqrt();
            let room = soft.thick + 0.02 + (fast(soft) + fast(jelly)) * dt * 1.5;
            let room = v(room, room, room);
            let (low, high) = (low - room, high + room);
            let over = |p: V, low: V, high: V| p.x > low.x && p.y > low.y && p.z > low.z && p.x < high.x && p.y < high.y && p.z < high.z;
            if (jelly.asleep && soft.asleep) || other_low.max(low) != other_low.max(low).min(other_high.min(high)) {
                continue;
            }
            let deep = jelly.usual() * 1.5;
            let out = soft.outward();
            for (i, p) in soft.points.iter().enumerate().filter(|(_, p)| over(p.at, low, high)) {
                let mut best = (f32::MAX, [0; 3], [0.0; 3], 0.0_f32);
                for face in &jelly.faces {
                    let corners = face.map(|k| jelly.points[k as usize].at);
                    let up = (corners[1] - corners[0]).cross(corners[2] - corners[0]).unit();
                    // one on top of another meets its top, though a side may be nearer
                    if out.get(i).is_some_and(|out| out.dot(up) > -0.2) {
                        continue;
                    }
                    let share = nearest(p.at, corners);
                    let d = p.at - shared(corners, share);
                    let far = d.len2();
                    if far < best.0 + 1e-6 {
                        let over = d.dot(up);
                        // over an edge it is as near to both faces: the one it faces
                        if far < best.0 - 1e-6 || over.abs() > best.3.abs() {
                            best = (far, *face, share, over);
                        }
                    }
                }
                if best.0 == f32::MAX {
                    continue;
                }
                let far = best.0.sqrt();
                let reach = soft.thick + 0.01 + (soft.speed[i].len() + jelly.speed[best.1[0] as usize].len()) * dt * 1.5;
                if (best.3 >= far * 0.5 && far < reach) || (best.3 < 0.0 && far < deep) {
                    all.push(Touch { soft: s, point: i as u32, jelly: j, face: best.1, share: best.2 });
                }
            }
        }
    }
    // one that lies still is woken by one that comes with a push
    for touch in &all {
        let speed = |soft: usize, i: u32| softs[soft].as_ref().map_or(V::ZERO, |soft| soft.speed[i as usize]);
        if (speed(touch.soft, touch.point) - speed(touch.jelly, touch.face[0])).len2() > 0.04 {
            for id in [touch.soft, touch.jelly] {
                if let Some(soft) = softs[id].as_mut().filter(|soft| soft.asleep) {
                    soft.wake();
                    soft.from.resize(soft.points.len(), V::ZERO);
                    soft.pull.clear();
                    soft.pull.resize(soft.points.len(), V::ZERO);
                }
            }
        }
    }
    all
}

/// Keeps a point out of a jelly.
fn press(softs: &mut [Option<Box<Soft>>], touch: &Touch, h: f32) {
    let (Some(soft), Some(jelly)) = (&softs[touch.soft], &softs[touch.jelly]) else { return };
    // one that sleeps is as a wall
    let light = |soft: &Soft, i: u32| if soft.asleep { 0.0 } else { soft.points[i as usize].light };
    let i = touch.point as usize;
    let mine = light(soft, touch.point);
    let lights = touch.face.map(|k| light(jelly, k));
    let corners = touch.face.map(|k| jelly.points[k as usize].at);
    let normal = (corners[1] - corners[0]).cross(corners[2] - corners[0]).unit();
    let p = soft.points[i].at;
    let deep = soft.thick - (p - shared(corners, touch.share)).dot(normal);
    let sum = mine + (0..3).map(|k| lights[k] * touch.share[k] * touch.share[k]).sum::<f32>();
    if deep <= 0.0 || sum <= 0.0 {
        return;
    }
    // it comes out a little at a time, and rubs
    let moved = |soft: &Soft, i: u32| if soft.asleep { V::ZERO } else { soft.points[i as usize].at - soft.from[i as usize] };
    let went = moved(soft, touch.point) - shared(touch.face.map(|k| moved(jelly, k)), touch.share);
    let out = normal * deep.min(OUT * h - went.dot(normal).min(0.0));
    let slid = went + out;
    let slid = slid - normal * slid.dot(normal);
    let long = slid.len();
    let by = if long > 1e-9 { out - slid * (0.8 * out.len() / long).min(1.0) } else { out } * (1.0 / sum);
    if let Some(soft) = &mut softs[touch.soft] {
        soft.points[i].at += by * mine;
    }
    if let Some(jelly) = &mut softs[touch.jelly] {
        for (k, light) in lights.into_iter().enumerate() {
            jelly.points[touch.face[k] as usize].at -= by * (light * touch.share[k]);
        }
    }
}

impl Soft {
    pub(super) fn write(&self, out: &mut Writer) {
        out.words(&[self.kind as u32, self.steps, self.asleep.into()]);
        out.numbers(&[self.thick, self.apart, self.stiff, self.tear]);
        for list in [&self.speed, &self.rest, &self.marks] {
            out.all(list, |out, x| out.vector(*x));
        }
        out.all(&self.points, |out, p| {
            out.vector(p.at);
            out.numbers(&[p.light]);
        });
        out.all(&self.light, |out, x| out.numbers(&[*x]));
        for links in [&self.links, &self.bends] {
            out.all(links, |out, link| {
                out.words(&[link.a, link.b]);
                out.numbers(&[link.length, link.give]);
            });
        }
        out.all(&self.tets, |out, (tet, much)| {
            out.words(tet);
            out.numbers(&[*much]);
        });
        out.all(&self.faces, |out, face| out.words(face));
        out.all(&self.torn, |out, torn| out.words(&[u32::from(*torn)]));
        out.all(&self.skin, |out, (four, share)| {
            out.words(four);
            out.numbers(share);
        });
        out.all(&self.tethers, |out, (on, far)| {
            out.words(&[*on]);
            out.numbers(&[*far]);
        });
        out.all(&self.pins, |out, pin| {
            out.words(&[pin.body]);
            for (at, turn) in [pin.was, pin.now] {
                out.vector(at);
                out.vector(turn.v);
                out.numbers(&[turn.w]);
            }
            out.all(&pin.points, |out, (i, p)| {
                out.words(&[*i]);
                out.vector(*p);
            });
        });
        out.all(&self.limbs, |out, limb| {
            [limb.was[0], limb.was[1], limb.now[0], limb.now[1]].into_iter().for_each(|x| out.vector(x));
            out.numbers(&[limb.radius]);
        });
        out.all(&self.ignored, |out, id| out.words(&[*id]));
        out.all(&self.near, |out, id| out.words(&[*id]));
        out.all(self.ends.as_slice(), |out, ends| {
            out.words(&[ends.bodies[0], ends.bodies[1], ends.joint.unwrap_or(NO_BODY)]);
            out.numbers(&[ends.length]);
        });
    }

    pub(super) fn read(from: &mut Reader) -> Option<Soft> {
        let kind = match from.word()? {
            0 => Kind::Cloth,
            1 => Kind::Rope,
            _ => Kind::Jelly,
        };
        let (steps, asleep) = (from.word()?, from.word()? != 0);
        let [thick, apart, stiff, tear] = [from.number()?, from.number()?, from.number()?, from.number()?];
        let [speed, rest, marks] = [from.all(Reader::vector)?, from.all(Reader::vector)?, from.all(Reader::vector)?];
        let points = from.all(|from| Some(Point { at: from.vector()?, light: from.number()? }))?;
        let light = from.all(Reader::number)?;
        let mut links = || from.all(|from| Some(Link { a: from.word()?, b: from.word()?, length: from.number()?, give: from.number()? }));
        let (links, bends) = (links()?, links()?);
        let four = |from: &mut Reader| Some([from.word()?, from.word()?, from.word()?, from.word()?]);
        let tets = from.all(|from| Some((four(from)?, from.number()?)))?;
        let faces = from.all(|from| Some([from.word()?, from.word()?, from.word()?]))?;
        let torn = from.all(|from| Some(from.word()? != 0))?;
        let skin = from.all(|from| Some((four(from)?, [from.number()?, from.number()?, from.number()?, from.number()?])))?;
        let tethers = from.all(|from| Some((from.word()?, from.number()?)))?;
        let place = |from: &mut Reader| Some((from.vector()?, Turn { v: from.vector()?, w: from.number()? }));
        let pins = from.all(|from| Some(Pin { body: from.word()?, was: place(from)?, now: place(from)?, points: from.all(|from| Some((from.word()?, from.vector()?)))? }))?;
        let limbs = from.all(|from| Some(Limb { was: [from.vector()?, from.vector()?], now: [from.vector()?, from.vector()?], radius: from.number()? }))?;
        let (ignored, near) = (from.all(Reader::word)?, from.all(Reader::word)?);
        let ends = from.all(|from| Some(Ends { bodies: [from.word()?, from.word()?], joint: Some(from.word()?).filter(|joint| *joint != NO_BODY), length: from.number()? }))?.pop();
        let new = Soft::new(kind, vec![], vec![]);
        Some(Soft { points, speed, light, rest, links, bends, tets, faces, torn, skin, tethers, pins, limbs, ignored, ends, thick, apart, stiff, tear, marks, steps, asleep, near, ..new })
    }
}
