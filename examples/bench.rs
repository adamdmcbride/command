//! A pile of boxes dropped on a floor: the time of a step. `bench BOXES [THREADS]`
use command::physics::{math::{v, Turn}, touch::Shape, World};
fn main() {
    let boxes: usize = std::env::args().nth(1).and_then(|text| text.parse().ok()).unwrap_or(1000);
    let mut world = World::new(v(0.0, -9.8, 0.0));
    world.most_threads = std::env::args().nth(2).and_then(|text| text.parse().ok()).unwrap_or(0);
    world.add(Shape::Box(v(100.0, 0.5, 100.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    for i in 0..boxes {
        let (x, y, z) = (i % 10, i / 100, i / 10 % 10);
        world.add(Shape::Box(v(0.5, 0.5, 0.5)), v(x as f32 * 1.2, 1.0 + y as f32 * 1.2, z as f32 * 1.2), Turn::NONE, 1.0);
    }
    let mut times: Vec<f64> = (0..300).map(|_| {
        let start = std::time::Instant::now();
        world.step(1.0 / 60.0);
        start.elapsed().as_secs_f64() * 1000.0
    }).collect();
    let one = |world: &mut World, what: &mut dyn FnMut(&mut World)| {
        let start = std::time::Instant::now();
        (0..20).for_each(|_| what(world));
        start.elapsed().as_secs_f64() * 50.0
    };
    for body in 1..=boxes as u32 {
        world.push(body, v(0.0, 2.0, 0.3), v(0.0, 0.0, 0.0));
    }
    world.step(1.0 / 60.0);
    let there = world.moment();
    let save = one(&mut world, &mut |world| drop(world.moment()));
    let load = one(&mut world, &mut |world| world.go_back(&there));
    println!("{} awake: a moment kept {save:.3} ms, gone back to {load:.3} ms", world.awake());
    times.sort_by(f64::total_cmp);
    println!("{boxes} boxes: mean {:.2} ms, median {:.2}, p99 {:.2}; awake at the end {}; hash {:016x}",
        times.iter().sum::<f64>() / 300.0, times[150], times[297], world.awake(), world.hash());
}
