//! Characters walking over hills: the time of an update. `crowd [THREADS]`
use command::anim::{body::{moves, Rig}, clip::Clip, crowd::{Crowd, Kind}, ik::{reach, Limits}, pick::people, machine::{usual, Machine}, wave, Skeleton};
use command::physics::{land::Land, math::{v, V}, World};

fn main() {
    let threads = std::env::args().nth(1).and_then(|text| text.parse().ok()).unwrap_or(0);
    let skeleton = Skeleton::person(1.75);
    let rig = Rig::find(&skeleton, v(0.0, 0.0, -1.0)).unwrap();
    let mut clips = moves(&skeleton, &rig, 1.4, 4.2);
    clips.extend(people(&skeleton, &rig).unwrap());
    let machine = Machine::read(&usual(1.4, 4.2), &clips, &skeleton).unwrap();
    parts(&skeleton, &rig, &clips);
    for (count, near) in [(1, 1e9), (100, 1e9), (1000, 1e9), (1000, 25.0)] {
        let mut world = World::new(v(0.0, -9.8, 0.0));
        let heights = (0..257 * 257).map(|i| wave((i % 257) as f32 * 0.03).0 * 0.6 + wave((i / 257) as f32 * 0.04).0 * 0.6).collect();
        world.add_land(Land::new(257, 257, 0.75, heights).unwrap(), V::ZERO);
        let mut crowd = Crowd::new(Kind::new(skeleton.clone(), rig.clone(), clips.clone(), machine.clone()));
        (crowd.most_threads, crowd.near) = (threads, near);
        let way = |i: usize| v(wave(i as f32 * 0.137).0, 0.0, wave(i as f32 * 0.137).1) * (i % 5) as f32;
        let walkers: Vec<u32> = (0..count).map(|i| {
            let body = world.add_walker(0.3, 1.75, v((i % 32) as f32 * 3.0 - 48.0, 2.5, (i / 32) as f32 * 3.0 - 48.0), 70.0);
            let id = crowd.add(V::ZERO, v(0.0, 0.0, -1.0));
            crowd.change(id).unwrap().walker = Some(body);
            body
        }).collect();
        let mut times: Vec<f64> = (0..240).map(|_| {
            walkers.iter().enumerate().for_each(|(i, body)| world.walk(*body, way(i), 0.0));
            world.step(1.0 / 60.0);
            let start = std::time::Instant::now();
            crowd.update(1.0 / 60.0, V::ZERO, Some(&world));
            start.elapsed().as_secs_f64() * 1000.0
        }).skip(60).collect();
        times.sort_by(f64::total_cmp);
        println!("{count} characters, {}: median {:.3} ms, p99 {:.3}; hash {:016x}", if near > 1e8 { "all near" } else { "near 25 m" }, times[90], times[178], crowd.hash());
    }
}

/// The best of many goes at something, in µs.
fn best(mut go: impl FnMut()) -> f64 {
    (0..50).map(|_| {
        let start = std::time::Instant::now();
        (0..400).for_each(|_| go());
        start.elapsed().as_secs_f64() * 1e6 / 400.0
    }).fold(f64::MAX, f64::min)
}

fn parts(skeleton: &Skeleton, rig: &Rig, clips: &[Clip]) {
    let (mut pose, mut model) = (skeleton.pose(), skeleton.rest.clone());
    let (pose0, model0) = (pose.clone(), model.clone());
    let legs = best(|| {
        pose.copy_from_slice(&pose0);
        model.copy_from_slice(&model0);
        for leg in &rig.legs {
            let target = std::hint::black_box(model0[leg.end].at + v(0.02, 0.12, -0.1));
            reach(skeleton, &mut pose, &mut model, leg, target, Some(model0[leg.end].turn), rig.front, Limits::LEG);
        }
    });
    let mut t = 0.0;
    let lay = best(|| {
        t = (t + 0.0137) % 1.0;
        clips[1].lay(t, 1.0, None, &mut pose);
        clips[5].lay(t, 0.4, None, &mut pose);
    });
    println!("clips of {} bones: {:?} bytes", skeleton.bones.len(), clips.iter().map(Clip::bytes).collect::<Vec<_>>());
    println!("two legs and feet {legs:.2} µs; two clips blended {lay:.2} µs");
}
