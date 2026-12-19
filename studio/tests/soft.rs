//! Cloth, ropes and jelly.
use command::physics::{math::{v, Turn, V}, touch::Shape, World};

const DT: f32 = 1.0 / 60.0;
const NONE: u32 = u32::MAX;
const HERE: (V, Turn) = (V::ZERO, Turn::NONE);

fn empty() -> World {
    World::new(v(0.0, -9.8, 0.0))
}
fn floor() -> World {
    let mut world = empty();
    world.add(Shape::Box(v(50.0, 0.5, 50.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    world
}
fn run(world: &mut World, steps: usize) {
    (0..steps).for_each(|_| world.step(DT));
}
/// A sheet about a place, `across` by `down` metres in squares of `cell`, along x and the way given.
fn sheet(at: V, wide: usize, high: usize, cell: f32, down: V) -> (Vec<[f32; 3]>, Vec<u32>) {
    let points = (0..=high).flat_map(|j| (0..=wide).map(move |i| (i, j))).map(|(i, j)| {
        let p = at + v((i as f32 - wide as f32 * 0.5) * cell, 0.0, 0.0) + down * ((j as f32 - high as f32 * 0.5) * cell);
        [p.x, p.y, p.z]
    }).collect();
    let mut corners = Vec::new();
    for j in 0..high {
        for i in 0..wide {
            let a = (j * (wide + 1) + i) as u32;
            let (b, c, d) = (a + 1, a + wide as u32 + 1, a + wide as u32 + 2);
            corners.extend(if (i + j) % 2 == 0 { [a, b, d, a, d, c] } else { [a, b, c, b, d, c] });
        }
    }
    (points, corners)
}
const DOWN: V = v(0.0, -1.0, 0.0);
const FLAT: V = v(0.0, 0.0, 1.0);
fn cube(at: V, half: f32) -> (Vec<[f32; 3]>, Vec<u32>) {
    let points = (0..8).map(|i| [0, 1, 2].map(|k| at.get(k) + if i >> k & 1 == 1 { half } else { -half })).collect();
    (points, vec![0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5])
}
fn drawn(world: &World, id: u32) -> Vec<V> {
    world.soft(id).unwrap().drawn().collect()
}
fn hung(world: &mut World) -> u32 {
    let (points, corners) = sheet(v(0.0, 2.0, 0.0), 30, 30, 0.05, DOWN);
    let id = world.add_cloth(&points, &corners, 0.2, 0.2).unwrap();
    for i in 0..=30 {
        world.pin(id, v((i as f32 - 15.0) * 0.05, 2.75, 0.0), 0.01, NONE, HERE).unwrap();
    }
    id
}

#[test]
fn a_curtain_hangs_without_stretching_and_sleeps() {
    let mut world = empty();
    let id = hung(&mut world);
    run(&mut world, 60);
    let low = drawn(&world, id).iter().map(|p| p.y).fold(f32::MAX, f32::min);
    assert!((low - 1.25).abs() < 0.05, "hangs to {low}, and was made to 1.25");
    run(&mut world, 400);
    assert!(world.soft(id).unwrap().asleep());
    world.wind = v(0.0, 0.0, 6.0);
    run(&mut world, 60);
    let out = drawn(&world, id).iter().map(|p| p.z).fold(f32::MIN, f32::max);
    assert!(out > 0.3, "the wind only takes it {out}");
}

#[test]
fn cloth_lies_on_every_shape() {
    for kind in 0..4 {
        let mut world = floor();
        let at = v(0.0, 1.0, 0.0);
        let body = match kind {
            0 => world.add(Shape::Sphere(0.5), at, Turn::NONE, 0.0),
            1 => world.add(Shape::Box(v(0.5, 0.5, 0.5)), at, Turn::NONE, 0.0),
            2 => world.add(Shape::Capsule(0.4, 0.3), at, Turn::NONE, 0.0),
            _ => {
                let (points, corners) = cube(V::ZERO, 0.5);
                world.add_mesh(&points, &corners, at, Turn::NONE).unwrap()
            }
        };
        let (points, corners) = sheet(v(0.0, 2.2, 0.0), 24, 24, 0.06, FLAT);
        let id = world.add_cloth(&points, &corners, 0.2, 0.1).unwrap();
        for step in 0..300 {
            world.step(DT);
            for p in drawn(&world, id) {
                assert!(p.y > -0.02, "{kind}: through the floor at step {step}: {p:?}");
                let d = p - at;
                let inside = match kind {
                    0 => d.len() < 0.47,
                    2 => (d - v(0.0, d.y.clamp(-0.3, 0.3), 0.0)).len() < 0.37,
                    _ => d.x.abs().max(d.y.abs()).max(d.z.abs()) < 0.46,
                };
                assert!(!inside, "{kind}: inside body {body} at step {step}: {p:?}");
            }
        }
        let high = drawn(&world, id).iter().map(|p| p.y).fold(f32::MIN, f32::max);
        assert!(high > 1.4, "{kind}: it slid off: {high}");
    }
}

#[test]
fn a_ball_goes_through_a_curtain_and_is_slowed() {
    let mut world = empty();
    let id = hung(&mut world);
    world.gravity = V::ZERO;
    let ball = world.add(Shape::Sphere(0.3), v(0.0, 1.8, 3.0), Turn::NONE, 1.0);
    world.change(ball).unwrap().velocity = v(0.0, 0.0, -8.0);
    for _ in 0..40 {
        world.step(DT);
        let at = world.body(ball).unwrap().at;
        let least = drawn(&world, id).iter().map(|p| (*p - at).len()).fold(f32::MAX, f32::min);
        assert!(least > 0.27, "{least} from the middle of the ball");
    }
    let speed = world.body(ball).unwrap().velocity.len();
    assert!(speed < 7.8, "{speed}");
}

#[test]
fn a_net_catches_a_ball() {
    let mut world = empty();
    let (points, corners) = sheet(v(0.0, 2.0, 0.0), 24, 24, 0.1, FLAT);
    let id = world.add_cloth(&points, &corners, 0.4, 0.3).unwrap();
    for i in 0..=24 {
        for side in [-1.2, 1.2] {
            world.pin(id, v(side, 2.0, i as f32 * 0.1 - 1.2), 0.01, NONE, HERE);
            world.pin(id, v(i as f32 * 0.1 - 1.2, 2.0, side), 0.01, NONE, HERE);
        }
    }
    for mass in [0.5, 5.0, 20.0, 60.0] {
        let ball = world.add(Shape::Sphere(0.3), v(0.1, 3.5, 0.0), Turn::NONE, mass);
        let mut last = 0.0;
        for step in 0..500 {
            world.step(DT);
            let body = world.body(ball).unwrap();
            assert!(body.at.y > 1.0 && body.at.y < 4.5, "{mass} kg, step {step}: {:?}", body.at);
            last = body.velocity.len();
        }
        assert!(last < 0.5, "{mass} kg still goes {last}");
        world.remove(ball);
        run(&mut world, 60);
    }
}

#[test]
fn a_fold_does_not_fall_through_itself() {
    // a ribbon let down on a floor piles up higher than one layer
    let mut world = floor();
    let (points, corners) = sheet(v(0.0, 1.3, 0.0), 6, 50, 0.05, DOWN);
    let id = world.add_cloth(&points, &corners, 0.2, 0.3).unwrap();
    run(&mut world, 240);
    let points = drawn(&world, id);
    let mut near = 0;
    for i in 0..points.len() {
        for j in i + 1..points.len() {
            let apart = ((i / 7).abs_diff(j / 7)).max((i % 7).abs_diff(j % 7));
            near += usize::from(apart > 3 && (points[i] - points[j]).len() < 0.015);
        }
    }
    assert!(near < 8, "{near} pairs of points are one in another");
}

#[test]
fn a_cape_goes_where_its_wearer_goes() {
    let mut world = floor();
    let (points, corners) = sheet(v(0.0, 1.0, 0.0), 16, 20, 0.05, DOWN);
    let id = world.add_cloth(&points, &corners, 0.2, 0.2).unwrap();
    let at = |z: f32| (v(0.0, 1.5, z), Turn::NONE);
    let pins = [-0.3, 0.0, 0.3].map(|x| world.pin(id, v(x, 1.5, 0.0), 0.06, NONE, at(0.0)).unwrap());
    for step in 0..120 {
        let z = step as f32 * -0.08;
        pins.iter().for_each(|pin| world.hold(id, *pin, at(z)));
        world.set_limb(id, 0, [v(0.0, 0.4, z - 0.2), v(0.0, 1.4, z - 0.2)], 0.15);
        world.step(DT);
    }
    let behind = world.soft(id).unwrap().middle().z + 119.0 * 0.08;
    assert!(behind > 0.15 && behind < 0.6, "streams behind: {behind}");
    pins.iter().for_each(|pin| world.hold(id, *pin, at(100.0)));
    world.step(DT);
    assert!((world.soft(id).unwrap().middle().z - 100.0).abs() < 2.0, "put elsewhere, it goes along");
}

#[test]
fn a_rope_carries_a_weight_and_lets_go_when_cut() {
    let mut world = floor();
    let ball = world.add(Shape::Sphere(0.4), v(3.0, 6.0, 0.0), Turn::NONE, 300.0);
    let id = world.add_line(v(0.0, 6.0, 0.0), v(3.0, 6.0, 0.0), 3.0, 0.04, 0.2, [NONE, ball]).unwrap();
    for _ in 0..600 {
        world.step(DT);
        let at = world.body(ball).unwrap().at;
        assert!((at - v(0.0, 6.0, 0.0)).len() < 3.15, "{at:?}");
        let points = drawn(&world, id);
        assert!((points[points.len() - 1] - at).len() < 0.15, "its end is on the ball");
        let long: f32 = points.windows(2).map(|two| (two[1] - two[0]).len()).sum();
        assert!(long < 3.3, "{long}");
    }
    world.cut(id, 0.5);
    run(&mut world, 200);
    assert!(world.body(ball).unwrap().at.y < 0.5);
}

#[test]
fn a_rope_over_a_beam_lifts_the_lighter() {
    let mut world = floor();
    let half = std::f32::consts::FRAC_1_SQRT_2;
    world.add(Shape::Capsule(0.3, 2.0), v(0.0, 4.0, 0.0), Turn { v: v(half, 0.0, 0.0), w: half }, 0.0);
    let light = world.add(Shape::Sphere(0.3), v(-1.5, 5.0, 0.0), Turn::NONE, 5.0);
    let heavy = world.add(Shape::Sphere(0.3), v(1.5, 5.0, 0.0), Turn::NONE, 20.0);
    let id = world.add_line(v(-1.5, 5.0, 0.0), v(1.5, 5.0, 0.0), 3.2, 0.04, 0.0, [light, heavy]).unwrap();
    for _ in 0..90 {
        world.step(DT);
        let at = |id| world.body(id).unwrap().at;
        let near = drawn(&world, id).iter().map(|p| (p.x * p.x + (p.y - 4.0) * (p.y - 4.0)).sqrt()).fold(f32::MAX, f32::min);
        assert!(near > 0.29, "through the beam: {near}");
        assert!(at(light).y + 1.0 > at(heavy).y && at(heavy).y > 1.0, "{:?} {:?}", at(light), at(heavy));
    }
    let at = |id| world.body(id).unwrap().at;
    assert!(at(heavy).y < at(light).y - 0.3, "{:?} {:?}", at(light), at(heavy));
}

#[test]
fn jelly_squashes_and_comes_back() {
    let mut world = floor();
    let (points, corners) = cube(v(0.0, 3.0, 0.0), 0.5);
    let id = world.add_jelly(&points, &corners, 10.0, 0.3).unwrap();
    let mut flat = f32::MAX;
    let tall = |points: &[V]| points.iter().map(|p| p.y).fold(f32::MIN, f32::max) - points.iter().map(|p| p.y).fold(f32::MAX, f32::min);
    for _ in 0..120 {
        world.step(DT);
        let points = drawn(&world, id);
        flat = flat.min(tall(&points));
        assert!(points.iter().all(|p| p.y > -0.03), "{points:?}");
    }
    run(&mut world, 400);
    let end = tall(&drawn(&world, id));
    assert!(flat < 0.85, "squashed only to {flat}");
    assert!(end > 0.9 && end < 1.02, "{end} tall at the end");
    assert!(world.soft(id).unwrap().asleep());
    // a weight on it is held up
    let ball = world.add(Shape::Sphere(0.4), v(0.0, 2.0, 0.0), Turn::NONE, 5.0);
    run(&mut world, 300);
    let at = world.body(ball).unwrap().at;
    assert!(at.y > 1.0, "{at:?}");
}

#[test]
fn jellies_stack() {
    let mut world = floor();
    let ids: Vec<u32> = (0..3).map(|i| {
        let (points, corners) = cube(v(0.0, 0.6 + 1.1 * i as f32, 0.01 * i as f32), 0.5);
        world.add_jelly(&points, &corners, 10.0, 0.9).unwrap()
    }).collect();
    run(&mut world, 400);
    for (i, id) in ids.iter().enumerate() {
        let y = world.soft(*id).unwrap().middle().y;
        assert!(y > 0.4 + 0.85 * i as f32, "{i}: {y}");
    }
}

#[test]
fn too_hard_a_pull_tears() {
    let mut world = empty();
    let id = hung(&mut world);
    world.soft_mut(id).unwrap().tear = 1.3;
    run(&mut world, 60);
    assert!(!world.soft(id).unwrap().torn().contains(&true), "by its own weight it does not");
    let ball = world.add(Shape::Sphere(0.3), v(0.0, 2.0, 2.0), Turn::NONE, 500.0);
    world.change(ball).unwrap().velocity = v(0.0, 2.0, -30.0);
    run(&mut world, 60);
    assert!(world.soft(id).unwrap().torn().contains(&true));
}

fn all() -> World {
    let mut world = floor();
    world.wind = v(3.0, 0.0, 2.0);
    hung(&mut world);
    let ball = world.add(Shape::Sphere(0.4), v(2.0, 4.0, 0.5), Turn::NONE, 20.0);
    world.add_line(v(0.0, 5.0, 0.5), v(2.0, 4.0, 0.5), 2.5, 0.03, 0.3, [NONE, ball]).unwrap();
    for i in 0..3 {
        let (points, corners) = cube(v(0.3, 1.0 + i as f32 * 1.1, 1.5), 0.4);
        world.add_jelly(&points, &corners, 5.0, 0.4).unwrap();
        world.add(Shape::Box(v(0.2, 0.2, 0.2)), v(0.4, 5.0 + i as f32, 1.4), Turn::NONE, 3.0);
    }
    let (points, corners) = sheet(v(-2.0, 2.0, 0.0), 12, 12, 0.08, FLAT);
    world.add_cloth(&points, &corners, 0.3, 0.6).unwrap();
    world
}

#[test]
fn the_same_bits_with_any_threads_and_after_a_load() {
    let hash = |threads: usize| {
        let mut world = all();
        world.most_threads = threads;
        run(&mut world, 200);
        world.hash()
    };
    assert_eq!(hash(1), hash(4));
    let mut world = all();
    run(&mut world, 80);
    let saved = world.save().to_vec();
    run(&mut world, 120);
    assert_eq!(world.hash(), hash(1), "saving changes nothing");
    let there = world.hash();
    assert!(world.load(&saved));
    run(&mut world, 120);
    assert_eq!(world.hash(), there);
    let mut other = empty();
    assert!(other.load(&saved));
    run(&mut other, 120);
    assert_eq!(other.hash(), there);
}

#[test]
fn what_is_no_cloth_is_refused() {
    let mut world = empty();
    assert_eq!(world.add_cloth(&[[0.0; 3]; 3], &[0, 1, 9], 0.2, 0.2), None);
    assert_eq!(world.add_cloth(&[[f32::NAN; 3]; 3], &[0, 1, 2], 0.2, 0.2), None);
    assert_eq!(world.add_jelly(&[[0.0; 3]; 3], &[0, 1, 2], 1.0, 0.5), None);
    assert_eq!(world.add_line(V::ZERO, V::ZERO, 0.0, 0.1, 0.0, [NONE; 2]), None);
    assert_eq!(world.add_line(V::ZERO, v(1.0, 0.0, 0.0), 1.0, 0.1, 0.0, [NONE, 7]), None);
    run(&mut world, 2);
}

/// `cargo test --release --test soft -- --ignored --nocapture times`
#[test]
#[ignore]
fn times() {
    let time = |name: &str, world: &mut World| {
        let mut took: Vec<f64> = (0..300).map(|_| {
            let start = std::time::Instant::now();
            world.step(DT);
            start.elapsed().as_secs_f64() * 1000.0
        }).collect();
        took.sort_by(f64::total_cmp);
        println!("{name}: {:.3} ms, worst of a hundred {:.3}", took[150], took[297]);
    };
    let mut world = floor();
    world.wind = v(1.0, 0.0, 5.0);
    let body = world.add(Shape::Capsule(0.2, 0.6), v(0.0, 1.5, 0.3), Turn::NONE, 0.0);
    let id = hung(&mut world);
    (0..14).for_each(|i| world.set_limb(id, i, [v(0.0, i as f32 * 0.1, 0.3), v(0.0, i as f32 * 0.1 + 0.1, 0.3)], 0.1));
    assert!(body > 0);
    time("a cape of 961 points", &mut world);
    let mut world = floor();
    world.add_line(v(0.0, 5.0, 0.0), v(3.0, 4.0, 0.0), 5.0, 0.03, 0.3, [NONE; 2]).unwrap();
    time("a rope", &mut world);
    let mut world = floor();
    let (points, corners) = cube(v(0.0, 2.0, 0.0), 0.5);
    world.add_jelly(&points, &corners, 5.0, 0.4).unwrap();
    time("a jelly", &mut world);
    let mut world = empty();
    time("nothing", &mut world);
}
