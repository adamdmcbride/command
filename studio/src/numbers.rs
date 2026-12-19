//! Sines and powers from add, multiply and divide, so that every machine gets the same bits.

/// The sine and cosine of a number of turns, to the last bit or two.
pub fn sine_cosine(turns: f64) -> (f64, f64) {
    let quarter = (turns * 4.0).round();
    let x = (turns - quarter * 0.25) * std::f64::consts::TAU; // an eighth of a turn at most, either way
    let y = x * x;
    let (mut sine, mut cosine) = (1.0, 1.0);
    for k in (1..=9).rev() {
        let k = f64::from(2 * k);
        sine = 1.0 - y / (k * (k + 1.0)) * sine;
        cosine = 1.0 - y / (k * (k - 1.0)) * cosine;
    }
    let sine = sine * x;
    match quarter.rem_euclid(4.0) as u32 {
        0 => (sine, cosine),
        1 => (cosine, -sine),
        2 => (-sine, -cosine),
        _ => (-cosine, sine),
    }
}
pub fn sine(turns: f64) -> f64 {
    sine_cosine(turns).0
}
/// Of an angle in radians.
pub fn sin_cos(angle: f64) -> (f64, f64) {
    sine_cosine(angle / std::f64::consts::TAU)
}
#[no_mangle]
pub extern "C" fn cn_sin(angle: f64) -> f64 {
    sin_cos(angle).0
}
#[no_mangle]
pub extern "C" fn cn_cos(angle: f64) -> f64 {
    sin_cos(angle).1
}
/// Two to the power x.
pub fn two_to(x: f64) -> f64 {
    let x = x.clamp(-60.0, 60.0);
    let whole = x.floor();
    let y = (x - whole) * std::f64::consts::LN_2;
    let mut sum = 1.0;
    for k in (1..=14).rev() {
        sum = 1.0 + sum * y / f64::from(k);
    }
    sum * f64::from_bits(((1023 + whole as i64) as u64) << 52)
}
/// How many times two makes x, above 0.
pub fn log2(x: f64) -> f64 {
    let bits = x.max(1e-18).to_bits();
    let power = ((bits >> 52) & 0x7ff) as i64 - 1023;
    let part = f64::from_bits((bits & 0x000f_ffff_ffff_ffff) | (1023 << 52));
    let z = (part - 1.0) / (part + 1.0);
    let mut sum = 0.0;
    for k in (0..22).rev() {
        sum = sum * z * z + 1.0 / f64::from(2 * k + 1);
    }
    power as f64 + 2.0 * z * sum / std::f64::consts::LN_2
}

/// The angle with this cosine, 0 to 1, in radians.
pub fn arc_cosine(x: f64) -> f64 {
    let x = x.clamp(0.0, 1.0);
    let mut t = ((1.0 - x) / (1.0 + x)).sqrt(); // the tangent of half of it
    for _ in 0..3 {
        t /= 1.0 + (1.0 + t * t).sqrt(); // and of half of that
    }
    let mut sum = 0.0;
    for k in (0..10).rev() {
        sum = 1.0 / f64::from(2 * k + 1) - t * t * sum;
    }
    16.0 * t * sum
}
pub fn length(x: f64, y: f64) -> f64 {
    (x * x + y * y).sqrt()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sums_are_right() {
        for i in -40..40 {
            let x = f64::from(i) * 0.137;
            let (a, b) = sin_cos(x);
            assert!((a - x.sin()).abs() < 2e-15 && (b - x.cos()).abs() < 2e-15, "{x}");
            let part = (f64::from(i) / 40.0).abs();
            assert!((arc_cosine(part) - part.acos()).abs() < 1e-14, "{part}");
            assert_eq!(sine_cosine(0.25), (1.0, 0.0));
            assert!((two_to(x) / x.exp2() - 1.0).abs() < 1e-12, "{x}");
            assert!((log2(x.exp2()) - x).abs() < 1e-12, "{x}");
        }
    }
}
