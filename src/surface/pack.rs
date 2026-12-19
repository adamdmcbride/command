//! Pictures as graphics chips keep them: a byte a dot, blocks of 4 by 4, every smaller size after the last (BC7, its one-line kind;
//! BC5 for two numbers a dot).
use crate::physics::pool;

/// many: numbers a dot, 3 or 2.
pub fn pack(mut dots: Vec<u8>, mut side: usize, many: usize) -> Vec<u8> {
    let mut out = Vec::new();
    loop {
        let across = side.div_ceil(4);
        out.extend(pool::gather(across * across, pool::threads(0), |some| {
            let mut made = Vec::with_capacity(some.len() * 16);
            for i in some {
                let (x, y) = (i % across * 4, i / across * 4);
                let at = |i: usize, n: usize| dots[((y + i / 4).min(side - 1) * side + (x + i % 4).min(side - 1)) * many + n];
                if many == 3 {
                    made.extend(seven(&std::array::from_fn(|i| std::array::from_fn(|n| at(i, n)))));
                } else {
                    (0..2).for_each(|n| made.extend(four(&std::array::from_fn(|i| at(i, n)))));
                }
            }
            made
        }));
        if side == 1 {
            return out;
        }
        let half = side / 2;
        dots = (0..half * half * many)
            .map(|i| {
                let (x, y, n) = (i / many % half * 2, i / many / half * 2, i % many);
                let at = |x: usize, y: usize| u32::from(dots[(y * side + x) * many + n]);
                ((at(x, y) + at(x + 1, y) + at(x, y + 1) + at(x + 1, y + 1) + 2) / 4) as u8
            })
            .collect();
        side = half;
    }
}

const PARTS: [i32; 16] = [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64];

/// BC7: two colours, and how far between them each dot is.
fn seven(dots: &[[u8; 3]; 16]) -> [u8; 16] {
    let mut mean = [0.0f32; 3];
    for dot in dots {
        (0..3).for_each(|n| mean[n] += f32::from(dot[n]) / 16.0);
    }
    let off = |dot: &[u8; 3]| -> [f32; 3] { std::array::from_fn(|n| f32::from(dot[n]) - mean[n]) };
    let dotted = |a: &[f32; 3], b: &[f32; 3]| a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    let mut spread = [[0.0f32; 3]; 3];
    for dot in dots {
        let o = off(dot);
        (0..9).for_each(|k| spread[k / 3][k % 3] += o[k / 3] * o[k % 3]);
    }
    let mut way = [0.6f32, 0.6, 0.5]; // the way they differ most
    for _ in 0..5 {
        let to: [f32; 3] = std::array::from_fn(|n| dotted(&spread[n], &way));
        let len = dotted(&to, &to).sqrt();
        if len < 1e-6 {
            break;
        }
        way = to.map(|x| x / len);
    }
    let (mut low, mut high) = (0.0f32, 0.0f32);
    for dot in dots {
        let far = dotted(&off(dot), &way);
        (low, high) = (low.min(far), high.max(far));
    }
    // the ends are seven bits and a one
    let end = |far: f32| -> [i32; 3] { std::array::from_fn(|n| (((mean[n] + way[n] * far) - 1.0) / 2.0).round().clamp(0.0, 127.0) as i32) };
    let mut ends = [end(low), end(high)];
    let span: [i32; 3] = std::array::from_fn(|n| (ends[1][n] - ends[0][n]) * 2);
    let len: i32 = span.iter().map(|x| x * x).sum();
    let mut steps = dots.map(|dot| {
        let along: i32 = (0..3).map(|n| (i32::from(dot[n]) - ends[0][n] * 2 - 1) * span[n]).sum();
        let part = if len == 0 { 0 } else { (64 * along + len / 2).div_euclid(len) };
        (0..16).min_by_key(|k| (PARTS[*k] - part).abs()).unwrap_or(0)
    });
    if steps[0] > 7 {
        ends.swap(0, 1);
        steps = steps.map(|s| 15 - s);
    }
    let (mut bits, mut at) = (1u128 << 6, 7);
    let mut put = |x: u128, wide: u32| {
        bits |= x << at;
        at += wide;
    };
    for (a, b) in ends[0].iter().zip(ends[1]) {
        put(*a as u128, 7);
        put(b as u128, 7);
    }
    put(127, 7);
    put(127, 7);
    put(3, 2);
    steps.iter().enumerate().for_each(|(i, s)| put(*s as u128, if i == 0 { 3 } else { 4 }));
    bits.to_le_bytes()
}

/// BC4: two numbers and six between.
fn four(dots: &[u8; 16]) -> [u8; 8] {
    let (low, high) = dots.iter().fold((255, 0), |(l, h): (u8, u8), x| (l.min(*x), h.max(*x)));
    let mut bits = u64::from(high) | u64::from(low) << 8;
    if high > low {
        let wide = u32::from(high - low);
        for (i, x) in dots.iter().enumerate() {
            let k = (u32::from(high - x) * 7 + wide / 2) / wide; // 0 at the high end, 7 at the low
            let code = match k {
                0 => 0,
                7 => 1,
                k => u64::from(k) + 1,
            };
            bits |= code << (16 + 3 * i);
        }
    }
    bits.to_le_bytes()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn blocks_come_back() {
        let dots: [[u8; 3]; 16] = std::array::from_fn(|i| [40 + i as u8 * 9, 200 - i as u8 * 7, 90]);
        let bits = u128::from_le_bytes(seven(&dots));
        assert_eq!(bits & 127, 64);
        let get = |at: u32, wide: u32| ((bits >> at) & ((1 << wide) - 1)) as i32;
        for (i, dot) in dots.iter().enumerate() {
            let part = PARTS[if i == 0 { get(65, 3) } else { get(64 + 4 * i as u32, 4) } as usize];
            for (n, want) in dot.iter().enumerate() {
                let (a, b) = (get(7 + 14 * n as u32, 7) * 2 + 1, get(14 + 14 * n as u32, 7) * 2 + 1);
                let got = ((64 - part) * a + part * b + 32) >> 6;
                assert!((got - i32::from(*want)).abs() <= 4, "{i} {n}: {got} {want}");
            }
        }
        let line: [u8; 16] = std::array::from_fn(|i| 10 + i as u8 * 11);
        let bits = u64::from_le_bytes(four(&line));
        let (a, b) = ((bits & 255) as u32, (bits >> 8 & 255) as u32);
        for (i, want) in line.iter().enumerate() {
            let got = match (bits >> (16 + 3 * i) & 7) as u32 {
                0 => a,
                1 => b,
                k => ((8 - k) * a + (k - 1) * b) / 7,
            };
            assert!(got.abs_diff(u32::from(*want)) <= 13, "{i}: {got} {want}");
        }
        assert_eq!(pack(vec![7; 64 * 64 * 2], 64, 2).len(), (256 + 64 + 16 + 4 + 1 + 1 + 1) * 16);
    }
}
