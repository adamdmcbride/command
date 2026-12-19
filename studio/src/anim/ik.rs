//! Limbs that reach and heads that look: exact, with limits. Places are told from the model.
use super::body::Limb;
use super::{from_to, limit, mix, wave, Place, Skeleton};
use crate::physics::math::{Turn, V};

/// Degrees. How a limb may bend: 0 is straight.
#[derive(Clone, Copy, Debug)]
pub struct Limits {
    pub straight: f32,
    pub bent: f32,
    /// How far its top bone may turn from where it rests.
    pub swing: f32,
    /// From this part of its length on, it straightens ever more slowly, so that it never snaps straight. 1: all the way.
    pub soft: f32,
}

impl Limits {
    pub const LEG: Limits = Limits { straight: 2.0, bent: 150.0, swing: 120.0, soft: 0.99 };
    pub const ARM: Limits = Limits { straight: 2.0, bent: 145.0, swing: 170.0, soft: 0.97 };
}

/// Brings a limb's end to `target`, or as near as its bones and limits allow, turned as `end` says. `hint`: the way its middle goes
/// when it is straight. Returns how far short it falls.
#[allow(clippy::too_many_arguments)]
pub fn reach(skeleton: &Skeleton, pose: &mut [Place], model: &mut [Place], limb: &Limb, target: V, end: Option<Turn>, hint: V, limits: Limits) -> f32 {
    let (a, b, c) = (model[limb.top].at, model[limb.mid].at, model[limb.end].at);
    let (upper, lower) = ((b - a).len(), (c - b).len());
    if upper < 1e-5 || lower < 1e-5 {
        return (target - c).len();
    }
    // how far its end can be from its top
    let across = |degrees: f32| (upper * upper + lower * lower + 2.0 * upper * lower * wave(degrees / 360.0).1).max(0.0).sqrt();
    let whole = across(limits.straight);
    let far = soften((target - a).len(), whole * limits.soft, whole).max(across(limits.bent));
    let way = (target - a).unit_or((c - a).unit());
    // the middle keeps to the side it is on
    let was = (c - a).unit_or(way);
    let side = b - a - was * (b - a).dot(was);
    let side = if side.len() > upper * 0.02 { from_to(was, way).apply(side) } else { hint };
    let side = (side - way * side.dot(way)).unit_or((hint - way * hint.dot(way)).unit());
    let along = (upper * upper - lower * lower + far * far) / (2.0 * far.max(1e-6));
    let out = (upper * upper - along * along).max(0.0).sqrt();
    let mid = a + way * along + side * out;

    let turn = from_to((b - a).unit(), (mid - a).unit());
    let rest = skeleton.rest[limb.top].turn;
    let turned = turn.after(model[limb.top].turn).after(rest.back());
    let held = limit(turned, limits.swing).after(rest).after(model[limb.top].turn.back()).unit();
    let bend = from_to(turn.apply((c - b).unit()), (a + way * far - mid).unit());
    // if its top was held back, the rest keeps its bend
    let back = held.after(turn.back());
    let bend = back.after(bend).after(back.back());
    // its three bones, and then what hangs on them, once
    let above = skeleton.bones[limb.top].parent.map_or(Turn::NONE, |p| model[p].turn);
    let top = held.after(model[limb.top].turn);
    let mid = bend.after(held).after(model[limb.mid].turn);
    pose[limb.top].turn = above.back().after(top).unit();
    pose[limb.mid].turn = top.back().after(mid).unit();
    if let Some(end) = end {
        pose[limb.end].turn = mid.back().after(end).unit();
    }
    skeleton.place(pose, model, limb.top);
    (target - model[limb.end].at).len()
}

/// Ported from ozz-animation 0.17.0 (MIT, see THIRD_PARTY.md), SoftenTarget in ik_two_bone_job.cc.
fn soften(far: f32, from: f32, whole: f32) -> f32 {
    let room = whole - from;
    if far <= from || room <= 1e-6 {
        return far.min(whole);
    }
    let x = 3.0 + (far - from) / room;
    from + room - room * 81.0 / (x * x * x * x)
}

/// Turns a chain of bones so that the last one's `front` (the way it faces at rest) looks at `target`. Each bone: its part of
/// what turning is left, and the most it may turn, in degrees.
pub fn look(skeleton: &Skeleton, pose: &mut [Place], model: &mut [Place], chain: &[(usize, f32, f32)], front: V, target: V, weight: f32) {
    let Some(&(head, ..)) = chain.last() else { return };
    for &(bone, part, most) in chain {
        let now = model[head].turn.after(skeleton.rest[head].turn.back()).apply(front);
        let turn = from_to(now.unit(), (target - model[head].at).unit_or(now));
        skeleton.spin(pose, model, bone, limit(mix(Turn::NONE, turn, part * weight), most));
    }
}
