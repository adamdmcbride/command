use command::physics::{joint::Kind, land::Land, math::{v, Turn, V}, touch::Shape, World};

const DT: f32 = 1.0 / 60.0;

fn floor() -> World {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    world.add(Shape::Box(v(50.0, 0.5, 50.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    world
}
fn cube(world: &mut World, at: V) -> u32 {
    world.add(Shape::Box(v(0.5, 0.5, 0.5)), at, Turn::NONE, 1.0)
}
fn run(world: &mut World, steps: usize) {
    for _ in 0..steps {
        world.step(DT);
    }
}

#[test]
fn falls_as_fast_as_it_should() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let id = cube(&mut world, v(0.0, 100.0, 0.0));
    run(&mut world, 60);
    let body = world.body(id).unwrap();
    assert!((body.velocity.y + 9.8).abs() < 0.01, "{:?}", body.velocity);
    assert!((body.at.y - 95.1).abs() < 0.1, "{:?}", body.at);
}

#[test]
fn a_tower_of_ten_stands_and_sleeps() {
    let mut world = floor();
    let ids: Vec<u32> = (0..10).map(|i| cube(&mut world, v(0.0, 0.5 + i as f32, 0.0))).collect();
    run(&mut world, 600);
    for (i, id) in ids.iter().enumerate() {
        let at = world.body(*id).unwrap().at;
        assert!((at - v(0.0, 0.5 + i as f32, 0.0)).len() < 0.1, "{i}: {at:?}");
    }
    assert_eq!(world.awake(), 0);
}

#[test]
fn a_push_wakes_a_sleeping_tower() {
    let mut world = floor();
    let ids: Vec<u32> = (0..5).map(|i| cube(&mut world, v(0.0, 0.5 + i as f32, 0.0))).collect();
    run(&mut world, 300);
    assert_eq!(world.awake(), 0);
    let at = world.body(ids[0]).unwrap().at;
    world.push(ids[0], v(30.0, 0.0, 0.0), at);
    run(&mut world, 300);
    assert!(world.body(ids[4]).unwrap().at.y < 4.0);
}

#[test]
fn taking_the_bottom_away_drops_the_rest() {
    let mut world = floor();
    let a = cube(&mut world, v(0.0, 0.5, 0.0));
    let b = cube(&mut world, v(0.0, 1.5, 0.0));
    run(&mut world, 300);
    assert_eq!(world.awake(), 0);
    world.remove(a);
    run(&mut world, 120);
    assert!((world.body(b).unwrap().at.y - 0.5).abs() < 0.05);
}

#[test]
fn friction_holds_or_lets_slide() {
    // a slope of about 20 degrees: tan = 0.364
    for (friction, holds) in [(0.5, true), (0.2, false)] {
        let mut world = World::new(v(0.0, -9.8, 0.0));
        let tilt = Turn { v: v(0.0, 0.0, 0.173_648), w: 0.984_808 };
        let slope = world.add(Shape::Box(v(50.0, 0.5, 50.0)), V::ZERO, tilt, 0.0);
        let id = world.add(Shape::Box(v(0.5, 0.5, 0.5)), tilt.apply(v(0.0, 1.0, 0.0)), tilt, 1.0);
        world.change(slope).unwrap().friction = friction;
        world.change(id).unwrap().friction = friction;
        let start = world.body(id).unwrap().at;
        run(&mut world, 120);
        let far = (world.body(id).unwrap().at - start).len();
        assert_eq!(far < 0.1, holds, "friction {friction} moved {far}");
    }
}

#[test]
fn a_ball_bounces_to_its_share() {
    let mut world = floor();
    let id = world.add(Shape::Sphere(0.5), v(0.0, 4.5, 0.0), Turn::NONE, 1.0);
    world.change(id).unwrap().bounce = 0.5;
    let mut top: f32 = 0.0;
    let mut hit = false;
    for _ in 0..180 {
        world.step(DT);
        let body = world.body(id).unwrap();
        hit |= body.velocity.y > 0.5;
        if hit {
            top = top.max(body.at.y - 0.5);
        }
    }
    assert!((top - 1.0).abs() < 0.15, "rose {top} of 4 m; a quarter is 1");
}

#[test]
fn a_hit_keeps_momentum() {
    let mut world = World::new(V::ZERO);
    let a = world.add(Shape::Sphere(0.5), v(-3.0, 0.1, 0.0), Turn::NONE, 2.0);
    let b = world.add(Shape::Sphere(0.5), V::ZERO, Turn::NONE, 1.0);
    world.change(a).unwrap().velocity = v(6.0, 0.0, 0.0);
    run(&mut world, 60);
    let total = world.body(a).unwrap().velocity * 2.0 + world.body(b).unwrap().velocity;
    assert!((total - v(12.0, 0.0, 0.0)).len() < 0.01, "{total:?}");
    assert!(world.body(b).unwrap().velocity.x > 1.0);
}

#[test]
fn a_fast_ball_does_not_pass_a_thin_wall() {
    for speed in [50.0, 200.0, 800.0] {
        let mut world = World::new(V::ZERO);
        world.add(Shape::Box(v(0.05, 2.0, 2.0)), V::ZERO, Turn::NONE, 0.0);
        let id = world.add(Shape::Sphere(0.1), v(-10.0, 0.0, 0.0), Turn::NONE, 1.0);
        world.change(id).unwrap().velocity = v(speed, 0.0, 0.0);
        run(&mut world, 60);
        assert!(world.body(id).unwrap().at.x < 0.0, "passed at {speed} m/s");
    }
}

#[test]
fn rays_find_the_first_body() {
    let mut world = floor();
    let ball = world.add(Shape::Sphere(1.0), v(0.0, 3.0, 0.0), Turn::NONE, 0.0);
    let hit = world.ray(v(0.0, 10.0, 0.0), v(0.0, -10.0, 0.0)).unwrap();
    assert_eq!((hit.body, hit.normal), (ball, v(0.0, 1.0, 0.0)));
    assert!((hit.at.y - 4.0).abs() < 1e-4);
    assert_eq!(world.ray(v(5.0, 10.0, 0.0), v(5.0, -10.0, 0.0)).unwrap().body, 0);
    assert!(world.ray(v(5.0, 10.0, 0.0), v(5.0, 1.0, 0.0)).is_none());
}

#[test]
fn touching_is_told_once() {
    let mut world = floor();
    let id = cube(&mut world, v(0.0, 2.0, 0.0));
    let mut told = 0;
    for _ in 0..300 {
        world.step(DT);
        told += world.began().iter().filter(|pair| **pair == (0, id)).count();
    }
    assert_eq!(told, 1);
}

fn pile() -> World {
    let mut world = floor();
    // walls: nothing slows a rolling ball, and one that leaves the floor falls for ever
    for (x, z) in [(6.0, 0.0), (-6.0, 0.0), (0.0, 6.0), (0.0, -6.0)] {
        let half = if x == 0.0 { v(7.0, 100.0, 0.5) } else { v(0.5, 100.0, 7.0) };
        world.add(Shape::Box(half), v(x, 99.0, z), Turn::NONE, 0.0);
    }
    for i in 0..200 {
        let f = i as f32;
        let at = v((f * 0.37) % 3.0, 1.0 + f * 0.6, (f * 0.73) % 3.0);
        let turn = Turn { v: v(f % 3.0, f % 5.0, f % 7.0), w: 4.0 }.unit();
        if i % 3 == 0 {
            world.add(Shape::Sphere(0.4), at, turn, 1.0);
        } else {
            world.add(Shape::Box(v(0.5, 0.3, 0.4)), at, turn, 1.0);
        }
    }
    run(&mut world, 900);
    world
}

#[test]
fn a_pile_stays_above_the_floor_and_comes_to_rest() {
    let world = pile();
    for id in 5..world.count() as u32 {
        let body = world.body(id).unwrap();
        assert!(body.at.y > 0.2, "{id}: {:?}", body.at);
        assert!(body.at.x.abs() < 6.0 && body.at.z.abs() < 6.0, "{id}: {:?}", body.at);
        assert!(body.velocity.len() < 1.0, "{id}: {:?}", body.velocity);
    }
}

#[test]
fn two_runs_agree_to_the_bit() {
    assert_eq!(pile().hash(), pile().hash());
}

fn hills(height: impl Fn(f32, f32) -> f32) -> (World, u32) {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let heights = (0..41).flat_map(|j| (0..41).map(move |i| (i as f32 - 20.0, j as f32 - 20.0))).map(|(x, z)| height(x, z)).collect();
    let id = world.add_land(Land::new(41, 41, 1.0, heights).unwrap(), V::ZERO);
    (world, id)
}

#[test]
fn every_shape_lies_on_flat_ground() {
    let (mut world, _) = hills(|_, _| 2.0);
    let side = Turn { v: v(0.0, 0.0, 0.707_106_77), w: 0.707_106_77 };
    let ball = world.add(Shape::Sphere(0.5), v(-4.0, 5.0, 0.3), Turn::NONE, 1.0);
    let cube = world.add(Shape::Box(v(0.5, 0.5, 0.5)), v(0.0, 5.0, 0.3), Turn::NONE, 1.0);
    let pill = world.add(Shape::Capsule(0.4, 0.8), v(4.0, 5.0, 0.3), side, 1.0);
    run(&mut world, 300);
    for (id, height) in [(ball, 2.5), (cube, 2.5), (pill, 2.4)] {
        let at = world.body(id).unwrap().at;
        assert!((at.y - height).abs() < 0.03, "{id}: {at:?}");
    }
    assert_eq!(world.awake(), 0);
}

#[test]
fn nothing_falls_through_hills() {
    let (mut world, land) = hills(|x, z| ((x * 0.7).sin() + (z * 0.5).cos()) * 1.5 + (x * x + z * z) * 0.02);
    for i in 0..60 {
        let at = v((i % 8) as f32 * 2.0 - 7.0, 8.0 + (i / 8) as f32 * 2.0, (i % 7) as f32 * 2.0 - 6.0);
        let shape = [Shape::Sphere(0.4), Shape::Box(v(0.6, 0.3, 0.4)), Shape::Capsule(0.3, 0.4)][i % 3];
        world.add(shape, at, Turn::NONE, 1.0);
    }
    run(&mut world, 900);
    for id in (0..61).filter(|id| *id != land) {
        let at = world.body(id).unwrap().at;
        let (low, _) = world.ray(v(at.x, 100.0, at.z), v(at.x, -100.0, at.z)).map(|hit| (hit.at.y, hit.body)).unwrap();
        assert!(at.y > -4.0 && at.y <= low + 0.01, "{id}: {at:?}");
        let ground = Land::new(41, 41, 1.0, (0..41).flat_map(|j| (0..41).map(move |i| (i as f32 - 20.0, j as f32 - 20.0)))
            .map(|(x, z): (f32, f32)| ((x * 0.7).sin() + (z * 0.5).cos()) * 1.5 + (x * x + z * z) * 0.02).collect()).unwrap();
        assert!(at.y > ground.under(at).unwrap().0, "{id} is under the ground: {at:?}");
    }
}

#[test]
fn rays_find_ground_and_capsules() {
    let (mut world, land) = hills(|x, _| x * 0.5);
    let hit = world.ray(v(3.3, 20.0, 1.7), v(3.3, -20.0, 1.7)).unwrap();
    assert_eq!(hit.body, land);
    assert!((hit.at.y - 1.65).abs() < 1e-3, "{hit:?}");
    let slant = world.ray(v(-18.0, 5.0, -18.0), v(18.0, 5.0, 18.0)).unwrap();
    assert!((slant.at.x - 10.0).abs() < 1e-2, "{slant:?}");
    assert!(world.ray(v(0.0, 50.0, 0.0), v(1.0, 49.0, 0.0)).is_none());
    let pill = world.add(Shape::Capsule(0.5, 1.0), v(0.0, 30.0, 0.0), Turn::NONE, 0.0);
    let hit = world.ray(v(-5.0, 30.5, 0.0), v(5.0, 30.5, 0.0)).unwrap();
    assert_eq!(hit.body, pill);
    assert!((hit.at.x + 0.5).abs() < 1e-3);
    assert!((world.ray(v(0.0, 40.0, 0.0), v(0.0, 20.0, 0.0)).unwrap().at.y - 31.5).abs() < 1e-3);
}

#[test]
fn capsules_meet_each_shape() {
    let mut world = floor();
    let side = Turn { v: v(0.0, 0.0, 0.707_106_77), w: 0.707_106_77 };
    let low = world.add(Shape::Capsule(0.5, 1.0), v(0.0, 0.5, 0.0), side, 0.0);
    let over = world.add(Shape::Capsule(0.5, 1.0), v(0.0, 2.0, 0.0), side, 1.0);
    let ball = world.add(Shape::Sphere(0.3), v(8.0, 2.0, 0.0), Turn::NONE, 1.0);
    world.add(Shape::Capsule(0.5, 1.0), v(8.0, 0.5, 0.0), side, 0.0);
    run(&mut world, 60);
    assert!((world.body(over).unwrap().at.y - world.body(low).unwrap().at.y - 1.0).abs() < 0.05, "{:?}", world.body(over).unwrap().at);
    assert!((world.body(ball).unwrap().at.y - 1.3).abs() < 0.05, "{:?}", world.body(ball).unwrap().at);
}

#[test]
fn a_chain_hangs_together() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let mut last = world.add(Shape::Sphere(0.1), v(0.0, 10.0, 0.0), Turn::NONE, 0.0);
    let mut links = vec![last];
    for i in 1..=10 {
        let x = i as f32;
        let side = Turn { v: v(0.0, 0.0, 0.707_106_77), w: 0.707_106_77 };
        let link = world.add(Shape::Capsule(0.15, 0.35), v(x, 10.0, 0.0), side, 1.0);
        let middle = v(x - 0.5, 10.0, 0.0);
        world.tie(Kind::Ball, last, link, middle, middle, V::ZERO).unwrap();
        last = link;
        links.push(link);
    }
    let mut most = 0.0_f32;
    for _ in 0..600 {
        world.step(DT);
        for pair in links.windows(2) {
            let far = (world.body(pair[0]).unwrap().at - world.body(pair[1]).unwrap().at).len();
            most = most.max(far);
        }
    }
    assert!(world.body(last).unwrap().at.y < 5.0);
    assert!(most < 1.1, "links {most} apart as it whips down");
    let rest = links.windows(2).map(|pair| (world.body(pair[0]).unwrap().at - world.body(pair[1]).unwrap().at).len()).fold(0.0, f32::max);
    assert!(rest < 1.05, "links {rest} apart after ten seconds, still swinging");
}

#[test]
fn a_hinge_turns_one_way_and_its_motor_drives() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let post = world.add(Shape::Box(v(0.1, 1.0, 0.1)), v(0.0, 5.0, 0.0), Turn::NONE, 0.0);
    let door = world.add(Shape::Box(v(0.5, 0.9, 0.05)), v(0.6, 5.0, 0.0), Turn::NONE, 2.0);
    let at = v(0.1, 5.0, 0.0);
    let hinge = world.tie(Kind::Hinge, post, door, at, at, v(0.0, 1.0, 0.0)).unwrap();
    run(&mut world, 60);
    assert!((world.body(door).unwrap().at - v(0.6, 5.0, 0.0)).len() < 0.02, "sagged: {:?}", world.body(door).unwrap().at);
    let joint = world.joint(hinge).unwrap();
    (joint.motor_speed, joint.motor_twist) = (2.0, 50.0);
    run(&mut world, 120);
    let body = world.body(door).unwrap();
    assert!((body.spin - v(0.0, 2.0, 0.0)).len() < 0.05, "{:?}", body.spin);
    assert!((body.at.y - 5.0).abs() < 0.02);
}

#[test]
fn welds_hold_ropes_pull_and_rods_push() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let hook = world.add(Shape::Sphere(0.1), v(0.0, 10.0, 0.0), Turn::NONE, 0.0);
    let arm = world.add(Shape::Box(v(0.5, 0.1, 0.1)), v(0.5, 10.0, 0.0), Turn::NONE, 1.0);
    let end = world.add(Shape::Box(v(0.5, 0.1, 0.1)), v(1.5, 10.0, 0.0), Turn::NONE, 1.0);
    world.tie(Kind::Weld, hook, arm, v(0.0, 10.0, 0.0), v(0.0, 10.0, 0.0), V::ZERO);
    world.tie(Kind::Weld, arm, end, v(1.0, 10.0, 0.0), v(1.0, 10.0, 0.0), V::ZERO);
    let weight = world.add(Shape::Sphere(0.2), v(20.0, 9.0, 0.0), Turn::NONE, 1.0);
    let top = world.add(Shape::Sphere(0.1), v(20.0, 10.0, 0.0), Turn::NONE, 0.0);
    world.tie(Kind::Rope(3.0), top, weight, v(20.0, 10.0, 0.0), v(20.0, 9.0, 0.0), V::ZERO);
    run(&mut world, 300);
    assert!(world.body(end).unwrap().at.y > 9.8, "{:?}", world.body(end).unwrap().at);
    assert!((world.body(weight).unwrap().at.y - 7.0).abs() < 0.05, "{:?}", world.body(weight).unwrap().at);
    let rod = world.add(Shape::Sphere(0.2), v(20.0, 14.0, 0.0), Turn::NONE, 1.0);
    world.tie(Kind::Rod(4.0), top, rod, v(20.0, 10.0, 0.0), v(20.0, 14.0, 0.0), V::ZERO);
    run(&mut world, 5);
    assert!((world.body(rod).unwrap().at.y - 14.0).abs() < 0.05);
}

#[test]
fn untying_lets_go() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let a = world.add(Shape::Sphere(0.1), v(0.0, 10.0, 0.0), Turn::NONE, 0.0);
    let b = world.add(Shape::Sphere(0.1), v(0.0, 9.0, 0.0), Turn::NONE, 1.0);
    let joint = world.tie(Kind::Rod(1.0), a, b, v(0.0, 10.0, 0.0), v(0.0, 9.0, 0.0), V::ZERO).unwrap();
    run(&mut world, 300);
    assert_eq!(world.awake(), 0);
    world.untie(joint);
    run(&mut world, 60);
    assert!(world.body(b).unwrap().at.y < 5.0);
    assert!(world.joint(joint).is_none());
}

#[test]
fn a_walker_walks_climbs_stands_and_jumps() {
    // flat until x = 5, then up at about 27 degrees
    let (mut world, _) = hills(|x, _| (x - 5.0).max(0.0) * 0.5);
    let id = world.add_walker(0.4, 1.8, v(0.0, 1.0, 0.0), 70.0);
    run(&mut world, 30);
    assert!(world.standing(id));
    for _ in 0..120 {
        world.walk(id, v(5.0, 0.0, 0.0), 0.0);
        world.step(DT);
    }
    let at = world.body(id).unwrap().at;
    assert!((at.x - 10.0).abs() < 0.3 && (at.y - 3.4).abs() < 0.3, "{at:?}");
    for _ in 0..120 {
        world.walk(id, V::ZERO, 0.0);
        world.step(DT);
    }
    let stood = world.body(id).unwrap().at;
    assert!((stood - at).len() < 0.1, "slid from {at:?} to {stood:?}");
    let mut top = 0.0_f32;
    for i in 0..60 {
        world.walk(id, v(1.0, 0.0, 0.0), if i == 0 { 5.0 } else { 0.0 });
        world.step(DT);
        top = top.max(world.body(id).unwrap().at.y - stood.y);
    }
    assert!((1.0..1.8).contains(&top), "jumped {top}");
    assert_eq!(world.body(id).unwrap().turn, Turn::NONE);
}

#[test]
fn ghosts_tell_and_kinds_pass() {
    let mut world = floor();
    let ghost = world.add(Shape::Box(v(1.0, 1.0, 1.0)), v(0.0, 3.0, 0.0), Turn::NONE, 0.0);
    world.change(ghost).unwrap().ghost = true;
    let ball = world.add(Shape::Sphere(0.2), v(0.0, 6.0, 0.0), Turn::NONE, 1.0);
    let wall = world.add(Shape::Box(v(1.0, 0.1, 1.0)), v(0.0, 1.0, 0.0), Turn::NONE, 0.0);
    world.change(wall).unwrap().kind = 2;
    world.change(ball).unwrap().meets = 1;
    let mut told = false;
    for _ in 0..180 {
        world.step(DT);
        told |= world.began().contains(&(ghost, ball));
    }
    assert!(told);
    assert!(world.body(ball).unwrap().at.y < 0.3, "{:?}", world.body(ball).unwrap().at);
}

#[test]
fn any_number_of_threads_gives_the_same_bits() {
    let play = |threads| {
        let mut world = floor();
        world.most_threads = threads;
        for i in 0..2000 {
            let (x, y, z) = (i % 10, i / 100, i / 10 % 10);
            let at = v(x as f32 * 1.1 + (i % 3) as f32 * 0.1, 0.6 + y as f32 * 1.1, z as f32 * 1.1 + (i % 7) as f32 * 0.05);
            cube(&mut world, at);
        }
        run(&mut world, 60);
        world.hash()
    };
    let one = play(1);
    for threads in [2, 3, 8] {
        assert_eq!(play(threads), one, "{threads} threads");
    }
}

#[test]
fn a_walker_rides_and_jumps_a_moment_late() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let lift = world.add(Shape::Box(v(1.0, 0.5, 1.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    let id = world.add_walker(0.4, 1.8, v(0.0, 0.92, 0.0), 70.0);
    world.change(lift).unwrap().velocity = v(2.0, 0.0, 0.0);
    for _ in 0..60 {
        world.walk(id, V::ZERO, 0.0);
        world.step(DT);
    }
    let (a, b) = (world.body(id).unwrap().at, world.body(lift).unwrap().at);
    assert!((a.x - b.x).abs() < 0.2, "{a:?} {b:?}");
    world.remove(lift);
    for jump in [0.0, 0.0, 5.0, 5.0] {
        world.walk(id, V::ZERO, jump);
        world.step(DT);
    }
    assert!((world.body(id).unwrap().velocity.y - 4.67).abs() < 0.1, "{:?}", world.body(id).unwrap().velocity);
    assert!(!world.standing(id));
}

#[test]
fn a_walker_stops_at_the_edge_of_the_land() {
    let walked = |open: bool, pier: bool, way: V| {
        let mut world = World::new(v(0.0, -9.8, 0.0));
        let land = world.add_land(Land::new(11, 11, 1.0, vec![0.0; 121]).unwrap(), V::ZERO);
        if open {
            world.open(land);
        }
        if pier {
            world.add(Shape::Box(v(4.0, 0.5, 1.0)), v(8.9, -0.5, 0.0), Turn::NONE, 0.0);
        }
        let id = world.add_walker(0.4, 1.8, v(0.0, 0.92, 0.0), 70.0);
        // another that shoves it over
        let bully = world.add_walker(0.4, 1.8, way.unit() * -1.0 + v(0.0, 0.92, 0.0), 500.0);
        for i in 0..400 {
            world.walk(id, if i < 200 { way } else { V::ZERO }, if i % 50 == 0 { 5.0 } else { 0.0 });
            world.walk(bully, way, 0.0);
            world.step(DT);
        }
        world.body(id).unwrap().at
    };
    for way in [v(6.0, 0.0, 0.0), v(-6.0, 0.0, 0.0), v(4.0, 0.0, 5.0), v(1.0, 0.0, -6.0)] {
        let at = walked(false, false, way);
        assert!(at.y > 0.5 && at.x.abs() < 5.0 && at.z.abs() < 5.0 && at.x.abs().max(at.z.abs()) > 3.0, "{way:?}: {at:?}");
    }
    assert!(walked(true, false, v(6.0, 0.0, 0.0)).y < -5.0);
    let at = walked(false, true, v(2.0, 0.0, 0.0));
    assert!(at.x > 5.5 && at.y > 0.5, "{at:?}");
}

fn bent() -> Vec<[f32; 3]> {
    // about 100 points on a lump
    (0..100).map(|i| i as f32).map(|f| v((f * 2.4).cos(), f * 0.02 - 1.0, (f * 2.4).sin() * 0.7) * 0.5).map(|p| [p.x, p.y, p.z]).collect()
}

#[test]
fn hulls_lie_and_stack() {
    let mut world = floor();
    let cube: Vec<[f32; 3]> = (0..8).map(|i| std::array::from_fn(|k| if i >> k & 1 == 1 { 0.5 } else { -0.5 })).collect();
    let ids: Vec<u32> = (0..3).map(|i| world.add_hull(&cube, v(0.0, 0.6 + 1.1 * i as f32, 0.0), Turn::NONE, 1.0).unwrap()).collect();
    let lump = world.add_hull(&bent(), v(5.0, 2.0, 0.0), Turn::NONE, 1.0).unwrap();
    run(&mut world, 400);
    for (i, id) in ids.iter().enumerate() {
        assert!((world.body(*id).unwrap().at - v(0.0, 0.5 + i as f32, 0.0)).len() < 0.05, "{:?}", world.body(*id).unwrap().at);
    }
    let at = world.body(lump).unwrap().at;
    assert!(at.y > 0.2 && at.y < 1.0, "{at:?}");
    assert!((world.ray(v(0.0, 10.0, 0.0), v(0.0, -10.0, 0.0)).unwrap().at.y - 3.0).abs() < 0.05);
}

#[test]
fn bad_and_thin_hulls() {
    let mut world = floor();
    assert!(world.add_hull(&[[0.0, f32::NAN, 0.0]; 5], V::ZERO, Turn::NONE, 1.0).is_none());
    assert!(world.add_hull(&[], V::ZERO, Turn::NONE, 1.0).is_none());
    let sheet = [[0.0, 0.0, 0.0], [1.0, 0.0, 0.0], [1.0, 0.0, 1.0], [0.0, 0.0, 1.0]];
    let line = [[0.0, 0.0, 0.0], [2.0, 0.0, 0.0]];
    for (i, points) in [&sheet[..], &line[..], &[[0.0; 3]]].into_iter().enumerate() {
        let id = world.add_hull(points, v(i as f32 * 4.0, 1.0, 0.0), Turn::NONE, 1.0).unwrap();
        run(&mut world, 200);
        let at = world.body(id).unwrap().at;
        assert!(at.y > -0.02 && at.y < 0.1, "{i}: {at:?}");
    }
}

fn ramp(world: &mut World) -> u32 {
    let points = [[-5.0, 0.0, -5.0], [5.0, 5.0, -5.0], [5.0, 5.0, 5.0], [-5.0, 0.0, 5.0]];
    world.add_mesh(&points, &[0, 2, 1, 0, 3, 2], v(0.0, 1.0, 0.0), Turn::NONE).unwrap()
}

#[test]
fn a_mesh_is_stood_on_and_walked_up() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let mesh = ramp(&mut world);
    let hit = world.ray(v(1.0, 20.0, 1.0), v(1.0, -20.0, 1.0)).unwrap();
    assert_eq!(hit.body, mesh);
    assert!((hit.at.y - 4.0).abs() < 1e-3, "{hit:?}");
    let id = world.add_walker(0.4, 1.8, v(-4.0, 2.6, 0.0), 70.0);
    for _ in 0..100 {
        world.walk(id, v(4.0, 0.0, 0.0), 0.0);
        world.step(DT);
    }
    let at = world.body(id).unwrap().at;
    assert!(at.x > 2.0 && world.standing(id) && (at.y - 3.5 - at.x * 0.5 - 1.0).abs() < 0.2, "{at:?}");
    assert!(world.add_mesh(&[[0.0; 3]; 3], &[0, 1, 9], V::ZERO, Turn::NONE).is_none());
}

#[test]
fn sweeps_find_what_is_in_the_way() {
    let mut world = floor();
    let wall = world.add(Shape::Box(v(0.1, 2.0, 2.0)), v(5.0, 2.0, 0.0), Turn::NONE, 0.0);
    // it lies on the floor, which is not in its way
    let hit = world.sweep(Shape::Sphere(0.5), v(0.0, 0.5, 0.0), Turn::NONE, v(10.0, 0.5, 0.0)).unwrap();
    assert_eq!(hit.body, wall);
    assert!((hit.part - 0.44).abs() < 0.01 && hit.normal.x < -0.99, "{hit:?}");
    assert!(world.sweep(Shape::Box(v(0.5, 0.5, 0.5)), v(0.0, 2.0, 2.6), Turn::NONE, v(10.0, 2.0, 2.6)).is_none());
    assert!(world.sweep(Shape::Box(v(0.5, 0.5, 0.7)), v(0.0, 2.0, 2.6), Turn::NONE, v(10.0, 2.0, 2.6)).is_some());
    let down = world.sweep(Shape::Capsule(0.4, 0.5), v(0.0, 9.0, 0.0), Turn::NONE, v(0.0, -1.0, 0.0)).unwrap();
    assert!((9.0 - 10.0 * down.part - 0.9).abs() < 0.02, "{down:?}");
}

#[test]
fn a_fast_one_stops_at_what_moves() {
    let shoot = |fast| {
        let mut world = World::new(V::ZERO);
        let door = world.add(Shape::Box(v(0.02, 1.0, 1.0)), V::ZERO, Turn::NONE, 50.0);
        let ball = world.add(Shape::Sphere(0.05), v(-10.3, 0.0, 0.0), Turn::NONE, 0.01);
        world.set_fast(ball, fast);
        world.change(ball).unwrap().velocity = v(400.0, 0.0, 0.0);
        run(&mut world, 30);
        world.body(ball).unwrap().at.x < world.body(door).unwrap().at.x
    };
    assert!(shoot(true));
    assert!(!shoot(false));
}

#[test]
fn ghosts_notice_ground_meshes_and_each_other() {
    let (mut world, land) = hills(|_, _| 0.0);
    let mesh = ramp(&mut world);
    let mut falls = |shape, x: f32, y: f32| {
        let id = world.add(shape, v(x, y, 0.0), Turn::NONE, 1.0);
        world.change(id).unwrap().ghost = true;
        id
    };
    let (a, b, c) = (falls(Shape::Sphere(0.3), 10.0, 3.0), falls(Shape::Box(v(0.3, 0.3, 0.3)), 2.0, 8.0), falls(Shape::Capsule(0.3, 0.3), -10.0, 4.0));
    let d = falls(Shape::Sphere(0.5), -10.0, 4.2);
    let stays = world.add(Shape::Box(v(2.0, 0.5, 2.0)), v(10.0, 1.0, 0.0), Turn::NONE, 0.0);
    world.change(stays).unwrap().ghost = true;
    let mut told = Vec::new();
    for _ in 0..120 {
        world.step(DT);
        told.extend_from_slice(world.began());
    }
    for pair in [(land, a), (mesh, b), (land, c), (c, d), (a, stays)] {
        assert_eq!(told.iter().filter(|one| **one == pair).count(), 1, "{pair:?} in {told:?}");
    }
    assert!(!told.contains(&(land, stays)), "neither moves");
    world.remove(a);
    run(&mut world, 5);
}

#[test]
fn what_is_in_the_ground_comes_up() {
    let (mut world, _) = hills(|x, _| x * 0.1);
    let id = world.add(Shape::Box(v(0.5, 0.5, 0.5)), v(2.0, -30.0, 0.0), Turn::NONE, 1.0);
    run(&mut world, 120);
    assert!(world.body(id).unwrap().at.y > 0.5, "{:?}", world.body(id).unwrap().at);
}

#[test]
fn a_loaded_world_goes_on_to_the_same_bits() {
    let build = || {
        let (mut world, _) = hills(|x, z| (x * 0.7).sin() + (z * 0.5).cos());
        let post = world.add(Shape::Box(v(0.1, 1.0, 0.1)), v(0.0, 9.0, 0.0), Turn::NONE, 0.0);
        let door = world.add(Shape::Box(v(0.5, 0.9, 0.05)), v(0.6, 9.0, 0.0), Turn::NONE, 2.0);
        let hinge = world.tie(Kind::Hinge, post, door, v(0.1, 9.0, 0.0), v(0.1, 9.0, 0.0), v(0.0, 1.0, 0.0)).unwrap();
        let joint = world.joint(hinge).unwrap();
        (joint.motor_speed, joint.motor_twist) = (2.0, 50.0);
        ramp(&mut world);
        for i in 0..40 {
            let at = v((i % 8) as f32 - 4.0, 8.0 + (i / 8) as f32, (i % 5) as f32 - 2.0);
            if i % 4 == 0 { world.add_hull(&bent(), at, Turn::NONE, 1.0).unwrap() } else { world.add(Shape::Sphere(0.3 + i as f32 * 0.005), at, Turn::NONE, 1.0) };
        }
        let ghost = world.add(Shape::Box(v(3.0, 1.0, 3.0)), v(0.0, 2.0, 0.0), Turn::NONE, 0.0);
        world.change(ghost).unwrap().ghost = true;
        world.remove(10);
        (world, hinge)
    };
    let (mut world, hinge) = build();
    let walker = world.add_walker(0.4, 1.8, v(-8.0, 4.0, 3.0), 70.0);
    let on = |world: &mut World| {
        let mut told = Vec::new();
        for i in 0..200 {
            world.walk(walker, v(2.0, 0.0, 0.5), if i % 50 == 0 { 4.0 } else { 0.0 });
            world.step(DT);
            told.extend_from_slice(world.began());
        }
        world.untie(hinge);
        world.remove(3);
        for i in 20..24 {
            world.change(i).unwrap().velocity = v(1.0, 6.0, 0.0);
        }
        run(world, 60);
        (world.hash(), told, world.ray(v(0.1, 50.0, 0.1), v(0.1, -50.0, 0.1)).unwrap().at)
    };
    on(&mut world);
    let (mut world, _) = build();
    let _ = world.add_walker(0.4, 1.8, v(-8.0, 4.0, 3.0), 70.0);
    run(&mut world, 70);
    let saved = world.save().to_vec();
    let there = on(&mut world);
    assert!(world.load(&saved), "back in time");
    let moment = world.moment();
    assert_eq!(on(&mut world), there);
    world.go_back(&moment);
    assert_eq!(on(&mut world), there, "a moment ago, with the ramp that was taken away since");
    world.go_back(&moment);
    let (mut other, _) = hills(|_, _| 0.0);
    let _spare = World::new(V::ZERO);
    run(&mut other, 3);
    assert!(other.load(&saved), "in another world");
    drop(world);
    assert_eq!(on(&mut other), there);
    assert!(other.load(&saved));
    let again = other.save().to_vec();
    on(&mut other);
    assert!(other.load(&again), "saved again");
    assert_eq!(on(&mut other), there);
}

#[test]
fn a_moment_with_a_flood_and_dug_ground_goes_on_to_the_same_bits() {
    let heights = |dug: usize| (0..65 * 65).map(|i| if i % 65 < 4 + dug { 0.0 } else { ((i / 65) as f32 * 0.3).sin() + (i % 65) as f32 * 0.1 }).collect::<Vec<f32>>();
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let ground = world.add_land(Land::new(65, 65, 0.5, heights(0)).unwrap(), V::ZERO);
    for i in 0..10 {
        world.add(Shape::Box(v(0.4, 0.4, 0.4)), v(i as f32 - 5.0, 8.0, 0.0), Turn::NONE, 100.0);
    }
    let one = |world: &mut World, i: usize| {
        world.pour(v(10.0, 0.0, (i % 7) as f32), 0.8);
        if i % 20 == 5 {
            assert!(world.set_land(ground, heights(i / 5)));
        }
        if i == 45 {
            world.rain(0.05);
        }
        world.step(DT);
        world.hash()
    };
    (0..30).for_each(|i| { one(&mut world, i); });
    let moments: Vec<(_, u64)> = (30..60).map(|i| {
        let moment = world.moment();
        (moment, one(&mut world, i))
    }).collect();
    let later: Vec<_> = (60..180).map(|i| one(&mut world, i)).collect();
    for from in [29, 12, 0, 15, 22] {
        world.go_back(&moments[from].0);
        for (i, (_, there)) in moments.iter().enumerate().skip(from) {
            assert_eq!(one(&mut world, 30 + i), *there, "back to {from}, step {i}");
        }
        assert!((60..180).all(|i| one(&mut world, i) == later[i - 60]), "back to {from}, and long after");
    }
}

#[test]
fn a_platform_put_elsewhere_carries_again_after_going_back_or_loading() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let lift = world.add(Shape::Box(v(1.0, 0.5, 1.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    let id = world.add_walker(0.4, 1.8, v(0.0, 0.92, 0.0), 70.0);
    let walk = |world: &mut World| {
        world.walk(id, V::ZERO, 0.0);
        world.step(DT);
    };
    (0..30).for_each(|_| walk(&mut world));
    let before = world.body(id).unwrap().at.x;
    world.change(lift).unwrap().at.x += 0.5; // between steps: not yet ridden
    let (moment, saved) = (world.moment(), world.save().to_vec());
    walk(&mut world);
    let (there, hash) = (world.body(id).unwrap().at, world.hash());
    assert!((there.x - before - 0.5).abs() < 0.05, "{there:?}");
    walk(&mut world);
    world.go_back(&moment);
    walk(&mut world);
    assert_eq!((world.body(id).unwrap().at, world.hash()), (there, hash));
    assert!(world.load(&saved));
    walk(&mut world);
    assert_eq!((world.body(id).unwrap().at, world.hash()), (there, hash));
}

#[test]
fn a_bad_save_is_refused() {
    let mut world = floor();
    let id = cube(&mut world, v(0.0, 2.0, 0.0));
    let saved = world.save().to_vec();
    run(&mut world, 10);
    let hash = world.hash();
    for spoilt in [1, 5, 9, 13, 40, saved.len() - 1] {
        let mut bad = saved.clone();
        bad[spoilt] ^= 1;
        assert!(!world.load(&bad), "byte {spoilt}");
    }
    assert!(!world.load(&saved[..saved.len() - 4]) && !world.load(&[]) && !world.load(&saved[..7]));
    assert_eq!(world.hash(), hash);
    run(&mut world, 60);
    assert!(world.body(id).is_some());
}

#[test]
fn bad_numbers_change_nothing() {
    let mut world = floor();
    let id = cube(&mut world, v(0.0, 2.0, 0.0));
    world.change(id).unwrap().velocity = v(f32::NAN, 0.0, 0.0);
    world.change(id).unwrap().at = v(0.0, f32::INFINITY, 0.0);
    world.push(id, v(f32::NAN, 0.0, 0.0), V::ZERO);
    assert!(world.ray(V::ZERO, v(f32::NAN, 0.0, 0.0)).is_none());
    run(&mut world, 200);
    assert!((world.body(id).unwrap().at.y - 0.5).abs() < 0.02);
}

#[test]
fn a_mesh_is_dug_under_what_sleeps_on_it() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let sheet = |y: f32| [[-8.0, y, -8.0], [8.0, y, -8.0], [8.0, y, 8.0], [-8.0, y, 8.0]];
    let corners = [0, 2, 1, 0, 3, 2];
    let earth = world.add_mesh(&sheet(0.0), &corners, V::ZERO, Turn::NONE).unwrap();
    let a = cube(&mut world, v(0.0, 0.5, 0.0));
    let b = cube(&mut world, v(0.0, 1.5, 0.0));
    run(&mut world, 200);
    assert_eq!(world.awake(), 0);
    assert!(world.set_mesh(earth, &sheet(-3.0), &corners));
    run(&mut world, 200);
    assert!((world.body(a).unwrap().at.y + 2.5).abs() < 0.02 && (world.body(b).unwrap().at.y + 1.5).abs() < 0.04, "{:?}", world.body(a).unwrap().at);
    // the same again under what sleeps: nothing sinks
    assert_eq!(world.awake(), 0);
    for _ in 0..5 {
        assert!(world.set_mesh(earth, &sheet(-3.0), &corners));
        run(&mut world, 30);
    }
    assert!((world.body(a).unwrap().at.y + 2.5).abs() < 0.02, "{:?}", world.body(a).unwrap().at);
    // raised a little
    assert!(world.set_mesh(earth, &sheet(-2.8), &corners));
    run(&mut world, 100);
    assert!((world.body(a).unwrap().at.y + 2.3).abs() < 0.02, "{:?}", world.body(a).unwrap().at);
    assert!(!world.set_mesh(a, &sheet(0.0), &corners) && !world.set_mesh(earth, &sheet(f32::NAN), &corners));
    let saved = world.save().to_vec();
    assert!(world.load(&saved) && world.set_mesh(earth, &sheet(-4.0), &corners));
    world.remove(earth);
    run(&mut world, 100);
    assert!(world.body(b).unwrap().at.y < -5.0);
}

#[test]
fn a_walker_rides_what_is_put_elsewhere() {
    // a platform that a game moves and turns by itself, before or after it walks; not one that jumps far away
    for first in [true, false] {
        let mut world = World::new(v(0.0, -9.8, 0.0));
        let lift = world.add(Shape::Box(v(2.0, 0.5, 2.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
        let id = world.add_walker(0.4, 1.8, v(1.0, 0.92, 0.0), 70.0);
        run(&mut world, 5);
        for i in 1..=240 {
            let t = i as f32 * DT;
            let put = |world: &mut World| {
                let mut lift = world.change(lift).unwrap();
                lift.at = v(3.0 * t, (t * 2.0).sin() - 0.5, 0.0);
                lift.turn = Turn::NONE.spun(v(0.0, 0.2, 0.0), t);
            };
            if first {
                put(&mut world);
            }
            world.walk(id, V::ZERO, 0.0);
            if !first {
                put(&mut world);
            }
            world.step(DT);
        }
        let (a, b) = (world.body(id).unwrap().at, world.body(lift).unwrap().at);
        let off = v(a.x - b.x, 0.0, a.z - b.z);
        assert!((off.len() - 1.0).abs() < 0.15 && (a.y - b.y - 1.4).abs() < 0.15 && off.z < -0.3, "{first}: {a:?} {b:?}");
        world.change(lift).unwrap().at = v(100.0, 0.0, 0.0);
        world.walk(id, V::ZERO, 0.0);
        world.step(DT);
        assert!(world.body(id).unwrap().at.x < 20.0);
    }
}
