//! Command Engine's game AI. A mind has a behaviour tree, read from text; facts, which the game and its senses tell it; eyes and ears;
//! and a trace of why it did what it did. The same calls give the same on every machine, with any number of threads.
mod c;
pub mod tree;
mod words;

use crate::physics::pool;
use crate::vector::single::V;
use std::collections::BTreeMap;
use std::fmt::Write;
use tree::{Is, Kind, Tree, Word};

/// A mind looks about once in so many steps, not all in the same one.
const LOOKS: u32 = 6;
/// What failed is not tried again for so many seconds, if there is something else to do.
const REST: f64 = 1.0;
/// What it keeps of its trace.
const KEPT: usize = 64;

#[derive(Clone, Debug, PartialEq)]
pub enum Value {
    No,
    Number(f64),
    Text(String),
    Place(V),
}

impl Value {
    pub fn yes(&self) -> bool {
        !matches!(self, Value::No) && *self != Value::Number(0.0)
    }
}

impl std::fmt::Display for Value {
    fn fmt(&self, out: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            Value::No => write!(out, "no"),
            Value::Number(n) => write!(out, "{}", (n * 100.0).round() / 100.0),
            Value::Text(text) => write!(out, "\"{text}\""),
            Value::Place(p) => write!(out, "({:.1}, {:.1}, {:.1})", p.x, p.y, p.z),
        }
    }
}

#[derive(Clone, Copy, PartialEq)]
enum Answer {
    Yes,
    No,
    /// No, for something was tried and could not be done.
    Failed,
    /// It goes on.
    On,
}

/// What a mind's tree has going.
#[derive(Clone, Copy, Default)]
struct Going {
    /// The last step in which it was come to; if that was not the one before, it begins anew.
    step: u32,
    part: usize,
    time: f64,
    lucky: bool,
    /// When it may again.
    again: f64,
    /// When it may again, after it failed.
    retry: f64,
}

/// What the mind does now.
#[derive(Clone, Debug, PartialEq)]
pub struct Act {
    pub name: String,
    pub with: Vec<(String, Value)>,
    part: usize,
    result: Option<bool>,
}

/// How a thing sees and hears. `cos`: of half the angle it sees.
#[derive(Clone, Debug, Default)]
pub struct Senses {
    pub sight: f32,
    pub cos: f32,
    pub hearing: f32,
    /// The kinds it looks out for; none: all.
    pub kinds: Vec<String>,
}

/// Something to be seen; with a tree it is a mind.
#[derive(Clone)]
pub struct Thing {
    pub at: V,
    pub facing: V,
    pub kind: String,
    /// Its body in the physics, which is not in the way of its own eyes.
    pub body: u32,
    pub senses: Senses,
    facts: BTreeMap<String, Value>,
    tree: Option<usize>,
    going: Vec<Going>,
    act: Option<Act>,
    luck: u64,
    trace: Vec<String>,
    why: Vec<String>,
    seen: f64,
    heard: f64,
    alive: bool,
}

#[derive(Clone)]
struct Noise {
    at: V,
    far: f32,
    kind: String,
    by: u32,
}

/// Whether one thing can see another: from where, to where, and their bodies.
pub type Sees<'a> = &'a (dyn Fn(V, V, u32, u32) -> bool + Sync);

#[derive(Clone, Default)]
pub struct Minds {
    pub most_threads: usize,
    trees: Vec<Tree>,
    things: Vec<Thing>,
    noises: Vec<Noise>,
    started: Vec<u32>,
    step: u32,
    time: f64,
}

impl Minds {
    pub fn new() -> Minds {
        Minds::default()
    }

    /// Reads trees from text; those by names it knows take the old ones' place, and their minds begin anew.
    pub fn read(&mut self, text: &str) -> Result<(), String> {
        for tree in tree::read(text)? {
            match self.trees.iter().position(|old| old.name == tree.name) {
                Some(i) => {
                    for thing in self.things.iter_mut().filter(|thing| thing.tree == Some(i)) {
                        thing.going = vec![Going::default(); tree.parts.len()];
                        thing.act = None;
                    }
                    self.trees[i] = tree;
                }
                None => self.trees.push(tree),
            }
        }
        Ok(())
    }

    /// A new mind; None if there is no tree of that name. Returns its number, never used again for another.
    pub fn add(&mut self, tree: &str, kind: &str, at: V) -> Option<u32> {
        let tree = self.trees.iter().position(|known| known.name == tree)?;
        let id = self.add_thing(kind, at);
        let thing = &mut self.things[id as usize];
        thing.tree = Some(tree);
        thing.going = vec![Going::default(); self.trees[tree].parts.len()];
        Some(id)
    }

    /// Something with no mind that minds may see.
    pub fn add_thing(&mut self, kind: &str, at: V) -> u32 {
        let id = self.things.len() as u32;
        self.things.push(Thing {
            at, facing: V { z: -1.0, ..V::ZERO }, kind: kind.to_string(), body: u32::MAX, senses: Senses::default(), facts: BTreeMap::new(), tree: None,
            going: Vec::new(), act: None, luck: u64::from(id).wrapping_add(1).wrapping_mul(0x9e37_79b9_7f4a_7c15), trace: Vec::new(), why: Vec::new(),
            seen: -1.0, heard: -1.0, alive: true,
        });
        id
    }

    pub fn remove(&mut self, id: u32) {
        if let Some(thing) = self.change(id) {
            thing.alive = false;
        }
    }

    pub fn thing(&self, id: u32) -> Option<&Thing> {
        self.things.get(id as usize).filter(|thing| thing.alive)
    }
    pub fn change(&mut self, id: u32) -> Option<&mut Thing> {
        self.things.get_mut(id as usize).filter(|thing| thing.alive)
    }

    pub fn set(&mut self, id: u32, fact: &str, value: Value) {
        if let Some(thing) = self.change(id) {
            thing.facts.insert(fact.to_string(), value);
        }
    }
    pub fn get(&self, id: u32, fact: &str) -> Value {
        self.thing(id).and_then(|thing| thing.facts.get(fact)).cloned().unwrap_or(Value::No)
    }

    /// What a mind does.
    pub fn act(&self, id: u32) -> Option<&Act> {
        self.thing(id)?.act.as_ref()
    }
    /// The minds that began to do something else, or to do nothing, in the last step.
    pub fn started(&self) -> &[u32] {
        &self.started
    }
    /// The game did what the mind wanted, or could not.
    pub fn finish(&mut self, id: u32, worked: bool) {
        if let Some(act) = self.change(id).and_then(|thing| thing.act.as_mut()) {
            act.result = Some(worked);
        }
    }

    /// A noise that those within so far hear, if they hear so far.
    pub fn noise(&mut self, at: V, far: f32, kind: &str, by: u32) {
        self.noises.push(Noise { at, far, kind: kind.to_string(), by });
    }

    /// All look, listen and think; once a frame.
    pub fn think(&mut self, dt: f32, sees: Sees) {
        self.step += 1;
        self.time += f64::from(dt.max(0.0));
        self.sense(sees);
        self.started.clear();
        let (trees, step, time) = (&self.trees, self.step, self.time);
        for (id, thing) in self.things.iter_mut().enumerate().filter(|(_, thing)| thing.alive) {
            let Some(tree) = thing.tree.map(|i| &trees[i]) else { continue };
            let mut head = Head { thing, tree, step, time, next: None };
            head.thing.why.clear();
            head.tick(0);
            let next = head.next;
            let same = matches!((&next, &thing.act), (Some(a), Some(b)) if a.part == b.part && a.name == b.name);
            if same {
                // it goes on, perhaps to somewhere new
                if let (Some(next), Some(act)) = (next, &mut thing.act) {
                    if next.with != act.with {
                        act.with = next.with;
                        self.started.push(id as u32);
                    }
                }
            } else if next != thing.act {
                let line = next.as_ref().map_or_else(|| "does nothing".into(), |act| act.say());
                let why = thing.why.join("; ");
                if thing.trace.len() == KEPT {
                    thing.trace.remove(0);
                }
                thing.trace.push(format!("{time:.2} s: {line}, because: {why}"));
                thing.act = next;
                self.started.push(id as u32);
            }
        }
    }

    fn sense(&mut self, sees: Sees) {
        let noises = std::mem::take(&mut self.noises);
        let (things, step) = (&self.things, self.step);
        let threads = if things.len() < 64 { 1 } else { pool::threads(self.most_threads) };
        // the nearest of what each sees
        let seen = pool::gather(things.len(), threads, |part| {
            let mut near = Vec::new();
            part.map(|i| {
                let eye = &things[i];
                if !eye.alive || eye.senses.sight <= 0.0 || (step.wrapping_add(i as u32)) % LOOKS != 0 {
                    return None;
                }
                let front = V { y: 0.0, ..eye.facing }.unit();
                let looks_for = |thing: &Thing| if eye.senses.kinds.is_empty() { thing.kind != eye.kind } else { eye.senses.kinds.contains(&thing.kind) };
                near.clear();
                near.extend(things.iter().enumerate().filter_map(|(k, thing)| {
                    let d = thing.at - eye.at;
                    let far = d.len();
                    let ahead = far <= eye.senses.sight && (far < 0.5 || V { y: 0.0, ..d }.unit().dot(front) >= eye.senses.cos);
                    // Nonnegative distance bits sort numerically. The low half breaks ties by thing ID.
                    (ahead && k != i && thing.alive && looks_for(thing)).then_some((u64::from(far.to_bits()) << 32) | k as u64)
                }));
                near.sort_unstable();
                Some(near.iter().map(|&key| key as u32 as usize).find(|&k| sees(eye.at, things[k].at, eye.body, things[k].body)))
            }).collect::<Vec<Option<Option<usize>>>>()
        });
        let time = self.time;
        for (i, seen) in seen.into_iter().enumerate() {
            match seen {
                Some(Some(k)) => {
                    let (at, kind) = (self.things[k].at, self.things[k].kind.clone());
                    let eye = &mut self.things[i];
                    eye.seen = time;
                    eye.facts.insert("sees".into(), Value::Text(kind));
                    eye.facts.insert("seen_id".into(), Value::Number(k as f64));
                    eye.facts.insert("seen_at".into(), Value::Place(at));
                }
                Some(None) => {
                    self.things[i].facts.remove("sees");
                }
                None => {}
            }
        }
        for (i, thing) in self.things.iter_mut().enumerate().filter(|(_, thing)| thing.alive && thing.tree.is_some()) {
            let near = noises.iter().filter(|noise| noise.by != i as u32).map(|noise| ((noise.at - thing.at).len(), noise))
                .filter(|(far, noise)| *far <= noise.far && *far <= thing.senses.hearing).min_by(|a, b| a.0.total_cmp(&b.0));
            if let Some((_, noise)) = near {
                thing.heard = time;
                thing.facts.insert("hears".into(), Value::Text(noise.kind.clone()));
                thing.facts.insert("heard_at".into(), Value::Place(noise.at));
            } else if time - thing.heard > 1.0 {
                thing.facts.remove("hears");
            }
            for (fact, last) in [("seen_ago", thing.seen), ("heard_ago", thing.heard)] {
                if last >= 0.0 {
                    thing.facts.insert(fact.into(), Value::Number(time - last));
                }
            }
        }
    }

    /// Why a mind does what it does: what it found on its way down its tree, with the lines of the text, and the facts it knows.
    pub fn why(&self, id: u32) -> String {
        let Some(thing) = self.thing(id) else { return "there is no such mind".into() };
        let mut out = thing.act.as_ref().map_or_else(|| "does nothing".into(), Act::say);
        for step in &thing.why {
            _ = write!(out, "\n  {step}");
        }
        out += "\nfacts:";
        for (fact, value) in &thing.facts {
            _ = write!(out, " {fact}={value}");
        }
        out
    }

    /// The last things a mind began to do, and why.
    pub fn trace(&self, id: u32) -> String {
        self.thing(id).map(|thing| thing.trace.join("\n")).unwrap_or_default()
    }
}

impl Act {
    fn say(&self) -> String {
        let with: String = self.with.iter().map(|(name, value)| format!(" {name}={value}")).collect();
        format!("{}{with}", self.name)
    }
}

/// A mind at work on its tree.
struct Head<'a> {
    thing: &'a mut Thing,
    tree: &'a Tree,
    step: u32,
    time: f64,
    next: Option<Act>,
}

impl Head<'_> {
    fn note(&mut self, part: usize, what: &str) {
        let part = &self.tree.parts[part];
        self.thing.why.push(format!("line {} `{}`: {what}", part.line, part.text));
    }

    fn value(&self, word: &Word) -> Value {
        match word {
            Word::Plain(value) => value.clone(),
            Word::Fact(fact) => self.thing.facts.get(fact).cloned().unwrap_or(Value::No),
        }
    }

    fn tick(&mut self, part: usize) -> Answer {
        let tree = self.tree;
        let node = &tree.parts[part];
        let fresh = self.thing.going[part].step + 1 != self.step || self.step == 1;
        let going = &mut self.thing.going[part];
        going.step = self.step;
        if fresh {
            (going.part, going.time) = (0, self.time);
        }
        match &node.kind {
            Kind::First => {
                // from the top each time: what comes first may have become possible, but what failed rests a while
                let mut answer = Answer::No;
                for &inner in &node.parts {
                    if self.time < self.thing.going[inner].retry {
                        self.note(inner, "failed, rests");
                        continue;
                    }
                    match self.tick(inner) {
                        Answer::No => {}
                        Answer::Failed => {
                            self.thing.going[inner].retry = self.time + REST;
                            answer = Answer::Failed;
                        }
                        other => {
                            answer = other;
                            break;
                        }
                    }
                }
                if answer != Answer::On { self.begin_anew(part) }
                answer
            }
            Kind::All => {
                // what is being done goes on only while every `if` above it holds
                let at = self.thing.going[part].part;
                let mut answer = Answer::Yes;
                for (i, &inner) in node.parts.iter().enumerate() {
                    if i < at && !matches!(tree.parts[inner].kind, Kind::If { .. }) {
                        continue;
                    }
                    answer = self.tick(inner);
                    if answer != Answer::Yes {
                        self.thing.going[part].part = i.max(at);
                        break;
                    }
                }
                if answer != Answer::On { self.begin_anew(part) }
                answer
            }
            Kind::If { not, fact, is, than } => {
                let have = self.thing.facts.get(fact).cloned().unwrap_or(Value::No);
                let than = self.value(than);
                let order = match (&have, &than) {
                    (Value::Number(a), Value::Number(b)) => a.partial_cmp(b),
                    _ => None,
                };
                let holds = match is {
                    Is::Yes => have.yes(),
                    Is::Same => have == than || (!have.yes() && !than.yes()),
                    Is::Not => have != than && (have.yes() || than.yes()),
                    Is::Less => order.is_some_and(std::cmp::Ordering::is_lt),
                    Is::More => order.is_some_and(std::cmp::Ordering::is_gt),
                    Is::AtMost => order.is_some_and(std::cmp::Ordering::is_le),
                    Is::AtLeast => order.is_some_and(std::cmp::Ordering::is_ge),
                } != *not;
                self.note(part, &format!("{}, {fact} is {have}", if holds { "so" } else { "not so" }));
                if holds { Answer::Yes } else { Answer::No }
            }
            Kind::Do { name, with } => {
                // the one the mind has going, if the game has an answer for it
                let mine = self.thing.act.as_ref().filter(|act| act.part == part && !fresh);
                if let Some(worked) = mine.and_then(|act| act.result) {
                    self.thing.act = None;
                    self.note(part, if worked { "done" } else { "could not be done" });
                    self.begin_anew(part);
                    return if worked { Answer::Yes } else { Answer::Failed };
                }
                let with = with.iter().map(|(name, word)| (name.clone(), self.value(word))).collect();
                self.next = Some(Act { name: name.clone(), with, part, result: None });
                self.note(part, "does it");
                Answer::On
            }
            Kind::Wait(seconds) => {
                let left = self.thing.going[part].time + f64::from(*seconds) - self.time;
                if left > 1e-9 {
                    self.note(part, &format!("waits {left:.1} s more"));
                    return Answer::On;
                }
                self.begin_anew(part);
                Answer::Yes
            }
            Kind::Set { fact, to } => {
                let value = self.value(to);
                self.thing.facts.insert(fact.clone(), value);
                Answer::Yes
            }
            Kind::Every(seconds) => {
                if fresh {
                    let again = self.thing.going[part].again;
                    if self.time < again {
                        self.note(part, &format!("not again for {:.1} s", again - self.time));
                        self.begin_anew(part);
                        return Answer::No;
                    }
                    self.thing.going[part].again = self.time + f64::from(*seconds);
                }
                let mut answer = Answer::Yes;
                let at = self.thing.going[part].part;
                for (i, &inner) in node.parts.iter().enumerate().skip(at) {
                    answer = self.tick(inner);
                    if answer != Answer::Yes {
                        self.thing.going[part].part = i;
                        break;
                    }
                }
                if answer != Answer::On { self.begin_anew(part) }
                answer
            }
            Kind::Chance(of) => {
                if fresh {
                    let luck = &mut self.thing.luck;
                    *luck ^= *luck << 13;
                    *luck ^= *luck >> 7;
                    *luck ^= *luck << 17;
                    let lucky = (*luck >> 40) as f32 / (1 << 24) as f32 * 100.0 < *of;
                    self.thing.going[part].lucky = lucky;
                }
                let lucky = self.thing.going[part].lucky;
                self.note(part, if lucky { "lucky" } else { "not this time" });
                self.begin_anew(part);
                if lucky { Answer::Yes } else { Answer::No }
            }
        }
    }

    /// The next time it is come to is the first.
    fn begin_anew(&mut self, part: usize) {
        self.thing.going[part].step = 0;
    }
}
