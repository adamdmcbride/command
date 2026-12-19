use command::physics::{land::Land, math::{v, Turn, V}, touch::Shape, water::{Sea, Waves}, World};

const DT: f32 = 1.0 / 60.0;
const SEA: Sea = Sea { level: 0.0, high: 0.0, metre: 1.0, x: 0.0, z: 0.0 };

fn empty() -> World {
    World::new(v(0.0, -9.8, 0.0))
}
fn ground(size: usize, height: impl Fn(f32, f32) -> f32) -> (World, u32, Vec<f32>) {
    let mut world = empty();
    let half = (size - 1) as f32 * 0.5;
    let heights: Vec<f32> = (0..size * size).map(|i| height((i % size) as f32 - half, (i / size) as f32 - half)).collect();
    let id = world.add_land(Land::new(size, size, 1.0, heights.clone()).unwrap(), V::ZERO);
    (world, id, heights)
}
/// A valley with a wall across it at x = 0, as a box.
fn dammed() -> (World, u32) {
    let (mut world, _, _) = ground(65, |x, z| if z.abs() > 12.0 || x.abs() > 28.0 { 10.0 } else { 0.0 });
    let dam = world.add(Shape::Box(v(0.5, 4.0, 14.0)), v(0.0, 3.9, 0.0), Turn::NONE, 0.0);
    (world, dam)
}
fn run(world: &mut World, steps: usize) {
    (0..steps).for_each(|_| world.step(DT));
}

#[test]
fn light_things_float_and_heavy_ones_sink() {
    let mut world = empty();
    world.set_sea(Some(SEA));
    let half = v(0.5, 0.5, 0.5);
    let [light, wood, iron] = [5.0, 600.0, 3000.0].map(|mass| world.add(Shape::Box(half), v(mass, 2.0, 0.0), Turn::NONE, mass));
    let ball = world.add(Shape::Sphere(0.4), v(-9.0, 2.0, 0.0), Turn::NONE, 50.0);
    let hull = world.add_hull(&[[0.0, -0.5, 0.0], [1.0, 0.5, 1.0], [-1.0, 0.5, 1.0], [1.0, 0.5, -1.0], [-1.0, 0.5, -1.0]], v(-30.0, 2.0, 0.0), Turn::NONE, 100.0).unwrap();
    run(&mut world, 900);
    for id in [light, wood, ball, hull] {
        let body = world.body(id).unwrap();
        assert!(body.at.y.abs() < 0.6 && body.velocity.len() < 0.2 && body.wet() > 0.2 && body.wet() < 0.9, "{id}: {:?} {:?} {}", body.at, body.velocity, body.wet());
    }
    assert!((world.body(wood).unwrap().wet() - 0.6).abs() < 0.05, "{}", world.body(wood).unwrap().wet());
    assert!(world.body(iron).unwrap().at.y < -10.0);
    assert!(world.body(ball).unwrap().at.y.abs() < 0.2);
}

#[test]
fn people_float_with_their_heads_out_and_jump_from_water() {
    let mut world = empty();
    world.set_sea(Some(SEA));
    let hero = world.add_walker(0.35, 1.8, v(0.0, 1.0, 0.0), 75.0);
    for _ in 0..400 {
        world.walk(hero, v(2.0, 0.0, 0.0), 0.0);
        world.step(DT);
    }
    let body = world.body(hero).unwrap();
    assert!(body.at.y + 0.9 > 0.1 && body.at.y < -0.2 && body.at.x > 3.0, "{:?}", body.at);
    assert!(!world.standing(hero));
    world.walk(hero, V::ZERO, 5.0);
    let mut most = f32::MIN;
    for _ in 0..60 {
        world.step(DT);
        most = most.max(world.body(hero).unwrap().at.y);
    }
    assert!(most > 0.4, "{most}");
}

#[test]
fn waves_lift_and_the_top_is_where_they_say() {
    let mut world = empty();
    world.set_sea(Some(Sea { high: 1.5, ..SEA }));
    let crate_ = world.add(Shape::Box(v(0.5, 0.3, 0.5)), V::ZERO, Turn::NONE, 100.0);
    let (mut low, mut high) = (f32::MAX, f32::MIN);
    for step in 0..1200 {
        world.step(DT);
        let at = world.body(crate_).unwrap().at;
        let (top, _, _) = world.water_at(at.x, at.z).unwrap();
        assert!(step < 120 || (at.y - top).abs() < 0.5, "{step}: {} {top}", at.y);
        (low, high) = (low.min(at.y), high.max(at.y));
    }
    assert!(high - low > 0.8 && high - low < 3.2, "{low} {high}");
    assert!((0..100).all(|i| Waves::new(7.0, 1.5, 1.0).at(i as f32 * 3.1, 0.0, 1.0).0.abs() <= 1.5));
}

#[test]
fn a_boat_goes_where_it_is_steered() {
    let mut world = empty();
    world.set_sea(Some(SEA));
    let boat = world.add(Shape::Box(v(1.0, 0.6, 2.5)), v(0.0, 0.3, 0.0), Turn::NONE, 800.0);
    let go = |world: &mut World, steer: f32| for _ in 0..300 {
        world.sail(boat, 1.0, steer, 10.0);
        world.step(DT);
    };
    go(&mut world, 0.0);
    let body = *world.body(boat).unwrap();
    assert!(body.velocity.z < -6.0 && body.velocity.x.abs() < 0.5, "{:?}", body.velocity);
    go(&mut world, 1.0);
    let body = *world.body(boat).unwrap();
    assert!(body.at.x > 3.0 && body.turn.axes()[1].y > 0.9, "{:?}", body.at);
    run(&mut world, 900);
    assert!(world.body(boat).unwrap().velocity.len() < 1.0);
}

#[test]
fn a_lake_lies_still_and_sleeps() {
    let (mut world, _, _) = ground(65, |x, z| (x * x + z * z) * 0.01);
    assert!(world.fill(v(0.0, 3.0, 0.0)) && !world.fill(v(30.0, 3.0, 0.0)));
    let all = world.water.flows[0].amount();
    run(&mut world, 600);
    assert!(!world.water.flows[0].moving());
    assert!((world.water.flows[0].amount() / all - 1.0).abs() < 0.001);
    let (top, depth, speed) = world.water_at(2.0, 0.0).unwrap();
    assert!((top - 3.0).abs() < 0.02 && (depth - 2.96).abs() < 0.03 && speed.len() < 0.01, "{top} {depth} {speed:?}");
}

#[test]
fn a_dam_holds_until_it_goes() {
    let (mut world, dam) = dammed();
    assert!(world.fill(v(-10.0, 5.0, 0.0)));
    run(&mut world, 300);
    let dry = world.water_at(10.0, 0.0);
    assert!(dry.is_none(), "{dry:?}");
    let raft = world.add(Shape::Box(v(1.0, 0.3, 1.0)), v(-4.0, 5.0, 0.0), Turn::NONE, 200.0);
    let toy = world.add(Shape::Box(v(0.5, 0.5, 0.5)), v(8.0, 0.5, 0.0), Turn::NONE, 100.0);
    run(&mut world, 200);
    assert!(world.body(raft).unwrap().at.y > 2.0 && world.body(toy).unwrap().velocity.len() < 0.01);
    world.remove(dam);
    run(&mut world, 120);
    assert!(world.water_at(10.0, 0.0).is_some_and(|(_, depth, speed)| depth > 0.3 && speed.x > 1.0), "{:?}", world.water_at(10.0, 0.0));
    run(&mut world, 120);
    assert!(world.body(toy).unwrap().at.x > 10.0, "{:?}", world.body(toy).unwrap().at);
    assert!(world.body(raft).unwrap().at.x > 0.0, "{:?}", world.body(raft).unwrap().at);
}

#[test]
fn water_goes_where_it_is_dug() {
    let wall = |x: f32, z: f32| if x.abs() < 1.5 && z.abs() <= 12.0 { 6.0 } else if z.abs() > 12.0 || x.abs() > 28.0 { 10.0 } else { 0.0 };
    let (mut world, id, heights) = ground(65, wall);
    world.fill(v(-10.0, 4.0, 0.0));
    run(&mut world, 200);
    assert!(world.water_at(10.0, 0.0).is_none());
    let dug: Vec<f32> = heights.iter().enumerate().map(|(i, h)| if (i / 65_usize).abs_diff(32) < 3 { 0.0 } else { *h }).collect();
    assert!(world.set_land(id, dug) && !world.set_land(id, vec![0.0; 3]));
    run(&mut world, 200);
    assert!(world.water_at(10.0, 0.0).is_some());
    assert!(world.ray(v(0.0, 9.0, 0.0), v(0.0, -9.0, 0.0)).unwrap().at.y.abs() < 0.01);
}

#[test]
fn none_is_lost_but_over_the_edge() {
    let (mut world, _, _) = ground(65, |x, z| if x.abs().max(z.abs()) > 30.0 { 9.0 } else { (x * 0.3).sin() + (z * 0.4).cos() });
    for _ in 0..600 {
        world.pour(v(5.0, 0.0, 5.0), 2.0);
        world.step(DT);
    }
    let all = world.water.flows[0].amount();
    assert!((all - 1200.0).abs() < 8.0, "{all}");
    run(&mut world, 600);
    assert!((world.water.flows[0].amount() - all).abs() < 8.0);
}

#[test]
fn water_runs_on_to_the_same_bits() {
    let begin = || {
        let (mut world, dam) = dammed();
        world.set_sea(Some(Sea { level: -2.0, high: 1.0, ..SEA }));
        world.fill(v(-10.0, 5.0, 0.0));
        for i in 0..20 {
            world.add(Shape::Box(v(0.4, 0.4, 0.4)), v(-12.0 + i as f32, 6.0, (i % 5) as f32), Turn::NONE, 50.0);
        }
        world.remove(dam);
        run(&mut world, 60);
        world
    };
    let on = |world: &mut World| {
        for _ in 0..200 {
            world.rain(0.0001);
            world.step(DT);
        }
        world.hash()
    };
    let (mut a, mut b) = (begin(), begin());
    b.most_threads = 1;
    let saved = a.save().to_vec();
    let there = on(&mut a);
    assert_eq!(on(&mut b), there, "two runs");
    assert!(a.load(&saved));
    assert_eq!(on(&mut a), there, "back in time");
    let mut other = empty();
    assert!(other.load(&saved));
    assert_eq!(on(&mut other), there, "in another world");
}

#[test]
#[ignore = "how long it takes: cargo test --release --test water -- --ignored --nocapture"]
fn cost() {
    let time = |name: &str, world: &mut World| {
        let from = std::time::Instant::now();
        run(world, 120);
        println!("{name}: {:.3} ms a step", from.elapsed().as_secs_f64() * 1000.0 / 120.0);
    };
    for size in [129, 257, 513] {
        let (mut world, _, _) = ground(size, |x, z| if x.abs().max(z.abs()) > size as f32 * 0.5 - 3.0 { 20.0 } else { (x * 0.2).sin() * 2.0 + (z * 0.17).cos() * 2.0 });
        world.rain(1.0);
        time(&format!("{size} x {size}, all of it flowing"), &mut world);
        let flow = &world.water.flows[0];
        let (mut out, mut tiles) = (vec![0.0; size * size * 4], vec![0; size.div_ceil(16) * size.div_ceil(16)]);
        let from = std::time::Instant::now();
        (0..20).for_each(|_| flow.read(None, &mut out, &mut tiles));
        println!("    to draw it: {:.3} ms", from.elapsed().as_secs_f64() * 1000.0 / 20.0);
        let from = std::time::Instant::now();
        let moments: Vec<_> = (0..20).map(|_| { world.step(DT); world.moment() }).collect();
        let kept = from.elapsed().as_secs_f64() * 1000.0 / 20.0;
        let from = std::time::Instant::now();
        (0..20).for_each(|i| world.go_back(&moments[i * 7 % 20]));
        println!("    a step and a moment kept: {kept:.3} ms, gone back to: {:.3} ms", from.elapsed().as_secs_f64() * 1000.0 / 20.0);
    }
    let mut world = empty();
    world.set_sea(Some(Sea { high: 1.0, ..SEA }));
    time("nothing in the sea", &mut world);
    for i in 0..1000 {
        world.add(Shape::Box(v(0.5, 0.5, 0.5)), v((i % 32) as f32 * 3.0, 1.0, (i / 32) as f32 * 3.0), Turn::NONE, 200.0);
    }
    time("a thousand crates on waves", &mut world);
    let sea = world.water.sea;
    world.set_sea(None);
    time("the same falling", &mut world);
    world.set_sea(sea);
    world.set_sea(None);
    for id in 0..1000 {
        world.remove(id);
    }
    time("no water", &mut world);
}
