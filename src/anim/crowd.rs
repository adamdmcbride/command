//! Many characters of one kind, moved on together on as many threads as it helps.
use super::body::Rig;
use super::clip::Clip;
use super::ik::{look, reach, Limits};
use super::pick::{feet, Book, WAIT};
use super::machine::{Machine, State, AHEAD, DONE, FLOOR, MOST, RISE, SIDE, SPEED, TIME};
use super::{ease, from_to, mix, yaw, Place, Skeleton, UP};
use crate::physics::math::{v, Turn, V};
use crate::physics::{pool, touch::Shape, World};
use std::sync::Mutex;

/// Characters a thread takes at a time.
const BLOCK: usize = 16;
/// How many lines of its past a character keeps.
const KEPT: usize = 32;
/// Metres a second, each second, that a blend of clips follows its speed by; and how fast it turns to face.
const CATCH: f32 = 16.0;
const TURN: f32 = 12.0;

/// Seconds in which a move begins, and in which it ends.
const ACT: f32 = 0.12;
const ACTED: f32 = 0.2;

/// What a character plays over what it else does: a clip, how far through it is, how fast, and how much of it shows.
#[derive(Clone, Copy, Debug)]
struct Act {
    clip: usize,
    phase: f32,
    speed: f32,
    shows: f32,
    over: bool,
}

/// What characters of one kind share.
#[derive(Clone, Debug, Default)]
pub struct Kind {
    pub skeleton: Skeleton,
    pub rig: Option<Rig>,
    pub clips: Vec<Clip>,
    pub machine: Machine,
    /// What steps are picked from.
    pub book: Book,
}

impl Kind {
    pub fn new(skeleton: Skeleton, rig: Rig, clips: Vec<Clip>, machine: Machine) -> Kind {
        let mut kind = Kind { skeleton, rig: Some(rig), clips, ..Kind::default() };
        kind.set(machine);
        kind
    }

    fn set(&mut self, machine: Machine) {
        let mut picks: Vec<usize> = machine.states.iter().flat_map(|state| state.picks.iter().copied()).collect();
        picks.sort_unstable();
        picks.dedup();
        self.book = self.rig.as_ref().filter(|rig| rig.legs.len() == 2).map_or(Book::default(), |rig| Book::new(&self.clips, &picks, &self.skeleton, rig));
        self.machine = machine;
    }
}

#[derive(Clone, Copy, Debug, Default)]
struct Foot {
    /// Where it is planted, in the world.
    pin: Option<V>,
    /// How far it is drawn from where its clip has it, along the ground and up.
    off: V,
    rise: f32,
    /// It steps back to where its clip has it.
    home: bool,
    /// How firmly its clips have it planted, 0 to 1.
    planted: f32,
}

/// How a bone differed from where its new state has it, and how fast that changed; the turns as vectors.
#[derive(Clone, Copy, Debug)]
struct Apart {
    at: V,
    going: V,
    turn: V,
    turning: V,
}

/// A turn as a vector: along its axis, as long as the tangent of a quarter of it.
fn flat(turn: Turn) -> V {
    let turn = if turn.w < 0.0 { Turn { v: -turn.v, w: -turn.w } } else { turn };
    turn.v * (1.0 / (1.0 + turn.w))
}

fn unflat(r: V) -> Turn {
    Turn { v: r * 2.0, w: 1.0 - r.len2() }.unit()
}

#[derive(Clone, Debug)]
pub struct Character {
    /// Where its feet are, and which way it faces.
    pub at: V,
    pub facing: V,
    pub velocity: V,
    pub floor: bool,
    /// The body of the physics it goes with.
    pub walker: Option<u32>,
    /// It goes where its clips take it.
    pub rooted: bool,
    /// The way it is told to face; None: the way it goes.
    pub face: Option<V>,
    pub look: Option<V>,
    /// Arms (by number) and where their hands should be.
    pub hands: [Option<V>; 2],
    pub values: Vec<f32>,
    /// What it did and why, oldest first.
    pub trace: Vec<String>,
    /// Names of events since they were last taken: (clip, event).
    pub events: Vec<(u16, u16)>,
    /// Its bones told from where it stands.
    pub model: Vec<Place>,
    /// Whether the last update posed it anew.
    pub fresh: bool,
    /// Root motion in the last update, told from where it stood.
    pub moved: Place,
    state: usize,
    clock: f32,
    phase: f32,
    waited: f32,
    /// What it plays most of, and how many times a second.
    clip: usize,
    pace: f32,
    /// The last pose and the one before it, what is laid over them apart; how many seconds were between them; and how the
    /// last differed from the next when the state changed.
    pose: Vec<Place>,
    before: Vec<Place>,
    between: f32,
    apart: Vec<Apart>,
    fade: f32,
    faded: f32,
    changed: bool,
    /// The recording it walks by, and how long since it looked for a better moment.
    picked: Option<usize>,
    looked: f32,
    /// Seconds it has stood as it stands.
    stood: f32,
    over: Vec<f32>,
    act: Option<Act>,
    /// How much of it is its whole body, not only what is above its hips.
    whole: f32,
    feet: Vec<Foot>,
    footing: f32,
    drop: f32,
    looking: (V, f32),
    holding: [(V, f32); 2],
}

impl Character {
    pub fn place(&self, front: V) -> Place {
        Place { at: self.at, turn: yaw(front, self.facing) }
    }

    /// How firmly a foot is planted now, 0 to 1.
    pub fn planted(&self, leg: usize) -> f32 {
        self.feet.get(leg).map_or(0.0, |foot| if foot.home { 0.0 } else { foot.planted })
    }

    /// The clip it plays most of, how far through it is (0 to 1), and how many times it plays it a second.
    pub fn playing(&self) -> (usize, f32, f32) {
        (self.clip, self.phase, self.pace)
    }

    /// Plays a clip over what it does, once; or, if it loops or stays, until told another; None: ends it.
    pub fn act(&mut self, clip: Option<usize>, speed: f32) {
        match (clip, &mut self.act) {
            (None, Some(act)) => act.over = true,
            (None, None) => {}
            (Some(clip), act) => *act = Some(Act { clip, phase: 0.0, speed, shows: 0.0, over: false }),
        }
    }

    pub fn acting(&self) -> Option<usize> {
        self.act.filter(|act| !act.over).map(|act| act.clip)
    }

    /// Whether a foot that was planted is stepping back to where its clip has it.
    pub fn stepping(&self, leg: usize) -> bool {
        self.feet.get(leg).is_some_and(|foot| foot.home)
    }
}

pub struct Crowd {
    pub kind: Kind,
    /// The most threads an update may use; 0 to choose. It changes nothing but the time.
    pub most_threads: usize,
    /// Within this of the eye a character is posed every update and its feet find the ground; to twice as far, every second
    /// update; to four times, every fourth; and past that, every eighth.
    pub near: f32,
    all: Vec<Option<Character>>,
    tick: usize,
}

pub type Moment = (Vec<Option<Character>>, usize);

#[derive(Default)]
struct Scratch {
    pose: Vec<Place>,
    model: Vec<Place>,
}

impl Crowd {
    /// What an update changes.
    pub fn moment(&self) -> Moment {
        (self.all.clone(), self.tick)
    }
    pub fn go_back(&mut self, to: &Moment) {
        (self.all, self.tick) = to.clone();
    }
    /// All but the first `count` there ever were go, and their numbers are free again.
    pub fn keep_first(&mut self, count: usize) {
        self.all.truncate(count);
    }
    pub fn new(kind: Kind) -> Crowd {
        Crowd { kind, most_threads: 0, near: 25.0, all: Vec::new(), tick: 0 }
    }

    pub fn front(&self) -> V {
        self.kind.rig.as_ref().map_or(v(0.0, 0.0, -1.0), |rig| rig.front)
    }

    /// A new character; its number is never used again.
    pub fn add(&mut self, at: V, facing: V) -> usize {
        let (front, phase) = (self.front(), ((self.all.len() * 61) % 100) as f32 * 0.01);
        let kind = &self.kind;
        self.all.push(Some(Character {
            at, facing: v(facing.x, 0.0, facing.z).unit_or(front), velocity: V::ZERO, floor: true, walker: None, rooted: false,
            face: None, look: None, hands: [None; 2], values: vec![0.0; kind.machine.values.len()], trace: Vec::new(), events: Vec::new(),
            model: kind.skeleton.rest.clone(), fresh: true, moved: Place::NONE, state: 0, clock: 0.0,
            // not all in step
            phase,
            waited: 0.0, clip: 0, pace: 0.0, pose: kind.skeleton.pose(), before: kind.skeleton.pose(), between: 0.0, apart: Vec::new(), fade: 0.0, faded: 0.0, changed: false, picked: None, looked: 0.0, stood: 9.0,
            over: vec![0.0; kind.machine.overs.len()], act: None, whole: 1.0, feet: vec![Foot::default(); kind.rig.as_ref().map_or(0, |rig| rig.legs.len())],
            footing: 1.0, drop: 0.0, looking: (V::ZERO, 0.0), holding: [(V::ZERO, 0.0); 2],
        }));
        self.all.len() - 1
    }

    pub fn get(&self, id: usize) -> Option<&Character> {
        self.all.get(id)?.as_ref()
    }

    pub fn change(&mut self, id: usize) -> Option<&mut Character> {
        self.all.get_mut(id)?.as_mut()
    }

    pub fn remove(&mut self, id: usize) {
        if let Some(one) = self.all.get_mut(id) {
            *one = None;
        }
    }

    /// Every number given so far, the removed too.
    pub fn count(&self) -> usize {
        self.all.len()
    }

    /// Whether a character does no more than its clip does: nothing laid over it.
    pub fn plain(&self, id: usize) -> bool {
        self.get(id).is_some_and(|one| self.kind.machine.overs.iter().all(|over| one.values[over.by] <= 0.0) && one.act.is_none())
    }

    pub fn state(&self, id: usize) -> Option<&str> {
        Some(&self.kind.machine.states[self.get(id)?.state].name)
    }

    /// New states for all; each starts over in the first.
    pub fn set_machine(&mut self, machine: Machine) {
        for one in self.all.iter_mut().flatten() {
            let mut values = vec![0.0; machine.values.len()];
            for (i, name) in self.kind.machine.values.iter().enumerate() {
                if let Some(to) = machine.value(name) {
                    values[to] = one.values[i];
                }
            }
            (one.values, one.over, one.state, one.clock, one.changed) = (values, vec![0.0; machine.overs.len()], 0, 0.0, false);
        }
        self.kind.set(machine);
    }

    /// Moves everyone on by `dt` seconds. `world`: the physics the walkers are in, and whose ground feet find.
    /// `eye`: where they are seen from.
    pub fn update(&mut self, dt: f32, eye: V, world: Option<&World>) {
        if dt.is_nan() || dt <= 0.0 || self.kind.machine.states.is_empty() {
            return;
        }
        self.tick = self.tick.wrapping_add(1);
        let (kind, near, tick, front) = (&self.kind, self.near, self.tick, self.front());
        let one = |scratch: &mut Scratch, id: usize, c: &mut Character| {
            c.follow(dt, world);
            let far = (c.at - eye).len();
            let every = if far <= near || c.rooted { 1 } else if far <= near * 2.0 { 2 } else if far <= near * 4.0 { 4 } else { 8 };
            c.waited += dt;
            c.fresh = (tick + id).is_multiple_of(every);
            c.moved = Place::NONE;
            if c.fresh {
                let dt = std::mem::take(&mut c.waited);
                c.advance(kind, dt, front, every == 1, scratch);
                c.finish(kind, dt, front, if every == 1 { world } else { None }, every == 1, scratch);
            }
        };
        let most = pool::threads(self.most_threads);
        let blocks: Vec<Mutex<(usize, &mut [_])>> = self.all.chunks_mut(BLOCK).enumerate().map(|(i, block)| Mutex::new((i * BLOCK, block))).collect();
        let work = |_: usize, i: usize| {
            let Ok(mut block) = blocks[i].lock() else { return };
            let (first, all) = &mut *block;
            let mut scratch = Scratch::default();
            for (i, c) in all.iter_mut().enumerate() {
                if let Some(c) = c {
                    one(&mut scratch, *first + i, c);
                }
            }
        };
        pool::run(most.min(blocks.len()).max(1), std::iter::once(blocks.len()), &work);
    }

    /// One number for everyone's pose and place, to compare two runs.
    pub fn hash(&self) -> u64 {
        let places = self.all.iter().flatten().flat_map(|c| std::iter::once(Place { at: c.at, turn: yaw(UP, c.facing) }).chain(c.model.iter().copied()));
        let numbers = places.flat_map(|p| [p.at.x, p.at.y, p.at.z, p.turn.v.x, p.turn.v.y, p.turn.v.z, p.turn.w]);
        crate::hash(numbers.map(|x| u64::from(x.to_bits())))
    }
}

impl Character {
    /// Goes with its body, and turns the way it goes.
    fn follow(&mut self, dt: f32, world: Option<&World>) {
        if let Some((world, id)) = world.zip(self.walker) {
            if let Some(body) = world.body(id) {
                let down = match body.shape {
                    Shape::Capsule(r, half) => r + half,
                    Shape::Sphere(r) => r,
                    Shape::Box(h) => h.y,
                    Shape::Land(_) | Shape::Hull | Shape::Mesh => 0.0,
                };
                self.at = body.at - UP * down;
                self.velocity = body.velocity;
                self.floor = world.standing(id) || body.wet() > 0.4; // in water it treads
            }
        }
        let level = v(self.velocity.x, 0.0, self.velocity.z);
        let want = self.face.or((level.len() > 0.3).then_some(level)).map(|way| v(way.x, 0.0, way.z).unit());
        if let Some(want) = want.filter(|want| want.len2() > 0.5) {
            // straight back has no shorter way: to its right
            let aside = if self.facing.dot(want) < -0.99 { UP.cross(want) } else { want };
            let step = (aside - self.facing) * (TURN * dt).min(1.0);
            self.facing = (self.facing + step).unit_or(want);
        }
    }

    /// Its state and clips: from here to a pose.
    fn advance(&mut self, kind: &Kind, dt: f32, front: V, near: bool, scratch: &mut Scratch) {
        let machine = &kind.machine;
        let turn = yaw(front, self.facing);
        if !self.rooted {
            let way = turn.undo(self.velocity);
            let (side, ahead) = (way.dot(front.cross(UP)), way.dot(front));
            let most = CATCH * dt;
            self.values[AHEAD] += (ahead - self.values[AHEAD]).clamp(-most, most);
            self.values[SIDE] += (side - self.values[SIDE]).clamp(-most, most);
            self.values[SPEED] = v(way.x, 0.0, way.z).len();
            self.values[RISE] = self.velocity.y;
        } else {
            self.values[SPEED] = (self.values[AHEAD] * self.values[AHEAD] + self.values[SIDE] * self.values[SIDE]).sqrt();
        }
        self.values[FLOOR] = f32::from(self.floor);
        self.clock += dt;
        self.values[TIME] += dt;
        if let Some(rule) = machine.next(self.state, &self.values) {
            if self.trace.len() == KEPT {
                self.trace.remove(0);
            }
            self.trace.push(format!("{:.2}s {} -> {}: {}", self.clock, machine.states[self.state].name, machine.states[rule.to].name, machine.why(rule, &self.values)));
            let picks = |state: usize| near && !machine.states[state].picks.is_empty();
            let loops = |state: usize| !machine.states[state].once && kind.clips[machine.states[state].clips[0].0].loops;
            let rounds = loops(self.state) && loops(rule.to);
            if !rounds && !picks(rule.to) {
                self.phase = 0.0;
            }
            self.state = rule.to;
            (self.values[TIME], self.values[DONE]) = (0.0, 0.0);
            if !(self.picked.is_some() && picks(rule.to)) {
                (self.fade, self.faded, self.changed) = (rule.fade, 0.0, rule.fade > 0.0);
            }
        }

        let state = &machine.states[self.state];
        let weights = state.blend(&self.values);
        let mut parts = [(0_usize, 0.0_f32); MOST];
        let mut count = 0;
        let steps = near && self.pick(kind, state, dt, turn, front, scratch);
        for (i, (clip, _)) in state.clips.iter().enumerate().filter(|(i, _)| weights[*i] > 0.0) {
            parts[count] = (*clip, weights[i]);
            count += 1;
        }
        if let Some(clip) = self.picked.filter(|_| steps) {
            (parts[0], count) = ((clip, 1.0), 1);
        }
        let parts = &parts[..count];
        let heaviest = parts.iter().fold((0, 0.0), |most, part| if part.1 > most.1 { *part } else { most }).0;

        // in step with the ground, or else as fast as they were made
        let stride = parts.iter().fold(V::ZERO, |sum, (clip, w)| sum + kind.clips[*clip].travel * *w).len();
        let seconds: f32 = parts.iter().map(|(clip, w)| kind.clips[*clip].seconds * w).sum();
        let pace = if steps {
            // as fast as it goes
            let clip = &kind.clips[parts[0].0];
            let fast = clip.moved(self.phase, (self.phase + 0.2 / seconds).min(1.0)).at.len() * 5.0;
            if fast > 0.4 && self.values[SPEED] > 0.4 { (self.values[SPEED] / fast).clamp(0.8, 1.3) / seconds } else { 1.0 / seconds }
        } else if stride > 0.1 && !self.rooted { (self.values[SPEED] / stride).clamp(0.1 / seconds, 2.5 / seconds) } else { 1.0 / seconds };
        (self.clip, self.pace) = (heaviest, pace);
        let last = self.phase;
        let mut next = last + dt * pace;
        let once = state.once || !kind.clips[heaviest].loops;
        if once {
            next = next.min(1.0);
            self.values[DONE] = f32::from(next >= 1.0);
        }
        for (i, event) in kind.clips[heaviest].events.iter().enumerate() {
            let passed = kind.clips[heaviest].passed(last, next).any(|e| std::ptr::eq(e, event));
            if passed && self.events.len() < 64 {
                self.events.push((heaviest as u16, i as u16));
            }
        }
        for (clip, w) in parts {
            let part = kind.clips[*clip].moved(last, next);
            self.moved.at += part.at * *w;
            self.moved.turn = mix(Turn::NONE, part.turn, *w).after(self.moved.turn);
        }
        if self.rooted {
            self.at += turn.apply(self.moved.at);
            self.velocity = turn.apply(self.moved.at) * (1.0 / dt);
            self.facing = turn.after(self.moved.turn).apply(front);
        }
        self.phase = if once { next } else { next - next.floor() };

        scratch.pose.clear();
        scratch.pose.extend_from_slice(&self.pose);
        let lay = |phase: f32, pose: &mut [Place]| {
            let mut sum = 0.0;
            for (clip, w) in parts {
                sum += w;
                kind.clips[*clip].lay(phase, w / sum, None, pose);
            }
        };
        // Into another state a body keeps its speed: what was between the last state's pose and this one's, and how fast
        // that changed, dies away. (After Daniel Holden's inertialization: THIRD_PARTY.md.)
        if std::mem::take(&mut self.changed) {
            scratch.model.clear();
            scratch.model.extend_from_slice(&self.pose);
            lay(last, &mut scratch.model);
            lay(self.phase, &mut scratch.pose);
            let on = if self.between > 0.0 { (dt / self.between).min(1.0) } else { 0.0 };
            self.apart.clear();
            for (((pose, before), from), to) in self.pose.iter().zip(&self.before).zip(&scratch.model).zip(&scratch.pose) {
                // where the last state would have had it next
                let at = pose.at + (pose.at - before.at) * on;
                let turn = mix(Turn::NONE, pose.turn.after(before.turn.back()), on).after(pose.turn);
                let (far, bent) = (pose.at - from.at, flat(pose.turn.after(from.turn.back())));
                let (farther, more) = (at - to.at, flat(turn.after(to.turn.back())));
                self.apart.push(Apart { at: far, going: (farther - far) * (1.0 / dt), turn: bent, turning: (more - bent) * (1.0 / dt) });
            }
        } else {
            lay(self.phase, &mut scratch.pose);
        }
        let pose = &mut scratch.pose;
        self.faded += dt;
        if self.faded < self.fade * 2.5 {
            let half = self.fade / 3.0;
            let w = crate::numbers::two_to(f64::from(-2.0 * self.faded / half)) as f32;
            let (a, b) = ((1.0 + 2.0 * std::f32::consts::LN_2 / half * self.faded) * w, self.faded * w);
            for (place, apart) in pose.iter_mut().zip(&self.apart) {
                place.at += apart.at * a + apart.going * b;
                place.turn = unflat(apart.turn * a + apart.turning * b).after(place.turn).unit();
            }
        }
        self.before.copy_from_slice(if self.between > 0.0 { &self.pose } else { pose });
        self.pose.copy_from_slice(pose);
        self.between = dt;

        for (i, foot) in self.feet.iter_mut().enumerate() {
            let planted: f32 = parts.iter().map(|(clip, w)| kind.clips[*clip].plant(self.phase, i) * w).sum();
            foot.planted = planted;
        }
        for (over, at) in machine.overs.iter().zip(&mut self.over) {
            let weight = self.values[over.by].clamp(0.0, 1.0);
            if weight <= 0.0 {
                *at = 0.0;
                continue;
            }
            let clip = &kind.clips[over.clip];
            *at += dt / clip.seconds;
            *at = if clip.loops { *at - at.floor() } else { at.min(1.0) };
            let mask = over.mask.as_deref();
            if over.add { clip.add(*at, weight, mask, pose) } else { clip.lay(*at, weight, mask, pose) }
        }
        self.make_move(kind, dt, pose);
    }

    /// Picks the next step from recordings, if it may; its clip is then `picked`, and `phase` when in it.
    fn pick(&mut self, kind: &Kind, state: &State, dt: f32, turn: Turn, front: V, scratch: &mut Scratch) -> bool {
        let speed = self.values[SPEED];
        let (way, face) = (turn.undo(v(self.velocity.x, 0.0, self.velocity.z)), turn.undo(self.face.unwrap_or(self.velocity)));
        let face = if speed > 0.3 || self.face.is_some() { v(face.x, 0.0, face.z).unit_or(front) } else { front };
        self.stood = if speed > 0.1 || face.dot(front) < 0.9 { 0.0 } else { self.stood + dt };
        // no one was recorded going sideways, back, or as fast as one can
        let may = !self.rooted && self.stood < 0.8 && !kind.book.moments.is_empty() && !state.picks.is_empty() && self.act.is_none() && speed < kind.book.fastest * 1.1 && (speed < 0.3 || way.dot(face) > speed * 0.5);
        if !may {
            self.change(self.picked.is_some());
            self.picked = None;
            return false;
        }
        self.looked += dt;
        if self.picked.is_none() || self.looked >= WAIT {
            self.looked = 0.0;
            let rig = kind.rig.as_ref().expect("a book has a rig");
            kind.skeleton.model(&self.pose, &mut scratch.model);
            kind.skeleton.model(&self.before, &mut scratch.pose);
            let found = kind.book.find(feet(rig, &scratch.model, &scratch.pose, self.between.max(dt)), way, face, self.picked.map(|clip| (clip, self.phase)));
            if let Some((clip, at)) = found {
                (self.picked, self.phase) = (Some(clip), at);
                self.change(true);
            }
        }
        self.picked.is_some()
    }

    /// What it does next is not what it did: the last dies away.
    fn change(&mut self, yes: bool) {
        if yes && !self.changed {
            (self.fade, self.faded, self.changed) = (0.25, 0.0, true);
        }
    }

    /// The move it makes over all that.
    fn make_move(&mut self, kind: &Kind, dt: f32, pose: &mut [Place]) {
        // going somewhere, its legs are needed for that
        let to = f32::from(self.values[SPEED] < 0.3 && self.floor);
        self.whole += (to - self.whole).clamp(-dt * 6.0, dt * 6.0);
        let Some(act) = &mut self.act else { return };
        let clip = &kind.clips[act.clip];
        let last = act.phase;
        let next = last + dt * act.speed / clip.seconds;
        act.phase = if clip.loops { next - next.floor() } else { next.min(1.0) };
        {
            let left = (1.0 - last) * clip.seconds / act.speed;
            for event in clip.passed(last, if clip.loops { next } else { next.min(1.0) }) {
                if let Some(i) = clip.events.iter().position(|one| std::ptr::eq(one, event)).filter(|_| self.events.len() < 64) {
                    self.events.push((act.clip as u16, i as u16));
                }
            }
            act.over |= !clip.loops && !clip.stays && left <= ACTED.min(clip.seconds / act.speed * 0.4);
        }
        act.shows = (act.shows + if act.over { -dt / ACTED } else { dt / ACT }).clamp(0.0, 1.0);
        let (clip, phase, shows, ended) = (act.clip, act.phase, ease(act.shows), act.over && act.shows <= 0.0);
        if ended {
            self.act = None;
            return;
        }
        let clip = &kind.clips[clip];
        let upper = kind.rig.as_ref().and_then(|rig| rig.upper(&kind.skeleton)).map(|bone| kind.skeleton.mask(bone));
        let mask: Vec<f32> = (0..pose.len()).map(|i| clip.mask.as_ref().map_or(1.0, |mask| mask[i]) * upper.as_ref().map_or(1.0, |upper| upper[i].max(self.whole))).collect();
        clip.lay(phase, shows, Some(&mask), pose);
        if let Some(rig) = &kind.rig {
            for (i, (leg, foot)) in rig.legs.iter().zip(&mut self.feet).enumerate() {
                let much = mask[leg.top] * shows;
                foot.planted += (clip.plant(phase, i) - foot.planted) * much;
            }
        }
    }

    /// Feet, head and hands; then its bones told from where it stands.
    fn finish(&mut self, kind: &Kind, dt: f32, front: V, world: Option<&World>, near: bool, scratch: &mut Scratch) {
        let skeleton = &kind.skeleton;
        let Scratch { pose, model } = scratch;
        skeleton.model(pose, model);
        if let Some(rig) = kind.rig.as_ref().filter(|_| near) {
            let turn = yaw(front, self.facing);
            self.stand(skeleton, rig, dt, turn, world, pose, model);
            self.watch(skeleton, rig, dt, turn, pose, model);
        } else {
            self.feet.iter_mut().for_each(|foot| *foot = Foot::default());
            self.drop = 0.0;
        }
        self.model.copy_from_slice(model);
    }

    #[allow(clippy::too_many_arguments)]
    fn stand(&mut self, skeleton: &Skeleton, rig: &Rig, dt: f32, turn: Turn, world: Option<&World>, pose: &mut [Place], model: &mut [Place]) {
        let to = f32::from(self.floor);
        self.footing += (to - self.footing).clamp(-dt * 8.0, dt * 8.0);
        if self.footing <= 0.0 {
            self.feet.iter_mut().for_each(|foot| *foot = Foot::default());
            self.drop = 0.0;
            return;
        }
        let leg_length = rig.legs[0].length(skeleton);
        let mut goals = [(V::ZERO, Turn::NONE, 0.0_f32); 8];
        let mut lowest: f32 = 0.0;
        let mut stepping = self.feet.iter().any(|foot| foot.home);
        for ((leg, foot), goal) in rig.legs.iter().zip(&mut self.feet).zip(&mut goals) {
            let planted = foot.planted;
            let ankle = model[leg.end];
            let here = self.at + turn.apply(ankle.at);
            // a planted foot keeps its place, until that is too far off: then it steps
            let far = if self.values[SPEED] < 0.1 { 0.08 } else { 0.35 } * leg_length;
            foot.home &= planted > 0.5 && foot.off.len() > leg_length * 0.02;
            if planted > 0.5 && self.floor && !foot.home {
                let pin = *foot.pin.get_or_insert(here + foot.off);
                foot.off = v(pin.x - here.x, 0.0, pin.z - here.z);
                if foot.off.len() > far && !stepping {
                    (foot.home, foot.pin) = (true, None);
                }
            } else {
                foot.pin = None;
            }
            if foot.pin.is_none() {
                foot.off = foot.off * (1.0 - 10.0 * dt).max(0.0);
            }
            stepping |= foot.home;
            let lift = if foot.home { foot.off.len().min(leg_length * 0.2) * 0.5 } else { 0.0 };
            let spot = here + foot.off;
            let top = v(spot.x, self.at.y + leg_length * 0.7, spot.z);
            let ground = world.and_then(|world| world.under(top, leg_length * 1.5));
            let (rise, up) = ground.map_or((0.0, UP), |(high, up)| (high - self.at.y, if up.y > 0.5 { up } else { UP }));
            foot.rise += (rise - foot.rise).clamp(-dt * 5.0, dt * 5.0);
            lowest = lowest.min(foot.rise);
            let tilt = from_to(UP, turn.undo(up).unit());
            *goal = (ankle.at + (turn.undo(foot.off) + UP * (foot.rise + lift)) * self.footing, mix(Turn::NONE, tilt, planted.max(0.3) * self.footing).after(ankle.turn), planted);
        }
        // the hips come down for the foot that is lowest
        self.drop += (lowest.max(-leg_length * 0.45) - self.drop) * (dt * 14.0).min(1.0);
        skeleton.shift(pose, model, rig.hips, UP * (self.drop * self.footing));
        for (leg, (goal, flat, _)) in rig.legs.iter().zip(goals) {
            reach(skeleton, pose, model, leg, goal, Some(flat), rig.front, Limits::LEG);
        }
    }

    fn watch(&mut self, skeleton: &Skeleton, rig: &Rig, dt: f32, turn: Turn, pose: &mut [Place], model: &mut [Place]) {
        let toward = |at: &mut f32, on: bool| *at = (*at + if on { dt * 4.0 } else { -dt * 4.0 }).clamp(0.0, 1.0);
        toward(&mut self.looking.1, self.look.is_some());
        if let Some(target) = self.look {
            self.looking.0 = target;
        }
        if let Some(head) = rig.head.filter(|_| self.looking.1 > 0.0) {
            let target = turn.undo(self.looking.0 - self.at);
            let chain = [(rig.chest, 0.25, 25.0), (rig.neck, 0.4, 30.0), (Some(head), 1.0, 40.0)];
            let chain: [(usize, f32, f32); 3] = chain.map(|(bone, part, most)| (bone.unwrap_or(head), if bone.is_some() { part } else { 0.0 }, most));
            look(skeleton, pose, model, &chain, rig.front, target, ease(self.looking.1));
        }
        for ((arm, hand), holding) in rig.arms.iter().zip(self.hands).zip(&mut self.holding) {
            toward(&mut holding.1, hand.is_some());
            if let Some(target) = hand {
                holding.0 = target;
            }
            if holding.1 > 0.0 {
                let target = model[arm.end].at.mix(turn.undo(holding.0 - self.at), ease(holding.1));
                reach(skeleton, pose, model, arm, target, None, -UP - rig.front, Limits::ARM);
            }
        }
    }
}
