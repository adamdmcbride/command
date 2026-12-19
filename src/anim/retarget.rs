//! Motion made for one body, put on another: bones are matched by what their names mean, and each turns as its match does.
//! After what Godot's RetargetModifier3D does, with the bones' maps and both resting poses found here.
use super::{from_to, yaw, Place, Skeleton, UP};
use crate::physics::math::{v, Turn, V};

/// Which side a bone is on (l, r or neither), and what it is.
fn meaning(name: &str) -> (char, String) {
    let name = name.rsplit([':', '|']).next().unwrap_or(name);
    // words, lower case; a new one at each capital after a small letter
    let mut words: Vec<String> = vec![String::new()];
    let mut small = false;
    for c in name.chars() {
        if !c.is_alphanumeric() || (c.is_uppercase() && small) {
            words.push(String::new());
        }
        if c.is_alphanumeric() {
            words.last_mut().unwrap().extend(c.to_lowercase());
        }
        small = c.is_lowercase();
    }
    let mut side = ' ';
    let mut what = String::new();
    for word in words {
        // a side may be joined on, as in leftupleg
        let (its, rest) = match word.as_str() {
            "l" | "left" => ('l', ""),
            "r" | "right" => ('r', ""),
            "def" | "org" | "bip" | "bip01" | "bip001" | "j" | "c" | "cc" | "base" | "bone" | "jnt" | "joint" | "mixamorig" => (' ', ""),
            word => word.strip_prefix("left").map(|rest| ('l', rest)).or(word.strip_prefix("right").map(|rest| ('r', rest))).unwrap_or((' ', word)),
        };
        side = if its == ' ' { side } else { its };
        let number = rest.trim_start_matches('0');
        what += if rest.chars().all(|c| c.is_ascii_digit()) { number } else { rest };
    }
    let what = what.replace('0', "");
    let same = match what.as_str() {
        "hip" | "pelvis" => "hips",
        "thigh" | "upleg" => "upperleg",
        "leg" | "shin" | "calf" | "knee" => "lowerleg",
        "ankle" => "foot",
        "toes" | "toebase" | "ball" => "toe",
        "clavicle" | "collar" => "shoulder",
        "arm" | "uparm" => "upperarm",
        "forearm" | "elbow" => "lowerarm",
        "wrist" => "hand",
        "neck1" => "neck",
        "chest" | "upperchest" | "torso" | "abdomen" => "spine",
        what if what.starts_with("spine") => "spine",
        what => what.strip_prefix("hand").filter(|finger| !finger.is_empty()).unwrap_or(what),
    };
    (side, same.into())
}

/// For each bone of `to`, its match in `from`.
fn matches(from: &Skeleton, to: &Skeleton) -> Vec<Option<usize>> {
    let [their, our] = [from, to].map(|skeleton| skeleton.bones.iter().map(|bone| meaning(&bone.name)).collect::<Vec<_>>());
    let spine = |skeleton: &Skeleton, all: &[(char, String)]| -> Vec<usize> { skeleton.order.iter().copied().filter(|i| all[*i].1 == "spine").collect() };
    let (their_spine, our_spine) = (spine(from, &their), spine(to, &our));
    our.iter().enumerate().map(|(i, what)| {
        if let Some(k) = our_spine.iter().position(|bone| *bone == i) {
            // as far up: the last goes with the last
            return their_spine.get(((k + 1) * their_spine.len()).div_ceil(our_spine.len()).max(1) - 1).copied();
        }
        from.find(&to.bones[i].name).or_else(|| their.iter().position(|other| other == what))
    }).collect()
}

/// The way a skeleton faces, by which of its thighs is its right one.
fn front(skeleton: &Skeleton) -> V {
    let thigh = |side: char| skeleton.bones.iter().position(|bone| meaning(&bone.name) == (side, "upperleg".into())).map(|i| skeleton.rest[i].at);
    let right = thigh('r').zip(thigh('l')).map_or(V::ZERO, |(r, l)| r - l);
    UP.cross(v(right.x, 0.0, right.z)).unit()
}

/// The hips of both, the turn about y from one's front to the other's, and how much bigger the second is.
fn fitted(from: &Skeleton, to: &Skeleton, matched: &[Option<usize>]) -> Result<(usize, Turn, f32), String> {
    let hips = (0..to.bones.len()).find(|i| matched[*i].is_some() && meaning(&to.bones[*i].name).1 == "hips");
    let Some((hips, their_hips)) = hips.and_then(|i| Some((i, matched[i]?))) else {
        return Err("no bone of the two skeletons is hips (or pelvis): name one so in both".into());
    };
    let (theirs, ours) = (front(from), front(to));
    let about = if theirs.len2() > 0.0 && ours.len2() > 0.0 { yaw(theirs, ours) } else { Turn::NONE };
    let high = |skeleton: &Skeleton, hips: usize| skeleton.rest[hips].at.y - skeleton.rest.iter().map(|place| place.at.y).fold(f32::MAX, f32::min);
    Ok((hips, about, high(to, hips) / high(from, their_hips).max(1e-4)))
}

/// The turn and the size that take one skeleton's way over the ground to another's.
pub fn fit(from: &Skeleton, to: &Skeleton) -> Result<(Turn, f32), String> {
    fitted(from, to, &matches(from, to)).map(|(_, about, size)| (about, size))
}

/// Poses of `from` (frame by frame, each bone told from its parent) as poses of `to`.
pub fn retarget(from: &Skeleton, to: &Skeleton, poses: &[Place]) -> Result<Vec<Place>, String> {
    let matched = matches(from, to);
    let what: Vec<String> = to.bones.iter().map(|bone| meaning(&bone.name).1).collect();
    let (hips, about, size) = fitted(from, to, &matched)?;

    // the turn that takes our limb, at rest, to lie as theirs does
    let mut lie = vec![Turn::NONE; to.bones.len()];
    for &i in &to.order {
        let limb = matches!(what[i].as_str(), "upperarm" | "lowerarm" | "upperleg" | "lowerleg");
        let next = (0..to.bones.len()).find(|k| to.bones[*k].parent == Some(i) && matches!(what[*k].as_str(), "lowerarm" | "hand" | "lowerleg" | "foot"));
        lie[i] = match (limb, matched[i], next, next.and_then(|next| matched[next])) {
            (true, Some(m), Some(next), Some(their_next)) => {
                let (us, them) = (to.rest[next].at - to.rest[i].at, about.apply(from.rest[their_next].at - from.rest[m].at));
                from_to(us.unit(), them.unit())
            }
            // hands and fingers go on as the arm does; feet stand
            _ if matches!(what[i].as_str(), "foot" | "toe") => Turn::NONE,
            _ => to.bones[i].parent.map_or(Turn::NONE, |parent| lie[parent]),
        };
    }
    // bones that carry the hips about, too
    let mut carries = vec![false; to.bones.len()];
    let mut up = Some(hips);
    while let Some(i) = up {
        carries[i] = matched[i].is_some();
        up = to.bones[i].parent;
    }

    let mut all = Vec::with_capacity(poses.len() / from.bones.len().max(1) * to.bones.len());
    let (mut theirs, mut ours) = (Vec::new(), vec![Place::NONE; to.bones.len()]);
    for frame in poses.chunks_exact(from.bones.len()) {
        from.model(frame, &mut theirs);
        let first = all.len();
        all.resize(first + to.bones.len(), Place::NONE);
        for &i in &to.order {
            let parent = to.bones[i].parent.map_or(Place::NONE, |parent| ours[parent]);
            let mut here = to.bones[i].rest.on(parent);
            if let Some(m) = matched[i] {
                let by = about.after(theirs[m].turn).after(from.rest[m].turn.back()).after(about.back());
                here.turn = by.after(lie[i]).after(to.rest[i].turn).unit();
                if carries[i] {
                    here.at = to.rest[i].at + about.apply(theirs[m].at - from.rest[m].at) * size;
                }
            }
            ours[i] = here;
            all[first + i] = here.on(parent.back());
        }
    }
    Ok(all)
}
