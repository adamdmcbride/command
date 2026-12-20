#[path = "../src/flight.rs"]
mod flight;

#[test]
fn valley() {
    let mut map = vec![0.; flight::SIDE.pow(2)];
    flight::generate(&mut map, 38);
    let mut same = map.clone();
    flight::generate(&mut same, 38);
    assert_eq!(map, same);
    let mut other = map.clone();
    flight::generate(&mut other, 130);
    assert_ne!(other, map);
    assert!(map.iter().all(|h| h.is_finite()));
    assert!(map.iter().copied().fold(0., f32::max) > 90.);
    for z in -200..=200 {
        let x = flight::river(z as f32).round() as i32;
        assert!(map[(z + 256) as usize * flight::SIDE + (x + 256) as usize] < -1.);
    }
}

#[test]
fn motion_drives_the_mix() {
    let render = |v: f32| {
        let mut stereo = vec![0u8; 48000 * 4];
        flight::mix(&mut stereo, &[[v, 15., 0., 0.], [v, 15., 0., 0.]]);
        stereo
    };
    let power = |b: Vec<u8>| {
        b.chunks_exact(2)
            .map(|p| i16::from_le_bytes([p[0], p[1]]) as i64)
            .map(|x| x * x)
            .sum::<i64>()
    };
    assert_eq!(render(20.), render(20.));
    assert!(power(render(45.)) > 2 * power(render(1.)));
}
