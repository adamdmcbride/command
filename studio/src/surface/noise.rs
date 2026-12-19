//! Noise that meets itself: the square 0 to 1 is cut in `wide` by `tall`, which wrap round.

pub fn hash(x: i64, y: i64, seed: u32) -> f64 {
    let mut h = (x as u32).wrapping_mul(0x9e37_79b1) ^ (y as u32).wrapping_mul(0x85eb_ca77) ^ seed.wrapping_mul(0xc2b2_ae3d);
    h = (h ^ (h >> 15)).wrapping_mul(0x2c1b_3c6d);
    h = (h ^ (h >> 12)).wrapping_mul(0x297a_2d39);
    h ^= h >> 15;
    f64::from(h) / 4_294_967_296.0
}

pub fn smooth(from: f64, to: f64, x: f64) -> f64 {
    let t = ((x - from) / (to - from)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}
pub fn mix(a: f64, b: f64, t: f64) -> f64 {
    a + (b - a) * t
}

/// -1 to 1.
pub fn noise(u: f64, v: f64, wide: i64, tall: i64, seed: u32) -> f64 {
    let (x, y) = (u * wide as f64, v * tall as f64);
    let (i, j) = (x.floor(), y.floor());
    let (fx, fy) = (x - i, y - j);
    let lean = |di: i64, dj: i64| {
        let (p, q) = ((i as i64 + di).rem_euclid(wide), (j as i64 + dj).rem_euclid(tall));
        let (a, b) = (hash(p, q, seed) * 2.0 - 1.0, hash(p, q, seed ^ 0x5bd1) * 2.0 - 1.0);
        a * (fx - di as f64) + b * (fy - dj as f64)
    };
    let ease = |t: f64| t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
    let (s, t) = (ease(fx), ease(fy));
    (1.6 * mix(mix(lean(0, 0), lean(1, 0), s), mix(lean(0, 1), lean(1, 1), s), t)).clamp(-1.0, 1.0)
}

/// Noise on noise, each half the size: about -1 to 1.
pub fn rich(u: f64, v: f64, wide: i64, tall: i64, times: u32, seed: u32) -> f64 {
    let (mut sum, mut much) = (0.0, 0.55);
    for k in 0..times {
        sum += much * noise(u, v, wide << k, tall << k, seed.wrapping_add(k * 101));
        much *= 0.5;
    }
    sum
}

/// Pebbles: how far to the nearest middle and to the second, in cells, and the nearest's number.
pub fn cells(u: f64, v: f64, wide: i64, tall: i64, seed: u32) -> (f64, f64, f64) {
    let (x, y) = (u * wide as f64, v * tall as f64);
    let (i, j) = (x.floor() as i64, y.floor() as i64);
    let (mut first, mut second, mut which) = (9.0, 9.0, 0.0);
    for dj in -2..=2 {
        for di in -2..=2 {
            let (p, q) = ((i + di).rem_euclid(wide), (j + dj).rem_euclid(tall));
            let mx = (i + di) as f64 + 0.15 + 0.7 * hash(p, q, seed);
            let my = (j + dj) as f64 + 0.15 + 0.7 * hash(p, q, seed ^ 0x77);
            let far = ((x - mx) * (x - mx) + (y - my) * (y - my)).sqrt();
            if far < first {
                second = first;
                (first, which) = (far, hash(p, q, seed ^ 0x1234));
            } else if far < second {
                second = far;
            }
        }
    }
    (first, second, which)
}
