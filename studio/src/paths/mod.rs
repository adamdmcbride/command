//! Command Engine's pathfinding and crowds. The ground is a grid of columns, each with the floors one can stand on there, one above
//! another. It is made from heights, from walls drawn on the grid and from solid shapes, and only the part that changes is made again.
//! The same calls give the same bits on every machine, with any number of threads: long searches are counted in places looked at, not in
//! time. Written for the studio from published methods; nothing here comes from another engine's source.
pub(crate) mod c;
mod coarse;
pub mod crowd;
pub mod find;

use crate::physics::{land::Land, math::{v, Turn, V}, touch::{self, Placed, Shape}, World};
use std::sync::{Arc, OnceLock};

/// A floor, by its number: column * layers + layer.
pub type Node = u32;
pub const NOWHERE: Node = u32::MAX;
/// A gap lower than this is solid.
const LEAST_ROOM: f32 = 0.5;
/// The most places the edge of a body may reach over.
const MOST_REACH: usize = 1024;

/// Those who walk: how wide and tall, the steepest they climb (how far up for each metre along), the highest step.
#[derive(Clone, Copy, Debug)]
pub struct Size {
    pub radius: f32,
    pub height: f32,
    pub slope: f32,
    pub step: f32,
}

#[derive(Clone, Copy)]
struct Floor {
    y: f32,
    slope: f32,
    /// Up to what is above; 0: no floor.
    room: f32,
}
const NONE: Floor = Floor { y: 0.0, slope: 0.0, room: 0.0 };

/// Something solid that never moves.
#[derive(Clone)]
struct Solid {
    shape: Shape,
    at: V,
    axes: [V; 3],
    land: Option<Arc<Land>>,
    /// A hull's or a mesh's triangles, in the world; then that is all it is.
    faces: Vec<[V; 3]>,
    reach: V,
}

/// A way off the ground, such as a jump or a ladder. `kind` is the game's own number for it.
#[derive(Clone, Copy, Debug)]
pub struct Link {
    pub from: V,
    pub to: V,
    pub both: bool,
    pub kind: u32,
}

/// A link's ends for one size: from, to, the link, its cost.
type Hop = (Node, Node, u32, u32);

#[derive(Clone)]
struct Sized {
    size: Size,
    /// The places round one that its edge may be over, near ones first: across, along, and where in this list it is come to from.
    round: Vec<(i32, i32, [u16; 2])>,
    /// How a floor's middle is for this size: 0 no place to be, 1 near a wall, 2 free.
    open: Vec<u8>,
    hops: Vec<Hop>,
    hops_back: Vec<Hop>,
    /// The coarse map, each block once it is needed.
    blocks: Vec<OnceLock<coarse::Block>>,
}

#[derive(Clone)]
pub struct Map {
    at: V,
    wide: usize,
    deep: usize,
    cell: f32,
    layers: usize,
    heights: Vec<f32>,
    walls: Vec<bool>,
    cost: Vec<u8>,
    solids: Vec<Option<Solid>>,
    links: Vec<Option<Link>>,
    floors: Vec<Floor>,
    sizes: Vec<Sized>,
    changed: Vec<[usize; 4]>,
    relink: bool,
    version: u32,
}

impl Map {
    /// Ground `wide` by `deep` cells from the corner `at`, with at most so many floors above one another.
    pub fn new(at: V, wide: usize, deep: usize, cell: f32, layers: usize) -> Option<Map> {
        let (wide, deep, layers) = (wide.max(1), deep.max(1), layers.clamp(1, 8));
        let columns = wide.checked_mul(deep).filter(|n| *n <= 1 << 24 && cell > 0.0)?;
        Some(Map {
            at, wide, deep, cell, layers, heights: Vec::new(), walls: vec![false; columns], cost: vec![1; columns], solids: Vec::new(),
            links: Vec::new(), floors: vec![NONE; columns * layers], sizes: Vec::new(), changed: Vec::new(), relink: false, version: 0,
        })
    }

    /// The heights of the middles of all the cells, rows along x: ground everywhere. Only before that, shapes alone are ground.
    pub fn set_heights(&mut self, heights: Vec<f32>) -> bool {
        let good = heights.len() == self.wide * self.deep && heights.iter().all(|h| h.is_finite());
        if good {
            self.heights = heights;
            self.changed.push([0, 0, self.wide - 1, self.deep - 1]);
        }
        good
    }

    /// Returns the size's number.
    pub fn add_size(&mut self, size: Size) -> Option<u32> {
        let far = size.radius + self.cell * 0.75;
        let most = (far / self.cell).ceil() as i32;
        if !(size.radius > 0.0 && size.height > 0.0) || most > 18 {
            return None;
        }
        let mut round: Vec<(i32, i32, [u16; 2])> = Vec::new();
        let beyond = |d: i32| (d.abs() as f32 - 0.5).max(0.0) * self.cell;
        for z in -most..=most {
            for x in -most..=most {
                if beyond(x) * beyond(x) + beyond(z) * beyond(z) < far * far {
                    round.push((x, z, [0, 0]));
                }
            }
        }
        round.sort_by_key(|&(x, z, _)| (x.abs() + z.abs(), z, x));
        let index = |x: i32, z: i32| round.iter().position(|p| (p.0, p.1) == (x, z)).unwrap_or(0) as u16;
        let from: Vec<[u16; 2]> = round.iter().map(|&(x, z, _)| {
            let (a, b) = (index(x - x.signum(), z), index(x, z - z.signum()));
            if x == 0 { [b, b] } else if z == 0 { [a, a] } else { [a, b] }
        }).collect();
        round.iter_mut().zip(from).for_each(|(place, from)| place.2 = from);
        if round.len() > MOST_REACH {
            return None;
        }
        self.sizes.push(Sized { size, round, open: vec![0; self.floors.len()], hops: Vec::new(), hops_back: Vec::new(),
            blocks: (0..self.blocks()).map(|_| OnceLock::new()).collect() });
        self.changed.push([0, 0, self.wide - 1, self.deep - 1]);
        Some(self.sizes.len() as u32 - 1)
    }

    /// Something solid: ground, or a wall if it is too steep or high to walk on. Returns its number.
    pub fn add(&mut self, shape: Shape, at: V, turn: Turn, land: Option<Land>) -> u32 {
        self.add_solid(shape, at, turn, land.map(Arc::new))
    }
    fn add_solid(&mut self, shape: Shape, at: V, turn: Turn, land: Option<Arc<Land>>) -> u32 {
        let axes = turn.unit().axes();
        let reach = match (shape, &land) {
            (Shape::Land(_), Some(land)) => land.bounds().0,
            (Shape::Land(_), None) | (Shape::Hull | Shape::Mesh, _) => V::ZERO,
            (Shape::Sphere(r), _) => v(r, r, r),
            (Shape::Capsule(r, half), _) => (axes[1] * half).map2(V::ZERO, |x, _| x.abs() + r),
            (Shape::Box(h), _) => (0..3).fold(V::ZERO, |sum, i| sum + axes[i].map2(V::ZERO, |x, _| x.abs()) * h.get(i)),
        };
        self.put(Solid { shape, at, axes, land, faces: Vec::new(), reach })
    }
    fn put(&mut self, solid: Solid) -> u32 {
        self.touched(solid.at, solid.reach);
        self.solids.push(Some(solid));
        self.solids.len() as u32 - 1
    }
    /// Triangles; what is between two of them, one above the other, is solid too.
    fn add_faces(&mut self, faces: Vec<[V; 3]>) {
        let corners = || faces.iter().flatten().copied();
        if let Some((low, high)) = corners().map(|p| (p, p)).reduce(|a, b| (a.0.min(b.0), a.1.max(b.1))) {
            let (at, reach) = ((low + high) * 0.5, (high - low) * 0.5);
            self.put(Solid { shape: Shape::Mesh, at, axes: Turn::NONE.axes(), land: None, faces, reach });
        }
    }

    /// Everything in a world of physics that never moves.
    pub fn add_world(&mut self, world: &World) {
        for (id, body) in (0..world.count() as u32).filter_map(|id| Some((id, world.body(id)?))).filter(|(_, body)| body.inverse_mass == 0.0 && !body.ghost) {
            match body.shape {
                Shape::Hull => self.add_faces(world.faces(id)),
                Shape::Mesh => world.faces(id).into_iter().for_each(|face| self.add_faces(vec![face])),
                Shape::Land(i) => { self.add_solid(body.shape, body.at, body.turn, world.lands().get(i as usize).cloned()); }
                _ => { self.add(body.shape, body.at, body.turn, None); }
            }
        }
    }

    pub fn remove(&mut self, solid: u32) {
        if let Some(solid) = self.solids.get_mut(solid as usize).and_then(Option::take) {
            self.touched(solid.at, solid.reach);
        }
    }

    fn touched(&mut self, at: V, reach: V) {
        let (low, high) = (at - reach, at + reach);
        self.changed.extend(self.cells(low, high, self.cell));
    }

    /// The cells from one corner to another, and so far out: first and last, across and along.
    fn cells(&self, low: V, high: V, out: f32) -> Option<[usize; 4]> {
        let span = |low: f32, high: f32, at: f32, count: usize| {
            let (low, high) = (((low - at - out) / self.cell).floor(), ((high - at + out) / self.cell).floor());
            (high >= 0.0 && low < count as f32).then(|| (low.max(0.0) as usize, (high as usize).min(count - 1)))
        };
        let (x, z) = (span(low.x, high.x, self.at.x, self.wide)?, span(low.z, high.z, self.at.z, self.deep)?);
        Some([x.0, z.0, x.1, z.1])
    }

    fn each(&mut self, low: V, high: V, change: impl Fn(&mut Map, usize)) {
        let just_in = v(self.cell, 0.0, self.cell) * 0.01;
        if let Some([x0, z0, x1, z1]) = self.cells(low + just_in, high - just_in, 0.0) {
            (z0..=z1).for_each(|z| (x0..=x1).for_each(|x| change(self, z * self.wide + x)));
            self.changed.push([x0, z0, x1, z1]);
        }
    }

    /// Walls the cells between two corners, or opens them.
    pub fn set_wall(&mut self, low: V, high: V, wall: bool) {
        self.each(low, high, |map, column| map.walls[column] = wall);
    }

    /// How many times slower the going is between two corners: 1 to 255.
    pub fn set_cost(&mut self, low: V, high: V, cost: u8) {
        self.each(low, high, |map, column| map.cost[column] = cost.max(1));
    }

    pub fn add_link(&mut self, link: Link) -> u32 {
        self.links.push(Some(link));
        self.relink = true;
        self.links.len() as u32 - 1
    }

    pub fn remove_link(&mut self, link: u32) {
        if let Some(link) = self.links.get_mut(link as usize) {
            *link = None;
            self.relink = true;
        }
    }

    pub fn link(&self, link: u32) -> Option<&Link> {
        self.links.get(link as usize)?.as_ref()
    }

    pub fn size(&self, size: u32) -> Option<&Size> {
        self.sizes.get(size as usize).map(|s| &s.size)
    }

    /// Makes again what changed. Everything that looks at the map calls this first.
    pub fn fresh(&mut self) {
        if self.changed.is_empty() && !self.relink {
            return;
        }
        let mut changed = std::mem::take(&mut self.changed);
        let all = [0, 0, self.wide - 1, self.deep - 1];
        if changed.iter().map(|r| (r[2] - r[0] + 1) * (r[3] - r[1] + 1)).sum::<usize>() >= self.wide * self.deep {
            changed = vec![all];
        }
        for &part in &changed {
            self.make_floors(part);
        }
        for s in 0..self.sizes.len() {
            let far = (self.sizes[s].size.radius / self.cell).ceil() as usize + 2;
            for &[x0, z0, x1, z1] in &changed {
                let part = [x0.saturating_sub(far), z0.saturating_sub(far), (x1 + far).min(all[2]), (z1 + far).min(all[3])];
                self.make_open(s, part);
                self.drop_blocks(s, part);
            }
            let hops = std::mem::take(&mut self.sizes[s].hops);
            self.make_hops(s);
            if self.sizes[s].hops != hops {
                self.drop_blocks(s, all);
            }
        }
        self.relink = false;
        self.version += 1;
    }

    fn make_floors(&mut self, [x0, z0, x1, z1]: [usize; 4]) {
        // what is solid in each column: the column, from, to, the slope on top
        let mut spans: Vec<(u32, f32, f32, f32)> = Vec::new();
        if !self.heights.is_empty() {
            let height = |x: usize, z: usize| self.heights[z * self.wide + x];
            for z in z0..=z1 {
                for x in x0..=x1 {
                    let part = |low: f32, high: f32, cells: usize| if cells > 0 { (high - low) / (cells as f32 * self.cell) } else { 0.0 };
                    let (l, r) = (x.saturating_sub(1), (x + 1).min(self.wide - 1));
                    let (b, f) = (z.saturating_sub(1), (z + 1).min(self.deep - 1));
                    let (dx, dz) = (part(height(l, z), height(r, z), r - l), part(height(x, b), height(x, f), f - b));
                    spans.push(((z * self.wide + x) as u32, f32::MIN, height(x, z), (dx * dx + dz * dz).sqrt()));
                }
            }
        }
        for solid in self.solids.iter().flatten() {
            let Some([a, b, c, d]) = self.cells(solid.at - solid.reach, solid.at + solid.reach, self.cell * 0.5) else { continue };
            for z in b.max(z0)..=d.min(z1) {
                for x in a.max(x0)..=c.min(x1) {
                    let middle = self.middle(x, z);
                    spans.extend(solid.span(middle, self.cell).map(|(low, high, slope)| ((z * self.wide + x) as u32, low, high, slope)));
                }
            }
        }
        spans.sort_by(|a, b| a.0.cmp(&b.0).then(a.1.total_cmp(&b.1)).then(a.2.total_cmp(&b.2)));
        for z in z0..=z1 {
            let first = (z * self.wide + x0) * self.layers;
            self.floors[first..first + (x1 - x0 + 1) * self.layers].fill(NONE);
        }
        for same in spans.chunk_by(|a, b| a.0 == b.0) {
            let column = same[0].0 as usize;
            if self.walls[column] {
                continue;
            }
            let mut layer = column * self.layers;
            let end = layer + self.layers;
            let (_, _, mut top, mut slope) = same[0];
            for &(_, low, high, next) in &same[1..] {
                if low - top >= LEAST_ROOM && layer < end {
                    self.floors[layer] = Floor { y: top, slope, room: low - top };
                    layer += 1;
                }
                if high > top || (high == top && next > slope) {
                    (top, slope) = (high, next);
                }
            }
            // if there are too many floors, the top one stays
            self.floors[layer.min(end - 1)] = Floor { y: top, slope, room: f32::MAX };
        }
    }

    fn make_open(&mut self, s: usize, [x0, z0, x1, z1]: [usize; 4]) {
        let mut open = std::mem::take(&mut self.sizes[s].open);
        let sized = &self.sizes[s];
        for z in z0..=z1 {
            #[allow(clippy::needless_range_loop)] // n is the floor's number too
            for n in (z * self.wide + x0) * self.layers..(z * self.wide + x1 + 1) * self.layers {
                open[n] = if fits(&sized.size, &self.floors[n]) {
                    let gap = self.gap(sized, n as Node, self.place(n as Node));
                    let radius = sized.size.radius - self.cell * 1e-3;
                    u8::from(gap >= radius) + u8::from(gap >= radius + self.cell * 0.71)
                } else {
                    0
                };
            }
        }
        self.sizes[s].open = open;
    }

    fn make_hops(&mut self, s: usize) {
        let mut hops: Vec<Hop> = Vec::new();
        for (id, link) in self.links.iter().enumerate().filter_map(|(id, link)| Some((id as u32, link.as_ref()?))) {
            let (Some(a), Some(b)) = (self.nearest(s, link.from, 1.5), self.nearest(s, link.to, 1.5)) else { continue };
            // never less than the way over the ground would be, or the search's guess would be too high
            let up = (link.to - link.from).len() / self.cell * 10.0;
            let cost = find::guess(self, a, b).max(up as u32).max(1);
            hops.push((a, b, id, cost));
            if link.both {
                hops.push((b, a, id, cost));
            }
        }
        hops.sort_unstable();
        let mut back: Vec<Hop> = hops.iter().map(|&(a, b, id, cost)| (b, a, id, cost)).collect();
        back.sort_unstable();
        self.sizes[s].hops = hops;
        self.sizes[s].hops_back = back;
    }

    fn middle(&self, x: usize, z: usize) -> V {
        self.at + v((x as f32 + 0.5) * self.cell, 0.0, (z as f32 + 0.5) * self.cell)
    }

    fn column(&self, n: Node) -> (usize, usize) {
        let column = n as usize / self.layers;
        (column % self.wide, column / self.wide)
    }

    /// The middle of a floor.
    pub fn place(&self, n: Node) -> V {
        let (x, z) = self.column(n);
        V { y: self.floors[n as usize].y, ..self.middle(x, z) }
    }

    fn cell_of(&self, p: V) -> Option<(usize, usize)> {
        let (x, z) = ((p.x - self.at.x) / self.cell, (p.z - self.at.z) / self.cell);
        (x >= 0.0 && z >= 0.0 && x < self.wide as f32 && z < self.deep as f32).then_some((x as usize, z as usize))
    }

    /// The floor one steps to in a column beside.
    fn next(&self, size: &Size, n: Node, dx: i32, dz: i32) -> Option<Node> {
        let (x, z) = self.column(n);
        let (x, z) = (x as i32 + dx, z as i32 + dz);
        if x < 0 || z < 0 || x >= self.wide as i32 || z >= self.deep as i32 {
            return None;
        }
        let here = self.floors[n as usize];
        let first = (z as usize * self.wide + x as usize) * self.layers;
        let far = if dx != 0 && dz != 0 { self.cell * 1.5 } else { self.cell * 1.1 };
        let mut best = (f32::MAX, None);
        for (i, floor) in self.floors[first..first + self.layers].iter().enumerate() {
            if floor.room == 0.0 {
                break;
            }
            let up = (floor.y - here.y).abs();
            if up < best.0 && fits(size, floor) && up <= size.step.max(far * here.slope.max(floor.slope)) {
                best = (up, Some((first + i) as Node));
            }
        }
        best.1
    }

    /// The same as `next`, quicker far from walls.
    fn step(&self, sized: &Sized, n: Node, dx: i32, dz: i32) -> Option<Node> {
        if sized.open[n as usize] == 2 {
            let m = (n as usize / self.layers) as i32 + dx + dz * self.wide as i32;
            let first = m as usize * self.layers;
            // one gets there, and there is but one floor there
            if self.layers == 1 || self.floors[first + 1].room == 0.0 {
                return Some(first as Node);
            }
        }
        self.next(&sized.size, n, dx, dz)
    }

    /// Calls for each cell near that cannot be walked to from here, with its low corner.
    fn walls_round(&self, sized: &Sized, n: Node, mut call: impl FnMut(f32, f32)) {
        let mut reached = [NOWHERE; MOST_REACH];
        reached[0] = n;
        let (x, z) = self.column(n);
        for (i, &(dx, dz, from)) in sized.round.iter().enumerate().skip(1) {
            reached[i] = from.iter().find_map(|&from| {
                let (fx, fz, _) = sized.round[from as usize];
                let from = reached[from as usize];
                if from == NOWHERE { None } else { self.next(&sized.size, from, dx - fx, dz - fz) }
            }).unwrap_or(NOWHERE);
            if reached[i] == NOWHERE {
                call(self.at.x + (x as i32 + dx) as f32 * self.cell, self.at.z + (z as i32 + dz) as f32 * self.cell);
            }
        }
    }

    /// From a place on a floor to the nearest wall or edge, if it is near.
    fn gap(&self, sized: &Sized, n: Node, p: V) -> f32 {
        let mut least = f32::MAX;
        self.walls_round(sized, n, |x, z| {
            let d = v(p.x - p.x.clamp(x, x + self.cell), 0.0, p.z - p.z.clamp(z, z + self.cell));
            least = least.min(d.len2());
        });
        least.sqrt()
    }

    /// How far a place is from the nearest wall or edge for this size, up to a little over its radius.
    pub fn clearance(&mut self, size: u32, p: V) -> f32 {
        self.fresh();
        self.floor_at(size as usize, p).map_or(0.0, |n| self.gap(&self.sizes[size as usize], n, p))
    }

    /// A place pushed out of the walls round it.
    fn press(&self, s: usize, n: Node, mut p: V) -> V {
        let radius = self.sizes[s].size.radius;
        self.walls_round(&self.sizes[s], n, |x, z| {
            let d = v(p.x - p.x.clamp(x, x + self.cell), 0.0, p.z - p.z.clamp(z, z + self.cell));
            let far = d.len();
            if far < radius && far > 1e-6 {
                p += d * ((radius - far) / far);
            }
        });
        p
    }

    /// The floor one is on after going from a floor to a place near.
    fn follow(&self, s: usize, n: Node, p: V) -> Option<Node> {
        let size = &self.sizes[s].size;
        let (x, z) = self.column(n);
        let (gx, gz) = self.cell_of(p)?;
        let (dx, dz) = (gx as i32 - x as i32, gz as i32 - z as i32);
        let go = |n: Option<Node>, count: i32, x: i32, z: i32| (0..count.abs()).fold(n, |n, _| self.next(size, n?, x * count.signum(), z * count.signum()));
        let across = go(go(Some(n), dx, 1, 0), dz, 0, 1);
        if across.is_some() || dx == 0 || dz == 0 { across } else { go(go(Some(n), dz, 0, 1), dx, 1, 0) }
    }

    /// The floor under a place, or a little above it.
    fn floor_at(&self, s: usize, p: V) -> Option<Node> {
        let (x, z) = self.cell_of(p)?;
        let size = &self.sizes[s].size;
        let first = (z * self.wide + x) * self.layers;
        (first..first + self.layers).filter(|&n| fits(size, &self.floors[n]) && self.floors[n].y <= p.y + size.step.max(size.height * 0.5))
            .min_by(|&a, &b| (self.floors[a].y - p.y).abs().total_cmp(&(self.floors[b].y - p.y).abs())).map(|n| n as Node)
    }

    /// The nearest floor with room for this size, looking so far.
    fn nearest(&self, s: usize, p: V, far: f32) -> Option<Node> {
        let open = &self.sizes[s].open;
        if let Some(n) = self.floor_at(s, p).filter(|&n| open[n as usize] > 0) {
            return Some(n);
        }
        let [x0, z0, x1, z1] = self.cells(p, p, far)?;
        let mut best = (far * far * 2.0, None);
        for z in z0..=z1 {
            #[allow(clippy::needless_range_loop)] // n is the floor's number too
            for n in (z * self.wide + x0) * self.layers..(z * self.wide + x1 + 1) * self.layers {
                let d = (self.place(n as Node) - p).len2();
                if open[n] > 0 && d < best.0 {
                    best = (d, Some(n as Node));
                }
            }
        }
        best.1
    }

    /// The nearest floor with room that can be walked to from this one, if it is near.
    fn nearest_from(&self, s: usize, n: Node) -> Option<Node> {
        let sized = &self.sizes[s];
        let mut seen = vec![n];
        let mut i = 0;
        while i < seen.len() && seen.len() < 400 {
            if sized.open[seen[i] as usize] > 0 {
                return Some(seen[i]);
            }
            for (dx, dz) in [(1, 0), (-1, 0), (0, 1), (0, -1)] {
                seen.extend(self.next(&sized.size, seen[i], dx, dz).filter(|next| !seen.contains(next)));
            }
            i += 1;
        }
        None
    }

    /// Walks straight from a place on a floor to another place; the floor there, or None if something is in the way or the going changes.
    fn line(&self, s: usize, n: Node, p: V, q: V) -> Option<Node> {
        self.walk(s, n, p, q, false)
    }

    /// The same; `free`: and it is near no wall, which is quicker to tell.
    fn walk(&self, s: usize, mut n: Node, p: V, q: V, free: bool) -> Option<Node> {
        let sized = &self.sizes[s];
        let (x, z) = self.column(n);
        let (gx, gz) = self.cell_of(q)?;
        let (mut left_x, mut left_z) = ((gx as i32 - x as i32).abs(), (gz as i32 - z as i32).abs());
        let (sx, sz) = ((gx as i32 - x as i32).signum(), (gz as i32 - z as i32).signum());
        // how far along the line the borders are
        let d = q - p;
        let border = |p: f32, at: f32, i: usize, way: i32, d: f32| {
            if way == 0 { f32::MAX } else { (at + (i as i32 + i32::from(way > 0)) as f32 * self.cell - p) / d }
        };
        let (mut tx, mut tz) = (border(p.x, self.at.x, x, sx, d.x), border(p.z, self.at.z, z, sz, d.z));
        let (px, pz) = (self.cell / d.x.abs(), self.cell / d.z.abs());
        let cost = self.cost[n as usize / self.layers];
        while left_x + left_z > 0 {
            let enter;
            if left_z == 0 || (left_x > 0 && tx < tz) {
                n = self.step(sized, n, sx, 0)?;
                (enter, left_x, tx) = (tx, left_x - 1, tx + px);
            } else {
                n = self.step(sized, n, 0, sz)?;
                (enter, left_z, tz) = (tz, left_z - 1, tz + pz);
            }
            let leave = if left_x == 0 && left_z == 0 { 1.0 } else { (if left_x > 0 { tx } else { f32::MAX }).min(if left_z > 0 { tz } else { f32::MAX }) };
            if self.cost[n as usize / self.layers] != cost {
                return None;
            }
            if sized.open[n as usize] < 2 && (free || self.gap(sized, n, p + d * ((enter + leave) * 0.5)) < sized.size.radius - self.cell * 0.05) {
                return None;
            }
        }
        Some(n)
    }

    /// Whether one of this size can walk straight from one place to another.
    pub fn clear(&mut self, size: u32, from: V, to: V) -> bool {
        self.fresh();
        let Some(n) = self.floor_at(size as usize, from) else { return false };
        self.line(size as usize, n, from, to).is_some()
    }

    /// Whether nothing solid is between two places in the air, for eyes.
    pub fn sees(&self, from: V, to: V) -> bool {
        let steps = ((to - from).len() / self.cell * 2.0).ceil().max(1.0) as usize;
        (1..steps).all(|i| {
            let p = from.mix(to, i as f32 / steps as f32);
            self.cell_of(p).is_none_or(|(x, z)| {
                let column = z * self.wide + x;
                let floors = &self.floors[column * self.layers..][..self.layers];
                !self.walls[column] && (floors[0].room == 0.0 || floors.iter().any(|floor| floor.y <= p.y && p.y - floor.y <= floor.room))
            })
        })
    }

    /// The ground's height at a place on a floor.
    fn height(&self, s: usize, n: Node, p: V) -> f32 {
        let middle = self.place(n);
        let (dx, dz) = ((p.x - middle.x) / self.cell, (p.z - middle.z) / self.cell);
        let size = &self.sizes[s].size;
        let beside = |x: i32, z: i32| if x == 0 && z == 0 { Some(n) } else { self.next(size, n, x, z) };
        let y = |x: f32, z: f32| beside(x.signum() as i32 * i32::from(x != 0.0), z.signum() as i32 * i32::from(z != 0.0)).map_or(middle.y, |n| self.floors[n as usize].y);
        let (a, b, c, d) = (middle.y, y(dx, 0.0), y(0.0, dz), y(dx, dz));
        let (tx, tz) = (dx.abs().min(1.0), dz.abs().min(1.0));
        (a * (1.0 - tx) + b * tx) * (1.0 - tz) + (c * (1.0 - tx) + d * tx) * tz
    }

    /// Whether two may not pass each other on a floor: the way through is less than two wide, across or along.
    fn narrow(&self, s: usize, n: Node) -> bool {
        let sized = &self.sizes[s];
        let size = &sized.size;
        let most = (size.radius * 4.0 / self.cell).ceil() as i32;
        let free = |dx: i32, dz: i32| {
            let mut at = n;
            (0..most).take_while(|_| self.next(size, at, dx, dz).map(|next| at = next).is_some()).count() as i32
        };
        sized.open[n as usize] < 2 && (free(1, 0) + free(-1, 0) + 1 < most || free(0, 1) + free(0, -1) + 1 < most)
    }

    /// One number for the whole map, to compare two machines.
    pub fn hash(&mut self) -> u64 {
        self.fresh();
        let floors = self.floors.iter().map(|floor| u64::from(floor.y.to_bits()) << 32 | u64::from(floor.room.to_bits()));
        crate::hash(floors.chain(self.sizes.iter().flat_map(|sized| sized.open.iter().map(|open| u64::from(*open)))))
    }
}

fn fits(size: &Size, floor: &Floor) -> bool {
    floor.room >= size.height && floor.slope <= size.slope
}

/// How low and how high a triangle is over the square about a place, `half` to each side.
fn over(face: &[V; 3], middle: V, half: f32) -> Option<(f32, f32)> {
    let mut part: Vec<V> = face.to_vec();
    for way in [v(1.0, 0.0, 0.0), v(-1.0, 0.0, 0.0), v(0.0, 0.0, 1.0), v(0.0, 0.0, -1.0)] {
        let inside = |p: V| half - (p - middle).dot(way);
        let whole = std::mem::take(&mut part);
        for (i, &p) in whole.iter().enumerate() {
            let q = whole[(i + 1) % whole.len()];
            let (a, b) = (inside(p), inside(q));
            if a >= 0.0 {
                part.push(p);
            }
            if (a >= 0.0) != (b >= 0.0) {
                part.push(p + (q - p) * (a / (a - b)));
            }
        }
    }
    part.iter().map(|p| (p.y, p.y)).reduce(|a, b| (a.0.min(b.0), a.1.max(b.1)))
}

impl Solid {
    /// From where to where it fills a column, and the slope on top. A box is taken wider by half a cell, so that no wall is missed.
    fn span(&self, middle: V, cell: f32) -> Option<(f32, f32, f32)> {
        let slope = |n: V| (n.x * n.x + n.z * n.z).sqrt() / n.y.abs().max(1e-3);
        if let Some(land) = &self.land {
            let (height, n) = land.under(middle - self.at)?;
            return Some((f32::MIN, height + self.at.y, slope(n)));
        }
        let more = cell * 0.49;
        if !self.faces.is_empty() {
            let mut found: Option<(f32, f32, f32)> = None;
            for face in &self.faces {
                if let Some((low, high)) = over(face, middle, more) {
                    let steep = slope((face[1] - face[0]).cross(face[2] - face[0]));
                    found = Some(found.map_or((low, high, steep), |was| (was.0.min(low), was.1.max(high), if high > was.1 { steep } else { was.2 })));
                }
            }
            return found.map(|(low, high, steep)| (low - 0.05, high, steep));
        }
        let shape = match self.shape {
            Shape::Sphere(r) => Shape::Sphere(r + more),
            Shape::Capsule(r, half) => Shape::Capsule(r + more, half),
            Shape::Box(h) => {
                let up = (0..3).max_by(|&a, &b| self.axes[a].y.abs().total_cmp(&self.axes[b].y.abs()));
                let fat = |i: usize| if Some(i) == up { h.get(i) } else { h.get(i) + more * (self.axes[i].x.abs() + self.axes[i].z.abs()) };
                Shape::Box(v(fat(0), fat(1), fat(2)))
            }
            Shape::Land(_) | Shape::Hull | Shape::Mesh => return None,
        };
        let placed = Placed { shape, at: self.at, axes: self.axes };
        let reach = self.reach.y + cell * 2.0 + 1.0;
        let (above, below) = (V { y: self.at.y + reach, ..middle }, V { y: self.at.y - reach, ..middle });
        let (down, n) = touch::ray(&placed, above, v(0.0, -1.0, 0.0))?;
        let (up, _) = touch::ray(&placed, below, v(0.0, 1.0, 0.0))?;
        Some((below.y + up, above.y - down, slope(n)))
    }
}
