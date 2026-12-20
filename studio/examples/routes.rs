//! Paired timing for weighted routes. Run --release --example routes [-- THREADS].
use command::paths::{find::Paths, Map, Size};
use command::physics::math::{v, V};
use std::time::Instant;

fn terrain(threads: usize) -> Paths {
    let mut map = Map::new(V::ZERO, 151, 139, 0.5, 2).unwrap();
    assert!(map.set_heights(vec![0.0; 151 * 139]));
    map.add_size(Size { radius: 0.35, height: 1.8, slope: 1.0, step: 0.4 }).unwrap();
    for i in 0..9 {
        let x = 4.0 + 8.0 * i as f32;
        let gap = 12.0 + (i * 23 % 45) as f32;
        map.set_cost(v(x, 0.0, 0.0), v(x + 2.0, 0.0, gap), 7);
        map.set_cost(v(x, 0.0, gap + 5.0), v(x + 2.0, 0.0, 69.5), 19);
    }
    map.fresh();
    let mut paths = Paths::new(map);
    paths.most_threads = threads;
    paths
}

fn main() {
    let threads = std::env::args().nth(1).map_or(0, |s| s.parse().expect("worker count"));
    let mut times = [const { Vec::new() }; 3];
    let mut expected = None;
    for round in 0..12 {
        let mut paths = terrain(threads);
        let mut trace = 0_u64;
        let mut record = |word: u32| trace = trace.wrapping_mul(0x0100_0000_01b3) ^ u64::from(word);
        for (stage, samples) in times.iter_mut().enumerate() {
            if stage == 2 {
                paths.map.set_cost(v(31.0, 0.0, 9.0), v(41.0, 0.0, 60.0), 255);
            }
            let tickets: Vec<_> = (0..32).map(|i| {
                paths.ask(0, v(1.0, 0.0, 2.0 + (i * 7 % 65) as f32), v(74.0, 0.0, 2.0 + (i * 29 % 65) as f32))
            }).collect();
            let start = Instant::now();
            while paths.waiting() > 0 {
                paths.work(8192);
                record(paths.looked as u32);
                record(paths.waiting() as u32);
            }
            let elapsed = start.elapsed().as_nanos();
            if round > 0 {
                samples.push(elapsed);
            }
            for ticket in tickets {
                let route = paths.take(ticket).unwrap();
                assert!(route.whole);
                record(route.points.len() as u32);
                for point in route.points {
                    for word in [point.at.x.to_bits(), point.at.y.to_bits(), point.at.z.to_bits(), point.link] {
                        record(word);
                    }
                }
            }
        }
        assert_eq!(*expected.get_or_insert(trace), trace);
    }
    for (stage, mut samples) in ["cold", "warm", "edited"].into_iter().zip(times) {
        samples.sort_unstable();
        println!("stage={stage} threads={threads} median_ns={} max_ns={} trace={:016x}", samples[5], samples[10], expected.unwrap());
    }
}
