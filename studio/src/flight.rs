//! Height field and stereo bed for CommandFlight. The host owns all buffers.
pub const SIDE: usize = 513;
pub fn river(z: f32) -> f32 {
    18. * (z * 0.031).sin() + 8. * (z * 0.061 + 1.).sin()
}

fn random(mut n: u32) -> f32 {
    n ^= n >> 16;
    n = n.wrapping_mul(0x45d9f3b);
    n ^= n >> 16;
    n = n.wrapping_mul(0x45d9f3b);
    ((n ^ (n >> 16)) >> 8) as f32 / 8388608. - 1.
}
fn blend(a: f32, b: f32, t: f32) -> f32 {
    a + t * (b - a)
}
fn noise(x: f32, y: f32, seed: u32) -> f32 {
    let key = (x.floor() as i32 as u32)
        .wrapping_add((y.floor() as i32 as u32).wrapping_mul(65537))
        .wrapping_add(seed);
    let smooth = |v: f32| {
        let a = v - v.floor();
        a * a * (3. - 2. * a)
    };
    let row = |k: u32| blend(random(k), random(k.wrapping_add(1)), smooth(x));
    blend(row(key), row(key.wrapping_add(65537)), smooth(y))
}

pub fn generate(out: &mut [f32], seed: u32) {
    let seed = random(seed).to_bits();
    for (j, row) in out.chunks_exact_mut(SIDE).enumerate() {
        let z = j as f32 - 256.;
        let center = river(z);
        for (i, h) in row.iter_mut().enumerate() {
            let x = i as f32 - 256.;
            let d = (x - center).abs();
            let delta = (d - 11. + noise(x / 21., z / 16., seed) * 3.).max(0.);
            let warp = noise(x / 60., z / 60., seed);
            let (mut u, mut v) = (x / 93. + warp * 0.4, z / 80.);
            let mut ridges = 0.;
            let mut gain = 1.;
            for _ in 0..6 {
                let ridge = 1. - noise(u, v, seed ^ 97).abs();
                ridges += ridge * ridge * gain;
                (u, v) = (1.64 * u + 1.29 * v, 1.64 * v - 1.29 * u);
                gain *= 0.49;
            }
            let wall = (delta - 13.).max(0.) * (0.20 + 0.48 * ridges);
            let bed = ((d - 12.) * 0.42).clamp(-4., 1.5);
            let headwall = ((z.abs() - 202.) * 1.45).max(0.) * (0.65 + 0.7 * ridges);
            *h = bed + delta * (0.08 + 0.09 * warp) + wall + headwall;
        }
    }
    // Conservative downhill transfer produces scree at the foot of steep cliffs.
    for _ in 0..4 {
        for j in 1..SIDE - 1 {
            for i in 1..SIDE - 1 {
                let k = j * SIDE + i;
                let mut low = k;
                for p in [k - 1, k + 1, k - SIDE, k + SIDE] {
                    if out[p] < out[low] {
                        low = p;
                    }
                }
                let amount = 0.18 * (out[k] - out[low] - 1.35).max(0.);
                out[low] += amount;
                out[k] -= amount;
            }
        }
    }
}

// Each cue is speed, altitude, waterfall proximity and signed lateral pan.
// Fixed-rate synthesis keeps offline and live sound on the same timeline.
pub fn mix(out: &mut [u8], cues: &[[f32; 4]]) {
    let frames = out.len() / 4;
    let mut bass = [0.; 2];
    let mut air = [0.; 2];
    let mut rumble = 0.;
    for (i, sample) in out.chunks_exact_mut(4).enumerate() {
        let pos = (i as f64 * (cues.len() - 1) as f64 / frames as f64) as f32;
        let k = (pos as usize).min(cues.len() - 2);
        let cue = |a: usize| blend(cues[k][a], cues[k + 1][a], pos - k as f32);
        let wind = (cue(0) / 32.).clamp(0., 2.);
        let surf = 1. / (1. + cue(1).max(0.) * 0.28);
        let fall = cue(2).clamp(0., 1.);
        let pan = cue(3).clamp(-1., 1.);
        let common = random(i as u32);
        rumble += (common - rumble) * 0.017;
        let fade = (i.min(frames - i - 1) as f32 / 2400.).min(1.);
        for ch in 0..2 {
            let white = random((i as u32).wrapping_add(0x12000000 * (1 + ch as u32)));
            bass[ch] += (white - bass[ch]) * 0.045;
            air[ch] += (white - air[ch]) * 0.40;
            let stream = surf * 0.18 + fall * 0.46 * (1. + if ch == 0 { -pan } else { pan });
            let a = (rumble * 0.85 + bass[ch] * 0.46 + air[ch] * 0.045) * wind
                + (air[ch] * 0.42 + white * 0.12 + bass[ch]) * stream;
            let value = (32760. * fade * a / (1. + a.abs())) as i16;
            sample[2 * ch..2 * ch + 2].copy_from_slice(&value.to_le_bytes());
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn flight_river(z: f32) -> f32 {
    river(z)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn flight_land(out: *mut f32, seed: u32) {
    generate(
        unsafe { std::slice::from_raw_parts_mut(out, SIDE * SIDE) },
        seed,
    );
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn flight_mix(
    out: *mut u8,
    frames: usize,
    cues: *const [f32; 4],
    count: usize,
) {
    if count >= 2 {
        mix(
            unsafe { std::slice::from_raw_parts_mut(out, frames * 4) },
            unsafe { std::slice::from_raw_parts(cues, count) },
        );
    }
}
