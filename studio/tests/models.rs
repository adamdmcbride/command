use command::{models::{Join, Part, Wrong}, vector::double::{v, V}};

fn near(a: f64, b: f64, by: f64) {
    assert!((a - b).abs() <= by, "{a} is not {b}");
}

fn solid(part: &Part, volume: f64, by: f64) {
    assert!(part.closed(), "it has holes");
    near(part.volume(), volume, by);
}

fn shifted(mut part: Part, by: V) -> Part {
    part.map(|p| p + by);
    part
}

#[test]
fn shapes_are_solid_and_the_right_size() {
    solid(&Part::block(v(2.0, 3.0, 4.0)), 24.0, 1e-9);
    solid(&Part::ball(1.0, 64), 4.1888, 0.03);
    solid(&Part::cone(1.0, 1.0, 2.0, 128), std::f64::consts::TAU, 0.01);
    solid(&Part::cone(1.0, 0.0, 3.0, 128), std::f64::consts::PI, 0.01);
    solid(&Part::ring(2.0, 0.5, 96), 9.87, 0.1);
    solid(&Part::pipe(&[(V::ZERO, 0.5), (v(0.0, 2.0, 0.0), 0.5), (v(1.0, 4.0, 0.0), 0.2)], 24, false), 2.0, 0.5);
    solid(&Part::lathe(&[[0.0, 0.0], [1.0, 0.5], [0.0, 1.0]], 64), 1.047, 0.01);
    solid(&Part::prism(&[[0.0, 0.0], [2.0, 0.0], [2.0, 1.0], [1.0, 1.0], [1.0, 2.0], [0.0, 2.0]], 1.0), 3.0, 1e-9);
}

#[test]
fn cutting_adding_and_keeping() {
    let block = Part::block(v(2.0, 2.0, 2.0));
    let other = shifted(Part::block(v(2.0, 2.0, 2.0)), v(1.0, 0.5, 0.25));
    let overlap = 1.0 * 1.5 * 1.75;
    for (how, volume) in [(Join::Cut, 8.0 - overlap), (Join::Add, 16.0 - overlap), (Join::Keep, overlap)] {
        let mut part = block.clone();
        assert_eq!(part.join(&other, how), None);
        solid(&part, volume, 1e-6);
    }
}

#[test]
fn a_hole_through_and_a_ball_out_of_a_corner() {
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    assert_eq!(part.join(&Part::cone(0.5, 0.5, 4.0, 32), Join::Cut), None);
    solid(&part, 8.0 - 2.0 * 0.7804, 2e-3);
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    assert_eq!(part.join(&shifted(Part::ball(1.0, 32), v(1.0, 1.0, 1.0)), Join::Cut), None);
    assert!(part.closed());
    near(part.volume(), 8.0 - 4.1 / 8.0, 0.02);
}

#[test]
fn faces_that_touch_flat_join_cleanly() {
    let mut part = Part::block(v(1.0, 1.0, 1.0));
    assert_eq!(part.join(&shifted(Part::block(v(1.0, 1.0, 1.0)), v(1.0, 0.0, 0.0)), Join::Add), None);
    solid(&part, 2.0, 1e-9);
    assert_eq!(part.faces.len(), 6, "the flat sides became one");
    let mut part = Part::block(v(1.0, 1.0, 1.0));
    assert_eq!(part.join(&Part::block(v(1.0, 1.0, 1.0)), Join::Cut), None);
    near(part.volume(), 0.0, 1e-9);
}

#[test]
fn a_bevelled_block_is_solid_and_a_little_smaller() {
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    part.bevel(0.2, 1);
    assert!(part.closed());
    assert_eq!(part.faces.len(), 6 + 12 + 8);
    assert!(part.volume() < 8.0 && part.volume() > 7.4, "{}", part.volume());
    let mut round = Part::block(v(2.0, 2.0, 2.0));
    round.bevel(0.2, 3);
    assert!(round.closed());
    assert!(round.volume() > 7.2 && round.volume() < part.volume());
    let (low, high) = round.bounds();
    near((high - low).x, 2.0, 1e-9);
}

#[test]
fn a_bevel_leaves_the_smooth_side_of_a_can_alone() {
    let mut part = Part::cone(1.0, 1.0, 2.0, 32);
    part.bevel(0.1, 2);
    assert!(part.closed());
    let (low, high) = part.bounds();
    near((high - low).x, 2.0, 1e-9);
    assert!(part.volume() < 6.24 && part.volume() > 5.9, "{}", part.volume());
}

#[test]
fn a_bevel_survives_a_cut_shape() {
    let mut part = Part::block(v(2.0, 1.0, 2.0));
    assert_eq!(part.join(&shifted(Part::block(v(1.0, 2.0, 1.0)), v(0.75, 0.0, 0.75)), Join::Cut), None);
    let before = part.volume();
    part.bevel(0.08, 2);
    assert!(part.closed());
    assert!(part.volume() < before && part.volume() > before * 0.9, "{} of {before}", part.volume());
}

#[test]
fn smoothing_a_block_makes_it_round() {
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    part.smooth(3);
    assert!(part.closed());
    let far: Vec<f64> = part.points.iter().map(|p| p.len()).collect();
    let (least, most) = (far.iter().copied().fold(f64::MAX, f64::min), far.iter().copied().fold(0.0, f64::max));
    assert!(most / least < 1.15, "{least} {most}");
    assert_eq!(part.faces.len(), 6 * 64);
}

#[test]
fn pulling_mirroring_and_repeating() {
    let mut part = Part::block(v(1.0, 1.0, 1.0));
    part.pull(v(0.0, 1.0, 0.0), 1.0, 1.0);
    solid(&part, 2.0, 1e-9);
    part.pull(v(0.0, 1.0, 0.0), 0.0, 0.5);
    part.pull(v(0.0, 1.0, 0.0), -0.5, 1.0);
    solid(&part, 2.0 - 0.125, 1e-9);
    let mut part = shifted(Part::block(v(1.0, 1.0, 1.0)), v(2.0, 0.0, 0.0));
    let before = part.clone();
    part.map(|p| v(-p.x, p.y, p.z));
    near(part.volume(), before.volume(), 1e-9);
    part.repeat(4, |p, i| p + v(0.0, 0.0, 2.0 * i as f64));
    solid(&part, 4.0, 1e-9);
}

#[test]
fn drawing_has_outward_normals_and_sharp_or_smooth_edges() {
    let drawn = Part::block(v(1.0, 1.0, 1.0)).draw(30.0);
    assert_eq!((drawn.len(), drawn[0].points.len(), drawn[0].corners.len()), (1, 24, 36));
    for (p, n) in drawn[0].points.iter().zip(&drawn[0].normals) {
        assert!(p.iter().zip(n).map(|(a, b)| a * b).sum::<f32>() > 0.4);
    }
    let ball = &Part::ball(1.0, 32).draw(30.0)[0];
    for (p, n) in ball.points.iter().zip(&ball.normals) {
        assert!(p.iter().zip(n).map(|(a, b)| a * b).sum::<f32>() > 0.98);
    }
}

#[test]
fn the_same_calls_make_the_same_model() {
    let make = || {
        let mut part = Part::ball(1.0, 24);
        assert_eq!(part.join(&Part::block(v(1.2, 1.2, 1.2)), Join::Cut), None);
        part.bevel(0.02, 1);
        part.bumps(0.1, 0.5, 7);
        part.draw(30.0)
    };
    assert_eq!(make(), make());
}

/// Two balls of so many sides, one out of the other: what is left, and what they share, make the first; as near as may be to true.
#[test]
fn joins_of_many_faces_are_solid_and_the_right_size() {
    for sides in [8, 16, 32, 64, 128, 256] {
        let (ball, other) = (Part::ball(1.0, sides), shifted(Part::ball(1.0, sides), v(0.5, 0.13, 0.07)));
        let [cut, add, keep] = [Join::Cut, Join::Add, Join::Keep].map(|how| {
            let mut part = ball.clone();
            assert_eq!(part.join(&other, how), None);
            assert!(part.closed(), "{sides} sides");
            part.volume()
        });
        near(cut + keep, ball.volume(), 1e-6);
        near(add, 2.0 * ball.volume() - keep, 1e-6);
        if sides > 63 {
            near(cut, 1.5995, 0.02);
        }
    }
}

#[test]
fn cuts_all_over_leave_no_cracks() {
    let mut seed = 1_u64;
    let mut number = || {
        seed = seed.wrapping_mul(6_364_136_223_846_793_005).wrapping_add(1_442_695_040_888_963_407);
        (seed >> 33) as f64 / f64::from(1_u32 << 31)
    };
    for _ in 0..300 {
        let mut shape = || match (number() * 4.0) as u32 {
            0 => Part::block(v(1.0 + number(), 1.0 + number(), 1.0 + number())),
            1 => Part::cone(0.4 + number(), number(), 1.0 + number(), 8 + (number() * 56.0) as usize),
            2 => Part::ring(0.8 + number(), 0.2 + 0.3 * number(), 8 + (number() * 24.0) as usize),
            _ => Part::ball(0.5 + number(), 8 + (number() * 24.0) as usize),
        };
        let (first, mut other) = (shape(), shape());
        let (by, axis, angle) = (v(number() - 0.5, number() - 0.5, number() - 0.5), v(number(), number(), number()), number() * 6.0);
        other.map(|p| command::vector::turned(p, axis, angle) + by);
        let (mut cut, mut keep) = (first.clone(), first.clone());
        assert_eq!(cut.join(&other, Join::Cut), None);
        assert_eq!(keep.join(&other, Join::Keep), None);
        assert!(cut.closed() && keep.closed());
        near(cut.volume() + keep.volume(), first.volume(), 1e-5);
    }
}

#[test]
fn many_cuts_in_a_row() {
    let mut part = Part::block(v(4.0, 1.0, 4.0));
    for i in 0..25 {
        assert_eq!(part.join(&shifted(Part::cone(0.3, 0.3, 2.0, 32), v(f64::from(i % 5) * 0.75 - 1.5, 0.0, f64::from(i / 5) * 0.75 - 1.5)), Join::Cut), None);
    }
    solid(&part, 16.0 - 25.0 * 0.28093, 1e-3);
    part.bevel(0.01, 1);
    assert!(part.closed());
}

#[test]
fn a_cut_leaves_whole_faces_and_their_paint() {
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    let mut other = shifted(Part::block(v(1.0, 1.0, 1.0)), v(1.0, 1.0, 1.0));
    other.faces.iter_mut().for_each(|face| face.paint = 7);
    assert_eq!(part.join(&other, Join::Cut), None);
    assert_eq!((part.faces.len(), part.faces.iter().filter(|face| face.paint == 7).count()), (9, 3));
    // bent faces, too: smoothed, and cut far away from most
    let mut part = Part::block(v(2.0, 2.0, 2.0));
    part.smooth(3);
    let before = part.faces.len();
    assert_eq!(part.join(&shifted(Part::block(v(0.1, 0.1, 0.1)), v(0.0, 0.0, 0.8)), Join::Cut), None);
    assert!(part.closed() && part.faces.len() < before + 30, "{} of {before}", part.faces.len());
}

#[test]
fn rounded_numbers_still_touch() {
    // a tenth and two tenths are not three, as games write them
    let (low, high) = (f64::from(0.1_f32) + f64::from(0.2_f32), f64::from(0.3_f32));
    assert!(low != high);
    let mut part = shifted(Part::block(v(1.0, 1.0, 1.0)), v(low - 0.5, 0.0, 0.0));
    assert_eq!(part.join(&shifted(Part::block(v(1.0, 1.0, 1.0)), v(high + 0.5, 0.0, 0.0)), Join::Add), None);
    solid(&part, 2.0, 1e-5);
    assert_eq!(part.faces.len(), 6);
}

#[test]
fn parts_that_overlap_themselves_or_only_touch_are_cut_right() {
    let mut cross = Part::block(v(3.0, 1.0, 1.0));
    cross.append(&Part::block(v(1.0, 3.0, 1.0)));
    let mut part = Part::block(v(4.0, 4.0, 0.5));
    assert_eq!(part.join(&cross, Join::Cut), None);
    solid(&part, 8.0 - 2.5, 1e-9);
    // faces that share no corners
    let mut loose = Part::default();
    for i in 0..6 {
        let mut one = Part::block(v(1.0, 1.0, 1.0));
        one.faces = vec![one.faces[i].clone()];
        loose.append(&one);
    }
    let mut part = Part::block(v(2.0, 2.0, 0.5));
    assert_eq!(part.join(&loose, Join::Cut), None);
    solid(&part, 1.5, 1e-9);
    // along one edge
    let mut two = Part::block(v(1.0, 1.0, 1.0));
    two.append(&shifted(Part::block(v(1.0, 1.0, 1.0)), v(1.0, 1.0, 0.0)));
    two.weld(1e-6);
    assert_eq!(two.join(&shifted(Part::block(v(1.0, 1.0, 1.0)), v(0.5, 0.5, 0.0)), Join::Cut), None);
    near(two.volume(), 1.5, 1e-9);
}

#[test]
fn a_sheet_is_the_top_of_the_ground() {
    let ground = Part::sheet(4.0, 4.0, 4, 4);
    let mut part = ground.clone();
    assert_eq!(part.join(&Part::block(v(1.0, 1.0, 1.0)), Join::Cut), None);
    let (low, high) = part.bounds();
    near(low.y, -0.5, 1e-9);
    near(high.y, 0.0, 1e-9);
    let mut block = Part::block(v(1.0, 1.0, 1.0));
    assert_eq!(block.join(&ground, Join::Cut), None);
    solid(&block, 0.5, 1e-9);
    // a tube with no ends has neither inside nor top
    let mut tube = Part::cone(1.0, 1.0, 1.0, 8);
    tube.faces.retain(|face| face.at.len() == 4);
    let before = tube.volume();
    assert_eq!(tube.join(&Part::block(v(1.0, 1.0, 1.0)), Join::Cut), Some(Wrong::Refused));
    near(tube.volume(), before, 0.0);
}
