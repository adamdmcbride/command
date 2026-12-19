//! Crowds through rooms with doors, 128 m square: what each part costs. `doors [THREADS]`
use command::paths::{crowd::{Crowd, State}, find::Paths, Map, Size};
use command::physics::math::{v, V};
use std::time::Instant;

const FAR: usize = 512;
const STEPS: usize = 7200;

fn rooms() -> Paths {
    let mut map = Map::new(V::ZERO, FAR, FAR, 0.25, 2).unwrap();
    map.set_heights(vec![0.0; FAR * FAR]);
    map.add_size(Size { radius: 0.35, height: 1.8, slope: 1.0, step: 0.4 });
    for i in 1..4 {
        let x = i as f32 * 32.0;
        map.set_wall(v(x, 0.0, 0.0), v(x + 0.5, 0.0, 128.0), true);
        for door in 0..8 {
            let z = door as f32 * 16.0 + 4.0 + i as f32 * 2.0;
            map.set_wall(v(x, 0.0, z), v(x + 0.5, 0.0, z + if door % 2 == 0 { 1.25 } else { 2.5 }), false);
        }
    }
    Paths::new(map)
}
fn ms(start: Instant) -> f64 {
    start.elapsed().as_secs_f64() * 1000.0
}

fn main() {
    let threads: usize = std::env::args().nth(1).and_then(|text| text.parse().ok()).unwrap_or(0);
    let mut paths = rooms();
    let start = Instant::now();
    _ = paths.map.clear(0, V::ZERO, V::ZERO);
    print!("map {:.1} ms", ms(start));
    let start = Instant::now();
    paths.map.set_wall(v(64.0, 0.0, 8.0), v(64.5, 0.0, 9.25), true);
    _ = paths.map.clear(0, V::ZERO, V::ZERO);
    print!(", a door shut {:.3}", ms(start));
    let start = Instant::now();
    let route = paths.find(0, v(3.0, 0.0, 3.0), v(124.0, 0.0, 120.0)).unwrap();
    println!(", a way of {:.0} m {:.2}", route.len(), ms(start));
    for (count, shared) in [(1, false), (100, false), (100, true), (2000, false), (2000, true)] {
        let mut paths = rooms();
        paths.most_threads = threads;
        let mut crowd = Crowd::new();
        let ids: Vec<u32> = (0..count).map(|i| crowd.add(&mut paths, 0, v(2.0 + (i % 28) as f32, 0.0, 2.0 + (i / 28) as f32 * 1.7), 4.0).unwrap()).collect();
        if shared {
            crowd.go(&mut paths, &ids, v(112.0, 0.0, 64.0));
        } else {
            ids.iter().for_each(|id| crowd.go(&mut paths, &[*id], v(98.5 + (id % 28) as f32, 0.0, 2.0 + (id / 28) as f32 * 1.7)));
        }
        let mut times = Vec::new();
        let there = |crowd: &Crowd| ids.iter().filter(|id| crowd.agent(**id).unwrap().state == State::Arrived).count();
        let mut known = 0;
        for step in 0..STEPS {
            let start = Instant::now();
            crowd.step(&mut paths, None, 1.0 / 60.0);
            times.push(ms(start));
            if known == 0 && paths.waiting() == 0 {
                known = step + 1;
            }
        }
        times.sort_by(f64::total_cmp);
        println!("{count} agents, {}: a step {:.3} ms in the middle, {:.3} at p99, {:.2} at worst; all knew the way after {known} frames, {} there in 120 s; hash {:016x}",
            if shared { "one place" } else { "each its own place" }, times[STEPS / 2], times[STEPS * 99 / 100], times[STEPS - 1], there(&crowd), crowd.hash());
    }
}
