//! Bodies made by code: a person's bones, skin weights for any model, and how something with legs stands, walks, runs and jumps.
use super::clip::Clip;
use super::ik::{reach, Limits};
use super::{about, ease, from_to, wave, Bone, Place, Skeleton, UP};
use crate::physics::math::{v, Turn, V};

/// Three bones: thigh, shin and foot; or upper arm, forearm and hand.
#[derive(Clone, Copy, Debug)]
pub struct Limb {
    pub top: usize,
    pub mid: usize,
    pub end: usize,
    /// When it steps, as a part of a round.
    phase: f32,
}

impl Limb {
    pub fn length(&self, skeleton: &Skeleton) -> f32 {
        let rest = &skeleton.rest;
        (rest[self.mid].at - rest[self.top].at).len() + (rest[self.end].at - rest[self.mid].at).len()
    }
}

/// Which bones of a skeleton do what.
#[derive(Clone, Debug)]
pub struct Rig {
    pub hips: usize,
    pub chest: Option<usize>,
    pub neck: Option<usize>,
    pub head: Option<usize>,
    pub legs: Vec<Limb>,
    pub arms: Vec<Limb>,
    /// The way it faces at rest.
    pub front: V,
}

impl Rig {
    /// The bone that all above the hips hangs on.
    pub fn upper(&self, skeleton: &Skeleton) -> Option<usize> {
        let mut bone = self.neck.or(self.arms.first().map(|arm| arm.top))?;
        while let Some(parent) = skeleton.bones[bone].parent.filter(|parent| *parent != self.hips) {
            bone = parent;
        }
        Some(bone)
    }

    /// Found by the bones' names (foot, hand, head, in any case) and parents. A foot's shin and thigh are the two bones above it.
    pub fn find(skeleton: &Skeleton, front: V) -> Result<Rig, String> {
        let bones = &skeleton.bones;
        let named = |i: usize, words: &[&str]| {
            let name = bones[i].name.to_lowercase();
            words.iter().any(|word| name.contains(word)) && !name.contains("ik") && !name.contains("pole")
        };
        let parent = |i: usize| bones[i].parent;
        let front = v(front.x, 0.0, front.z).unit_or(v(0.0, 0.0, -1.0));
        let right = front.cross(UP);
        let limbs = |words: &[&str], apart: f32| {
            let mut limbs: Vec<Limb> = (0..bones.len()).filter(|i| named(*i, words) && !named(*i, &["toe"]) && parent(*i).is_none_or(|p| !named(p, words)))
                .filter_map(|end| {
                    let mid = parent(end)?;
                    Some(Limb { top: parent(mid)?, mid, end, phase: 0.0 })
                }).collect();
            // from the front back; each steps with the one across from it on the next row
            limbs.sort_by(|a, b| skeleton.rest[b.top].at.dot(front).total_cmp(&skeleton.rest[a.top].at.dot(front)));
            for (i, limb) in limbs.iter_mut().enumerate() {
                let side = u32::from(skeleton.rest[limb.top].at.dot(right) > 0.0);
                limb.phase = ((side + i as u32 / 2) % 2) as f32 * 0.5 + apart;
            }
            limbs
        };
        let legs = limbs(&["foot", "ankle", "hoof", "paw"], 0.0);
        let Some(hips) = legs.first().and_then(|leg| parent(leg.top)) else {
            return Err("no legs: name the bones at their ends foot.L and foot.R, each below a shin, a thigh and the hips".into());
        };
        if legs.iter().any(|leg| leg.length(skeleton) < 1e-4) {
            return Err("a leg has no length".into());
        }
        let head = (0..bones.len()).filter(|i| named(*i, &["head"])).min_by_key(|i| bones[*i].name.len());
        let neck = head.and_then(parent).filter(|i| *i != hips);
        let chest = neck.and_then(parent).filter(|i| *i != hips);
        Ok(Rig { hips, chest, neck, head, arms: limbs(&["hand", "wrist"], 0.5), legs, front })
    }
}

impl Skeleton {
    /// A person so many metres tall, who faces -z with arms half down.
    pub fn person(height: f32) -> Skeleton {
        const HIPS: usize = 0;
        const CHEST: usize = 2;
        let mut at: Vec<(String, Option<usize>, V, f32)> = vec![
            ("hips".into(), None, v(0.0, 0.53, 0.0), 0.055),
            ("spine".into(), Some(HIPS), v(0.0, 0.585, 0.0), 0.065),
            ("chest".into(), Some(1), v(0.0, 0.70, 0.0), 0.075),
            ("neck".into(), Some(CHEST), v(0.0, 0.82, 0.0), 0.03),
            ("head".into(), Some(3), v(0.0, 0.87, 0.0), 0.06),
        ];
        for (side, x) in [("L", -1.0), ("R", 1.0)] {
            let first = at.len();
            let mut bone = |name: &str, parent: usize, p: V, thick: f32| at.push((format!("{name}.{side}"), Some(parent), p, thick));
            bone("upper_arm", CHEST, v(x * 0.115, 0.80, 0.0), 0.028);
            bone("forearm", first, v(x * 0.225, 0.685, 0.0), 0.023);
            bone("hand", first + 1, v(x * 0.325, 0.58, -0.005), 0.022);
            bone("thigh", HIPS, v(x * 0.055, 0.515, 0.0), 0.048);
            bone("shin", first + 3, v(x * 0.055, 0.28, -0.008), 0.034);
            bone("foot", first + 4, v(x * 0.055, 0.045, 0.01), 0.028);
            bone("toe", first + 5, v(x * 0.055, 0.015, -0.075), 0.02);
        }
        let bones = at.iter().map(|(name, parent, p, thick)| {
            let from = parent.map_or(V::ZERO, |i: usize| at[i].2);
            Bone { name: name.clone(), parent: *parent, rest: Place { at: (*p - from) * height, turn: Turn::NONE }, thick: thick * height }
        }).collect();
        Skeleton::new(bones).unwrap_or_default()
    }

    /// Which bones a model's point moves with, and how much with each: the nearest, shared near a joint with the one across it.
    pub fn weights(&self, p: V) -> [(u16, f32); 4] {
        // Visit each segment once. A leaf extends the direction of its parent.
        let mut all = vec![f32::MAX; self.bones.len()];
        for (i, bone) in self.bones.iter().enumerate() {
            let here = self.rest[i].at;
            if let Some(parent) = bone.parent {
                all[parent] = all[parent].min(from_line(p, self.rest[parent].at, here));
            }
            if self.hang[i].len() == 1 {
                let way = bone.parent.map_or(UP, |parent| (here - self.rest[parent].at).unit());
                all[i] = from_line(p, here, here + way * (bone.thick * 2.0));
            }
        }
        for (distance, bone) in all.iter_mut().zip(&self.bones) {
            *distance -= bone.thick;
        }
        let Some(near) = (0..all.len()).min_by(|a, b| all[*a].total_cmp(&all[*b])) else { return [(0, 0.0); 4] };
        let joined = |i: usize, k: usize| i == k || self.bones[i].parent == Some(k) || self.bones[k].parent == Some(i);
        let soft = |i: usize, k: usize| ((self.bones[i].thick + self.bones[k].thick) * 0.5).max(1e-6);
        let mut found: Vec<(u16, f32)> = (0..all.len()).filter(|i| joined(*i, near)).map(|i| {
            let x = (1.0 - (all[i] - all[near]) / soft(i, near)).max(0.0);
            (i as u16, x * x)
        }).filter(|(_, w)| *w > 0.0).collect();
        found.sort_by(|a, b| b.1.total_cmp(&a.1));
        found.truncate(4);
        let sum: f32 = found.iter().map(|(_, w)| w).sum();
        std::array::from_fn(|i| found.get(i).map_or((0, 0.0), |(bone, w)| (*bone, w / sum)))
    }
}

fn from_line(p: V, a: V, b: V) -> f32 {
    let line = b - a;
    let t = ((p - a).dot(line) / line.len2().max(1e-12)).clamp(0.0, 1.0);
    (p - a - line * t).len()
}

/// How something goes on its legs.
#[derive(Clone, Copy, Debug)]
pub struct Gait {
    /// Metres a second: to the right, and ahead.
    pub side: f32,
    pub ahead: f32,
    /// Of a round, in which each foot steps once.
    pub seconds: f32,
    /// The part of a round that each foot stands.
    pub stand: f32,
    /// How high a foot is lifted, as a part of a leg.
    pub lift: f32,
    /// Above 0: how far the hips come up again over each standing foot (1: all the way). Below: how far they sink there, as a
    /// part of a leg.
    pub bounce: f32,
    /// Degrees it leans ahead; how far the arms swing (1: straight ahead) and bend.
    pub lean: f32,
    pub swing: f32,
    pub bend: f32,
}

impl Gait {
    pub fn walk(side: f32, ahead: f32) -> Gait {
        Gait { side, ahead, seconds: 0.85, stand: 0.58, lift: 0.1, bounce: 0.75, lean: 3.0, swing: 0.45, bend: 0.25 }
    }
    pub fn run(ahead: f32) -> Gait {
        Gait { side: 0.0, ahead, seconds: 0.58, stand: 0.3, lift: 0.34, bounce: -0.05, lean: 11.0, swing: 0.8, bend: 1.3 }
    }
}

const FRAMES: usize = 48;
/// The part of its stand after which a foot goes up on its toe.
const FLAT: f32 = 0.7;

/// Poses a skeleton for one frame.
struct Poser<'a> {
    skeleton: &'a Skeleton,
    rig: &'a Rig,
    pose: Vec<Place>,
    model: Vec<Place>,
    leg: f32,
    right: V,
}

impl<'a> Poser<'a> {
    fn new(skeleton: &'a Skeleton, rig: &'a Rig) -> Poser<'a> {
        let leg = rig.legs.iter().map(|leg| leg.length(skeleton)).fold(0.0, f32::max);
        Poser { skeleton, rig, pose: skeleton.pose(), model: skeleton.rest.clone(), leg, right: rig.front.cross(UP) }
    }
    fn spin(&mut self, bone: Option<usize>, by: Turn) {
        if let Some(bone) = bone {
            self.skeleton.spin(&mut self.pose, &mut self.model, bone, by);
        }
    }
    fn hips(&mut self, by: V) {
        self.skeleton.shift(&mut self.pose, &mut self.model, self.rig.hips, by);
    }
    /// An arm: how far ahead it swings, out to the side, and how its elbow bends.
    fn arm(&mut self, arm: Limb, swing: f32, out: f32, bend: f32) {
        let side = self.right * self.skeleton.rest[arm.top].at.dot(self.right).signum();
        let front = self.rig.front;
        let upper = (side * out - UP + front * swing).unit();
        let lower = (upper + front * bend + UP * (bend * 0.35 * swing.max(0.0)) - side * (bend * 0.15)).unit();
        for (bone, next, way) in [(arm.top, arm.mid, upper), (arm.mid, arm.end, lower)] {
            let now = (self.model[next].at - self.model[bone].at).unit();
            self.spin(Some(bone), from_to(now, way));
        }
    }
    /// A foot, moved from where it rests; `tip`: degrees its toe points up.
    fn foot(&mut self, leg: Limb, by: V, tip: f32) {
        let target = self.skeleton.rest[leg.end].at + by;
        let flat = about(self.right, tip).after(self.skeleton.rest[leg.end].turn);
        reach(self.skeleton, &mut self.pose, &mut self.model, &leg, target, Some(flat), self.rig.front, Limits::LEG);
    }
    /// Feet where they rest, and arms at its sides.
    fn stand(&mut self, down: f32) {
        self.hips(UP * (-down * self.leg));
        for &leg in &self.rig.legs {
            self.foot(leg, V::ZERO, 0.0);
        }
    }
}

/// A clip from a function that poses each frame.
fn make(name: &str, skeleton: &Skeleton, rig: &Rig, seconds: f32, loops: bool, frame: impl Fn(&mut Poser, f32)) -> Clip {
    let mut places = Vec::with_capacity(FRAMES * skeleton.bones.len());
    for i in 0..FRAMES {
        let mut poser = Poser::new(skeleton, rig);
        frame(&mut poser, i as f32 / if loops { FRAMES } else { FRAMES - 1 } as f32);
        places.extend_from_slice(&poser.pose);
    }
    Clip::new(name, seconds, loops, skeleton.bones.len(), places).expect("made poses are whole")
}

/// Goes on its legs, in place: the feet go back under it just as fast as it goes ahead. Says `step` as each foot comes down.
pub fn gait(name: &str, skeleton: &Skeleton, rig: &Rig, g: Gait) -> Clip {
    let poser = Poser::new(skeleton, rig);
    let (leg_length, right) = (poser.leg, poser.right);
    let travel = (right * g.side + rig.front * g.ahead) * g.seconds;
    // a little of the stride goes behind the hips
    let stride = travel * g.stand;
    let start = 0.4;
    let standing = |at: f32, leg: &Limb| {
        let p = at + leg.phase;
        (p - p.floor()) / g.stand
    };
    // low enough that every planted foot is reached
    let low = rig.legs.iter().map(|leg| {
        let (top, end) = (skeleton.rest[leg.top].at, skeleton.rest[leg.end].at);
        let most = leg.length(skeleton) * 0.985;
        [start, start - FLAT].map(|x| {
            let gap = end + stride * x - top;
            -gap.y - (most * most - gap.x * gap.x - gap.z * gap.z).max(most * most * 0.25).sqrt()
        }).into_iter().fold(0.0, f32::max)
    }).fold(0.0, f32::max);
    let heel = (g.ahead / (g.ahead.abs() + g.side.abs()).max(1e-6)).clamp(-1.0, 1.0);
    let mut clip = make(name, skeleton, rig, g.seconds, true, |p, at| {
        let first = rig.legs[0].phase;
        // twice a round, about the middle of each foot's stand
        let wave_at = wave((at + first - g.stand * 0.5) * 2.0);
        let turn = wave(at + first - g.stand * 0.5 + 0.25).0;
        // it walks over each foot as a pendulum stands on its head; it runs as on springs
        let over = 0.5 + 0.5 * wave_at.1;
        p.hips(UP * -if g.bounce > 0.0 { low * (1.0 - g.bounce * over) } else { low - g.bounce * over * leg_length });
        p.spin(Some(rig.hips), about(right, -g.lean * 0.4 * heel));
        p.spin(Some(rig.hips), about(UP, turn * -5.0 * heel));
        p.spin(rig.chest, about(right, -g.lean * 0.6 * heel));
        p.spin(rig.chest, about(UP, turn * 12.0 * heel));
        p.spin(rig.head, about(UP, turn * -7.0 * heel).after(about(right, g.lean * 0.8 * heel)));
        for leg in &rig.legs {
            let x = standing(at, leg);
            let (along, up, tip) = if x < 1.0 {
                // on its heel, then flat, then on its toe
                let late = ((x - FLAT) / (1.0 - FLAT)).max(0.0);
                let early = (1.0 - x / 0.15).max(0.0);
                (start - x, late * late * 0.12, 14.0 * early * heel - 35.0 * late * late * heel.max(0.0))
            } else {
                let q = (x * g.stand - g.stand) / (1.0 - g.stand);
                // leaves and lands at the ground's speed
                let pace = -(1.0 - g.stand) / g.stand;
                let (qq, qqq) = (q * q, q * q * q);
                let along = (2.0 * qqq - 3.0 * qq + 1.0) * (start - 1.0) + (qqq - 2.0 * qq + q) * pace + (3.0 * qq - 2.0 * qqq) * start + (qqq - qq) * pace;
                let hump = 4.0 * q * (1.0 - q);
                (along, hump * hump * g.lift + (1.0 - ease(q * 2.5)) * 0.12, -35.0 * heel.max(0.0) * (1.0 - ease(q * 1.6)) + 14.0 * ease(q * 2.0 - 1.0) * heel)
            };
            p.foot(*leg, stride * along + UP * (up * leg_length), tip);
        }
        for arm in &rig.arms {
            // against the leg of its side
            let swing = wave(at + arm.phase - g.stand * 0.5 + 0.25).0;
            p.arm(*arm, g.swing * swing * heel, 0.2, g.bend * (1.0 + 0.4 * swing));
        }
    });
    clip.travel = travel;
    clip.planted = rig.legs.iter().map(|leg| (0..FRAMES).map(|i| f32::from(standing(i as f32 / FRAMES as f32, leg) < FLAT)).collect()).collect();
    for leg in &rig.legs {
        let at = 1.0 - leg.phase;
        clip = clip.event(at - at.floor(), "step");
    }
    clip
}

/// All that a character needs to get about: idle, walk, back, left, right, run, jump, fall and land.
pub fn moves(skeleton: &Skeleton, rig: &Rig, walk: f32, run: f32) -> Vec<Clip> {
    let sway = move |p: &mut Poser, at: f32, down: f32| {
        let (s, c) = wave(at);
        p.hips(p.right * (s * 0.008 * p.leg));
        p.stand(down + 0.004 * c);
        p.spin(rig.chest, about(p.right, 1.2 * c));
        p.spin(rig.head, about(p.right, -c));
        c
    };
    let mut all = vec![make("idle", skeleton, rig, 3.2, true, |p, at| {
        let c = sway(p, at, 0.008);
        for arm in &rig.arms {
            p.arm(*arm, 0.02 + 0.015 * c, 0.16, 0.2);
        }
    })];
    all.push(gait("walk", skeleton, rig, Gait::walk(0.0, walk)));
    all.push(gait("back", skeleton, rig, Gait::walk(0.0, -walk * 0.8)));
    all.push(gait("left", skeleton, rig, Gait::walk(-walk * 0.7, 0.0)));
    all.push(gait("right", skeleton, rig, Gait::walk(walk * 0.7, 0.0)));
    all.push(gait("run", skeleton, rig, Gait::run(run)));
    all.push(make("jump", skeleton, rig, 0.45, false, |p, at| {
        let up = ease(at * 2.5);
        p.spin(Some(rig.hips), about(p.right, -6.0 * up));
        for (i, leg) in rig.legs.iter().enumerate() {
            let first = i % 2 == 0;
            let (ahead, tuck) = if first { (0.22, 0.42) } else { (-0.12, 0.12) };
            let by = p.rig.front * (ahead * up * p.leg) + UP * (tuck * up * p.leg);
            p.foot(*leg, by, -25.0 * up);
        }
        for (i, arm) in rig.arms.iter().enumerate() {
            p.arm(*arm, up * if i % 2 == 0 { 0.3 } else { 1.1 }, 0.2 + 0.3 * up, 0.3 + 0.6 * up);
        }
    }));
    all.push(make("fall", skeleton, rig, 0.9, true, |p, at| {
        for (i, leg) in rig.legs.iter().enumerate() {
            let kick = wave(at + leg.phase).0;
            let by = p.rig.front * ((0.06 + 0.08 * kick) * p.leg) + UP * ((if i % 2 == 0 { 0.2 } else { 0.1 }) * p.leg);
            p.foot(*leg, by, -20.0);
        }
        for arm in &rig.arms {
            let flap = wave(at + arm.phase).0;
            p.arm(*arm, 0.3 * flap, 1.0 + 0.2 * flap, 0.4);
        }
    }));
    let mut land = make("land", skeleton, rig, 0.32, false, |p, at| {
        let down = if at < 0.3 { ease(at / 0.3) } else { 1.0 - ease((at - 0.3) / 0.7) };
        p.stand(0.02 + 0.2 * down);
        p.spin(rig.chest, about(p.right, -14.0 * down));
        for arm in &rig.arms {
            p.arm(*arm, 0.3 * down, 0.16 + 0.35 * down, 0.2 + 0.5 * down);
        }
    });
    land.planted = vec![vec![1.0; FRAMES]; rig.legs.len()];
    all.push(land.event(0.0, "land"));
    all[0].planted = vec![vec![1.0; FRAMES]; rig.legs.len()];
    all.iter_mut().for_each(|clip| clip.thin(skeleton));
    all
}
