//! Two groups crossing on level ground. Run with --release [-- THREADS] and compare the entire trace.
use command::paths::{crowd::Crowd, find::Paths, Map, Size};
use command::physics::math::v;
use std::time::Instant;

fn main() {
    let threads = std::env::args().nth(1).map_or(0, |s| s.parse().expect("worker count"));
    for count in [96, 512, 2048] {
        let mut map = Map::new(v(-48.0, 0.0, -48.0), 192, 192, 0.5, 2).unwrap();
        assert!(map.set_heights(vec![0.0; 192 * 192]));
        let size = map.add_size(Size { radius: 0.35, height: 1.8, slope: 1.0, step: 0.4 }).unwrap();
        let mut paths = Paths::new(map);
        paths.most_threads = threads;
        let mut crowd = Crowd::new();
        for sign in [-1.0, 1.0] {
            let ids: Vec<_> = (0..count / 2).map(|i| {
                let x = sign * (2.0 + (i / 32) as f32 * 0.85);
                let z = (i % 32) as f32 * 0.85 - 13.0;
                crowd.add(&mut paths, size, v(x, 0.0, z), 3.0).unwrap()
            }).collect();
            crowd.go(&mut paths, &ids, v(-sign * 35.0, 0.0, 0.0));
        }
        let mut times = Vec::with_capacity(300);
        let mut trace = 0_u64;
        for frame in 0..360 {
            let start = Instant::now();
            crowd.step(&mut paths, None, 1.0 / 60.0);
            let elapsed = start.elapsed().as_nanos();
            if frame >= 60 {
                times.push(elapsed);
            }
            trace = trace.wrapping_mul(0x0100_0000_01b3) ^ crowd.hash();
        }
        times.sort_unstable();
        println!("agents={count} threads={threads} median_ns={} p95_ns={} trace={trace:016x}", times[150], times[284]);
    }
}
