//! A clip: a motion. Each bone has as few keys as it needs, evenly spaced in time.
use super::{mix, yaw, Place, Skeleton, UP};
use super::body::Rig;
use crate::physics::math::{v, Turn, V};

#[derive(Clone, Debug)]
pub struct Event {
    /// When, as a part of the clip, 0 to 1.
    pub at: f32,
    pub name: String,
}

/// How far thinning may move anything, in metres.
const NEAR: f32 = 0.0015;

/// A bone's keys: where its turns begin and how many there are, and its places.
#[derive(Clone, Copy, Debug)]
struct Track {
    turn: u32,
    turns: u16,
    places: u16,
    place: u32,
}

#[derive(Clone, Debug)]
pub struct Clip {
    pub name: String,
    pub seconds: f32,
    pub loops: bool,
    /// How many poses it was made of. A loop's last leads to its first; any other clip ends on its last.
    frames: usize,
    tracks: Vec<Track>,
    turns: Vec<[i16; 4]>,
    places: Vec<V>,
    /// Root motion: where the model has gone by each frame, and at the end. Empty: nowhere.
    root: Vec<Place>,
    /// How far it goes in one round, told from the model: for a walk, its stride.
    pub travel: V,
    /// For each leg, frame by frame: 1 while its foot is planted.
    pub planted: Vec<Vec<f32>>,
    pub events: Vec<Event>,
    /// The bones it is about; None: all.
    pub mask: Option<Vec<f32>>,
    /// No steps slower than this (metres a second) are picked from it.
    pub slowest: f32,
    /// Played over what a character does, its end stays.
    pub stays: bool,
}

impl Clip {
    pub fn new(name: &str, seconds: f32, loops: bool, bones: usize, places: Vec<Place>) -> Result<Clip, String> {
        let frames = places.len() / bones.max(1);
        if bones == 0 || frames == 0 || frames * bones != places.len() {
            return Err(format!("clip {name}: needs whole frames of {bones} bones"));
        }
        if !(seconds > 0.0 && seconds.is_finite()) {
            return Err(format!("clip {name}: needs a length above 0"));
        }
        if places.iter().any(|p| !(p.at.len2() + p.turn.v.len2() + p.turn.w).is_finite()) {
            return Err(format!("clip {name}: has places that are not numbers"));
        }
        let mut clip = Clip {
            name: name.into(), seconds, loops, frames, tracks: Vec::new(), turns: Vec::new(), places: Vec::new(), root: Vec::new(), travel: V::ZERO,
            planted: Vec::new(), events: Vec::new(), mask: None, slowest: 0.0, stays: false,
        };
        clip.keep(bones, &places, None);
        Ok(clip)
    }

    /// Takes poses, frame by frame. `skeleton`: no more keys than show on it.
    fn keep(&mut self, bones: usize, poses: &[Place], skeleton: Option<&Skeleton>) {
        (self.tracks, self.turns, self.places) = (Vec::new(), Vec::new(), Vec::new());
        for bone in 0..bones {
            let all: Vec<Place> = (0..self.frames).map(|frame| poses[frame * bones + bone]).collect();
            let span = skeleton.map(|skeleton| skeleton.span(bone));
            // the pose at key `i` of `count`, and whether so many are enough
            let key = |i: usize, count: usize| {
                let (p, q, t) = between(if count < 2 { 0.0 } else { i as f32 / if self.loops { count } else { count - 1 } as f32 }, self.frames, self.loops);
                all[p].mix(all[q], t)
            };
            let enough = |count: usize, how: &dyn Fn(Place, Place) -> f32| {
                let keys: Vec<Place> = (0..count).map(|i| key(i, count)).collect();
                (0..self.frames).all(|frame| {
                    let (p, q, t) = between(self.time(frame), count, self.loops);
                    how(keys[p].mix(keys[q], t), all[frame]) < NEAR
                })
            };
            let fewest = |how: &dyn Fn(Place, Place) -> f32| {
                [1, 2, 3, 4, 6, 8, 12, 16, 24, 32].into_iter().filter(|count| span.is_some() && *count < self.frames).find(|count| enough(*count, how)).unwrap_or(self.frames)
            };
            let wide = span.unwrap_or(1.0);
            let turns = fewest(&|a, b| a.turn.back().after(b.turn).v.len() * 2.0 * wide);
            let places = fewest(&|a, b| (a.at - b.at).len());
            self.tracks.push(Track { turn: self.turns.len() as u32, turns: turns as u16, place: self.places.len() as u32, places: places as u16 });
            self.turns.extend((0..turns).map(|i| {
                let turn = key(i, turns).turn;
                [turn.v.x, turn.v.y, turn.v.z, turn.w].map(|x| (x * 32767.0).round() as i16)
            }));
            self.places.extend((0..places).map(|i| key(i, places).at));
        }
    }

    pub fn frames(&self) -> usize {
        self.frames
    }

    /// When a frame is, 0 to 1.
    pub fn time(&self, frame: usize) -> f32 {
        frame as f32 / if self.loops { self.frames } else { (self.frames - 1).max(1) } as f32
    }

    /// Every bone of every frame.
    fn poses(&self) -> Vec<Place> {
        (0..self.frames).flat_map(|frame| (0..self.tracks.len()).map(move |bone| self.bone(self.time(frame), bone))).collect()
    }

    /// Leaves out the keys that would not be missed.
    pub fn thin(&mut self, skeleton: &Skeleton) {
        self.keep(self.tracks.len(), &self.poses(), Some(skeleton));
    }

    /// What its keys take up.
    pub fn bytes(&self) -> usize {
        self.tracks.len() * size_of::<Track>() + self.turns.len() * 8 + self.places.len() * size_of::<V>()
    }

    pub fn event(mut self, at: f32, name: &str) -> Clip {
        self.events.push(Event { at, name: name.into() });
        self
    }

    pub fn bone(&self, at: f32, bone: usize) -> Place {
        let track = self.tracks[bone];
        let turn = |i: usize| {
            let [x, y, z, w] = self.turns[track.turn as usize + i].map(f32::from);
            Turn { v: v(x, y, z), w }
        };
        let place = |i: usize| self.places[track.place as usize + i];
        Place {
            turn: if track.turns == 1 {
                turn(0).unit()
            } else {
                let (i, j, t) = between(at, track.turns as usize, self.loops);
                let (a, b) = (turn(i), turn(j));
                let t = if a.v.dot(b.v) + a.w * b.w < 0.0 { -t } else { t };
                let s = 1.0 - t.abs();
                Turn { v: a.v * s + b.v * t, w: a.w * s + b.w * t }.unit()
            },
            at: if track.places == 1 {
                place(0)
            } else {
                let (i, j, t) = between(at, track.places as usize, self.loops);
                place(i).mix(place(j), t)
            },
        }
    }

    /// The pose at a time (0 to 1) laid on `pose`: weight 1 replaces it. `mask`: a part of the weight for each bone.
    pub fn lay(&self, at: f32, weight: f32, mask: Option<&[f32]>, pose: &mut [Place]) {
        for (b, place) in pose.iter_mut().enumerate().take(self.tracks.len()) {
            let w = weight * mask.map_or(1.0, |mask| mask[b]);
            if w > 0.0 {
                let here = self.bone(at, b);
                *place = if w >= 1.0 { here } else { place.mix(here, w) };
            }
        }
    }

    /// How the clip differs from its own start, added to `pose`.
    pub fn add(&self, at: f32, weight: f32, mask: Option<&[f32]>, pose: &mut [Place]) {
        for (b, place) in pose.iter_mut().enumerate().take(self.tracks.len()) {
            let w = weight * mask.map_or(1.0, |mask| mask[b]);
            if w > 0.0 {
                let (here, start) = (self.bone(at, b), self.bone(0.0, b));
                place.at += (here.at - start.at) * w;
                place.turn = place.turn.after(mix(Turn::NONE, start.turn.back().after(here.turn), w)).unit();
            }
        }
    }

    /// 0 to 1: how firmly a leg's foot is planted.
    pub fn plant(&self, at: f32, leg: usize) -> f32 {
        let Some(planted) = self.planted.get(leg).filter(|planted| planted.len() == self.frames) else { return 0.0 };
        let (i, j, t) = between(at, self.frames, self.loops);
        planted[i] + (planted[j] - planted[i]) * t
    }

    /// The events passed on the way from one time to another; `to` may be past 1, for a loop gone round.
    pub fn passed(&self, from: f32, to: f32) -> impl Iterator<Item = &Event> {
        self.passed_indices(from, to).map(|i| &self.events[i])
    }

    pub(super) fn passed_indices(&self, from: f32, to: f32) -> impl Iterator<Item = usize> + '_ {
        self.events.iter().enumerate().filter_map(move |(i, e)| {
            ((from..to).contains(&e.at) || (self.loops && (from..to).contains(&(e.at + 1.0)))).then_some(i)
        })
    }

    fn rooted(&self, at: f32) -> Place {
        if self.root.is_empty() {
            return Place { at: self.travel * at, turn: Turn::NONE };
        }
        let x = at.clamp(0.0, 1.0) * (self.root.len() - 1) as f32;
        let i = (x as usize).min(self.root.len() - 2);
        self.root[i].mix(self.root[i + 1], x - i as f32)
    }

    /// Root motion: where a model that stood at 0 at time `from` stands at `to` (past 1: a loop gone round).
    pub fn moved(&self, from: f32, to: f32) -> Place {
        let part = |a: f32, b: f32| self.rooted(b).on(self.rooted(a).back());
        if to > 1.0 && self.loops {
            part(0.0, (to - 1.0).min(1.0)).on(part(from, 1.0))
        } else {
            part(from, to)
        }
    }

    /// Takes what a bone does along the ground, and its turning about y, out of the poses and into the root motion.
    pub fn take_root(&mut self, bone: usize) {
        let (bones, mut poses) = (self.tracks.len(), self.poses());
        let first = poses[bone];
        let front = first.turn.undo(v(0.0, 0.0, 1.0)); // whatever faced +z at the start
        let mut root = Vec::with_capacity(self.frames + 1);
        for frame in 0..self.frames {
            let place = &mut poses[frame * bones + bone];
            let now = place.turn.apply(front);
            let turn = if now.x * now.x + now.z * now.z > 1e-4 { yaw(v(0.0, 0.0, 1.0), now) } else { Turn::NONE };
            let gone = Place { at: v(place.at.x, 0.0, place.at.z) - turn.apply(v(first.at.x, 0.0, first.at.z)), turn };
            *place = place.on(gone.back());
            root.push(gone);
        }
        self.keep(bones, &poses, None);
        if self.loops && self.frames > 1 {
            // what the last frame does on its way to the first: as the one before it did
            let step = root[self.frames - 1].on(root[self.frames - 2].back());
            root.push(step.on(root[self.frames - 1]));
        }
        if root.len() > 1 {
            self.travel = root[root.len() - 1].at - root[0].at;
            self.root = root;
        }
    }

    /// Where its model goes, frame by frame, when its poses do not.
    pub fn set_root(&mut self, root: Vec<Place>) {
        self.travel = root.last().zip(root.first()).map_or(V::ZERO, |(last, first)| last.at - first.at);
        self.root = root;
    }

    /// Says `step` as each foot comes down.
    pub fn say_steps(&mut self) {
        for planted in &self.planted {
            for frame in (1..self.frames).filter(|i| planted[*i] > 0.5 && planted[*i - 1] < 0.5) {
                self.events.push(Event { at: self.time(frame), name: "step".into() });
            }
        }
    }

    /// Finds when each foot is planted: while it is at its lowest, and stays if it is known where the model goes. And from that how far the clip would go, if it goes nowhere.
    pub fn find_planted(&mut self, skeleton: &Skeleton, rig: &Rig) {
        let (bones, poses) = (self.tracks.len(), self.poses());
        let mut model = Vec::new();
        let mut feet = vec![Vec::with_capacity(self.frames); rig.legs.len()];
        for frame in 0..self.frames {
            skeleton.model(&poses[frame * bones..][..bones], &mut model);
            for (leg, feet) in rig.legs.iter().zip(&mut feet) {
                feet.push(model[leg.end].at);
            }
        }
        self.planted = feet.iter().zip(&rig.legs).map(|(feet, leg)| {
            // a recording has odd moments: not the lowest of all
            let mut heights: Vec<f32> = feet.iter().map(|p| p.y).collect();
            let rank = if self.root.is_empty() { 0 } else { heights.len() / 10 };
            let low = *heights.select_nth_unstable_by(rank, f32::total_cmp).1;
            let length = leg.length(skeleton);
            let there = |frame: usize| self.rooted(self.time(frame)).point(feet[frame]);
            let stays = |frame: usize| {
                let (a, b) = (frame.saturating_sub(1), (frame + 1).min(self.frames - 1));
                let gone = there(b) - there(a);
                v(gone.x, 0.0, gone.z).len() < length * 0.6 * self.seconds * (self.time(b) - self.time(a))
            };
            let near = low + length * if self.root.is_empty() { 0.05 } else { 0.03 };
            (0..self.frames).map(|i| f32::from(feet[i].y < near && (self.root.is_empty() || stays(i)))).collect()
        }).collect();
        if self.loops && self.root.is_empty() {
            let (mut sum, mut count) = (V::ZERO, 0);
            for (feet, planted) in feet.iter().zip(&self.planted) {
                for i in 0..self.frames {
                    let j = (i + 1) % self.frames;
                    if planted[i] > 0.5 && planted[j] > 0.5 {
                        sum += feet[i] - feet[j];
                        count += 1;
                    }
                }
            }
            let travel = sum * (self.frames as f32 / count.max(1) as f32);
            let travel = travel - UP * travel.y;
            let leg = rig.legs.first().map_or(1.0, |leg| leg.length(skeleton));
            if travel.len() > leg * 0.2 {
                self.travel = travel;
            }
        }
    }
}

/// The keys of `count` before and after a time (0 to 1), and how far it is between them.
fn between(at: f32, count: usize, loops: bool) -> (usize, usize, f32) {
    let x = at.clamp(0.0, 1.0) * if loops { count } else { count - 1 } as f32;
    let i = x as usize;
    let t = x - i as f32;
    if loops { (i % count, (i + 1) % count, t) } else { (i.min(count - 1), (i + 1).min(count - 1), t) }
}
