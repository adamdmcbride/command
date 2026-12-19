use command::land::Land;
use command::physics::land::Land as Ground;

fn hilly() -> Land {
    let mut land = Land::new([100.0, 80.0], 1.0);
    land.hills(10.0, 30.0, 4);
    land
}

#[test]
fn hills_rise_and_fall_within_their_height() {
    let land = hilly();
    let (low, high) = land.heights.iter().fold((f32::MAX, f32::MIN), |(a, b), h| (a.min(*h), b.max(*h)));
    assert!(low > -12.0 && high < 12.0 && high - low > 6.0, "{low} {high}");
    assert_eq!((land.wide, land.deep), (101, 81));
    assert!(land.heights.windows(2).enumerate().all(|(i, w)| i % 101 == 100 || (w[0] - w[1]).abs() < 4.0));
}

#[test]
fn an_island_is_under_water_at_its_edges_and_dry_in_its_middle() {
    let mut land = Land::new([100.0, 100.0], 1.0);
    land.raise([0.0, 0.0], 60.0, 8.0);
    land.island(15.0, 3.0);
    for i in 0..land.heights.len() {
        let [x, z] = land.place(i);
        if x.abs() > 49.0 || z.abs() > 49.0 {
            assert!(land.heights[i] < -1.0, "{x} {z} {}", land.heights[i]);
        }
    }
    assert!(land.height([0.0, 0.0]) > 5.0);
}

#[test]
fn rain_wears_land_down_and_keeps_it_whole() {
    let mut land = hilly();
    let before = land.clone();
    land.erode(2.0, 3);
    let sum = |land: &Land| land.heights.iter().map(|h| f64::from(*h)).sum::<f64>() / land.heights.len() as f64;
    assert!(land.heights.iter().all(|h| h.is_finite() && h.abs() < 15.0));
    assert!((sum(&land) - sum(&before)).abs() < 1.0);
    assert_ne!(land, before);
    let mut again = before.clone();
    again.erode(2.0, 3);
    assert_eq!(land, again);
}

#[test]
fn smoothing_at_a_corner_reads_the_previous_pass_and_leaves_the_rest_alone() {
    let mut land = Land::new([2.0, 2.0], 1.0);
    land.heights[0] = 12.0;
    land.smooth([-1.0, -1.0], 1.0, 2);
    assert_eq!(land.heights, [1.75, 7.0 / 6.0, 0.0, 7.0 / 6.0, 0.0, 0.0, 0.0, 0.0, 0.0]);
}

#[test]
fn a_flat_place_is_flat_and_a_road_is_even() {
    let mut land = hilly();
    let level = land.flatten([10.0, 5.0], 6.0);
    for [x, z] in [[10.0, 5.0], [14.0, 5.0], [10.0, 0.5]] {
        assert!((land.height([x, z]) - level).abs() < 1e-3);
    }
    let mut land = hilly();
    let steepest = |land: &Land| (-35..35).map(|x| (land.height([f64::from(x), 0.0]) - land.height([f64::from(x) + 1.0, 0.0])).abs()).fold(0.0, f64::max);
    let before = steepest(&land);
    land.road(&[[-40.0, 0.0], [40.0, 0.0]], 4.0, Some(3));
    assert!(steepest(&land) < before);
    assert!((land.height([0.0, 1.0]) - land.height([0.0, -1.0])).abs() < 0.05, "level across");
    assert_eq!(land.paint[40 * 101 + 50], 3);
}

#[test]
fn a_river_only_runs_down() {
    let mut land = hilly();
    land.river(&[[-40.0, -20.0], [0.0, 10.0], [40.0, 20.0]], 6.0, 1.5, Some(2));
    let heights: Vec<f64> = (0..=50).map(|i| f64::from(i) / 50.0).map(|t| land.height([-40.0 + 40.0 * t, -20.0 + 30.0 * t])).collect();
    assert!(heights.windows(2).all(|w| w[1] <= w[0] + 0.15), "{heights:?}");
}

#[test]
fn scattered_things_keep_apart_and_to_their_ground() {
    let mut land = hilly();
    land.paint_where(1, [0.0, 90.0], [0.0, 100.0]);
    let places = land.scatter(60, 4.0, Some(1), 60.0, [-100.0, 100.0], 9);
    assert!(places.len() > 30);
    for (i, p) in places.iter().enumerate() {
        assert!((f64::from(p[1]) - land.height([f64::from(p[0]), f64::from(p[2])])).abs() < 1e-3);
        assert!(p[1] > -2.0);
        assert!(places[..i].iter().all(|q| (q[0] - p[0]).hypot(q[2] - p[2]) >= 3.99));
    }
    assert!(land.scatter(50, 4.0, Some(9), 60.0, [-100.0, 100.0], 9).is_empty());
}

#[test]
fn it_is_the_ground_physics_has() {
    let land = hilly();
    assert!(Ground::new(land.wide, land.deep, land.cell as f32, land.heights.clone()).is_some());
}

#[test]
fn terraces_are_steps() {
    let mut land = hilly();
    land.terrace(2.0);
    let flat = land.heights.iter().filter(|h| (*h / 2.0 - (*h / 2.0).round()).abs() < 1e-3).count();
    assert!(flat * 2 > land.heights.len());
}
