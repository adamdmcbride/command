//! A move told as a few poses, in text: README.md says how.
use super::body::{Limb, Rig};
use super::clip::Clip;
use super::ik::{reach, Limits};
use super::{about, Place, Skeleton, UP};
use crate::physics::math::V;

#[derive(Clone, Copy)]
enum What {
    /// A hand's or foot's place.
    End(Limb, bool),
    Hips,
    Turn(usize),
}

/// What one of its parts does: when, and three or six numbers.
struct Part {
    name: String,
    what: What,
    keys: Vec<(f32, [f32; 6])>,
}

impl Part {
    /// Through every key, going no further than the keys do (Fritsch and Carlson, 1980).
    fn at(&self, time: f32, around: Option<f32>) -> [f32; 6] {
        let many = self.keys.len() as isize;
        let key = |i: isize| match around {
            Some(all) => {
                let (time, x) = self.keys[i.rem_euclid(many) as usize];
                (time + i.div_euclid(many) as f32 * all, x)
            }
            None => self.keys[i.clamp(0, many - 1) as usize],
        };
        let i = self.keys.iter().take_while(|(at, _)| *at <= time).count() as isize - 1;
        let keys = [key(i - 1), key(i), key(i + 1), key(i + 2)];
        let long = keys[2].0 - keys[1].0;
        if long <= 0.0 {
            return keys[1].1;
        }
        let t = (time - keys[1].0) / long;
        std::array::from_fn(|k| {
            let steep = |a: usize| if keys[a + 1].0 > keys[a].0 { (keys[a + 1].1[k] - keys[a].1[k]) / (keys[a + 1].0 - keys[a].0) } else { 0.0 };
            let slope = |a: f32, b: f32| if a * b <= 0.0 { 0.0 } else { 2.0 * a * b / (a + b) };
            let (from, to) = (slope(steep(0), steep(1)) * long, slope(steep(1), steep(2)) * long);
            let (tt, ttt) = (t * t, t * t * t);
            (2.0 * ttt - 3.0 * tt + 1.0) * keys[1].1[k] + (ttt - 2.0 * tt + t) * from + (3.0 * tt - 2.0 * ttt) * keys[2].1[k] + (ttt - tt) * to
        })
    }
}

/// The move, and which bones it moves.
pub fn read(name: &str, text: &str, skeleton: &Skeleton, rig: Option<&Rig>, stands: &[Place]) -> Result<Clip, String> {
    let rig = rig.ok_or("only a body with legs and hips can be told moves")?;
    let (mut parts, mut events, mut last, mut loops): (Vec<Part>, Vec<(f32, String)>, f32, bool) = (Vec::new(), Vec::new(), 0.0, false);
    let mut stays = false;
    for (number, line) in text.lines().enumerate() {
        let wrong = |what: String| format!("line {}: {what}", number + 1);
        let line = line.split('#').next().unwrap_or("").trim();
        match line {
            "" => continue,
            "loop" => loops = true,
            "stay" => stays = true,
            _ => {}
        }
        if matches!(line, "loop" | "stay") {
            continue;
        }
        let (time, rest) = line.split_once(char::is_whitespace).unwrap_or((line, ""));
        let time: f32 = time.parse().ok().filter(|time: &f32| (last..=60.0).contains(time)).ok_or_else(|| wrong(format!("{time} is no time: a line is `SECONDS part numbers, part numbers`, each later than the one above")))?;
        last = time;
        for one in rest.split(',').map(str::trim).filter(|one| !one.is_empty()) {
            let words: Vec<&str> = one.split_whitespace().collect();
            if words[0] == "say" && words.len() == 2 {
                events.push((time, words[1].into()));
                continue;
            }
            let bone = skeleton.find(words[0]).ok_or_else(|| wrong(format!("no bone {}; there are {}", words[0], skeleton.bones.iter().map(|bone| bone.name.as_str()).collect::<Vec<_>>().join(" "))))?;
            let limb = |limbs: &[Limb]| limbs.iter().find(|limb| limb.end == bone).copied();
            let what = limb(&rig.arms).map(|limb| What::End(limb, true)).or(limb(&rig.legs).map(|limb| What::End(limb, false)))
                .unwrap_or(if bone == rig.hips { What::Hips } else { What::Turn(bone) });
            let numbers: Vec<f32> = words[1..].iter().filter_map(|word| word.parse().ok()).filter(|x: &f32| x.is_finite()).collect();
            let many = numbers.len();
            if many != words.len() - 1 || !(many == 3 || many == 6 && matches!(what, What::Hips)) {
                return Err(wrong(format!("{}: {}", words[0], match what {
                    What::End(..) => "three numbers, where it is: metres right, up and ahead of where the character stands",
                    What::Hips => "three numbers, how far they move: metres right, up and ahead; or three more, degrees as for other bones",
                    What::Turn(_) => "three numbers, how it turns: degrees ahead, to the right, and leaning right",
                })));
            }
            let key = (time, std::array::from_fn(|i| numbers.get(i).copied().unwrap_or(0.0)));
            match parts.iter_mut().find(|part| part.name == words[0]) {
                Some(part) if part.keys.last().is_some_and(|key| key.0 >= time) => return Err(wrong(format!("{} twice at {time}", words[0]))),
                Some(part) => part.keys.push(key),
                None => parts.push(Part { name: words[0].into(), what, keys: vec![key] }),
            }
        }
    }
    if parts.is_empty() || last < 0.05 {
        return Err("a move is lines as `0.4 hand.R 0.3 1.6 0.2, chest 10 0 0`, the last of them its end".into());
    }
    if loops {
        // its end is its start
        parts.iter_mut().filter(|part| part.keys.len() > 1).for_each(|part| part.keys.retain(|key| key.0 < last));
    }
    // what others hang on before what hangs on it, and what reaches after all of them
    parts.sort_by_key(|part| match part.what {
        What::Hips => (0, 0),
        What::Turn(bone) => (1, usize::MAX - skeleton.mask(bone).iter().filter(|x| **x > 0.0).count()),
        What::End(_, hand) => (2, usize::from(hand)),
    });
    let (front, right) = (rig.front, rig.front.cross(UP));
    let way = |x: &[f32]| right * x[0] + UP * x[1] + front * x[2];
    let turned = |x: &[f32]| about(UP, -x[1]).after(about(right, -x[0])).after(about(front, x[2]));
    let frames = ((last * 30.0).ceil() as usize).max(2) + usize::from(!loops);
    let mut places = Vec::with_capacity(frames * skeleton.bones.len());
    let mut still = Vec::new();
    skeleton.model(stands, &mut still);
    for frame in 0..frames {
        let time = last * frame as f32 / if loops { frames } else { frames - 1 } as f32;
        let (mut pose, mut model) = (stands.to_vec(), still.clone());
        let mut feet = rig.legs.clone();
        for part in &parts {
            let x = part.at(time, loops.then_some(last));
            match part.what {
                What::Hips => {
                    skeleton.shift(&mut pose, &mut model, rig.hips, way(&x));
                    skeleton.spin(&mut pose, &mut model, rig.hips, turned(&x[3..]));
                }
                What::Turn(bone) => skeleton.spin(&mut pose, &mut model, bone, turned(&x)),
                What::End(limb, hand) => {
                    feet.retain(|leg| leg.end != limb.end);
                    let (end, limits, hint) = if hand { (None, Limits::ARM, -UP - front) } else { (Some(still[limb.end].turn), Limits::LEG, front) };
                    reach(skeleton, &mut pose, &mut model, &limb, way(&x), end, hint, limits);
                }
            }
        }
        for leg in feet {
            reach(skeleton, &mut pose, &mut model, &leg, still[leg.end].at, Some(still[leg.end].turn), front, Limits::LEG);
        }
        places.extend(pose);
    }
    let mut clip = Clip::new(name, last, loops, skeleton.bones.len(), places)?;
    clip.find_planted(skeleton, rig);
    clip.travel = V::ZERO;
    clip.stays = stays;
    let mut mask = vec![0.0; skeleton.bones.len()];
    for part in &parts {
        let bone = match part.what {
            What::Hips => rig.hips,
            What::Turn(bone) => bone,
            What::End(limb, _) => limb.top,
        };
        skeleton.mask(bone).into_iter().enumerate().filter(|(_, x)| *x > 0.0).for_each(|(i, _)| mask[i] = 1.0);
    }
    clip.mask = Some(mask);
    Ok(events.into_iter().fold(clip, |clip, (time, name)| clip.event((time / last).min(0.999), &name)))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::physics::math::v;

    #[test]
    fn a_hand_goes_where_it_is_told() {
        let skeleton = Skeleton::person(1.75);
        let rig = Rig::find(&skeleton, v(0.0, 0.0, -1.0)).unwrap();
        let clip = read("wave", "0 hand.R 0.4 1.0 0.1\n0.5 hand.R 0.4 1.7 0.1, chest 0 10 0, say high\n1 hand.R 0.4 1.0 0.1", &skeleton, Some(&rig), &skeleton.pose()).unwrap();
        let (mut pose, mut model) = (skeleton.pose(), Vec::new());
        clip.lay(0.5, 1.0, None, &mut pose);
        skeleton.model(&pose, &mut model);
        let hand = model[skeleton.find("hand.R").unwrap()].at;
        assert!((hand - v(0.4, 1.7, -0.1)).len() < 0.05, "{hand:?}");
        let chest = model[skeleton.find("upper_arm.R").unwrap()].at;
        assert!(chest.z > 0.01, "turned right, its right arm goes back: {chest:?}");
        assert_eq!(clip.events[0].name, "high");
        for wrong in ["", "0 hand.R 1 2", "0 tail 1 2 3\n1 tail 0 0 0", "1 chest 0 0 0\n0.5 chest 0 0 0"] {
            assert!(read("x", wrong, &skeleton, Some(&rig), &skeleton.pose()).is_err(), "{wrong}");
        }
    }
}
