//! Characters that move: skeletons, clips of motion and how they blend, what they do when, feet on the ground, hands that
//! reach, heads that look; and bodies and motion made by code. Plain f32 arithmetic, so the same bits on every machine with
//! any number of threads. How to use it: README.md.
pub mod body;
mod c;
pub mod clip;
pub mod crowd;
pub mod ik;
pub mod machine;
pub mod pick;
pub mod poses;
pub mod retarget;

use crate::physics::math::{v, Turn, V};

pub const UP: V = v(0.0, 1.0, 0.0);

/// Where a bone is, and how it is turned.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Place {
    pub at: V,
    pub turn: Turn,
}

impl Place {
    pub const NONE: Place = Place { at: V::ZERO, turn: Turn::NONE };
    /// This, told from `parent`, as `parent` is told.
    pub fn on(self, parent: Place) -> Place {
        Place { at: parent.point(self.at), turn: parent.turn.after(self.turn) }
    }
    pub fn point(self, p: V) -> V {
        self.at + self.turn.apply(p)
    }
    /// What undoes it.
    pub fn back(self) -> Place {
        Place { at: -self.turn.undo(self.at), turn: self.turn.back() }
    }
    pub fn mix(self, o: Place, t: f32) -> Place {
        Place { at: self.at.mix(o.at, t), turn: mix(self.turn, o.turn, t) }
    }
}

/// Part of the way from one turn to another, the short way round.
pub fn mix(a: Turn, b: Turn, t: f32) -> Turn {
    let t = if a.v.dot(b.v) + a.w * b.w < 0.0 { -t } else { t };
    let s = 1.0 - t.abs();
    Turn { v: a.v * s + b.v * t, w: a.w * s + b.w * t }.unit()
}

/// The shortest turn that takes one direction to another, both of length 1.
pub fn from_to(a: V, b: V) -> Turn {
    let w = 1.0 + a.dot(b);
    if w < 1e-5 {
        // straight back: about any axis across
        let axis = if a.y.abs() < 0.9 { UP } else { v(1.0, 0.0, 0.0) };
        return Turn { v: (axis - a * a.dot(axis)).unit(), w: 0.0 };
    }
    Turn { v: a.cross(b), w }.unit()
}

/// The turn about y that takes one level direction to another.
pub fn yaw(from: V, to: V) -> Turn {
    from_to(v(from.x, 0.0, from.z).unit(), v(to.x, 0.0, to.z).unit())
}

/// The sine and cosine of so many whole turns.
pub fn wave(turns: f32) -> (f32, f32) {
    let (s, c) = crate::numbers::sine_cosine(f64::from(turns));
    (s as f32, c as f32)
}

pub fn about(axis: V, degrees: f32) -> Turn {
    let (s, c) = wave(degrees / 720.0);
    Turn { v: axis.unit() * s, w: c }
}

/// No further than `most` degrees (to 180).
pub fn limit(turn: Turn, most: f32) -> Turn {
    let turn = if turn.w < 0.0 { Turn { v: -turn.v, w: -turn.w } } else { turn };
    let (s, c) = wave(most.clamp(0.0, 180.0) / 720.0);
    if turn.w >= c { turn } else { Turn { v: turn.v.unit() * s, w: c } }
}

/// 0 to 1, starting and ending gently.
pub fn ease(t: f32) -> f32 {
    let t = t.clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

#[derive(Clone, Debug)]
pub struct Bone {
    pub name: String,
    pub parent: Option<usize>,
    /// At rest, told from its parent.
    pub rest: Place,
    /// How far its flesh reaches: for skinning.
    pub thick: f32,
}

#[derive(Clone, Debug, Default)]
pub struct Skeleton {
    pub bones: Vec<Bone>,
    /// Parents before children.
    order: Vec<usize>,
    /// At rest, told from the model.
    pub rest: Vec<Place>,
    undo: Vec<Place>,
    /// For each bone: it and all that hang on it, parents before children.
    hang: Vec<Vec<usize>>,
}

impl Skeleton {
    pub fn new(bones: Vec<Bone>) -> Result<Skeleton, String> {
        let mut order = Vec::with_capacity(bones.len());
        let mut placed = vec![false; bones.len()];
        while order.len() < bones.len() {
            let before = order.len();
            for (i, bone) in bones.iter().enumerate() {
                if !placed[i] && bone.parent.is_none_or(|p| placed.get(p) == Some(&true)) {
                    placed[i] = true;
                    order.push(i);
                }
            }
            if order.len() == before {
                let lost = placed.iter().position(|placed| !placed).unwrap_or(0);
                return Err(format!("bone {} has no way to the root", bones[lost].name));
            }
        }
        let mut hang = vec![Vec::new(); bones.len()];
        for &i in &order {
            let mut up = Some(i);
            while let Some(bone) = up {
                hang[bone].push(i);
                up = bones[bone].parent;
            }
        }
        let mut skeleton = Skeleton { order, rest: Vec::new(), undo: Vec::new(), hang, bones };
        let mut rest = Vec::new();
        skeleton.model(&skeleton.pose(), &mut rest);
        skeleton.undo = rest.iter().map(|place| place.back()).collect();
        skeleton.rest = rest;
        Ok(skeleton)
    }

    pub fn find(&self, name: &str) -> Option<usize> {
        self.bones.iter().position(|bone| bone.name == name)
    }

    /// The pose at rest. A pose: every bone's place, told from its parent.
    pub fn pose(&self) -> Vec<Place> {
        self.bones.iter().map(|bone| bone.rest).collect()
    }

    /// A pose's bones told from the model.
    pub fn model(&self, pose: &[Place], out: &mut Vec<Place>) {
        out.resize(self.bones.len(), Place::NONE);
        for &i in &self.order {
            out[i] = self.bones[i].parent.map_or(pose[i], |p| pose[i].on(out[p]));
        }
    }

    /// How far each bone moves a model's points from where they rest.
    pub fn skin(&self, model: &[Place], out: &mut [Place]) {
        for ((out, place), undo) in out.iter_mut().zip(model).zip(&self.undo) {
            *out = undo.on(*place);
        }
    }

    /// 1 for a bone and all that hang on it, 0 for the rest.
    pub fn mask(&self, bone: usize) -> Vec<f32> {
        let mut mask = vec![0.0; self.bones.len()];
        self.hang[bone].iter().for_each(|i| mask[*i] = 1.0);
        mask
    }

    /// How far from a bone the ends of what hangs on it are, at rest.
    pub fn span(&self, bone: usize) -> f32 {
        self.hang[bone].iter().map(|i| (self.rest[*i].at - self.rest[bone].at).len()).fold(self.bones[bone].thick, f32::max)
    }

    /// Where a bone of a changed pose, and what hangs on it, now are.
    pub fn place(&self, pose: &[Place], model: &mut [Place], bone: usize) {
        for &i in &self.hang[bone] {
            model[i] = self.bones[i].parent.map_or(pose[i], |p| pose[i].on(model[p]));
        }
    }

    /// Turns a bone of a pose by `by`, told from the model.
    pub fn spin(&self, pose: &mut [Place], model: &mut [Place], bone: usize, by: Turn) {
        let parent = self.bones[bone].parent.map_or(Turn::NONE, |p| model[p].turn);
        pose[bone].turn = parent.back().after(by.after(model[bone].turn)).unit();
        self.place(pose, model, bone);
    }

    /// Moves a bone of a pose by `by`, told from the model.
    pub fn shift(&self, pose: &mut [Place], model: &mut [Place], bone: usize, by: V) {
        let parent = self.bones[bone].parent.map_or(Turn::NONE, |p| model[p].turn);
        pose[bone].at += parent.undo(by);
        self.hang[bone].iter().for_each(|i| model[*i].at += by);
    }
}
