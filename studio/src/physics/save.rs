//! A world as bytes, and back. Only for the same physics built for the same kind of machine: anything else is refused.
use super::joint::Joint;
use super::land::Land;
use super::math::{v, Turn, V};
use super::soft::Soft;
use super::touch::Shape;
use super::water::Water;
use super::{box3d, Body, World};
use std::sync::Arc;

/// What begins a save, and how it is written.
const MARK: u32 = 0x5350_4543;
const VERSION: u32 = 4;
/// Box3D's source and the machine it was built for, as one number: see build.rs.
const BUILD: &str = env!("PHYSICS_BUILD");

fn build() -> u32 {
    u32::from_str_radix(BUILD, 16).expect("build.rs writes it")
}
fn check(words: &[u32]) -> u32 {
    let hash = crate::hash(words.iter().map(|word| u64::from(*word)));
    (hash ^ hash >> 32) as u32
}

pub(super) struct Reader<'a>(std::slice::Iter<'a, u32>);
impl Reader<'_> {
    pub(super) fn word(&mut self) -> Option<u32> {
        self.0.next().copied()
    }
    fn long(&mut self) -> Option<u64> {
        Some(u64::from(self.word()?) | u64::from(self.word()?) << 32)
    }
    pub(super) fn number(&mut self) -> Option<f32> {
        self.word().map(f32::from_bits)
    }
    pub(super) fn vector(&mut self) -> Option<V> {
        Some(v(self.number()?, self.number()?, self.number()?))
    }
    /// How many of something, of at least a word each.
    fn count(&mut self) -> Option<usize> {
        self.word().map(|count| count as usize).filter(|count| *count <= self.0.len())
    }
    pub(super) fn all<T>(&mut self, mut one: impl FnMut(&mut Self) -> Option<T>) -> Option<Vec<T>> {
        let count = self.count()?;
        (0..count).map(|_| one(self)).collect()
    }
}

#[derive(Default)]
pub(super) struct Writer(Vec<u32>);
impl Writer {
    pub(super) fn words(&mut self, words: &[u32]) {
        self.0.extend(words);
    }
    fn long(&mut self, x: u64) {
        self.words(&[x as u32, (x >> 32) as u32]);
    }
    pub(super) fn numbers(&mut self, numbers: &[f32]) {
        self.0.extend(numbers.iter().map(|x| x.to_bits()));
    }
    pub(super) fn vector(&mut self, x: V) {
        self.numbers(&[x.x, x.y, x.z]);
    }
    pub(super) fn all<T>(&mut self, list: &[T], mut one: impl FnMut(&mut Self, &T)) {
        self.0.push(list.len() as u32);
        list.iter().for_each(|x| one(self, x));
    }
}

impl World {
    /// Everything in it, until the next save. A `load` of it goes on to the same bits.
    pub fn save(&mut self) -> &[u8] {
        let mut out = Writer::default();
        out.words(&[MARK, VERSION, build(), 0]);
        out.vector(self.gravity);
        out.all(&self.bodies, |out, body| {
            let (shape, size) = match body.shape {
                Shape::Sphere(r) => (box3d::SPHERE, v(r, 0.0, 0.0)),
                Shape::Box(h) => (box3d::BOX, h),
                Shape::Capsule(r, half) => (box3d::CAPSULE, v(r, half, 0.0)),
                Shape::Land(i) => (box3d::LAND, v(f32::from_bits(i), 0.0, 0.0)),
                Shape::Hull => (box3d::HULL, V::ZERO),
                Shape::Mesh => (box3d::MESH, V::ZERO),
            };
            let is = [body.ghost, body.alive, body.asleep, body.goes, body.upright].iter().enumerate().map(|(i, is)| u32::from(*is) << i).sum();
            out.words(&[shape, is, body.kind, body.meets, body.air, body.rise]);
            out.long(body.native);
            [size, body.at, body.turn.v, body.velocity, body.spin].into_iter().for_each(|x| out.vector(x));
            out.numbers(&[body.turn.w, body.friction, body.bounce, body.inverse_mass, body.wet]);
        });
        out.all(&self.ours, |out, id| out.words(&[*id]));
        out.all(&self.lands, |out, land| {
            out.words(&[land.wide as u32, land.deep as u32, land.cell.to_bits()]);
            out.all(&land.heights, |out, height| out.numbers(&[*height]));
        });
        out.all(&self.edged, |out, id| out.words(&[*id]));
        out.all(&self.joints, |out, joint| {
            out.words(&[joint.a, joint.b, joint.alive.into()]);
            out.numbers(&[joint.motor_speed, joint.motor_twist, joint.told.0, joint.told.1]);
            out.long(joint.native);
        });
        out.all(&self.met, |out, pair| out.words(&[pair.0, pair.1]));
        out.vector(self.wind);
        out.vector(self.air);
        out.long(self.blown.to_bits());
        out.words(&[self.anchor.unwrap_or(u32::MAX)]);
        out.all(&self.softs, |out, soft| out.all(soft.as_slice(), |out, soft| soft.write(out)));
        self.water.write(&mut out);
        out.all(&self.put, |out, (id, at, turn)| {
            out.words(&[*id]);
            out.vector(*at);
            out.vector(turn.v);
            out.numbers(&[turn.w]);
        });
        let (mut data, mut size) = (std::ptr::null(), 0);
        // Safe: the bytes live until pb_drop.
        unsafe {
            let saved = box3d::pb_save(self.native, &mut data, &mut size, false);
            let bytes = std::slice::from_raw_parts(data, size);
            out.words(&[size as u32]);
            out.0.extend(bytes.chunks(4).map(|part| u32::from_le_bytes(std::array::from_fn(|i| part.get(i).copied().unwrap_or(0)))));
            box3d::pb_drop(saved);
        }
        out.0[3] = check(&out.0[4..]);
        self.saved.clear();
        self.saved.extend(out.0.iter().flat_map(|word| word.to_le_bytes()));
        &self.saved
    }

    /// What was saved last.
    pub fn saved(&self) -> &[u8] {
        &self.saved
    }

    /// Puts everything back as it was saved. False, with nothing changed, if these are no such bytes, or from another build.
    pub fn load(&mut self, bytes: &[u8]) -> bool {
        let words: Vec<u32> = bytes.chunks_exact(4).map(|word| u32::from_le_bytes([word[0], word[1], word[2], word[3]])).collect();
        if !bytes.len().is_multiple_of(4) || words.len() < 4 || words[..3] != [MARK, VERSION, build()] || words[3] != check(&words[4..]) {
            return false;
        }
        self.read(&mut Reader(words[4..].iter())).is_some()
    }

    fn read(&mut self, from: &mut Reader) -> Option<()> {
        let world = u64::from(self.native >> 16) - 1;
        // which of the worlds it is in stands in every number of Box3D's
        let mine = |number: u64| number & !0xffff_0000 | world << 16;
        let gravity = from.vector()?;
        let bodies = from.all(|from| {
            let [shape, is, kind, meets, air, rise] = [from.word()?, from.word()?, from.word()?, from.word()?, from.word()?, from.word()?];
            let native = mine(from.long()?);
            let [size, at, turn, velocity, spin] = [from.vector()?, from.vector()?, from.vector()?, from.vector()?, from.vector()?];
            let [w, friction, bounce, inverse_mass, wet] = [from.number()?, from.number()?, from.number()?, from.number()?, from.number()?];
            let shape = match shape {
                box3d::SPHERE => Shape::Sphere(size.x),
                box3d::BOX => Shape::Box(size),
                box3d::CAPSULE => Shape::Capsule(size.x, size.y),
                box3d::LAND => Shape::Land(size.x.to_bits()),
                box3d::HULL => Shape::Hull,
                _ => Shape::Mesh,
            };
            let [ghost, alive, asleep, goes, upright] = std::array::from_fn(|i| is >> i & 1 == 1);
            Some(Body { shape, at, turn: Turn { v: turn, w }, velocity, spin, friction, bounce, inverse_mass, ghost, kind, meets, native, alive, asleep, goes, air, rise, wet, upright })
        })?;
        let ours = from.all(Reader::word)?;
        let lands = from.all(|from| {
            let (wide, deep, cell) = (from.word()? as usize, from.word()? as usize, from.number()?);
            Land::new(wide, deep, cell, from.all(Reader::number)?).map(Arc::new)
        })?;
        let edged = from.all(Reader::word)?;
        let joints = from.all(|from| {
            let (a, b, alive) = (from.word()?, from.word()?, from.word()? != 0);
            let [motor_speed, motor_twist, speed, twist] = [from.number()?, from.number()?, from.number()?, from.number()?];
            Some(Joint { a, b, motor_speed, motor_twist, told: (speed, twist), native: mine(from.long()?), alive })
        })?;
        let met = from.all(|from| Some((from.word()?, from.word()?)))?;
        let (wind, air, blown) = (from.vector()?, from.vector()?, f64::from_bits(from.long()?));
        let anchor = Some(from.word()?).filter(|id| *id != u32::MAX);
        let softs = from.all(|from| Some(from.all(Soft::read)?.pop().map(Box::new)))?;
        let water = Water::read(from)?;
        let put = from.all(|from| Some((from.word()?, from.vector()?, Turn { v: from.vector()?, w: from.number()? })))?;
        let size = from.word()? as usize;
        let bytes: Vec<u8> = from.0.by_ref().flat_map(|word| word.to_le_bytes()).collect();
        let bytes = bytes.get(..size)?;
        let slots = unsafe { box3d::pb_load(self.native, bytes.as_ptr(), bytes.len(), false) };
        if slots.is_null() {
            return None;
        }
        self.kept.clear();
        self.lookout(u32::MAX, super::SLOTS, slots);
        (self.gravity, self.bodies, self.ours, self.lands, self.edged, self.joints, self.met) = (gravity, bodies, ours, lands, edged, joints, met);
        (self.wind, self.air, self.blown, self.anchor, self.softs, self.water, self.put) = (wind, air, blown, anchor, softs, water, put);
        self.began.clear();
        Some(())
    }
}
