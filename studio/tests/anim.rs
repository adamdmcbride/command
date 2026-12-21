use command::anim::body::{gait, moves, Gait, Rig};
use command::anim::clip::Clip;
use command::anim::crowd::{Crowd, Kind};
use command::anim::ik::{look, reach, Limits};
use command::anim::machine::{usual, Machine};
use command::anim::pick::people;
use command::anim::retarget::retarget;
use command::anim::{about, from_to, limit, mix, wave, yaw, Bone, Place, Skeleton, UP};
use command::physics::{land::Land, math::{v, Turn, V}, World};

const DT: f32 = 1.0 / 60.0;
const FRONT: V = v(0.0, 0.0, -1.0);

fn person() -> Kind {
    let skeleton = Skeleton::person(1.75);
    let rig = Rig::find(&skeleton, FRONT).unwrap();
    let mut clips = moves(&skeleton, &rig, 1.4, 4.2);
    clips.extend(people(&skeleton, &rig).unwrap());
    let machine = Machine::read(&usual(1.4, 4.2), &clips, &skeleton).unwrap();
    Kind::new(skeleton, rig, clips, machine)
}
fn height(x: f32, z: f32) -> f32 {
    wave(x / 11.0).0 * 0.6 + wave(z / 9.0).1 * 0.5
}
fn hills() -> World {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let heights = (0..161 * 161).map(|i| height((i % 161) as f32 * 0.5 - 40.0, (i / 161) as f32 * 0.5 - 40.0)).collect();
    world.add_land(Land::new(161, 161, 0.5, heights).unwrap(), V::ZERO);
    world
}
fn flat(p: V) -> V {
    v(p.x, 0.0, p.z)
}
fn bone(kind: &Kind, crowd: &Crowd, id: usize, name: &str) -> V {
    let one = crowd.get(id).unwrap();
    one.place(FRONT).point(one.model[kind.skeleton.find(name).unwrap()].at)
}
fn valid(places: &[Place]) -> bool {
    places.iter().all(|p| p.at.len().is_finite() && ((p.turn.v.len2() + p.turn.w * p.turn.w) - 1.0).abs() < 1e-3)
}
fn angle(turn: Turn) -> f32 {
    2.0 * turn.v.len().atan2(turn.w.abs()).to_degrees()
}

#[test]
fn turns_are_right() {
    for i in -40..40 {
        let t = i as f32 * 0.037;
        let (s, c) = wave(t);
        let a = f64::from(t) * std::f64::consts::TAU;
        assert!((f64::from(s) - a.sin()).abs() < 1e-5 && (f64::from(c) - a.cos()).abs() < 1e-5, "{t}");
    }
    let turn = from_to(v(1.0, 0.0, 0.0), UP);
    assert!((turn.apply(v(1.0, 0.0, 0.0)) - UP).len() < 1e-5);
    assert!((from_to(UP, -UP).apply(UP) + UP).len() < 1e-5);
    assert!((angle(limit(about(UP, 100.0), 30.0)) - 30.0).abs() < 0.1);
    assert!((angle(mix(Turn::NONE, about(UP, 90.0), 0.5)) - 45.0).abs() < 0.1);
}

#[test]
fn a_skeleton_takes_bones_in_any_order_but_no_ring() {
    let bone = |name: &str, parent| Bone { name: name.into(), parent, rest: Place { at: UP, turn: Turn::NONE }, thick: 0.1 };
    let skeleton = Skeleton::new(vec![bone("b", Some(1)), bone("a", None)]).unwrap();
    assert_eq!(skeleton.rest[0].at, v(0.0, 2.0, 0.0));
    assert!(Skeleton::new(vec![bone("a", Some(1)), bone("b", Some(0))]).is_err());
    assert!(Skeleton::new(vec![bone("a", Some(9))]).is_err());
}

#[test]
fn blends_stay_valid() {
    let kind = person();
    let mut pose = kind.skeleton.pose();
    for i in 0..500 {
        let (a, b) = (&kind.clips[i % kind.clips.len()], &kind.clips[i * 7 % kind.clips.len()]);
        a.lay(i as f32 * 0.013 % 1.0, 0.5, None, &mut pose);
        b.add(i as f32 * 0.031 % 1.0, 0.7, None, &mut pose);
        assert!(valid(&pose), "{i}");
    }
    // a part of the body alone, and all of it when there is no mask
    let arm = kind.skeleton.find("upper_arm.L").unwrap();
    let mask = kind.skeleton.mask(arm);
    assert_eq!(mask.iter().filter(|w| **w > 0.0).count(), 3);
    assert!(mask[arm] > 0.0);
    let before = kind.skeleton.pose();
    let mut after = before.clone();
    kind.clips[5].lay(0.3, 1.0, Some(&mask), &mut after);
    for (i, (a, b)) in before.iter().zip(&after).enumerate() {
        assert!(a == b || mask[i] > 0.0, "{i}");
    }
    assert!(before[arm] != after[arm]);
}

#[test]
fn a_blend_by_direction_is_whole_and_exact() {
    let kind = person();
    let state = &kind.machine.states[kind.machine.state("move").unwrap()];
    let mut values = vec![0.0; kind.machine.values.len()];
    for i in 0..400 {
        (values[1], values[2]) = ((i % 20) as f32 * 0.4 - 3.0, (i / 20) as f32 * 0.4 - 4.0);
        let weights = state.blend(&values);
        assert!((weights.iter().sum::<f32>() - 1.0).abs() < 1e-4 && weights.iter().all(|w| *w >= 0.0), "{weights:?}");
    }
    (values[1], values[2]) = (4.2, 0.0);
    let weights = state.blend(&values);
    let run = state.clips.iter().position(|(clip, _)| kind.clips[*clip].name == "run").unwrap();
    assert!(weights[run] > 0.999, "{weights:?}");
}

#[test]
fn a_clip_made_by_code_plants_its_feet() {
    let kind = person();
    let rig = kind.rig.as_ref().unwrap();
    for (walk, most) in [(Gait::walk(0.0, 1.4), 0.004), (Gait::walk(-1.0, 0.0), 0.004), (Gait::run(4.2), 0.012)] {
        let clip = gait("g", &kind.skeleton, rig, walk);
        let mut model = Vec::new();
        for (i, leg) in rig.legs.iter().enumerate() {
            let mut first: Option<V> = None;
            let mut checked = 0;
            for k in 0..400 {
                let at = k as f32 / 400.0;
                let mut pose = kind.skeleton.pose();
                clip.lay(at, 1.0, None, &mut pose);
                kind.skeleton.model(&pose, &mut model);
                let here = model[leg.end].at + clip.travel * at;
                if clip.plant(at, i) < 1.0 {
                    first = None;
                } else {
                    checked += 1;
                    let start = *first.get_or_insert(here);
                    assert!((here - start).len() < most, "slid {} at {at} in {walk:?}", (here - start).len());
                }
            }
            assert!(checked > 80, "{checked}");
        }
    }
}

#[test]
fn root_motion_is_taken_out_and_given_back() {
    // one bone that goes 2 m ahead and a quarter round in a second
    let frames: Vec<Place> = (0..30).map(|i| {
        let t = i as f32 / 29.0;
        Place { at: v(0.0, 1.0, -2.0 * t), turn: about(UP, 90.0 * t) }
    }).collect();
    let mut clip = Clip::new("go", 1.0, false, 1, frames).unwrap();
    clip.take_root(0);
    let end = clip.moved(0.0, 1.0);
    assert!((end.at - v(0.0, 0.0, -2.0)).len() < 1e-3, "{end:?}");
    assert!((angle(end.turn) - 90.0).abs() < 0.1, "{end:?}");
    let left = clip.bone(0.7, 0);
    assert!((left.at - v(0.0, 1.0, 0.0)).len() < 1e-3 && angle(left.turn) < 0.2, "{left:?}");
    // in parts it comes to the same
    let parts = clip.moved(0.4, 1.0).on(clip.moved(0.0, 0.4));
    assert!((parts.at - end.at).len() < 1e-3 && (parts.turn.w - end.turn.w).abs() < 1e-3, "{parts:?}");
}

#[test]
fn a_rooted_character_goes_where_its_clip_goes() {
    let mut crowd = Crowd::new(person());
    let id = crowd.add(V::ZERO, FRONT);
    let one = crowd.change(id).unwrap();
    one.rooted = true;
    one.values[1] = 1.4;
    for _ in 0..300 {
        crowd.update(DT, V::ZERO, None);
    }
    let at = crowd.get(id).unwrap().at;
    assert!((at.z + 1.4 * 5.0).abs() < 0.5 && at.x.abs() < 0.1, "{at:?}");
}

#[test]
fn a_limb_reaches_or_stops_at_its_limit() {
    let kind = person();
    let rig = kind.rig.as_ref().unwrap();
    for (leg, hint, limits) in [(rig.legs[0], FRONT, Limits::LEG), (rig.arms[1], -UP, Limits::ARM)] {
        let length = leg.length(&kind.skeleton);
        let top = kind.skeleton.rest[leg.top].at;
        for i in 0..300 {
            let way = v(wave(i as f32 * 0.37).0, -0.6 + wave(i as f32 * 0.11).0 * 0.5, wave(i as f32 * 0.23).1).unit();
            let far = length * (0.3 + 1.2 * i as f32 / 300.0);
            let (mut pose, mut model) = (kind.skeleton.pose(), kind.skeleton.rest.clone());
            let short = reach(&kind.skeleton, &mut pose, &mut model, &leg, top + way * far, None, hint, limits);
            assert!(valid(&pose));
            let bend = {
                let (a, b, c) = (model[leg.top].at, model[leg.mid].at, model[leg.end].at);
                (b - a).unit().dot((c - b).unit()).clamp(-1.0, 1.0).acos().to_degrees()
            };
            assert!(bend > limits.straight - 0.6 && bend < limits.bent + 0.5, "bent {bend}");
            let swing = angle(model[leg.top].turn.after(kind.skeleton.rest[leg.top].turn.back()));
            assert!(swing < limits.swing + 0.5, "swung {swing}");
            if far < length * limits.soft * 0.99 && swing < limits.swing - 1.0 && bend < limits.bent - 1.0 {
                assert!(short < 1e-3, "short by {short} at {far} of {length}");
            } else if far > length {
                assert!(short > far - length - 1e-3 && (swing > limits.swing - 1.0 || short < far - length * 0.95), "{short} {far}");
            }
        }
    }
    // a held hip: no further than its limit, though the target is
    let (mut pose, mut model) = (kind.skeleton.pose(), kind.skeleton.rest.clone());
    let leg = rig.legs[0];
    let held = Limits { swing: 20.0, ..Limits::LEG };
    let short = reach(&kind.skeleton, &mut pose, &mut model, &leg, kind.skeleton.rest[leg.top].at + FRONT * 0.7, None, FRONT, held);
    assert!(short > 0.1 && (angle(model[leg.top].turn) - 20.0).abs() < 0.5, "{short} {}", angle(model[leg.top].turn));
}

#[test]
fn a_leg_straightens_without_a_snap() {
    let kind = person();
    let leg = kind.rig.as_ref().unwrap().legs[0];
    let (top, length) = (kind.skeleton.rest[leg.top].at, leg.length(&kind.skeleton));
    let knee = |far: f32| {
        let (mut pose, mut model) = (kind.skeleton.pose(), kind.skeleton.rest.clone());
        reach(&kind.skeleton, &mut pose, &mut model, &leg, top - UP * far, None, FRONT, Limits::LEG);
        model[leg.mid].at
    };
    let mut last = knee(length * 0.9);
    for i in 0..400 {
        let now = knee(length * (0.9 + i as f32 * 0.0005));
        assert!((now - last).len() < length * 0.006, "{i}: {}", (now - last).len() / length);
        last = now;
    }
}

#[test]
fn a_head_looks_and_stops_at_its_limit() {
    let kind = person();
    let find = |name: &str| kind.skeleton.find(name).unwrap();
    let chain = [(find("chest"), 0.25, 25.0), (find("neck"), 0.4, 30.0), (find("head"), 1.0, 40.0)];
    let off = |target: V| {
        let (mut pose, mut model) = (kind.skeleton.pose(), kind.skeleton.rest.clone());
        look(&kind.skeleton, &mut pose, &mut model, &chain, FRONT, target, 1.0);
        let head = model[find("head")];
        let way = head.turn.apply(FRONT);
        (way.dot((target - head.at).unit()).acos().to_degrees(), way.dot(FRONT).acos().to_degrees())
    };
    assert!(off(v(3.0, 2.0, -3.0)).0 < 2.0, "{:?}", off(v(3.0, 2.0, -3.0)));
    let (miss, turned) = off(v(0.3, 1.6, 5.0));
    assert!(miss > 30.0 && turned > 80.0 && turned < 96.0, "{miss} {turned}");
}

#[test]
fn states_are_read_and_what_is_wrong_is_said() {
    let kind = person();
    let wrong = |text: &str| Machine::read(text, &kind.clips, &kind.skeleton).unwrap_err();
    assert_eq!(wrong("state a\n\tclip wlak"), "line 2: no clip wlak; there are idle, walk, back, left, right, run, jump, fall, land");
    assert!(wrong("state a\n\tclip idle\ngo a b when floor").starts_with("line 3: no state b"));
    assert!(wrong("state a\n\tclip idle\ngo a a when speed >> 2").contains("is no test"));
    assert!(wrong("state a\n\tclip idle\n\tclip run").contains("by what they blend"));
    assert!(wrong("stat a").starts_with("line 1: `stat a` is not understood"));
    let text = "state a\n\tclip idle # rest\nstate b\n\tclip run\ngo a b when angry > 2 and not tired fade 0.5\nover jump by wave from upper_arm.L add";
    let machine = Machine::read(text, &kind.clips, &kind.skeleton).unwrap();
    let mut values = vec![0.0; machine.values.len()];
    assert!(machine.next(0, &values).is_none());
    values[machine.value("angry").unwrap()] = 3.0;
    let rule = machine.next(0, &values).unwrap();
    assert_eq!((rule.to, machine.why(rule, &values).as_str()), (1, "angry 3.00 > 2 and not tired"));
    values[machine.value("tired").unwrap()] = 1.0;
    assert!(machine.next(0, &values).is_none());
    assert_eq!(machine.overs.len(), 1);
}

/// A walker and its character, walked for some steps; what is checked each step is given the crowd.
fn walked(steps: usize, speed: impl Fn(usize) -> (V, f32), mut check: impl FnMut(usize, &Kind, &Crowd, &World)) -> Crowd {
    let mut world = hills();
    let body = world.add_walker(0.3, 1.75, v(0.0, 2.2, 0.0), 70.0);
    let kind = person();
    let mut crowd = Crowd::new(kind.clone());
    let id = crowd.add(V::ZERO, FRONT);
    crowd.change(id).unwrap().walker = Some(body);
    for i in 0..steps {
        let (speed, jump) = speed(i);
        world.walk(body, speed, jump);
        world.step(DT);
        crowd.update(DT, crowd.get(id).unwrap().at, Some(&world));
        check(i, &kind, &crowd, &world);
    }
    crowd
}

#[test]
fn it_idles_walks_runs_jumps_and_lands_and_says_why() {
    let crowd = walked(420, |i| (FRONT * if i < 60 { 0.0 } else if i < 160 { 1.4 } else { 4.2 }, if i == 260 { 5.0 } else { 0.0 }), |_, _, _, _| {});
    let trace = &crowd.get(0).unwrap().trace;
    let told = trace.iter().map(|line| line.split("s ").nth(1).unwrap().split(':').next().unwrap()).collect::<Vec<_>>();
    let wanted = ["idle -> move", "move -> jump", "jump -> fall", "fall -> land", "land -> move"];
    let mut next = 0;
    for line in &told {
        if next < wanted.len() && *line == wanted[next] {
            next += 1;
        }
    }
    assert_eq!(next, wanted.len(), "{trace:#?}");
    assert!(trace.iter().any(|line| line.contains("speed 1.4") && line.contains("> 0.2")), "{trace:#?}");
}

#[test]
fn clip_events_keep_their_indices_across_loops_and_a_full_queue() {
    use command::anim::clip::Event;
    let mut kind = person();
    for clip in &mut kind.clips {
        clip.events.clear();
    }
    let mut overlay = kind.clips[0].clone();
    overlay.loops = true;
    for at in [0.125, 0.875, 0.0, 0.875] {
        overlay.events.push(Event { at, name: "hit".into() });
    }
    let times = |to| overlay.passed(0.875, to).map(|e| e.at).collect::<Vec<_>>();
    assert_eq!(times(1.125), [0.875, 0.0, 0.875]);
    assert_eq!(times(1.25), [0.125, 0.875, 0.0, 0.875]);

    overlay.events.resize(80, Event { at: 0.0, name: "hit".into() });
    let index = kind.clips.len();
    kind.clips.push(overlay);
    let mut crowd = Crowd::new(kind);
    let id = crowd.add(V::ZERO, FRONT);
    let one = crowd.change(id).unwrap();
    one.events.push((0, 0));
    one.act(Some(index), 1.0);
    crowd.update(DT, V::ZERO, None);
    let events = &crowd.get(id).unwrap().events;
    assert_eq!(events.len(), 64);
    assert_eq!(events[0], (0, 0));
    assert_eq!(events[1], (index as u16, 2));
    assert_eq!(events[2..], (4..66).map(|i| (index as u16, i)).collect::<Vec<_>>());
}

#[test]
fn it_steps_twice_a_stride() {
    let mut crowd = walked(660, |i| (if i < 60 { V::ZERO } else { FRONT * 1.4 }, 0.0), |_, _, _, _| {});
    let events = std::mem::take(&mut crowd.change(0).unwrap().events);
    let steps = events.iter().filter(|(clip, event)| crowd.kind.clips[*clip as usize].events[*event as usize].name == "step").count();
    // 10 s of a stride of about 0.8 s
    assert!((18..=27).contains(&steps), "{steps}");
}

/// The most a planted foot slides in one stand, and the most it is off the ground, walking at a speed.
fn slide(speed: f32) -> (f32, f32) {
    let mut pins: [Option<V>; 2] = [None; 2];
    let (mut slid, mut off, mut stands) = (0.0_f32, 0.0_f32, 0);
    walked(600, |i| (if i < 60 { V::ZERO } else { v(-0.5, 0.0, -0.866) * speed }, 0.0), |i, kind, crowd, _| {
        if i < 150 {
            return;
        }
        let one = crowd.get(0).unwrap();
        for (k, name) in ["foot.L", "foot.R"].into_iter().enumerate() {
            let here = bone(kind, crowd, 0, name);
            assert!(!one.stepping(k), "a foot lost its place at {speed} m/s");
            if one.planted(k) > 0.99 {
                if pins[k].is_none() {
                    stands += 1;
                }
                let pin = *pins[k].get_or_insert(here);
                slid = slid.max(flat(here - pin).len());
                off = off.max((here.y - height(here.x, here.z) - kind.skeleton.rest[kind.skeleton.find(name).unwrap()].at.y).abs());
            } else {
                pins[k] = None;
            }
        }
    });
    assert!(stands > 10, "{stands}");
    (slid, off)
}

#[test]
fn planted_feet_stay_put_on_hills() {
    for (speed, most) in [(1.4, 0.02), (2.8, 0.03), (4.2, 0.04)] {
        let (slid, off) = slide(speed);
        println!("{speed} m/s: slid {:.1} mm, {:.1} mm off the ground", slid * 1000.0, off * 1000.0);
        assert!(slid < most, "slid {slid} at {speed}");
        assert!(off < 0.04, "{off} off the ground at {speed}");
    }
}

#[test]
fn it_stops_with_its_feet_under_it() {
    let crowd = walked(300, |i| (if i > 60 && i < 187 { FRONT * 4.2 } else { V::ZERO }, 0.0), |_, _, _, _| {});
    let one = crowd.get(0).unwrap();
    for name in ["foot.L", "foot.R"] {
        let i = crowd.kind.skeleton.find(name).unwrap();
        let off = flat(one.model[i].at - crowd.kind.skeleton.rest[i].at).len();
        assert!(off < 0.12, "{name} {off}");
    }
}

#[test]
fn nothing_jerks_when_the_state_changes() {
    let mut last: Option<Vec<Place>> = None;
    let mut most: f32 = 0.0;
    walked(500, |i| (FRONT * if i % 200 < 60 { 0.0 } else { 3.0 }, if i == 180 || i == 300 { 5.0 } else { 0.0 }), |i, _, crowd, _| {
        let model = &crowd.get(0).unwrap().model;
        assert!(valid(model));
        if let Some(last) = last.replace(model.clone()).filter(|_| i > 70) {
            for (a, b) in last.iter().zip(model) {
                most = most.max((a.at - b.at).len() / DT);
            }
        }
    });
    // a running foot goes some 10 m/s past the hips
    assert!(most < 16.0, "a bone went {most} m/s");
}

#[test]
fn the_same_bits_on_one_and_eight_threads() {
    let run = |threads: usize| {
        let mut world = hills();
        let mut crowd = Crowd::new(person());
        crowd.most_threads = threads;
        for i in 0..300 {
            let body = world.add_walker(0.3, 1.75, v((i % 20) as f32 * 3.0 - 30.0, 2.2, (i / 20) as f32 * 3.0 - 22.0), 70.0);
            let id = crowd.add(V::ZERO, FRONT);
            crowd.change(id).unwrap().walker = Some(body);
        }
        for i in 0..150 {
            for body in 1..=300 {
                let way = v(wave(body as f32 * 0.137).0, 0.0, wave(body as f32 * 0.137).1);
                world.walk(body, way * (body % 5) as f32, if (i + body) % 90 == 0 { 5.0 } else { 0.0 });
            }
            world.step(DT);
            crowd.update(DT, V::ZERO, Some(&world));
        }
        (crowd.hash(), world.hash())
    };
    let one = run(1);
    assert_eq!(one, run(8));
    assert_eq!(one, run(3));
}

#[test]
fn far_ones_are_posed_less_often() {
    let mut crowd = Crowd::new(person());
    let ids: Vec<usize> = [10.0, 40.0, 80.0, 500.0].iter().map(|z| crowd.add(v(0.0, 0.0, *z), FRONT)).collect();
    let mut posed = [0; 4];
    for _ in 0..64 {
        crowd.update(DT, V::ZERO, None);
        ids.iter().enumerate().for_each(|(i, id)| posed[i] += usize::from(crowd.get(*id).unwrap().fresh));
    }
    assert_eq!(posed, [64, 32, 16, 8]);
}

#[test]
fn skin_holds_together() {
    let kind = person();
    let skeleton = &kind.skeleton;
    let mut torn: f32 = 0.0;
    for i in 0..4000 {
        // on the flesh of a bone
        let bone = 1 + i % (skeleton.bones.len() - 1);
        let (from, to) = (skeleton.rest[skeleton.bones[bone].parent.unwrap()].at, skeleton.rest[bone].at);
        let out = v(wave(i as f32 * 0.31).0, wave(i as f32 * 0.13).0, wave(i as f32 * 0.17).1).unit();
        let p = from.mix(to, (i as f32 * 0.0173) % 1.0) + out * skeleton.bones[bone].thick;
        let all = skeleton.weights(p);
        assert!((all.iter().map(|(_, w)| w).sum::<f32>() - 1.0).abs() < 1e-4);
        // a near point has nearly the same: no tears
        let next = skeleton.weights(p + v(0.0001, 0.0, 0.0001));
        let mut apart = 0.0;
        for bone in 0..skeleton.bones.len() as u16 {
            let of = |all: &[(u16, f32); 4]| all.iter().filter(|(b, w)| *b == bone && *w > 0.0).map(|(_, w)| w).sum::<f32>();
            apart += (of(&all) - of(&next)).abs();
        }
        torn = torn.max(apart);
    }
    assert!(torn < 0.15, "{torn}");
    // a leg's points go with that leg alone, even where the two nearly touch
    for i in 0..60 {
        let p = v(-0.004, 0.1 + i as f32 * 0.01, -0.01);
        assert!(skeleton.weights(p).iter().all(|(bone, w)| *w == 0.0 || !skeleton.bones[*bone as usize].name.ends_with(".R")), "{p:?}");
    }
}

#[test]
fn four_legs_walk_too() {
    let mut bones = vec![Bone { name: "hips".into(), parent: None, rest: Place { at: v(0.0, 0.8, 0.0), turn: Turn::NONE }, thick: 0.15 }];
    for (name, x, z) in [("FL", -0.2, -0.5), ("FR", 0.2, -0.5), ("BL", -0.2, 0.5), ("BR", 0.2, 0.5)] {
        let first = bones.len();
        let mut add = |part: &str, parent: usize, at: V| bones.push(Bone { name: format!("{part}.{name}"), parent: Some(parent), rest: Place { at, turn: Turn::NONE }, thick: 0.05 });
        add("thigh", 0, v(x, 0.0, z));
        add("shin", first, v(0.0, -0.38, -0.02));
        add("foot", first + 1, v(0.0, -0.36, 0.02));
    }
    let skeleton = Skeleton::new(bones).unwrap();
    let rig = Rig::find(&skeleton, FRONT).unwrap();
    assert_eq!(rig.legs.len(), 4);
    let clip = gait("trot", &skeleton, &rig, Gait::walk(0.0, 1.2));
    // each with the one across
    for at in [0.1, 0.4, 0.6, 0.9] {
        assert_eq!(clip.plant(at, 0), clip.plant(at, 3), "{at}");
    }
    let mut pose = skeleton.pose();
    clip.lay(0.37, 1.0, None, &mut pose);
    assert!(valid(&pose));
}

/// How fast the bones' speeds change in the step in which the state changes, beside how fast in all others: metres a second, the most.
fn kicks() -> (f32, f32) {
    let mut kind = person();
    // hit while it runs: at once out of one thing into another
    let text = "state move\n by ahead\n clip idle at 0\n clip run at 4.2\nstate hit\n clip jump once\ngo move hit when hurt fade 0.15\ngo hit move when time > 0.08 fade 0.15";
    kind.machine = Machine::read(text, &kind.clips, &kind.skeleton).unwrap();
    let mut crowd = Crowd::new(kind);
    let id = crowd.add(V::ZERO, FRONT);
    let hurt = crowd.kind.machine.value("hurt").unwrap();
    let mut seen: Vec<Vec<V>> = Vec::new();
    let (mut at_change, mut else_most, mut said) = (0.0_f32, 0.0_f32, 0);
    for i in 0..1200 {
        let one = crowd.change(id).unwrap();
        (one.velocity, one.floor) = (FRONT * 4.2, false);
        one.values[hurt] = f32::from(i > 60 && i % 37 == 0);
        crowd.update(DT, V::ZERO, None);
        let one = crowd.get(id).unwrap();
        seen.push(one.model.iter().map(|place| place.at).collect());
        let changed = one.trace.len() > said;
        crowd.change(id).unwrap().trace.clear();
        said = 0;
        if i > 64 {
            for ((a, b), c) in seen[i - 2].iter().zip(&seen[i - 1]).zip(&seen[i]) {
                let kick = (*c - *b * 2.0 + *a).len() / DT;
                let most = if changed { &mut at_change } else { &mut else_most };
                *most = most.max(kick);
            }
        }
    }
    (at_change, else_most)
}

#[test]
fn speed_is_kept_when_the_state_changes() {
    let (at_change, others) = kicks();
    println!("kick at a change {at_change:.2} m/s, else {others:.2}");
    assert!(at_change < others, "{at_change} {others}");
}

#[test]
fn motion_for_one_body_goes_on_another() {
    let ours = Skeleton::person(1.75);
    // the same body under other names, bigger, facing +z, its arms straight out, and its bones' own axes every which way
    let names = [("hips", "mixamorig:Hips"), ("spine", "mixamorig:Spine"), ("chest", "mixamorig:Spine2"), ("neck", "mixamorig:Neck"), ("head", "mixamorig:Head"),
        ("upper_arm.L", "mixamorig:LeftArm"), ("forearm.L", "mixamorig:LeftForeArm"), ("hand.L", "mixamorig:LeftHand"), ("thigh.L", "mixamorig:LeftUpLeg"),
        ("shin.L", "mixamorig:LeftLeg"), ("foot.L", "mixamorig:LeftFoot"), ("toe.L", "mixamorig:LeftToeBase"), ("upper_arm.R", "UpperArm_R"), ("forearm.R", "lowerarm_r"),
        ("hand.R", "Wrist.R"), ("thigh.R", "DEF-thigh.R"), ("shin.R", "calf_r"), ("foot.R", "r_ankle"), ("toe.R", "ball_r")];
    let half = yaw(FRONT, -FRONT);
    let mut rest: Vec<Place> = ours.rest.iter().enumerate().map(|(i, place)| Place { at: half.apply(place.at) * 1.5, turn: about(v(0.3, 1.0, i as f32), 37.0 * i as f32) }).collect();
    for (i, bone) in ours.bones.iter().enumerate() {
        if bone.name.starts_with("forearm") || bone.name.starts_with("hand") {
            let parent = bone.parent.unwrap();
            let long = (ours.rest[i].at - ours.rest[parent].at).len() * 1.5;
            rest[i].at = rest[parent].at + v(if bone.name.ends_with('L') { long } else { -long }, 0.0, 0.0);
        }
    }
    let bones = ours.bones.iter().enumerate().map(|(i, bone)| {
        let name = names.iter().find(|(our, _)| *our == bone.name).unwrap().1.into();
        Bone { name, parent: bone.parent, rest: bone.parent.map_or(rest[i], |p| rest[i].on(rest[p].back())), thick: 0.05 }
    }).collect();
    let theirs = Skeleton::new(bones).unwrap();
    let rig = Rig::find(&theirs, -FRONT).unwrap();
    let make = |skeleton: &Skeleton, rig: &Rig| moves(skeleton, rig, 1.4, 4.2);
    let (run, seconds) = (make(&theirs, &rig).into_iter().find(|clip| clip.name == "run").unwrap(), 12);
    let poses: Vec<Place> = (0..seconds).flat_map(|f| (0..theirs.bones.len()).map(move |b| (f, b))).map(|(f, b)| run.bone(f as f32 / seconds as f32, b)).collect();
    let put = retarget(&theirs, &ours, &poses).unwrap();
    let (mut a, mut b) = (Vec::new(), Vec::new());
    for f in 0..seconds {
        theirs.model(&poses[f * 19..][..19], &mut a);
        ours.model(&put[f * 19..][..19], &mut b);
        for (i, bone) in ours.bones.iter().enumerate() {
            let Some(p) = bone.parent.filter(|_| !bone.name.starts_with("toe") && !bone.name.starts_with("spine") && !bone.name.starts_with("chest") && !bone.name.starts_with("neck")) else { continue };
            let (them, us) = (half.apply(a[i].at - a[p].at).unit(), (b[i].at - b[p].at).unit());
            assert!(them.dot(us) > 0.995, "{f} {}: {them:?} {us:?}", bone.name);
            // and no bone is longer or shorter
            assert!(((b[i].at - b[p].at).len() - (ours.rest[i].at - ours.rest[p].at).len()).abs() < 1e-4);
        }
        let rise = |m: &[Place], skeleton: &Skeleton| m[0].at.y - skeleton.rest[0].at.y;
        assert!((rise(&a, &theirs) / 1.5 - rise(&b, &ours)).abs() < 0.01, "{} {}", rise(&a, &theirs), rise(&b, &ours));
    }
    // onto itself, nothing changes
    let same = retarget(&theirs, &theirs, &poses).unwrap();
    for (a, b) in same.iter().zip(&poses) {
        assert!((a.at - b.at).len() < 1e-4 && a.turn.back().after(b.turn).v.len() < 1e-3, "{a:?} {b:?}");
    }
}

#[test]
fn it_walks_as_recorded_people_do() {
    let clip = |frames, walking: fn(usize) -> f32| {
        let crowd = walked(frames, |i| (FRONT * walking(i), 0.0), |_, _, _, _| {});
        crowd.kind.clips[crowd.get(0).unwrap().playing().0].name.clone()
    };
    // Walk1, then Run1 or a turn in it, then as code has it
    assert_eq!(clip(200, |i| if i < 60 { 0.0 } else { 1.4 }), "recorded 0");
    assert!(["recorded 3", "recorded 4"].contains(&clip(200, |i| if i < 60 { 0.0 } else { 2.6 }).as_str()));
    assert_eq!(clip(200, |i| if i < 60 { 0.0 } else { 5.0 }), "run");
    // it stops as they do, and stands
    assert!(clip(210, |i| if (60..200).contains(&i) { 1.4 } else { 0.0 }).starts_with("recorded "));
    assert_eq!(clip(300, |i| if (60..200).contains(&i) { 1.4 } else { 0.0 }), "idle");
}
