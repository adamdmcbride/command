use command::paths::{crowd::{Crowd, State}, find::{Paths, NO_LINK}, Link, Map, Size};
use command::physics::{land::Land, math::{v, Turn, V}, touch::Shape, World};

const DT: f32 = 1.0 / 60.0;
const PERSON: Size = Size { radius: 0.35, height: 1.8, slope: 1.0, step: 0.4 };
const GIANT: Size = Size { radius: 1.0, height: 4.0, slope: 0.5, step: 0.5 };

/// Flat ground, its corner at 0, with two sizes.
fn flat(wide: f32, deep: f32) -> Paths {
    let cell = 0.25;
    let (x, z) = ((wide / cell) as usize, (deep / cell) as usize);
    let mut map = Map::new(V::ZERO, x, z, cell, 2).unwrap();
    assert!(map.set_heights(vec![0.0; x * z]));
    assert_eq!((map.add_size(PERSON), map.add_size(GIANT)), (Some(0), Some(1)));
    Paths::new(map)
}
fn wall(map: &mut Map, x0: f32, z0: f32, x1: f32, z1: f32) {
    map.set_wall(v(x0, 0.0, z0), v(x1, 0.0, z1), true);
}
/// Every place on the way has room for who goes there.
fn check(paths: &mut Paths, size: u32, points: &[command::paths::find::Point]) {
    let radius = paths.map.size(size).unwrap().radius;
    for pair in points.windows(2).filter(|pair| pair[1].link == NO_LINK) {
        let (a, b) = (pair[0].at, pair[1].at);
        let steps = ((b - a).len() / 0.05).ceil().max(1.0);
        for i in 0..=steps as usize {
            let p = a.mix(b, i as f32 / steps);
            let room = paths.map.clearance(size, p);
            assert!(room >= radius - 0.06, "{room} at {p:?} of {points:?}");
        }
    }
}
fn no_one_in_a_wall(paths: &mut Paths, crowd: &Crowd) {
    for id in 0..crowd.count() as u32 {
        let Some(agent) = crowd.agent(id).filter(|agent| agent.state != State::Crossing) else { continue };
        let room = paths.map.clearance(agent.size, agent.at);
        assert!(room >= paths.map.size(agent.size).unwrap().radius - 0.001, "{id} has {room} at {:?}, {:?}", agent.at, agent.state);
    }
}
fn deepest(crowd: &Crowd) -> f32 {
    let at: Vec<V> = (0..crowd.count() as u32).filter_map(|id| crowd.agent(id)).map(|agent| agent.at).collect();
    let mut most = 0.0_f32;
    for (i, a) in at.iter().enumerate() {
        for b in &at[..i] {
            most = most.max(0.7 - (*a - *b).len());
        }
    }
    most
}
fn count(crowd: &Crowd, state: State) -> usize {
    (0..crowd.count() as u32).filter(|id| crowd.agent(*id).is_some_and(|agent| agent.state == state)).count()
}
/// Runs until all have arrived; the seconds it took.
fn until_there(paths: &mut Paths, crowd: &mut Crowd, most: f32) -> f32 {
    let all = crowd.count();
    for step in 0..(most / DT) as usize {
        crowd.step(paths, None, DT);
        if step % 10 == 0 {
            no_one_in_a_wall(paths, crowd);
        }
        if count(crowd, State::Arrived) == all {
            return step as f32 * DT;
        }
    }
    panic!("{} of {all} arrived in {most} s; {} going, {} queueing, {} lost, {} thinking", count(crowd, State::Arrived),
        count(crowd, State::Going), count(crowd, State::Queueing), count(crowd, State::Lost), count(crowd, State::Thinking));
}

#[test]
fn straight_where_nothing_is_in_the_way() {
    let mut paths = flat(40.0, 40.0);
    let route = paths.find(0, v(3.1, 0.0, 4.2), v(33.3, 0.0, 21.7)).unwrap();
    assert!(route.whole);
    assert_eq!(route.points.len(), 2);
    assert!((route.points[1].at - v(33.3, 0.0, 21.7)).len() < 1e-4);
}

#[test]
fn near_the_shortest_round_walls() {
    // a wall from the side with its end at (20, 20): the shortest way turns about that end
    let mut paths = flat(40.0, 40.0);
    wall(&mut paths.map, 19.75, 0.0, 20.25, 20.0);
    for i in 0..12 {
        let (a, b) = (v(5.0 + i as f32, 0.0, 3.0 + i as f32 * 1.1), v(38.0 - i as f32 * 0.7, 0.0, 6.0 + i as f32 * 0.3));
        let route = paths.find(0, a, b).unwrap();
        assert!(route.whole);
        check(&mut paths, 0, &route.points);
        // a lower bound: about the wall's two corners with no width at all
        let (p, q) = (v(19.75, 0.0, 20.0), v(20.25, 0.0, 20.0));
        let least = (p - a).len() + (q - p).len() + (b - q).len();
        assert!(route.len() >= least && route.len() < least + 1.0, "{} of {least}: {:?}", route.len(), route.points);
    }
}

/// Boxes on flat ground, by their low and high corners, and the true shortest ways about them for a round body: found from the boxes
/// alone, by all that see one another of the points on circles about the corners.
struct Truth {
    walls: Vec<[f32; 4]>,
    points: Vec<V>,
    sees: Vec<Vec<u32>>,
    size: f32,
}
const R: f32 = 0.35;

fn clear(walls: &[[f32; 4]], a: V, b: V) -> bool {
    let d = b - a;
    walls.iter().all(|&[x0, z0, x1, z1]| {
        let (low, high) = (a.min(b), a.max(b));
        if low.x > x1 + R || high.x < x0 - R || low.z > z1 + R || high.z < z0 - R {
            return true;
        }
        let out = |p: V| v((x0 - p.x).max(p.x - x1).max(0.0), 0.0, (z0 - p.z).max(p.z - z1).max(0.0)).len();
        // through the box?
        let (mut near, mut far) = (0.0_f32, 1.0_f32);
        for (p, d, low, high) in [(a.x, d.x, x0, x1), (a.z, d.z, z0, z1)] {
            if d.abs() < 1e-9 {
                if p < low || p > high { far = -1.0 }
            } else {
                let (t, u) = ((low - p) / d, (high - p) / d);
                near = near.max(t.min(u));
                far = far.min(t.max(u));
            }
        }
        let corner = |x: f32, z: f32| {
            let t = ((v(x, 0.0, z) - a).dot(d) / d.len2().max(1e-12)).clamp(0.0, 1.0);
            (a + d * t - v(x, 0.0, z)).len()
        };
        let least = out(a).min(out(b)).min(corner(x0, z0)).min(corner(x0, z1)).min(corner(x1, z0)).min(corner(x1, z1));
        near > far && least >= R - 1e-4
    })
}

impl Truth {
    fn new(walls: Vec<[f32; 4]>, size: f32) -> Truth {
        let mut points = Vec::new();
        for &[x0, z0, x1, z1] in &walls {
            for (x, z, sx, sz) in [(x0, z0, -1.0, -1.0), (x1, z0, 1.0, -1.0), (x0, z1, -1.0, 1.0), (x1, z1, 1.0, 1.0)] {
                for k in 0..=6 {
                    let turn = (k as f32 * 15.0).to_radians();
                    // outside the circle, so that those beside one another see each other
                    let p = v(x + sx * turn.cos() * R * 1.009, 0.0, z + sz * turn.sin() * R * 1.009);
                    let inside = p.x >= R && p.z >= R && p.x <= size - R && p.z <= size - R;
                    if inside && clear(&walls, p, p) {
                        points.push(p);
                    }
                }
            }
        }
        let sees = points.iter().map(|a| (0..points.len() as u32).filter(|b| clear(&walls, *a, points[*b as usize])).collect()).collect();
        Truth { walls, points, sees, size }
    }

    fn paths(&self) -> Paths {
        let mut paths = flat(self.size, self.size);
        for &[x0, z0, x1, z1] in &self.walls {
            wall(&mut paths.map, x0, z0, x1, z1);
        }
        paths
    }

    fn shortest(&self, a: V, b: V) -> Option<f32> {
        if clear(&self.walls, a, b) {
            return Some((b - a).len());
        }
        let mut far: Vec<f32> = self.points.iter().map(|p| if clear(&self.walls, a, *p) { (*p - a).len() } else { f32::MAX }).collect();
        let end: Vec<f32> = self.points.iter().map(|p| if clear(&self.walls, *p, b) { (b - *p).len() } else { f32::MAX }).collect();
        let mut done = vec![false; far.len()];
        let mut best = f32::MAX;
        while let Some(k) = (0..far.len()).filter(|k| !done[*k] && far[*k] < best).min_by(|x, y| far[*x].total_cmp(&far[*y])) {
            done[k] = true;
            if end[k] < f32::MAX {
                best = best.min(far[k] + end[k]);
            }
            for &m in &self.sees[k] {
                let m = m as usize;
                far[m] = far[m].min(far[k] + (self.points[m] - self.points[k]).len());
            }
        }
        (best < f32::MAX).then_some(best)
    }
}

struct Random(u32);
impl Random {
    fn below(&mut self, most: u32) -> u32 {
        self.0 = self.0.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        (self.0 >> 12) % most
    }
}

/// Three walls with eight doors each, 128 m square.
fn house() -> Vec<[f32; 4]> {
    let mut walls = Vec::new();
    for i in 1..4 {
        let (x, mut z) = (i as f32 * 32.0, 0.0);
        for door in 0..8 {
            let at = door as f32 * 16.0 + 4.0 + i as f32 * 2.0;
            walls.push([x, z, x + 0.5, at]);
            z = at + if door % 2 == 0 { 1.25 } else { 2.5 };
        }
        walls.push([x, z, x + 0.5, 128.0]);
    }
    walls
}

#[test]
fn near_the_true_shortest() {
    let clutter = |seed: u32, count: u32, size: u32, most: u32| -> Vec<[f32; 4]> {
        let mut random = Random(seed);
        (0..count).map(|_| {
            let (x, z) = (random.below(size * 4) as f32 * 0.25, random.below(size * 4) as f32 * 0.25);
            [x, z, x + 0.25 + random.below(most * 4) as f32 * 0.25, z + 0.25 + random.below(most * 4) as f32 * 0.25]
        }).collect()
    };
    let scenes = [("house", house(), 128.0), ("pillars", clutter(3, 60, 64, 2), 64.0), ("clutter", clutter(5, 120, 64, 4), 64.0),
        ("thick clutter", clutter(9, 170, 64, 4), 64.0), ("long walls", {
            // each across or along
            let mut random = Random(11);
            (0..45).map(|i| {
                let (x, z, far) = (random.below(240) as f32 * 0.25, random.below(240) as f32 * 0.25, 4.0 + random.below(48) as f32 * 0.25);
                if i % 2 == 0 { [x, z, x + far, z + 0.5] } else { [x, z, x + 0.5, z + far] }
            }).collect()
        }, 64.0)];
    let one = |name: &str, walls: Vec<[f32; 4]>, size: f32| -> f32 {
        let truth = Truth::new(walls, size);
        let mut paths = truth.paths();
        let mut random = Random(77);
        let (mut worst, mut sum, mut count) = (1.0_f32, 0.0, 0);
        while count < 150 {
            let mut place = || v(1.0 + random.below((size as u32 - 2) * 8) as f32 * 0.125, 0.0, 1.0 + random.below((size as u32 - 2) * 8) as f32 * 0.125);
            let (a, b) = (place(), place());
            if paths.map.clearance(0, a) < R + 0.01 || paths.map.clearance(0, b) < R + 0.01 || (a - b).len() < 4.0 {
                continue;
            }
            count += 1;
            let route = paths.find(0, a, b).unwrap();
            let least = truth.shortest(a, b);
            assert_eq!(route.whole, least.is_some(), "{name}: from {a:?} to {b:?}: {least:?}");
            let Some(least) = least else { continue };
            check(&mut paths, 0, &route.points);
            let longer = route.len() / least;
            assert!(longer > 0.995, "{name}: shorter than can be, {} of {least} from {a:?} to {b:?}", route.len());
            worst = worst.max(longer);
            sum += longer;
        }
        println!("{name}: {:.4} of the shortest in the mean, {worst:.4} at worst", sum / count as f32);
        worst
    };
    let worst = std::thread::scope(|all| {
        let each = scenes.map(|(name, walls, size)| all.spawn(move || one(name, walls, size)));
        each.into_iter().fold(1.0, |worst: f32, scene| worst.max(scene.join().unwrap()))
    });
    assert!(worst < 1.05, "{worst}");
}

#[test]
fn wide_bodies_take_wide_doors() {
    let mut paths = flat(30.0, 30.0);
    wall(&mut paths.map, 15.0, 0.0, 15.5, 30.0);
    paths.map.set_wall(v(15.0, 0.0, 5.0), v(15.5, 0.0, 6.0), false); // a door for a person
    paths.map.set_wall(v(15.0, 0.0, 24.0), v(15.5, 0.0, 27.0), false); // and for a giant
    let (a, b) = (v(5.0, 0.0, 5.5), v(25.0, 0.0, 5.5));
    let person = paths.find(0, a, b).unwrap();
    let giant = paths.find(1, a, b).unwrap();
    assert!(person.whole && giant.whole);
    assert!(person.len() < 20.5, "{}", person.len());
    assert!(giant.len() > 40.0, "{}", giant.len());
    check(&mut paths, 1, &giant.points);
}

#[test]
fn closing_a_door_takes_another_way_and_opening_it_takes_it_back() {
    let mut paths = flat(30.0, 30.0);
    wall(&mut paths.map, 15.0, 0.0, 15.5, 30.0);
    paths.map.set_wall(v(15.0, 0.0, 5.0), v(15.5, 0.0, 6.0), false);
    paths.map.set_wall(v(15.0, 0.0, 24.0), v(15.5, 0.0, 25.0), false);
    let (a, b) = (v(5.0, 0.0, 5.5), v(25.0, 0.0, 5.5));
    assert!(paths.find(0, a, b).unwrap().len() < 21.0);
    let door = paths.map.add(Shape::Box(v(0.25, 1.0, 0.5)), v(15.25, 1.0, 5.5), Turn::NONE, None);
    let round = paths.find(0, a, b).unwrap();
    assert!(round.whole && round.len() > 35.0, "{}", round.len());
    wall(&mut paths.map, 15.0, 24.0, 15.5, 25.0);
    let shut = paths.find(0, a, b).unwrap();
    assert!(!shut.whole);
    assert!(shut.points[shut.points.len() - 1].at.x < 15.0);
    paths.map.remove(door);
    assert!(paths.find(0, a, b).unwrap().len() < 21.0);
}

#[test]
fn a_change_makes_the_map_that_building_it_at_once_makes() {
    let mut a = flat(20.0, 20.0);
    _ = a.map.hash();
    let turn = Turn { v: v(0.0, 0.3, 0.0), w: 0.95 };
    let box_at = v(9.3, 1.0, 11.1);
    let id = a.map.add(Shape::Box(v(2.0, 1.0, 0.1)), v(4.0, 1.0, 4.0), turn, None);
    _ = a.map.hash();
    a.map.add(Shape::Box(v(3.0, 1.0, 0.1)), box_at, turn, None);
    _ = a.map.hash();
    a.map.remove(id);
    let mut b = flat(20.0, 20.0);
    b.map.add(Shape::Box(v(3.0, 1.0, 0.1)), box_at, turn, None);
    assert_eq!(a.map.hash(), b.map.hash());
}

#[test]
fn slopes_steps_and_floors_above_one_another() {
    // a ground, a floor 3 m above it, a ramp up to that (30 degrees), and another too steep (60)
    let mut map = Map::new(V::ZERO, 120, 120, 0.25, 4).unwrap();
    map.add(Shape::Box(v(15.0, 0.5, 15.0)), v(15.0, -0.5, 15.0), Turn::NONE, None);
    map.add(Shape::Box(v(4.0, 0.25, 5.0)), v(20.0, 2.75, 15.0), Turn::NONE, None);
    let tilt = |half: f32, up: f32| (Turn { v: v(0.0, 0.0, half), w: (1.0 - half * half).sqrt() }, up);
    let (gentle, _) = tilt(0.258_819, 0.0); // 30 degrees about z
    let axes = gentle.axes();
    // its top's end is at (16, 3)
    let middle = v(16.0, 3.0, 13.0) - axes[0] * 3.0 - axes[1] * 0.1;
    map.add(Shape::Box(v(3.0, 0.1, 1.0)), middle, gentle, None);
    map.add_size(PERSON);
    map.add_size(Size { slope: 0.4, ..PERSON });
    let mut paths = Paths::new(map);
    let up = paths.find(0, v(5.0, 0.0, 13.0), v(21.0, 3.0, 15.0)).unwrap();
    assert!(up.whole, "{up:?}");
    assert!((up.points[up.points.len() - 1].at.y - 3.0).abs() < 0.01);
    check(&mut paths, 0, &up.points);
    // under the floor above
    let under = paths.find(0, v(5.0, 0.0, 17.0), v(21.0, 0.0, 17.0)).unwrap();
    assert!(under.whole && under.len() < 16.5 && under.points.iter().all(|p| p.at.y.abs() < 0.01), "{under:?}");
    assert!(!paths.find(1, v(5.0, 0.0, 13.0), v(21.0, 3.0, 15.0)).unwrap().whole, "too steep for it");
}

#[test]
fn ground_from_a_world_of_physics() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    let heights: Vec<f32> = (0..41 * 41).map(|i| if i % 41 > 25 { ((i % 41) as f32 - 25.0) * 0.3 } else { 0.0 }).collect();
    let ground = world.add_land(Land::new(41, 41, 1.0, heights).unwrap(), V::ZERO);
    world.add(Shape::Box(v(0.1, 2.0, 15.0)), v(0.0, 1.0, -5.0), Turn::NONE, 0.0);
    world.add(Shape::Box(v(1.0, 1.0, 1.0)), v(-5.0, 1.0, 0.0), Turn::NONE, 5.0); // it moves: no part of the map
    let mut map = Map::new(v(-20.0, 0.0, -20.0), 160, 160, 0.25, 2).unwrap();
    map.add_size(PERSON);
    map.add_world(&world);
    // A map keeps the old hill even if physics replaces its ground.
    assert!(world.set_land(ground, vec![0.0; 41 * 41]));
    drop(world);
    let mut paths = Paths::new(map);
    let route = paths.find(0, v(-10.0, 0.0, -5.0), v(16.0, 3.3, -5.0)).unwrap();
    assert!(route.whole && route.len() > 38.0, "{route:?}"); // round the thin wall's end, and up the hill
    check(&mut paths, 0, &route.points);
    assert!((route.points[route.points.len() - 1].at.y - 3.3).abs() < 0.2);
}

#[test]
fn a_link_is_taken_when_it_is_shorter_and_only_forwards() {
    let mut paths = flat(40.0, 20.0);
    wall(&mut paths.map, 19.0, 0.0, 21.0, 19.0);
    let (a, b) = (v(15.0, 0.0, 2.0), v(25.0, 0.0, 2.0));
    assert!(paths.find(0, a, b).unwrap().len() > 30.0);
    let link = paths.map.add_link(Link { from: v(18.0, 0.0, 2.0), to: v(22.0, 0.0, 2.0), both: false, kind: 0 });
    let jump = paths.find(0, a, b).unwrap();
    assert!(jump.points.iter().any(|p| p.link == link) && jump.len() < 11.0, "{jump:?}");
    assert!(paths.find(0, b, a).unwrap().len() > 30.0);
    let mut crowd = Crowd::new();
    let ids: Vec<u32> = (0..10).map(|i| crowd.add(&mut paths, 0, v(10.0, 0.0, 2.0 + i as f32), 4.0).unwrap()).collect();
    crowd.go(&mut paths, &ids[..5], b);
    crowd.go(&mut paths, &ids[5..], b + v(0.0, 0.0, 5.0));
    let mut highest = 0.0_f32;
    for _ in 0..900 {
        crowd.step(&mut paths, None, DT);
        highest = ids.iter().fold(highest, |most, id| most.max(crowd.agent(*id).unwrap().at.y));
    }
    assert_eq!(count(&crowd, State::Arrived), 10);
    assert!(highest > 0.5, "nobody jumped");
    paths.map.remove_link(link);
    assert!(paths.find(0, a, b).unwrap().len() > 30.0);
}

#[test]
fn a_long_search_is_spread_over_frames() {
    let mut paths = flat(100.0, 100.0);
    wall(&mut paths.map, 50.0, 0.0, 50.5, 99.0);
    let (a, b) = (v(5.0, 0.0, 5.0), v(95.0, 0.0, 5.0));
    let at_once = paths.find(0, a, b).unwrap();
    let ticket = paths.ask(0, a, b);
    let mut frames = 0;
    let route = loop {
        let before = paths.looked;
        paths.work(400);
        assert!(paths.looked - before <= 400 + 300 + 256);
        frames += 1;
        if let Some(route) = paths.take(ticket) {
            break route;
        }
    };
    assert!(frames > 10, "{frames}");
    assert_eq!(route, at_once);
}

#[test]
fn many_sent_to_one_place_share_one_field() {
    let mut paths = flat(40.0, 40.0);
    let mut crowd = Crowd::new();
    let ids: Vec<u32> = (0..200).map(|i| crowd.add(&mut paths, 0, v(2.0 + (i % 20) as f32, 0.0, 2.0 + (i / 20) as f32), 4.0).unwrap()).collect();
    crowd.go(&mut paths, &ids, v(30.0, 0.0, 30.0));
    assert_eq!((paths.fields(), paths.waiting()), (1, 1));
    until_there(&mut paths, &mut crowd, 30.0);
    ids.iter().for_each(|id| crowd.stop(&mut paths, *id));
    assert_eq!(paths.fields(), 0);
}

fn rooms() -> Paths {
    let mut paths = flat(40.0, 20.0);
    wall(&mut paths.map, 20.0, 0.0, 20.5, 20.0);
    paths.map.set_wall(v(20.0, 0.0, 9.5), v(20.5, 0.0, 10.75), false); // too narrow for two
    paths
}

#[test]
fn a_hundred_go_through_one_door() {
    let mut paths = rooms();
    let mut crowd = Crowd::new();
    let ids: Vec<u32> = (0..100).map(|i| crowd.add(&mut paths, 0, v(4.0 + (i % 10) as f32, 0.0, 5.0 + (i / 10) as f32), 3.0).unwrap()).collect();
    crowd.go(&mut paths, &ids, v(30.0, 0.0, 10.0));
    let mut most = 0.0_f32;
    for step in 0..3000 {
        crowd.step(&mut paths, None, DT);
        if step % 10 == 0 {
            no_one_in_a_wall(&mut paths, &crowd);
            most = most.max(deepest(&crowd));
        }
        if count(&crowd, State::Arrived) == 100 {
            println!("all through in {} s; deepest overlap {most}", step as f32 * DT);
            assert!(most < 0.35, "{most}");
            assert!(ids.iter().all(|id| crowd.agent(*id).unwrap().at.x > 20.5));
            return;
        }
    }
    panic!("only {} arrived", count(&crowd, State::Arrived));
}

#[test]
fn two_crowds_swap_rooms_through_one_door() {
    let mut paths = rooms();
    let mut crowd = Crowd::new();
    let mut side = |x: f32| -> Vec<u32> { (0..40).map(|i| crowd.add(&mut paths, 0, v(x + (i % 8) as f32, 0.0, 7.0 + (i / 8) as f32), 3.0).unwrap()).collect() };
    let (left, right) = (side(6.0), side(27.0));
    crowd.go(&mut paths, &left, v(34.0, 0.0, 4.0));
    crowd.go(&mut paths, &right, v(6.0, 0.0, 16.0));
    let took = until_there(&mut paths, &mut crowd, 90.0);
    println!("swapped in {took} s");
    assert!(left.iter().all(|id| crowd.agent(*id).unwrap().at.x > 20.5) && right.iter().all(|id| crowd.agent(*id).unwrap().at.x < 20.0));
}

#[test]
fn a_door_that_shuts_turns_a_crowd_round() {
    for shared in [false, true] {
        let mut paths = flat(30.0, 30.0);
        wall(&mut paths.map, 15.0, 0.0, 15.5, 30.0);
        paths.map.set_wall(v(15.0, 0.0, 5.0), v(15.5, 0.0, 7.0), false);
        paths.map.set_wall(v(15.0, 0.0, 24.0), v(15.5, 0.0, 26.0), false);
        let mut crowd = Crowd::new();
        let ids: Vec<u32> = (0..if shared { 20 } else { 5 }).map(|i| crowd.add(&mut paths, 0, v(3.0 + (i % 5) as f32, 0.0, 4.0 + (i / 5) as f32), 4.0).unwrap()).collect();
        crowd.go(&mut paths, &ids, v(25.0, 0.0, 6.0));
        (0..90).for_each(|_| crowd.step(&mut paths, None, DT));
        assert!(ids.iter().all(|id| crowd.agent(*id).unwrap().at.x < 15.0));
        wall(&mut paths.map, 15.0, 5.0, 15.5, 7.0);
        let mut far = 0.0_f32;
        for _ in 0..1800 {
            crowd.step(&mut paths, None, DT);
            far = ids.iter().fold(far, |far, id| far.max(crowd.agent(*id).unwrap().at.z));
            no_one_in_a_wall(&mut paths, &crowd);
        }
        assert_eq!(count(&crowd, State::Arrived), ids.len(), "shared: {shared}");
        assert!(far > 23.0);
    }
}

#[test]
fn a_door_that_shuts_on_people_puts_them_beside_it() {
    let mut paths = flat(30.0, 30.0);
    wall(&mut paths.map, 15.0, 0.0, 15.5, 30.0);
    paths.map.set_wall(v(15.0, 0.0, 5.0), v(15.5, 0.0, 8.0), false);
    paths.map.set_wall(v(15.0, 0.0, 24.0), v(15.5, 0.0, 26.0), false);
    let mut crowd = Crowd::new();
    let ids: Vec<u32> = (0..40).map(|i| crowd.add(&mut paths, 0, v(5.0 + (i % 10) as f32, 0.0, 5.0 + (i / 10) as f32), 4.0).unwrap()).collect();
    crowd.go(&mut paths, &ids, v(25.0, 0.0, 6.0));
    while !ids.iter().any(|id| (crowd.agent(*id).unwrap().at.x - 15.25).abs() < 0.2) {
        crowd.step(&mut paths, None, DT);
    }
    paths.map.add(Shape::Box(v(0.25, 1.0, 1.5)), v(15.25, 1.0, 6.5), Turn::NONE, None);
    until_there(&mut paths, &mut crowd, 40.0);
}

#[test]
fn no_way_at_all_is_told() {
    let mut paths = flat(30.0, 30.0);
    wall(&mut paths.map, 15.0, 0.0, 15.5, 30.0);
    for many in [1, 20] {
        let mut crowd = Crowd::new();
        let ids: Vec<u32> = (0..many).map(|i| crowd.add(&mut paths, 0, v(3.0 + i as f32 * 0.5, 0.0, 4.0), 4.0).unwrap()).collect();
        crowd.go(&mut paths, &ids, v(25.0, 0.0, 6.0));
        (0..600).for_each(|_| crowd.step(&mut paths, None, DT));
        assert_eq!(count(&crowd, State::Lost), many as usize);
    }
}

#[test]
fn walkers_of_the_physics_go_through_a_door_and_jump() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    world.add(Shape::Box(v(20.0, 0.5, 10.0)), v(0.0, -0.5, 0.0), Turn::NONE, 0.0);
    world.add(Shape::Box(v(0.2, 1.5, 4.5)), v(0.0, 1.5, -5.5), Turn::NONE, 0.0);
    world.add(Shape::Box(v(0.2, 1.5, 4.5)), v(0.0, 1.5, 5.5), Turn::NONE, 0.0); // a door 2 m wide
    world.add(Shape::Box(v(2.0, 0.5, 2.0)), v(14.0, 0.5, 0.0), Turn::NONE, 0.0); // a block 1 m high
    let mut map = Map::new(v(-20.0, 0.0, -10.0), 160, 80, 0.25, 2).unwrap();
    map.add_size(PERSON);
    map.add_world(&world);
    map.add_link(Link { from: v(11.3, 0.0, 0.0), to: v(13.0, 1.0, 0.0), both: false, kind: 0 });
    let mut paths = Paths::new(map);
    let mut crowd = Crowd::new();
    let mut ids = Vec::new();
    for i in 0..30 {
        let at = v(-8.0 - (i % 6) as f32, 0.0, (i / 6) as f32 * 1.2 - 2.0);
        let id = crowd.add(&mut paths, 0, at, 3.0).unwrap();
        crowd.agent_mut(id).unwrap().walker = world.add_walker(0.35, 1.8, at + v(0.0, 0.95, 0.0), 70.0);
        ids.push(id);
    }
    crowd.go(&mut paths, &ids[..1], v(14.0, 1.0, 0.0));
    crowd.go(&mut paths, &ids[1..], v(8.0, 0.0, 5.0));
    for _ in 0..1500 {
        crowd.step(&mut paths, Some(&mut world), DT);
        world.step(DT);
    }
    let up = world.body(crowd.agent(ids[0]).unwrap().walker).unwrap().at;
    assert!(up.y > 1.7 && up.x > 12.0, "the jumper is at {up:?}, {:?}", crowd.agent(ids[0]).unwrap().state);
    let through = ids[1..].iter().filter(|id| world.body(crowd.agent(**id).unwrap().walker).unwrap().at.x > 0.5).count();
    assert_eq!(through, 29);
    assert_eq!(count(&crowd, State::Arrived), 30);
}

#[test]
fn walkers_get_through_rubble_and_past_a_car() {
    let mut world = World::new(v(0.0, -9.8, 0.0));
    world.add(Shape::Box(v(40.0, 0.5, 40.0)), v(20.0, -0.5, 20.0), Turn::NONE, 0.0);
    let mut paths = flat(40.0, 40.0);
    let mut crowd = Crowd::new();
    let ids: Vec<u32> = (0..30).map(|i| {
        let at = v(5.0 + (i % 6) as f32, 0.0, 17.0 + (i / 6) as f32 * 1.1);
        let id = crowd.add(&mut paths, 0, at, 3.0).unwrap();
        crowd.agent_mut(id).unwrap().walker = world.add_walker(0.35, 1.8, at + v(0.0, 0.9, 0.0), 70.0);
        id
    }).collect();
    // pieces that fall in the way, and later are gone; a car that drives across
    let pieces: Vec<u32> = (0..60).map(|i| world.add(Shape::Box(v(0.15, 0.12, 0.2)), v(15.0 + (i % 5) as f32 * 0.5, 1.0 + (i % 3) as f32, 16.0 + (i / 5) as f32 * 0.6), Turn::NONE, 1.5)).collect();
    let car = world.add(Shape::Box(v(0.9, 0.5, 2.0)), v(10.0, 0.55, 2.0), Turn::NONE, 900.0);
    crowd.go(&mut paths, &ids, v(26.0, 0.0, 20.0));
    for step in 0..1800 {
        if step < 240 {
            world.change(car).unwrap().velocity = v(0.0, 0.0, 8.0);
        }
        if step == 600 {
            pieces.iter().for_each(|id| world.remove(*id));
        }
        crowd.step(&mut paths, Some(&mut world), DT);
        world.step(DT);
    }
    assert_eq!(count(&crowd, State::Arrived), 30);
    assert!(ids.iter().all(|id| (crowd.agent(*id).unwrap().at - v(26.0, 0.0, 20.0)).len() < 5.0));
}

#[test]
fn a_crowd_comes_to_rest_where_it_goes() {
    // none may go round and round the place for ever
    for (many, physics) in [(20, false), (30, false), (45, false), (20, true), (30, true), (45, true)] {
        for shift in 0..4 {
            let mut world = World::new(v(0.0, -9.8, 0.0));
            world.add(Shape::Box(v(40.0, 0.5, 40.0)), v(20.0, -0.5, 20.0), Turn::NONE, 0.0);
            let mut paths = flat(40.0, 40.0);
            let mut crowd = Crowd::new();
            let ids: Vec<u32> = (0..many).map(|i| {
                let at = v(5.0 + (i % 6) as f32 + shift as f32 * 0.13, 0.0, 8.0 + (i / 6) as f32 * 1.1);
                let id = crowd.add(&mut paths, 0, at, 3.0).unwrap();
                if physics {
                    crowd.agent_mut(id).unwrap().walker = world.add_walker(0.35, 1.8, at + v(0.0, 0.9, 0.0), 70.0);
                }
                id
            }).collect();
            crowd.go(&mut paths, &ids, v(24.0, 0.0, 20.0 + shift as f32));
            for _ in 0..1200 {
                crowd.step(&mut paths, if physics { Some(&mut world) } else { None }, DT);
                world.step(DT);
            }
            let there = count(&crowd, State::Arrived);
            assert!(there == many, "{there} of {many} at rest, physics: {physics}, {shift}");
        }
    }
}

/// Some change to a map of 48 m by 48 m: walls, floors above, dear ground and links.
fn change(map: &mut Map, random: &mut Random, links: &mut Vec<u32>) {
    let mut place = || v(random.below(190) as f32 * 0.25, 0.0, random.below(190) as f32 * 0.25);
    let (a, b) = (place(), place());
    let size = v(0.5 + random.below(24) as f32 * 0.25, 0.0, 0.5 + random.below(24) as f32 * 0.25);
    let spread = v(size.x, 0.0, if size.x > 3.0 { 0.5 } else { size.z });
    match random.below(8) {
        0..=3 => map.set_wall(a, a + spread, true),
        4 => map.set_wall(a, a + size, false),
        5 => map.set_cost(a, a + size, 1 + random.below(5) as u8),
        6 => _ = map.add(Shape::Box(v(size.x * 0.5, 0.1, size.z * 0.5)), a + v(0.0, 2.5, 0.0), Turn::NONE, None),
        _ if links.len() > 5 => map.remove_link(links.remove(0)),
        _ => links.push(map.add_link(Link { from: a, to: b, both: size.x > 3.0, kind: 0 })),
    }
}

#[test]
fn after_changes_ways_are_those_of_a_new_map() {
    for seed in 0..4 {
        let (mut old, mut random, mut links) = (flat(48.0, 48.0), Random(seed), Vec::new());
        let (mut none, mut all) = (0, 0);
        for round in 0..60 {
            (0..4).for_each(|_| change(&mut old.map, &mut random, &mut links));
            // the same changes, all at once
            let (mut new, mut again, mut new_links) = (flat(48.0, 48.0), Random(seed), Vec::new());
            for _ in 0..=round {
                (0..4).for_each(|_| change(&mut new.map, &mut again, &mut new_links));
                (0..24).for_each(|_| _ = again.below(1));
            }
            let mut place = || v(0.5 + random.below(188) as f32 * 0.25, 0.0, 0.5 + random.below(188) as f32 * 0.25);
            let places: Vec<(V, V)> = (0..6).map(|_| (place(), place())).collect();
            for (i, (a, b)) in places.into_iter().enumerate() {
                let size = u32::from(i % 3 == 2);
                let (p, q) = (old.find(size, a, b).unwrap(), new.find(size, a, b).unwrap());
                assert_eq!(format!("{p:?}"), format!("{q:?}"), "seed {seed} round {round} from {a:?} to {b:?}");
                if old.map.clearance(size, a) < 1.05 || old.map.clearance(size, b) < 1.05 {
                    continue;
                }
                // the cells, all of them looked at, must say the same: that one can get there, or not
                let field = new.field(size, b);
                new.work(usize::MAX);
                assert_eq!(p.whole, new.field_cost(field, a).is_some(), "seed {seed} round {round} from {a:?} to {b:?}");
                new.drop_field(field);
                check(&mut old, size, &p.points);
                all += 1;
                none += usize::from(!p.whole);
            }
        }
        println!("seed {seed}: {all} ways, {none} of them not there");
        assert!(all > 50);
    }
}

#[test]
fn where_one_cannot_go_one_gets_as_near_as_can_be() {
    let mut paths = flat(64.0, 64.0);
    wall(&mut paths.map, 30.0, 0.0, 30.5, 64.0);
    wall(&mut paths.map, 10.0, 20.0, 30.0, 20.5);
    let route = paths.find(0, v(5.0, 0.0, 5.0), v(50.0, 0.0, 41.0)).unwrap();
    let end = route.points[route.points.len() - 1].at;
    assert!(!route.whole && (end - v(29.6, 0.0, 41.0)).len() < 0.4, "{end:?}");
    check(&mut paths, 0, &route.points);
}

#[test]
fn changing_costs_across_blocks_preserves_routes_and_work_across_workers() {
    let run = |threads| {
        // The goal is in a partial block. The strip crosses several block boundaries.
        let mut paths = flat(26.5, 19.5);
        // Force the two low-cost searches through the blocks too.
        wall(&mut paths.map, 5.0, 5.5, 5.5, 10.5);
        paths.most_threads = threads;
        let mut progress = Vec::new();
        let mut routes = Vec::new();
        for cost in [1, 255, 1] {
            paths.map.set_cost(v(7.75, 0.0, 2.0), v(16.25, 0.0, 16.0), cost);
            let tickets: Vec<_> = (0..9).map(|i| {
                let z = 6.0 + i as f32 * 0.5;
                paths.ask(0, v(1.0, 0.0, z), v(25.0, 0.0, z))
            }).collect();
            for _ in 0..500 {
                paths.work(512);
                progress.push((paths.looked, paths.waiting()));
                if paths.waiting() == 0 {
                    break;
                }
            }
            assert_eq!(paths.waiting(), 0);
            for ticket in tickets {
                let route = paths.take(ticket).unwrap();
                assert!(route.whole);
                check(&mut paths, 0, &route.points);
                routes.push(route);
            }
        }
        assert_eq!(routes[..9], routes[18..]);
        assert!(routes[13].len() > routes[4].len());
        (progress, routes)
    };
    assert_eq!(run(1), run(8));
}

#[test]
fn the_same_bits_with_one_thread_and_eight() {
    let run = |threads: usize| {
        let mut paths = rooms();
        wall(&mut paths.map, 30.0, 5.0, 30.5, 20.0);
        paths.most_threads = threads;
        let mut crowd = Crowd::new();
        crowd.budget = 3000;
        let mut hashes = Vec::new();
        let ids: Vec<u32> = (0..300).map(|i| crowd.add(&mut paths, 0, v(2.0 + (i % 20) as f32 * 0.8, 0.0, 3.0 + (i / 20) as f32 * 0.8), 3.0).unwrap()).collect();
        crowd.go(&mut paths, &ids[..150], v(36.0, 0.0, 15.0));
        for (k, id) in ids[150..].iter().enumerate() {
            crowd.go(&mut paths, &[*id], v(22.0 + (k % 15) as f32, 0.0, 2.0 + (k / 15) as f32));
        }
        for step in 0..600 {
            if step == 200 {
                wall(&mut paths.map, 25.0, 0.0, 25.5, 15.0);
            }
            crowd.step(&mut paths, None, DT);
            hashes.push(crowd.hash());
        }
        (hashes, paths.map.hash())
    };
    let (one, eight) = (run(1), run(8));
    assert_eq!(one.0.iter().zip(&eight.0).position(|(a, b)| a != b), None);
    assert_eq!(one, eight);
    assert_ne!(one.0[599], one.0[598], "nothing moves");
}
