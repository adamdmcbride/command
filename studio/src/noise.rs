//! Noise: the same from the same seed, on every machine.
use crate::vector::double::V;

/// Smooth noise, -1 to 1.
pub fn noise(p: V, seed: u64) -> f64 {
    let value = |x: i64, y: i64, z: i64| {
        let mut h = seed ^ (x as u64).wrapping_mul(0x9e37_79b9_7f4a_7c15) ^ (y as u64).wrapping_mul(0xc2b2_ae3d_27d4_eb4f) ^ (z as u64).wrapping_mul(0x1656_67b1_9e37_79f9);
        h = (h ^ (h >> 31)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        h = (h ^ (h >> 29)).wrapping_mul(0x94d0_49bb_1331_11eb);
        ((h ^ (h >> 32)) & 0xffff_ffff) as f64 / f64::from(u32::MAX) * 2.0 - 1.0
    };
    let (x, y, z) = (p.x.floor(), p.y.floor(), p.z.floor());
    let ease = |t: f64| t * t * (3.0 - 2.0 * t);
    let (tx, ty, tz) = (ease(p.x - x), ease(p.y - y), ease(p.z - z));
    let mut sum = 0.0;
    for i in 0..8_i64 {
        let (a, b, c) = (i & 1, i >> 1 & 1, i >> 2);
        let part = |t: f64, bit: i64| if bit == 1 { t } else { 1.0 - t };
        sum += value(x as i64 + a, y as i64 + b, z as i64 + c) * part(tx, a) * part(ty, b) * part(tz, c);
    }
    sum
}

/// Noise on noise, each finer by half: -1 to 1, seldom near either.
pub fn rough(p: V, seed: u64) -> f64 {
    (0..5_u32).map(|i| noise(p * f64::from(1 << i), seed + u64::from(i)) * 0.5_f64.powi(i as i32 + 1)).sum::<f64>() * 1.6
}

/// The next number of a row of them, 0 to 1.
pub fn chance(state: &mut u64) -> f64 {
    *state = state.wrapping_add(0x9e37_79b9_7f4a_7c15);
    let mut h = *state;
    h = (h ^ (h >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
    h = (h ^ (h >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
    (h >> 33) as f64 / f64::from(1_u32 << 31)
}
