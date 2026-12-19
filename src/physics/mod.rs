//! Command Engine's physics: rigid boxes, balls, capsules, hulls, meshes and ground, joints, walkers, rays and sweeps. Box3D (../../box3d)
//! does the work; this is the same calls as ever over it, and what it lacks: walkers, and ghosts that notice everything.
//! The same calls give the same bits on every machine, with any number of threads.
mod again;
mod box3d;
mod c;
pub mod joint;
pub mod land;
pub mod math;
pub mod pool;
mod save;
pub mod soft;
mod soft_c;
pub mod touch;
pub mod water;

use self::box3d::{list, of, v3, v4, Made, Seen, V3};
use self::joint::{Joint, Kind};
use self::land::Land;
use self::math::{v, Turn, V};
use self::touch::Shape;
use std::ffi::c_void;
use std::ops::{Deref, DerefMut};
use std::sync::Arc;

const SUBSTEPS: u32 = 4;
/// A walker's steps.
const GRACE: u32 = 6;
const LOST: u32 = 1000;
/// Half as thin as a piece can be.
const THIN: f32 = 0.005;
/// Box3D's ground has its cells' diagonals the other way; turned round, they are the land's.
const QUARTER: Turn = Turn { v: v(0.0, std::f32::consts::FRAC_1_SQRT_2, 0.0), w: std::f32::consts::FRAC_1_SQRT_2 };

#[derive(Clone, Copy, PartialEq)]
pub struct Body {
    pub shape: Shape,
    pub at: V,
    pub turn: Turn,
    pub velocity: V,
    pub spin: V,
    pub friction: f32,
    pub bounce: f32,
    /// 0: it never moves by itself.
    pub inverse_mass: f32,
    /// Tells what it touches but stops nothing.
    pub ghost: bool,
    /// What it is, and what it meets: two bodies meet when each one's `meets` has a bit of the other's `kind`.
    pub kind: u32,
    pub meets: u32,
    native: u64,
    alive: bool,
    asleep: bool,
    /// Of no mass, but given a speed once.
    goes: bool,
    /// A walker's steps since it stood, and since it jumped.
    air: u32,
    rise: u32,
    /// How much of it is under water, 0 to 1; and whether it stays upright, as a walker does.
    wet: f32,
    upright: bool,
}

impl Body {
    pub fn wet(&self) -> f32 {
        self.wet
    }
    fn moves(&self) -> bool {
        self.inverse_mass > 0.0
    }
}

/// A body being changed: what is new is told to Box3D at the end.
pub struct Change<'a> {
    world: &'a mut World,
    id: usize,
    old: Body,
}
impl Deref for Change<'_> {
    type Target = Body;
    fn deref(&self) -> &Body {
        &self.world.bodies[self.id]
    }
}
impl DerefMut for Change<'_> {
    fn deref_mut(&mut self) -> &mut Body {
        &mut self.world.bodies[self.id]
    }
}
impl Drop for Change<'_> {
    fn drop(&mut self) {
        let old = &self.old;
        let mut new = self.world.bodies[self.id];
        // a walker that stands lets what it leans on sleep
        let told = |body: &Body| Body { air: 0, rise: 0, ..*body };
        if told(&new) == told(old) {
            return;
        }
        let finite = |x: V| x.len2().is_finite();
        if !finite(new.at) || !finite(new.turn.v) || !new.turn.w.is_finite() {
            (new.at, new.turn) = (old.at, old.turn);
        }
        if !finite(new.velocity) || !finite(new.spin) {
            (new.velocity, new.spin) = (old.velocity, old.spin);
        }
        if !new.friction.is_finite() || !new.bounce.is_finite() {
            (new.friction, new.bounce) = (old.friction, old.bounce);
        }
        new.turn = new.turn.unit();
        let body = new.native;
        // Safe: the body is alive.
        unsafe {
            if (new.at, new.turn) != (old.at, old.turn) {
                if !new.moves() && !matches!(new.shape, Shape::Land(_)) && self.world.put.iter().all(|one| one.0 != self.id as u32) {
                    self.world.put.push((self.id as u32, old.at, old.turn));
                }
                let (at, turn) = self.world.place(new.shape, new.at, new.turn);
                box3d::pb_place(body, &at, &turn);
            }
            if (new.velocity, new.spin) != (old.velocity, old.spin) {
                if !new.moves() && !new.goes {
                    if matches!(new.shape, Shape::Land(_) | Shape::Mesh) {
                        (new.velocity, new.spin) = (V::ZERO, V::ZERO);
                    } else {
                        new.goes = true;
                        box3d::pb_moves(body);
                    }
                }
                box3d::pb_motion(body, &v3(new.velocity), &v3(new.spin));
            }
            if (new.friction, new.bounce) != (old.friction, old.bounce) {
                box3d::pb_surface(body, new.friction.max(0.0), new.bounce.max(0.0));
            }
            if (new.kind, new.meets, new.ghost) != (old.kind, old.meets, old.ghost) {
                box3d::pb_meets(body, new.kind, new.meets, new.ghost);
            }
            box3d::pb_wake(body);
        }
        new.asleep = false;
        self.world.bodies[self.id] = new;
    }
}

#[derive(Debug, PartialEq)]
pub struct Hit {
    pub body: u32,
    pub part: f32,
    pub at: V,
    pub normal: V,
}

/// Something Box3D looks at while a body lives, or may come back (again.rs).
struct Look {
    shape: u32,
    at: *mut c_void,
}
// Safe: only read while any body has it.
unsafe impl Send for Look {}
unsafe impl Sync for Look {}
impl Drop for Look {
    fn drop(&mut self) {
        // Safe: no body has it now.
        unsafe { if self.shape == SLOTS { box3d::pb_drop_slots(self.at) } else { box3d::pb_unkeep(self.shape, self.at) } };
    }
}
/// The shapes of a loaded world, all together.
const SLOTS: u32 = u32::MAX;
#[derive(Clone)]
struct Kept {
    body: u32,
    _look: Arc<Look>,
}

pub struct World {
    pub gravity: V,
    /// The most threads a step may use; 0 to choose. It changes nothing but the time.
    pub most_threads: usize,
    native: u32,
    threads: u32,
    bodies: Vec<Body>,
    /// Our number of each of Box3D's bodies.
    ours: Vec<u32>,
    lands: Vec<Arc<Land>>,
    /// The bodies that are lands whose edges stop walkers.
    edged: Vec<u32>,
    joints: Vec<Joint>,
    began: Vec<(u32, u32)>,
    /// What never moves by itself but was put elsewhere since the last step, and where it was: it carries who stands on it.
    put: Vec<(u32, V, Turn)>,
    /// What ghosts are in, and what is in them.
    met: Vec<(u32, u32)>,
    kept: Vec<Kept>,
    saved: Vec<u8>,
    softs: Vec<Option<Box<soft::Soft>>>,
    /// What ropes hang from.
    anchor: Option<u32>,
    /// The game's wind, the weather's, and how many metres they have gone.
    pub wind: V,
    pub air: V,
    blown: f64,
    pub water: water::Water,
}

// Safe: what other threads may call (&self) only reads, in Box3D too.
unsafe impl Send for World {}
unsafe impl Sync for World {}

impl Drop for World {
    fn drop(&mut self) {
        box3d::free(self.native);
    }
}

impl World {
    pub fn new(gravity: V) -> World {
        World {
            gravity, most_threads: 0, native: box3d::make(), threads: 1, bodies: Vec::new(), ours: Vec::new(), lands: Vec::new(), edged: Vec::new(),
            joints: Vec::new(), began: Vec::new(), put: Vec::new(), met: Vec::new(), kept: Vec::new(), saved: Vec::new(),
            softs: Vec::new(), anchor: None, wind: V::ZERO, air: V::ZERO, blown: 0.0, water: water::Water::default(),
        }
    }

    /// A body's place as Box3D has it.
    fn place(&self, shape: Shape, at: V, turn: Turn) -> (V3, [f32; 4]) {
        if let Shape::Land(i) = shape {
            let half = self.lands[i as usize].bounds().0;
            return (v3(at + v(-half.x, 0.0, half.z)), v4(QUARTER));
        }
        (v3(at), v4(turn))
    }

    fn lookout(&mut self, body: u32, shape: u32, at: *mut c_void) {
        self.kept.retain(|kept| kept.body != body);
        if !at.is_null() {
            self.kept.push(Kept { body, _look: Arc::new(Look { shape, at }) });
        }
    }

    fn join(&mut self, shape: Shape, at: V, turn: Turn, mass: f32, native: u64, kept: (u32, *mut c_void)) -> u32 {
        let id = self.bodies.len() as u32;
        self.bodies.push(Body {
            shape, at, turn, velocity: V::ZERO, spin: V::ZERO, friction: 0.6, bounce: 0.0, inverse_mass: if mass > 0.0 { 1.0 / mass } else { 0.0 },
            ghost: false, kind: 1, meets: u32::MAX, native, alive: true, asleep: false, goes: false, air: LOST, rise: LOST, wet: 0.0, upright: false,
        });
        let place = (native >> 32) as usize - 1;
        if self.ours.len() <= place {
            self.ours.resize(place + 1, u32::MAX);
        }
        self.ours[place] = id;
        self.lookout(id, kept.0, kept.1);
        id
    }

    fn make(&mut self, shape: Shape, made: Made, at: V, turn: Turn) -> Option<u32> {
        let mut keep = std::ptr::null_mut();
        let (place, turned) = self.place(shape, at, turn);
        // Safe: `made` points at lists that live, as long as it says.
        let native = unsafe { box3d::pb_add(self.native, &made, &place, &turned, &mut keep) };
        (native != 0).then(|| self.join(shape, at, turn, made.mass, native, (made.shape, keep)))
    }

    fn made(shape: u32, size: V, mass: f32) -> Made {

        Made { shape, size: v3(size), mass, friction: 0.6, bounce: 0.0, kind: 1, meets: u32::MAX, ghost: 0, upright: 0, points: std::ptr::null(), heights: std::ptr::null(), corners: std::ptr::null(), count: 0, triangles: 0, wide: 0, deep: 0 }
    }

    /// A new body; mass 0 makes one that never moves. Returns its number, never used again for another.
    pub fn add(&mut self, shape: Shape, at: V, turn: Turn, mass: f32) -> u32 {
        self.add_shaped(shape, at, turn, mass, false)
    }
    fn add_shaped(&mut self, shape: Shape, at: V, turn: Turn, mass: f32, upright: bool) -> u32 {
        let sure = |x: V| if x.len2().is_finite() { x } else { V::ZERO };
        let (number, size) = match shape {
            Shape::Sphere(r) => (box3d::SPHERE, v(r.max(1e-3), 0.0, 0.0)),
            Shape::Capsule(r, half) => (box3d::CAPSULE, v(r.max(1e-3), half.max(1e-2), 0.0)),
            Shape::Box(h) => (box3d::BOX, h.max(v(1e-3, 1e-3, 1e-3))),
            Shape::Land(_) | Shape::Hull | Shape::Mesh => panic!("these are made by calls of their own"),
        };
        let turn = if turn.v.len2().is_finite() && turn.w.is_finite() { turn.unit() } else { Turn::NONE };
        let mass = if mass.is_finite() { mass.max(0.0) } else { 0.0 };
        let made = Made { upright: upright.into(), ..Self::made(number, sure(size), mass) };
        let id = self.make(shape, made, sure(at), turn).expect("such a shape can always be");
        self.bodies[id as usize].upright = upright;
        id
    }

    /// Its rows along z, from the far end: see QUARTER.
    fn turned(land: &Land) -> Vec<f32> {
        (0..land.wide).flat_map(|i| (0..land.deep).rev().map(move |j| (i, j))).map(|(i, j)| land.heights[j * land.wide + i]).collect()
    }
    fn made_land(land: &Land, turned: &[f32]) -> Made {
        Made { heights: turned.as_ptr(), wide: land.deep as u32, deep: land.wide as u32, ..Self::made(box3d::LAND, v(land.cell, 1.0, land.cell), 0.0) }
    }

    /// Ground from heights, its middle at `at`; None if the grid is no ground.
    pub fn add_land(&mut self, land: Land, at: V) -> u32 {
        let heights = Self::turned(&land);
        let made = Self::made_land(&land, &heights);
        self.lands.push(Arc::new(land));
        let id = self.make(Shape::Land(self.lands.len() as u32 - 1), made, at, Turn::NONE).expect("ground can always be");
        self.edged.push(id);
        id
    }

    /// A lump round these points (44 of them at the most), which are about its place. Points all nearly in a plane, or a line, make a thin box.
    /// None if one is no number.
    pub fn add_hull(&mut self, points: &[V3], at: V, turn: Turn, mass: f32) -> Option<u32> {
        let finite = |x: V| x.len2().is_finite();
        if points.is_empty() || !points.iter().all(|p| finite(of(*p))) || !finite(at) || !finite(turn.v) || !turn.w.is_finite() || !mass.is_finite() {
            return None;
        }
        let (turn, mass) = (turn.unit(), mass.max(0.0));
        let made = Made { points: points.as_ptr(), count: points.len() as u32, ..Self::made(box3d::HULL, V::ZERO, mass) };
        self.make(Shape::Hull, made, at, turn).or_else(|| {
            let far = |from: V| points.iter().map(|p| of(*p)).fold((0.0, from), |best, p| if (p - from).len2() > best.0 { ((p - from).len2(), p) } else { best }).1;
            let a = far(of(points[0]));
            let x = (far(a) - a).unit_or(v(1.0, 0.0, 0.0));
            let off = |p: V| p - a - x * (p - a).dot(x);
            let wide = points.iter().map(|p| off(of(*p))).fold(V::ZERO, |best, p| if p.len2() > best.len2() { p } else { best });
            let some = if x.x.abs() < 0.57 { v(1.0, 0.0, 0.0) } else { v(0.0, 1.0, 0.0) };
            let y = wide.unit_or((some - x * some.dot(x)).unit());
            let axes = [x, y, x.cross(y)];
            let span = axes.map(|axis| points.iter().map(|p| of(*p).dot(axis)).fold((f32::MAX, f32::MIN), |(low, high), t| (low.min(t), high.max(t))));
            let half = span.map(|(low, high)| ((high - low) * 0.5).max(THIN));
            let middle = (0..3).fold(V::ZERO, |sum, i| sum + axes[i] * ((span[i].0 + span[i].1) * 0.5));
            let made = Self::made(box3d::HULL, of(half), mass);
            // Safe: plain numbers.
            let native = unsafe { box3d::pb_add_flat(self.native, &made, &v3(at), &v4(turn), &v3(middle), &axes.map(v3)) };
            Some(self.join(Shape::Hull, at, turn, mass, native, (box3d::HULL, std::ptr::null_mut())))
        })
    }

    /// A surface of triangles, three corners each, going round to the left as seen from outside, which never moves.
    /// None if it is none.
    pub fn add_mesh(&mut self, points: &[V3], corners: &[u32], at: V, turn: Turn) -> Option<u32> {
        let finite = |x: V| x.len2().is_finite();
        let made = Self::mesh(points, corners)?;
        if !finite(at) || !finite(turn.v) || !turn.w.is_finite() {
            return None;
        }
        self.make(Shape::Mesh, made, at, turn.unit())
    }
    fn mesh(points: &[V3], corners: &[u32]) -> Option<Made> {
        let good = corners.len() >= 3 && corners.len().is_multiple_of(3) && corners.iter().all(|i| (*i as usize) < points.len()) && points.iter().all(|p| of(*p).len2().is_finite());
        good.then(|| Made { points: points.as_ptr(), corners: corners.as_ptr(), count: points.len() as u32, triangles: (corners.len() / 3) as u32, ..Self::made(box3d::MESH, V::ZERO, 0.0) })
    }

    /// Another surface for a mesh's body, as dug ground needs; what lies on it wakes. False, with nothing changed, if it is none.
    pub fn set_mesh(&mut self, id: u32, points: &[V3], corners: &[u32]) -> bool {
        let Some(body) = self.body(id).filter(|body| body.shape == Shape::Mesh) else { return false };
        let Some(made) = Self::mesh(points, corners) else { return false };
        let mut keep = std::ptr::null_mut();
        // Safe: it is alive, and the lists live for the call.
        let good = unsafe { box3d::pb_set_mesh(self.native, body.native, &made, &mut keep) };
        if good {
            self.lookout(id, box3d::MESH, keep);
        }
        good
    }

    /// A hull's or a mesh's triangles, in the world.
    pub fn faces(&self, id: u32) -> Vec<[V; 3]> {
        let Some(body) = self.body(id).filter(|body| matches!(body.shape, Shape::Hull | Shape::Mesh)) else { return Vec::new() };
        let corners = list(512, |out, most| unsafe { box3d::pb_faces(body.native, out, most) });
        corners.chunks_exact(3).map(|face| [of(face[0]), of(face[1]), of(face[2])]).collect()
    }

    /// Never passes through a thin thing, however fast. Every body stops at what never moves; this one at what moves too.
    pub fn set_fast(&mut self, id: u32, fast: bool) {
        if let Some(body) = self.body(id).filter(|body| body.moves()) {
            // Safe: it is alive.
            unsafe { box3d::pb_fast(body.native, fast) };
        }
    }

    /// Lets walkers fall off a land's edge.
    pub fn open(&mut self, land: u32) {
        self.edged.retain(|id| *id != land);
    }

    /// A walker's place and walk, without what would take it over the edge of the land it is over, with nothing beyond to stand on.
    fn kept(&self, mut at: V, radius: f32, mut walk: V) -> (V, V) {
        let lands = || self.edged.iter().filter_map(|id| self.body(*id)).filter_map(|body| if let Shape::Land(i) = body.shape { Some((body, &self.lands[i as usize])) } else { None });
        let over = |p: V| lands().any(|(body, land)| land.under(p - body.at).is_some());
        let lost = |p: V| !over(p) && self.under(p, 1000.0).is_none();
        let Some((body, land)) = lands().find(|(body, land)| land.under(at - body.at).is_some()) else { return (at, walk) };
        let half = land.bounds().0;
        for out in [v(1.0, 0.0, 0.0), v(-1.0, 0.0, 0.0), v(0.0, 0.0, 1.0), v(0.0, 0.0, -1.0)] {
            let room = half.dot(out).abs() - (at - body.at).dot(out);
            let speed = walk.dot(out).max(0.0);
            if room < radius + speed * 0.02 && lost(at + out * (room + 0.01)) {
                walk -= out * speed;
                at -= out * (radius * 0.5 - room).max(0.0); // pushed there
            }
        }
        (at, walk)
    }

    /// A body shaped as a person: a capsule that stays upright. `walk` moves it.
    pub fn add_walker(&mut self, radius: f32, height: f32, at: V, mass: f32) -> u32 {
        self.add_shaped(Shape::Capsule(radius, (height * 0.5 - radius).max(0.01)), at, Turn::NONE, mass, true)
    }

    /// What a body stands on: the direction up from it, and the other body.
    fn floor(&self, id: u32) -> Option<(V, u32)> {
        let body = self.body(id)?;
        let (mut up, mut on) = ([0.0; 3], 0);
        // Safe: it is alive.
        unsafe { box3d::pb_floor(body.native, 0.64, &mut up, &mut on) }.then(|| (of(up), self.ours[on as usize]))
    }

    /// Whether a walker stands, or stood a moment ago: ground that shakes or ends is still good to jump from.
    pub fn standing(&self, id: u32) -> bool {
        self.body(id).is_some_and(|body| body.rise > GRACE && (body.air <= GRACE || self.floor(id).is_some()))
    }

    /// Once a step, for a walker, which stops at the edge of a land: its speed over the ground, and an upward speed to jump with (0: none).
    pub fn walk(&mut self, id: u32, speed: V, jump: f32) {
        let Some((at, radius)) = self.body(id).map(|body| (body.at, if let Shape::Capsule(r, _) = body.shape { r } else { 0.0 })) else { return };
        let (at, speed) = self.kept(at, radius, speed);
        let floor = self.floor(id);
        let carried = floor.and_then(|(_, other)| self.body(other)).filter(|other| !other.moves()).map_or(V::ZERO, |other| other.velocity);
        let Some(mut body) = self.change(id) else { return };
        body.at = at;
        body.rise = (body.rise + 1).min(LOST);
        let floor = floor.map(|(up, _)| up).filter(|_| body.rise > GRACE);
        body.air = if floor.is_some() { 0 } else { (body.air + 1).min(LOST) };
        let swims = body.wet > 0.4 && floor.is_none();
        let speed = speed * if swims { 0.6 } else { 1.0 };
        let mut motion = v(speed.x, body.velocity.y, speed.z);
        let going = speed.x * speed.x + speed.z * speed.z > 1e-6;
        if let Some(up) = floor {
            motion.y = -(motion.x * up.x + motion.z * up.z) / up.y; // along the slope
            motion += carried;
        }
        if jump > 0.0 && (body.air <= GRACE || swims) && body.rise > GRACE {
            motion.y = jump + carried.y;
            body.air = LOST;
            body.rise = 0;
        }
        body.velocity = motion;
        body.friction = if floor.is_some() && !going { 4.0 } else { 0.0 };
    }

    /// Ties two bodies, which then pass through each other. `at_a`, `at_b`: where, in the world. Returns the joint's number.
    pub fn tie(&mut self, kind: Kind, a: u32, b: u32, at_a: V, at_b: V, axis: V) -> Option<u32> {
        let finite = [at_a, at_b, axis].iter().all(|x| x.len2().is_finite());
        let (p, q) = (self.body(a)?.native, self.body(b)?.native);
        let (number, length) = match kind {
            Kind::Ball => (0, 0.0),
            Kind::Hinge => (1, 0.0),
            Kind::Weld => (2, 0.0),
            Kind::Rope(length) => (3, length),
            Kind::Rod(length) => (4, length),
        };
        if a == b || !finite || !length.is_finite() {
            return None;
        }
        self.wake(a);
        self.wake(b);
        // Safe: both are alive.
        let native = unsafe { box3d::pb_tie(self.native, number, p, q, &v3(at_a), &v3(at_b), &v3(axis.unit_or(v(0.0, 1.0, 0.0))), length.max(THIN)) };
        self.joints.push(Joint { a, b, motor_speed: 0.0, motor_twist: 0.0, told: (0.0, 0.0), native, alive: true });
        Some(self.joints.len() as u32 - 1)
    }

    pub fn joint(&mut self, number: u32) -> Option<&mut Joint> {
        let joint = self.joints.get(number as usize).filter(|joint| joint.alive)?;
        let (a, b) = (joint.a, joint.b);
        self.wake(a);
        self.wake(b);
        self.joints.get_mut(number as usize)
    }

    pub fn untie(&mut self, number: u32) {
        if let Some(joint) = self.joint(number) {
            joint.alive = false;
            // Safe: it was alive.
            unsafe { box3d::pb_untie(joint.native) };
        }
    }

    pub fn body(&self, id: u32) -> Option<&Body> {
        self.bodies.get(id as usize).filter(|body| body.alive)
    }

    /// The body to change; if it does, it and what it touches wake.
    pub fn change(&mut self, id: u32) -> Option<Change<'_>> {
        let old = *self.body(id)?;
        Some(Change { world: self, id: id as usize, old })
    }

    fn wake(&mut self, id: u32) {
        let body = &mut self.bodies[id as usize];
        body.asleep = false;
        // Safe: it is alive.
        unsafe { box3d::pb_wake(body.native) };
    }

    pub fn remove(&mut self, id: u32) {
        if self.body(id).is_some() {
            self.wake(id);
            // Safe: it is alive, and is not from here.
            unsafe { box3d::pb_remove(self.bodies[id as usize].native) };
            self.bodies[id as usize].alive = false;
            self.lookout(id, 0, std::ptr::null_mut());
            for joint in self.joints.iter_mut().filter(|joint| joint.a == id || joint.b == id) {
                joint.alive = false;
            }
        }
    }

    /// A push (kg m/s) at a place in the world.
    pub fn push(&mut self, id: u32, push: V, at: V) {
        if !(push.len2() + at.len2()).is_finite() || !self.body(id).is_some_and(Body::moves) {
            return;
        }
        self.wake(id);
        let body = &mut self.bodies[id as usize];
        let (mut velocity, mut spin) = ([0.0; 3], [0.0; 3]);
        // Safe: it is alive.
        unsafe {
            box3d::pb_push(body.native, &v3(push), &v3(at));
            box3d::pb_read_motion(body.native, &mut velocity, &mut spin);
        }
        (body.velocity, body.spin) = (of(velocity), of(spin));
    }

    pub fn lands(&self) -> &[Arc<Land>] {
        &self.lands
    }

    pub fn count(&self) -> usize {
        self.bodies.len()
    }

    pub fn awake(&self) -> usize {
        self.bodies.iter().filter(|body| body.alive && body.moves() && !body.asleep).count()
    }

    /// The pairs that began to touch in the last step.
    pub fn began(&self) -> &[(u32, u32)] {
        &self.began
    }

    fn hit(&self, seen: Seen) -> Option<Hit> {
        (seen.body != u32::MAX).then(|| Hit { body: self.ours[seen.body as usize], part: seen.part, at: of(seen.at), normal: of(seen.normal) })
    }

    /// The first body on the way from one place to another.
    pub fn ray(&self, from: V, to: V) -> Option<Hit> {
        let way = to - from;
        let mut seen = Seen::NOTHING;
        if way.len2() > 0.0 && (way.len2() + from.len2()).is_finite() {
            unsafe { box3d::pb_ray(self.native, &v3(from), &v3(way), false, &mut seen) };
        }
        self.hit(seen)
    }

    /// The same for a ball, a box or a capsule on its way there; not what it is in already. `part`: how far it gets.
    pub fn sweep(&self, shape: Shape, from: V, turn: Turn, to: V) -> Option<Hit> {
        let (number, size) = match shape {
            Shape::Sphere(r) => (box3d::SPHERE, v(r, 0.0, 0.0)),
            Shape::Capsule(r, half) => (box3d::CAPSULE, v(r, half, 0.0)),
            Shape::Box(h) => (box3d::BOX, h),
            Shape::Land(_) | Shape::Hull | Shape::Mesh => return None,
        };
        let way = to - from;
        let mut seen = Seen::NOTHING;
        if way.len2() > 0.0 && (way.len2() + from.len2() + size.len2() + turn.v.len2() + turn.w).is_finite() {
            unsafe { box3d::pb_sweep(self.native, number, &v3(size), &v3(from), &v4(turn.unit()), &v3(way), &mut seen) };
        }
        self.hit(seen)
    }

    /// What there is to stand on from a place down to `far` below it: how high, and its direction. People are no ground.
    pub fn under(&self, from: V, far: f32) -> Option<(f32, V)> {
        let mut seen = Seen::NOTHING;
        if from.len2().is_finite() && far > 0.0 {
            unsafe { box3d::pb_ray(self.native, &v3(from), &[0.0, -far, 0.0], true, &mut seen) };
        }
        let mut best = (seen.body != u32::MAX).then(|| (from.y - far * seen.part, of(seen.normal)));
        if !self.lands.is_empty() {
            for body in self.bodies.iter().filter(|body| body.alive && !body.ghost) {
                let Shape::Land(i) = body.shape else { continue };
                let found = self.lands[i as usize].under(from - body.at).map(|(height, normal)| (height + body.at.y, normal));
                best = found.filter(|found| found.0 <= from.y && found.0 >= from.y - far && best.is_none_or(|best| found.0 > best.0)).or(best);
            }
        }
        best
    }

    /// One number for everything's place and motion, to compare two machines.
    pub fn hash(&self) -> u64 {
        let bodies = self.bodies.iter().filter(|body| body.alive);
        let parts = bodies.flat_map(|body| [body.at, body.turn.v, v(body.turn.w, 0.0, 0.0), body.velocity, body.spin]);
        let parts = parts.chain(self.softs.iter().flatten().flat_map(|soft| soft.state()));
        crate::hash(parts.flat_map(|part| [part.x, part.y, part.z]).map(|x| u64::from(x.to_bits())).chain(self.water.bits()))
    }

    pub fn step(&mut self, dt: f32) {
        if !(dt > 0.0 && dt.is_finite()) {
            return;
        }
        self.ride();
        let threads = (self.awake() / 150 + 1).min(pool::threads(self.most_threads)) as u32;
        // Safe: the world is alive, and so are its joints.
        unsafe {
            if threads != self.threads {
                self.threads = threads;
                box3d::pb_workers(self.native, threads);
            }
            box3d::pb_gravity(self.native, &v3(self.gravity));
            for joint in self.joints.iter_mut().filter(|joint| joint.alive && joint.told != (joint.motor_speed, joint.motor_twist)) {
                joint.told = (joint.motor_speed, joint.motor_twist);
                box3d::pb_motor(joint.native, joint.motor_speed, joint.motor_twist);
            }
        }
        self.float(dt);
        let soft = self.softs.iter().any(Option::is_some);
        let was: Vec<(V, Turn)> = if soft { self.bodies.iter().map(|body| (body.at, body.turn)).collect() } else { vec![] };
        box3d::step(self.native, dt, SUBSTEPS, threads == 1);
        let moved = list(self.bodies.len(), |out, most| unsafe { box3d::pb_moved(self.native, out, most) });
        for one in &moved {
            let body = &mut self.bodies[self.ours[one.body as usize] as usize];
            body.at = of(one.at);
            body.turn = Turn { v: of([one.turn[0], one.turn[1], one.turn[2]]), w: one.turn[3] };
            body.asleep = one.asleep != 0;
            (body.velocity, body.spin) = if body.asleep { (V::ZERO, V::ZERO) } else { (of(one.velocity), of(one.spin)) };
        }
        if !self.lands.is_empty() {
            for one in &moved {
                self.lift(self.ours[one.body as usize]);
            }
        }
        let began = list(64, |out, most| unsafe { box3d::pb_began(self.native, out, most) });
        self.began.clear();
        self.began.extend(began.iter().map(|[a, b]| (self.ours[*a as usize], self.ours[*b as usize])).map(|(a, b)| (a.min(b), a.max(b))));
        self.meet();
        self.began.sort_unstable();
        if soft {
            self.soften(dt, &was);
        }
    }

    fn ride(&mut self) {
        let put = std::mem::take(&mut self.put);
        if put.is_empty() {
            return;
        }
        for id in 0..self.bodies.len() as u32 {
            let Some(from) = self.body(id).filter(|body| body.air <= GRACE).map(|body| body.at) else { continue }; // (one that walks)
            let Some((_, on)) = self.floor(id) else { continue };
            let (Some((_, at, turn)), Some(now)) = (put.iter().find(|one| one.0 == on), self.body(on)) else { continue };
            let to = now.at + now.turn.apply(turn.back().apply(from - *at));
            if (to - from).len2() < 4.0 { // (further, and it was not ridden there)
                if let Some(mut body) = self.change(id) {
                    body.at = to;
                }
            }
        }
    }

    /// Ground is solid all the way down: what is in it comes up.
    fn lift(&mut self, id: u32) {
        let body = &self.bodies[id as usize];
        if body.ghost || !body.moves() {
            return;
        }
        let lands = self.bodies.iter().filter(|land| land.alive && !land.ghost && land.kind & body.meets != 0 && body.kind & land.meets != 0);
        let deep = lands.filter_map(|land| {
            let Shape::Land(i) = land.shape else { return None };
            let height = self.lands[i as usize].under(body.at - land.at)?.0 + land.at.y;
            (height > body.at.y && height < body.at.y + 500.0).then_some(height)
        });
        let Some(height) = deep.reduce(f32::max) else { return };
        let up = match body.shape {
            Shape::Sphere(r) => r,
            Shape::Capsule(r, half) => r + half * body.turn.apply(v(0.0, 1.0, 0.0)).y.abs(),
            Shape::Box(h) => (0..3).map(|i| h.get(i) * body.turn.axes()[i].y.abs()).sum(),
            Shape::Hull | Shape::Mesh | Shape::Land(_) => 0.1,
        };
        if let Some(mut body) = self.change(id) {
            body.at.y = height + up;
            body.velocity.y = body.velocity.y.max(0.0);
        }
    }

    /// Notes what came into ghosts. Box3D's own say nothing of ground, meshes and each other.
    fn meet(&mut self) {
        let mut met: Vec<(u32, u32)> = Vec::new();
        for (id, body) in self.bodies.iter().enumerate().filter(|(_, body)| body.alive && body.ghost) {
            let id = id as u32;
            for place in list(16, |out, most| unsafe { box3d::pb_met(self.native, body.native, out, most) }) {
                let other = self.ours[place as usize];
                if body.moves() || self.bodies[other as usize].moves() {
                    met.push((id.min(other), id.max(other)));
                }
            }
        }
        met.retain(|(a, b)| !self.joints.iter().any(|joint| joint.alive && (joint.a, joint.b) == (*a, *b) || (joint.b, joint.a) == (*a, *b)));
        met.sort_unstable();
        met.dedup();
        self.began.extend(met.iter().filter(|pair| self.met.binary_search(pair).is_err()));
        self.met = met;
    }
}
