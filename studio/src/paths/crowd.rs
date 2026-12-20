//! Crowds: many who go somewhere, out of each other's way. Each looks ahead and turns aside for those it would meet; those who touch are
//! moved apart, and nobody is ever moved into a wall. A way through too narrow for two is gone through from one side at a time.
use super::{find::{Paths, Point, NO_LINK}, Map, Node};
use crate::physics::{math::{v, V}, pool, World};
use std::{cmp::Ordering, collections::BTreeMap};

pub const NOBODY: u32 = u32::MAX;
/// As many sent to one place together share a field.
const SHARED: usize = 8;
/// How far ahead, in seconds, one turns aside for others.
const AHEAD: f32 = 1.5;
const SEES: f32 = 3.0;
/// How far off one sees that a way is narrow.
const LOOKS: f32 = 2.5;
/// As many go through a narrow way before those on the other side have their turn.
const TURN: u32 = 12;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum State {
    Idle,
    /// Waits to be told the way.
    Thinking,
    Going,
    /// Waits for its turn at a narrow way.
    Queueing,
    /// On a link.
    Crossing,
    Arrived,
    /// There is no way; it is as near as it gets.
    Lost,
}

#[derive(Clone, Copy)]
struct Cross {
    from: V,
    to: V,
    part: f32,
    link: u32,
}

#[derive(Clone)]
pub struct Agent {
    /// Its feet.
    pub at: V,
    pub velocity: V,
    pub state: State,
    pub speed: f32,
    pub goal: V,
    pub size: u32,
    /// The walker in the physics that it moves.
    pub walker: u32,
    pub cross: u32,
    radius: f32,
    node: Node,
    way: Vec<Point>,
    step: usize,
    whole: bool,
    ticket: u32,
    field: u32,
    crossing: Option<Cross>,
    gate: Option<u32>,
    slow: f32,
    /// How far the physics moved it in the last step.
    moved: V,
    alive: bool,
}

/// A narrow way: its middle, the side it is open to, and those let in.
#[derive(Clone)]
struct Gate {
    middle: V,
    side: V,
    inside: u32,
    passed: u32,
    others: bool,
}

#[derive(Clone, Default)]
pub struct Crowd {
    /// How many places all searches together may look at in one step.
    pub budget: usize,
    agents: Vec<Agent>,
    gates: Vec<Gate>,
    /// The gate each looked-at floor belongs to, by size and floor.
    narrow: BTreeMap<(u32, Node), Option<u32>>,
    seen: u32,
    tick: u32,
    arrived: Vec<u32>,
}

/// What one wants to do in this step.
struct Wish {
    velocity: V,
    step: usize,
    way: Option<Vec<Point>>,
    cross: Option<Cross>,
    end: bool,
    ask: bool,
}

fn flat(a: V) -> V {
    v(a.x, 0.0, a.z)
}
fn shorter(a: V, most: f32) -> V {
    let len = a.len();
    if len > most { a * (most / len) } else { a }
}

impl Agent {
    fn moves(&self) -> bool {
        self.alive && self.state != State::Crossing
    }
    /// Who gives way to whom: those who go through a narrow way to nobody, those with nowhere to go to all others.
    fn rank(&self) -> u32 {
        match self.state {
            _ if self.gate.is_some() => 2,
            State::Going | State::Queueing => 1,
            _ => 0,
        }
    }
}

impl Crowd {
    pub fn new() -> Crowd {
        Crowd { budget: 20_000, ..Crowd::default() }
    }

    /// A new one of a size, at the nearest place it fits; None if there is none near. Never the number of another.
    pub fn add(&mut self, paths: &mut Paths, size: u32, at: V, speed: f32) -> Option<u32> {
        paths.map.fresh();
        let radius = paths.map.size(size)?.radius;
        let node = paths.map.nearest(size as usize, at, 2.0)?;
        let same = paths.map.floor_at(size as usize, at) == Some(node);
        let at = if same { V { y: paths.map.height(size as usize, node, at), ..at } } else { paths.map.place(node) };
        let at = paths.map.press(size as usize, node, at);
        self.agents.push(Agent {
            at, velocity: V::ZERO, state: State::Idle, speed, goal: at, size, walker: NOBODY, cross: NO_LINK, radius, node, way: Vec::new(), step: 0,
            whole: true, ticket: 0, field: NOBODY, crossing: None, gate: None, slow: 0.0, moved: V::ZERO, alive: true,
        });
        Some(self.agents.len() as u32 - 1)
    }

    pub fn remove(&mut self, paths: &mut Paths, id: u32) {
        self.stop(paths, id);
        if let Some(agent) = self.agents.get_mut(id as usize) {
            agent.alive = false;
        }
    }

    pub fn agent(&self, id: u32) -> Option<&Agent> {
        self.agents.get(id as usize).filter(|agent| agent.alive)
    }
    pub fn agent_mut(&mut self, id: u32) -> Option<&mut Agent> {
        self.agents.get_mut(id as usize).filter(|agent| agent.alive)
    }
    pub fn count(&self) -> usize {
        self.agents.len()
    }
    /// Those who arrived, or found there is no way, in the last step.
    pub fn arrived(&self) -> &[u32] {
        &self.arrived
    }

    pub fn stop(&mut self, paths: &mut Paths, id: u32) {
        let Some(agent) = self.agents.get_mut(id as usize).filter(|agent| agent.alive) else { return };
        paths.forget(agent.ticket);
        paths.drop_field(agent.field);
        (agent.ticket, agent.field, agent.slow) = (0, NOBODY, 0.0);
        agent.way.clear();
        if agent.crossing.is_none() {
            agent.state = State::Idle;
        }
        self.leave_gate(id as usize);
    }

    /// Sends some to a place. Many at once share one field.
    pub fn go(&mut self, paths: &mut Paths, ids: &[u32], goal: V) {
        let mut sizes: BTreeMap<u32, usize> = BTreeMap::new();
        ids.iter().filter_map(|id| self.agent(*id)).for_each(|agent| *sizes.entry(agent.size).or_default() += 1);
        for &id in ids {
            let Some(agent) = self.agent(id) else { continue };
            let size = agent.size;
            // the new field first: the old may be the same
            let field = if sizes[&size] >= SHARED { paths.field(size, goal) } else { NOBODY };
            self.stop(paths, id);
            let agent = &mut self.agents[id as usize];
            (agent.goal, agent.field, agent.whole, agent.step) = (goal, field, true, 0);
            if agent.crossing.is_none() {
                agent.state = State::Thinking;
            }
            if field == NOBODY {
                agent.ticket = paths.ask(size, agent.at, goal);
            }
        }
    }

    fn leave_gate(&mut self, i: usize) {
        if let Some(gate) = self.agents[i].gate.take() {
            let gate = &mut self.gates[gate as usize];
            gate.inside = gate.inside.saturating_sub(1);
        }
    }

    /// One number for where all are, to compare two machines.
    pub fn hash(&self) -> u64 {
        let agents = self.agents.iter().filter(|agent| agent.alive);
        let numbers = agents.flat_map(|agent| [agent.at.x, agent.at.y, agent.at.z, agent.velocity.x, agent.velocity.z]);
        crate::hash(numbers.map(|x| u64::from(x.to_bits())))
    }

    /// Goes on for so many seconds, once a frame. With physics, call it before the physics' own step: it moves the walkers.
    pub fn step(&mut self, paths: &mut Paths, mut world: Option<&mut World>, dt: f32) {
        if dt <= 0.0 {
            return;
        }
        self.tick = self.tick.wrapping_add(1);
        self.arrived.clear();
        paths.work(self.budget);
        self.look(paths, world.as_deref());
        let threads = if self.agents.len() < 64 { 1 } else { paths.threads() };
        let map = &paths.map;
        let every = self.agents.len();

        let wishes = pool::gather(every, threads, |part| part.map(|i| self.wish(paths, i, dt)).collect::<Vec<_>>());
        let mut want: Vec<V> = wishes.iter().map(|wish| wish.velocity).collect();
        for (i, wish) in wishes.into_iter().enumerate() {
            self.obey(i, wish, &mut want[i]);
        }
        self.queue(map, &mut want);
        for agent in self.agents.iter_mut().filter(|agent| agent.ask_again()) {
            agent.slow = 0.0;
            if agent.ticket == 0 && agent.field == NOBODY {
                agent.ticket = paths.ask(agent.size, agent.at, agent.goal);
            }
        }

        let map = &paths.map;
        let near = Near::new(&self.agents);
        let mut at = pool::gather(every, threads, |part| part.map(|i| {
            let agent = &self.agents[i];
            let go = self.turn(&near, &want, i, dt);
            agent.at + shorter(go * dt, agent.radius)
        }).collect());
        for _ in 0..4 {
            at = pool::gather(every, threads, |part| part.map(|i| self.apart(map, &near, &at, i)).collect::<Vec<_>>());
        }
        let stood = pool::gather(every, threads, |part| part.map(|i| self.stand(map, i, at[i])).collect::<Vec<_>>());

        for (i, (node, at)) in stood.into_iter().enumerate() {
            let agent = &mut self.agents[i];
            if !agent.alive {
                continue;
            }
            if let Some(cross) = &mut agent.crossing {
                let way = cross.to - cross.from;
                cross.part += agent.speed * dt / way.len().max(0.1);
                let on_walker = world.as_deref_mut().filter(|world| world.body(agent.walker).is_some());
                let climbs = map.link(cross.link).is_some_and(|link| link.kind != 0);
                let there = match on_walker {
                    Some(world) => {
                        let flat_way = flat(way);
                        let seconds = (way.len() / agent.speed.max(0.1)).max(0.4);
                        let first = cross.part <= agent.speed * dt / way.len().max(0.1) + 1e-6;
                        let left = cross.to - agent.at;
                        if climbs {
                            let up = if left.y > 0.05 { v(0.0, 1.0, 0.0) } else { left.unit() };
                            if let Some(mut body) = world.change(agent.walker) {
                                body.velocity = up * agent.speed;
                            }
                        } else {
                            let jump = if first { way.y / seconds - world.gravity.y * seconds * 0.5 } else { 0.0 };
                            world.walk(agent.walker, flat_way * (1.0 / seconds), jump);
                        }
                        (flat(left).len() < agent.radius + 0.1 && left.y.abs() < 0.4) || cross.part > 6.0
                    }
                    None => {
                        let t = cross.part.min(1.0);
                        let arc = if climbs { 0.0 } else { 4.0 * t * (1.0 - t) * (0.3 + 0.2 * flat(way).len()).min(1.5) };
                        agent.at = cross.from + way * t + v(0.0, arc, 0.0);
                        agent.velocity = way.unit() * agent.speed;
                        t >= 1.0
                    }
                };
                if there {
                    if let Some(node) = map.floor_at(agent.size as usize, agent.at).or_else(|| map.nearest(agent.size as usize, agent.at, 1.0)) {
                        agent.node = node;
                    }
                    agent.crossing = None;
                    agent.cross = NO_LINK;
                    agent.state = if agent.way.is_empty() && agent.field == NOBODY && agent.ticket == 0 { State::Idle } else { State::Going };
                }
                continue;
            }
            let went = (at - agent.at) * (1.0 / dt);
            let mut made = flat(went);
            let walks = world.as_deref_mut().filter(|world| world.body(agent.walker).is_some());
            if let Some(world) = walks {
                agent.velocity = shorter(flat(went), agent.speed * 1.5);
                world.walk(agent.walker, agent.velocity, 0.0);
                made = flat(agent.moved) * (1.0 / dt);
            } else {
                agent.velocity = shorter(flat(went), agent.speed * 1.5);
                agent.at = at;
                agent.node = node;
            }
            let wanted = flat(want[i]);
            let slow = agent.state == State::Going && made.dot(wanted) < 0.2 * wanted.len2();
            agent.slow = if slow { agent.slow + dt } else { (agent.slow - dt * 2.0).max(0.0) };
        }
        self.settle(&near);
    }

    /// What changed since the last step: the map, answers, and where the physics moved them.
    fn look(&mut self, paths: &mut Paths, world: Option<&World>) {
        let changed = self.seen != paths.map.version;
        if changed {
            self.seen = paths.map.version;
            self.narrow.clear();
            self.gates.clear();
            self.agents.iter_mut().for_each(|agent| agent.gate = None);
        }
        for agent in self.agents.iter_mut().filter(|agent| agent.alive) {
            let s = agent.size as usize;
            if let Some(body) = world.and_then(|world| world.body(agent.walker)) {
                let half = if let crate::physics::touch::Shape::Capsule(r, half) = body.shape { r + half } else { 0.0 };
                let at = body.at - v(0.0, half, 0.0);
                agent.moved = at - agent.at;
                agent.at = at;
                if let Some(node) = paths.map.follow(s, agent.node, agent.at).or_else(|| paths.map.floor_at(s, agent.at)) {
                    agent.node = node;
                }
            }
            if changed && agent.crossing.is_none() {
                if let Some(node) = paths.map.floor_at(s, agent.at) {
                    agent.node = node;
                } else if let Some(node) = paths.map.nearest(s, agent.at, 3.0) {
                    // a wall was built where it stood: beside it, then
                    (agent.node, agent.at) = (node, paths.map.place(node));
                }
                let goes = matches!(agent.state, State::Going | State::Queueing | State::Thinking | State::Lost);
                if goes && agent.field != NOBODY {
                    agent.way.clear();
                    agent.state = if agent.state == State::Lost { State::Thinking } else { agent.state };
                } else if goes && agent.ticket == 0 {
                    agent.ticket = paths.ask(agent.size, agent.at, agent.goal);
                }
            }
            if agent.ticket != 0 {
                if let Some(route) = paths.take(agent.ticket) {
                    agent.ticket = 0;
                    (agent.way, agent.step, agent.whole) = (route.points, 0, route.whole);
                    if agent.crossing.is_none() {
                        agent.state = State::Going;
                    }
                }
            }
        }
    }

    fn wish(&self, paths: &Paths, i: usize, dt: f32) -> Wish {
        let agent = &self.agents[i];
        let mut wish = Wish { velocity: V::ZERO, step: agent.step, way: None, cross: None, end: false, ask: false };
        let going = matches!(agent.state, State::Going | State::Queueing) || (agent.state == State::Thinking && agent.field != NOBODY);
        if !agent.alive || !going {
            return wish;
        }
        let (map, s) = (&paths.map, agent.size as usize);
        let near = |p: V, far: f32| flat(p - agent.at).len2() < far * far;
        let turn = self.tick.wrapping_add(i as u32);
        if agent.field != NOBODY {
            let old = agent.way.get(agent.step);
            let due = old.is_none_or(|point| near(point.at, agent.radius.max(0.3))) && agent.step + 1 >= agent.way.len();
            if due || turn.is_multiple_of(8) {
                match paths.lead(agent.field, agent.node, agent.at) {
                    Some(way) => {
                        (wish.way, wish.step) = (Some(way), 0);
                    }
                    None if agent.way.is_empty() => return wish,
                    None => {}
                }
            }
        }
        let way = wish.way.as_ref().unwrap_or(&agent.way);
        let Some(mut point) = way.get(wish.step).copied() else {
            wish.end = wish.way.is_some() || agent.field == NOBODY;
            return wish;
        };
        // on to the next corner once it is in sight
        while let Some(next) = way.get(wish.step + 1) {
            if next.link != NO_LINK {
                if near(point.at, agent.radius.max(0.3)) {
                    wish.cross = Some(Cross { from: agent.at, to: next.at, part: 0.0, link: next.link });
                    wish.step += 1;
                    return wish;
                }
                break;
            }
            let there = near(point.at, 0.1) || (near(point.at, SEES) && turn.is_multiple_of(4) && map.line(s, agent.node, agent.at, next.at).is_some());
            if !there {
                break;
            }
            wish.step += 1;
            point = *next;
        }
        if agent.field == NOBODY && turn.is_multiple_of(32) && map.line(s, agent.node, agent.at, point.at).is_none() {
            wish.ask = agent.slow > 0.5;
        }
        let to = flat(point.at - agent.at);
        let far = to.len();
        let last = wish.step + 1 == way.len() && (agent.field == NOBODY || flat(point.at - agent.goal).len2() < 1e-4);
        wish.end = last && far < (agent.radius * 0.4).max(0.05);
        let speed = if last { agent.speed.min(far / (4.0 * dt).max(0.15)) } else { agent.speed };
        wish.velocity = to.unit() * speed;
        wish
    }

    fn obey(&mut self, i: usize, wish: Wish, want: &mut V) {
        let agent = &mut self.agents[i];
        if let Some(way) = wish.way {
            // a field's way, with none of its own: there is no way
            (agent.whole, agent.way) = (!way.is_empty(), way);
            if agent.state == State::Thinking {
                agent.state = State::Going;
            }
        }
        agent.step = wish.step;
        if wish.ask {
            agent.slow = f32::MAX;
        }
        if let Some(cross) = wish.cross {
            (agent.crossing, agent.cross, agent.state) = (Some(cross), cross.link, State::Crossing);
            *want = V::ZERO;
            self.leave_gate(i);
        } else if wish.end && agent.ticket == 0 {
            agent.state = if agent.whole { State::Arrived } else { State::Lost };
            agent.slow = 0.0;
            *want = V::ZERO;
            self.arrived.push(i as u32);
            self.leave_gate(i);
        }
    }

    /// Who may go through narrow ways, and who waits.
    fn queue(&mut self, map: &Map, want: &mut [V]) {
        for (i, want) in want.iter_mut().enumerate() {
            let agent = &self.agents[i];
            if !agent.alive || !matches!(agent.state, State::Going | State::Queueing) {
                if agent.gate.is_some() {
                    self.leave_gate(i);
                }
                continue;
            }
            let (s, node, at, radius, mine) = (agent.size, agent.node, agent.at, agent.radius, agent.gate);
            let way = want.unit();
            let mut gate = self.gate(map, s, node);
            let (mut n, mut ahead) = (node, at);
            for _ in 0..(LOOKS / radius) as usize {
                if gate.is_some() {
                    break;
                }
                ahead += way * radius;
                let Some(next) = map.follow(s as usize, n, ahead) else { break };
                n = next;
                gate = self.gate(map, s, n);
            }
            // one who came through keeps its right of way until it is clear of those who wait
            if mine.is_some_and(|id| gate.is_some_and(|gate| gate != id) || (gate.is_none() && (at - self.gates[id as usize].middle).len2() > LOOKS * LOOKS)) {
                self.leave_gate(i);
            }
            let mut waits = None;
            if let Some(id) = gate.filter(|id| Some(*id) != mine) {
                let gate = &mut self.gates[id as usize];
                let side = flat(at - gate.middle).unit();
                let within = self.narrow.get(&(s, node)).copied().flatten() == Some(id);
                if gate.inside == 0 && !(gate.others && side.dot(gate.side) > 0.0 && gate.passed >= TURN) {
                    (gate.side, gate.passed, gate.others) = (side, 0, false);
                }
                let same = side.dot(gate.side) > 0.0;
                if within || (same && !(gate.others && gate.passed >= TURN)) {
                    gate.inside += 1;
                    gate.passed += 1;
                    self.agents[i].gate = Some(id);
                } else {
                    gate.others |= !same;
                    waits = Some(gate.middle);
                }
            }
            self.agents[i].state = if waits.is_some() { State::Queueing } else { State::Going };
            if let Some(middle) = waits {
                // out of the way of those who come through
                *want = flat(at - middle).unit() * (self.agents[i].speed * 0.3);
            }
        }
        // a gate whose other side no longer waits forgets it
        if self.tick.is_multiple_of(60) {
            self.gates.iter_mut().filter(|gate| gate.inside == 0).for_each(|gate| gate.others = false);
        }
    }

    /// The narrow way a floor is in.
    fn gate(&mut self, map: &Map, s: u32, n: Node) -> Option<u32> {
        if let Some(known) = self.narrow.get(&(s, n)) {
            return *known;
        }
        if !map.narrow(s as usize, n) {
            self.narrow.insert((s, n), None);
            return None;
        }
        let id = self.gates.len() as u32;
        let mut all = vec![n];
        self.narrow.insert((s, n), Some(id));
        let mut i = 0;
        while i < all.len() && all.len() < 400 {
            for (dx, dz) in [(1, 0), (-1, 0), (0, 1), (0, -1)] {
                let next = map.next(&map.sizes[s as usize].size, all[i], dx, dz);
                if let Some(next) = next.filter(|&next| !matches!(self.narrow.get(&(s, next)), Some(Some(_))) && map.narrow(s as usize, next)) {
                    self.narrow.insert((s, next), Some(id));
                    all.push(next);
                }
            }
            i += 1;
        }
        let middle = all.iter().fold(V::ZERO, |sum, n| sum + map.place(*n)) * (1.0 / all.len() as f32);
        self.gates.push(Gate { middle, side: V::ZERO, inside: 0, passed: 0, others: false });
        Some(id)
    }

    /// The velocity one takes: the one it wants, turned aside for those it would meet.
    fn turn(&self, near: &Near, want: &[V], i: usize, dt: f32) -> V {
        let agent = &self.agents[i];
        if !agent.moves() {
            return V::ZERO;
        }
        let mut aside = V::ZERO;
        let wish = want[i];
        let speed = wish.len();
        // where all go to the same place they push in; stepping aside there, they would go round it for ever
        let comes = |other: &Agent| (other.goal - agent.goal).len2() < 1e-6 && flat(agent.goal - agent.at).len2() < SEES * SEES;
        if speed > 0.1 {
            let ahead = wish * (1.0 / speed);
            let right = v(-ahead.z, 0.0, ahead.x);
            near.each(agent.at, SEES, |j| {
                let other = &self.agents[j];
                let d = flat(other.at - agent.at);
                let both = agent.radius + other.radius;
                let c = d.len2() - both * both;
                if j == i || c <= 0.0 || d.len2() > SEES * SEES || comes(other) || (other.at.y - agent.at.y).abs() > 1.5 {
                    return;
                }
                let w = wish - flat(other.velocity);
                let (a, b) = (w.len2(), d.dot(w));
                let root = b * b - a * c;
                if b <= 0.0 || root <= 0.0 {
                    return;
                }
                let t = (b - root.sqrt()) / a;
                if t < AHEAD {
                    let force = speed * (1.0 - t / AHEAD) * (1.0 - t / AHEAD);
                    let meets = (d - w * t).unit();
                    let side = right.dot(meets);
                    // past it on the side that is nearer; head on, on the right
                    aside += right * (if side > 0.2 { -force } else { force }) - ahead * (force * 0.2 * ahead.dot(meets).max(0.0));
                }
            });
        }
        let aim = shorter(wish + shorter(aside, speed * 0.8), agent.speed);
        agent.velocity + shorter(aim - agent.velocity, agent.speed.max(1.0) * 10.0 * dt)
    }

    /// Where one is after those who touch it push it a part of the way off.
    fn apart(&self, map: &Map, near: &Near, at: &[V], i: usize) -> V {
        let agent = &self.agents[i];
        if !agent.moves() {
            return at[i];
        }
        let (mut push, mut count) = (V::ZERO, 0.0);
        let reach = agent.radius + near.widest;
        near.each(agent.at, agent.radius * 2.0 + near.widest * 2.0, |j| {
            let d = flat(at[i] - at[j]);
            // Most candidates miss. Check the compact positions before loading an agent.
            if j == i || d.len2() > reach * reach { return; }
            let other = &self.agents[j];
            let both = agent.radius + other.radius;
            let far = d.len();
            if !other.moves() || far >= both || (other.at.y - agent.at.y).abs() > 1.5 {
                return;
            }
            let share = match agent.rank().cmp(&other.rank()) {
                Ordering::Less => 0.85,
                Ordering::Greater => 0.15,
                Ordering::Equal => 0.5,
            };
            let way = if far > 1e-5 { d * (1.0 / far) } else { v(if i < j { 1.0 } else { -1.0 }, 0.0, 0.0) };
            push += way * ((both - far) * share);
            count += 1.0;
        });
        if count == 0.0 {
            return at[i];
        }
        let to = at[i] + shorter(push * (1.4 / (count + 0.4)), agent.radius * 0.5);
        map.follow(agent.size as usize, agent.node, to).map_or(at[i], |node| map.press(agent.size as usize, node, to))
    }

    /// Where one may stand: the place it was moved to, or as much of it as the walls allow.
    fn stand(&self, map: &Map, i: usize, to: V) -> (Node, V) {
        let agent = &self.agents[i];
        let s = agent.size as usize;
        let still = (agent.node, agent.at);
        if !agent.moves() {
            return still;
        }
        let sized = &map.sizes[s];
        // no nearer to a wall than its edge, or, if a wall was built over it, than it was
        let least = map.gap(sized, agent.node, agent.at).min(agent.radius) - 1e-4;
        let good = |p: V| -> Option<(Node, V)> {
            let node = map.follow(s, agent.node, p)?;
            (sized.open[node as usize] == 2 || map.gap(sized, node, p) >= least).then(|| (node, V { y: map.height(s, node, p), ..p }))
        };
        let press = |p: V| map.follow(s, agent.node, p).map_or(p, |node| map.press(s, node, p));
        let to = press(to);
        good(to).or_else(|| good(press(to))).or_else(|| good(V { x: to.x, ..agent.at })).or_else(|| good(V { z: to.z, ..agent.at })).unwrap_or(still)
    }

    /// Those who are held up by others who have arrived at the same place have arrived too.
    fn settle(&mut self, near: &Near) {
        for i in 0..self.agents.len() {
            let agent = &self.agents[i];
            if !agent.alive || agent.state != State::Going || agent.slow < 0.3 || agent.ticket != 0 {
                continue;
            }
            let mut done = false;
            near.each(agent.at, agent.radius + near.widest + 0.5, |j| {
                let other = &self.agents[j];
                let touch = agent.radius + other.radius + 0.1;
                done |= other.alive && other.state == State::Arrived && (other.goal - agent.goal).len2() < 1e-6 && (other.at - agent.at).len2() < touch * touch;
            });
            if done {
                self.agents[i].state = State::Arrived;
                self.arrived.push(i as u32);
                self.leave_gate(i);
            }
        }
    }
}

impl Agent {
    fn ask_again(&self) -> bool {
        self.alive && self.slow > 1e6
    }
}

/// Sorted by column, row, then agent. That order also fixes the order of floating point sums.
struct Near {
    squares: Vec<(i32, i32, u32)>,
    widest: f32,
    grid: Option<Grid>,
}

/// On compact maps, adjacent offsets delimit a cell's agents in the sorted array.
struct Grid {
    low: (i32, i32),
    high: (i32, i32),
    rows: usize,
    starts: Vec<usize>,
}

impl Grid {
    fn new(squares: &[(i32, i32, u32)]) -> Option<Grid> {
        let x0 = squares.first()?.0;
        let x1 = squares.last()?.0;
        let z0 = squares.iter().map(|p| p.1).min()?;
        let z1 = squares.iter().map(|p| p.1).max()?;
        let columns = (x1.abs_diff(x0) as usize).checked_add(1)?;
        let rows = (z1.abs_diff(z0) as usize).checked_add(1)?;
        let count = columns.checked_mul(rows)?;
        if count > squares.len() { return None; }
        let mut starts = Vec::with_capacity(count + 1);
        for (i, &(x, z, _)) in squares.iter().enumerate() {
            let index = x.abs_diff(x0) as usize * rows + z.abs_diff(z0) as usize;
            if starts.len() <= index { starts.resize(index + 1, i); }
        }
        // The last column can end before the highest occupied row.
        starts.resize(count + 1, squares.len());
        Some(Grid { low: (x0, z0), high: (x1, z1), rows, starts })
    }
}

fn cell(x: f32) -> i32 {
    (x / SEES).floor() as i32
}

impl Near {
    fn new(agents: &[Agent]) -> Near {
        let mut squares = Vec::with_capacity(agents.len());
        let mut widest = 0.0_f32;
        for (i, agent) in agents.iter().enumerate() {
            widest = widest.max(agent.radius);
            if agent.alive {
                squares.push((cell(agent.at.x), cell(agent.at.z), i as u32));
            }
        }
        squares.sort_unstable();
        Near { grid: Grid::new(&squares), squares, widest }
    }

    /// One lookup per column. All matching rows are contiguous, including ties.
    fn each(&self, at: V, far: f32, mut call: impl FnMut(usize)) {
        let (x0, x1) = (cell(at.x - far), cell(at.x + far));
        let (z0, z1) = (cell(at.z - far), cell(at.z + far));
        if let Some(grid) = &self.grid {
            let (low, high) = (z0.max(grid.low.1), z1.min(grid.high.1));
            if low > high { return; }
            for x in x0.max(grid.low.0)..=x1.min(grid.high.0) {
                let column = x.abs_diff(grid.low.0) as usize * grid.rows;
                let start = grid.starts[column + low.abs_diff(grid.low.1) as usize];
                let end = grid.starts[column + high.abs_diff(grid.low.1) as usize + 1];
                for &(_, _, id) in &self.squares[start..end] { call(id as usize); }
            }
            return;
        }
        if x1.abs_diff(x0) as usize > self.squares.len() {
            for &(x, z, id) in &self.squares {
                if (x0..=x1).contains(&x) && (z0..=z1).contains(&z) { call(id as usize); }
            }
            return;
        }
        let mut rest = self.squares.as_slice();
        for x in x0..=x1 {
            let start = rest.partition_point(|&(col, row, _)| (col, row) < (x, z0));
            rest = &rest[start..];
            if rest.is_empty() { break; }
            for &(col, row, id) in rest {
                if col != x || row > z1 { break; }
                call(id as usize);
            }
        }
    }
}

#[test]
fn columns_keep_rows_and_ties_in_order() {
    let near = Near { grid: None, squares: vec![(-2, 0, 7), (-1, -1, 4), (-1, -1, 8), (-1, 2, 1), (1, -1, 5), (1, 1, 2)], widest: 0.5 };
    let ids = |x, z, far| {
        let mut found = Vec::new();
        near.each(v(x, 0.0, z), far, |id| found.push(id));
        found
    };
    assert_eq!(ids(0.0, 0.0, 3.0), [4, 8, 5, 2]);
    assert_eq!(ids(-3.0, -3.0, 0.0), [4, 8]);
    assert!(ids(-3.01, -3.0, 0.0).is_empty());
    assert_eq!(ids(0.0, 0.0, 1e20), [7, 4, 8, 1, 5, 2]);
}

#[test]
fn dense_and_sparse_queries_visit_the_same_neighbors() {
    // Repeated cells, an empty column, negative coordinates and empty rows after the last agent.
    let mut squares = Vec::new();
    for x in [-2, 0, 1] {
        for z in -2..=if x == 1 { -1 } else { 2 } {
            for _ in 0..3 {
                squares.push((x, z, squares.len() as u32));
            }
        }
    }
    let dense = Near { grid: Grid::new(&squares), squares: squares.clone(), widest: 0.5 };
    assert!(dense.grid.is_some());
    let sparse = Near { grid: None, squares, widest: 0.5 };
    for x in -12..=12 {
        for z in -12..=12 {
            for far in [0.0, 0.5, SEES, 5.5, 1e20] {
                let ids = |near: &Near| {
                    let mut found = Vec::new();
                    near.each(v(x as f32, 0.0, z as f32), far, |id| found.push(id));
                    found
                };
                assert_eq!(ids(&dense), ids(&sparse));
            }
        }
    }
    assert!(Grid::new(&[]).is_none());
    assert!(Grid::new(&[(i32::MIN, i32::MIN, 0), (i32::MAX, i32::MAX, 1)]).is_none());
}
