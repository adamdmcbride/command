//! What a sound is like, in a line of words, for a listener who cannot hear.
use super::notes::name;
use crate::numbers::{log2, sine, two_to};

fn dots(power: f64) -> f64 {
    10.0 * log2(power.max(1e-12)) / std::f64::consts::LOG2_10
}

/// How loud each of the frequencies is, i * rate / many: the many are a power of two.
fn spectrum(sound: &[f32], many: usize) -> Vec<f64> {
    let mut re: Vec<f64> = (0..many)
        .map(|i| f64::from(*sound.get(i).unwrap_or(&0.0)) * (0.5 - 0.5 * sine(i as f64 / many as f64 + 0.25)))
        .collect();
    let mut im = vec![0.0; many];
    let bits = many.trailing_zeros();
    for i in 0..many {
        let j = i.reverse_bits() >> (usize::BITS - bits);
        if j > i {
            re.swap(i, j);
        }
    }
    let mut half = 1;
    while half < many {
        for k in 0..half {
            let turn = -(k as f64) / (2 * half) as f64;
            let (c, s) = (sine(turn + 0.25), sine(turn));
            for i in (k..many).step_by(2 * half) {
                let j = i + half;
                let (x, y) = (re[j] * c - im[j] * s, re[j] * s + im[j] * c);
                (re[j], im[j]) = (re[i] - x, im[i] - y);
                re[i] += x;
                im[i] += y;
            }
        }
        half *= 2;
    }
    (0..many / 2).map(|i| re[i] * re[i] + im[i] * im[i]).collect()
}

/// The pitch there, in Hz, if it has one.
fn pitch(sound: &[f32], rate: f64) -> Option<f64> {
    let many = sound.len().min((rate * 0.1) as usize);
    let sound = &sound[..many];
    let most = many / 2;
    let least = (rate / 4000.0) as usize;
    if most <= least + 2 {
        return None;
    }
    let alike: Vec<f64> = (0..most)
        .map(|gap| {
            let (a, b) = (&sound[..many - most], &sound[gap..gap + many - most]);
            let (mut both, mut each) = (0.0, 1e-9);
            for (x, y) in a.iter().zip(b) {
                both += f64::from(x * y);
                each += f64::from(x * x + y * y);
            }
            2.0 * both / each
        })
        .collect();
    let first = (1..most).find(|i| alike[*i] < 0.2)?; // past the peak at no gap
    let best = alike[first..].iter().fold(0.0, |top: f64, x| top.max(*x));
    if best < 0.75 {
        return None;
    }
    let at = (first.max(1)..most - 1).find(|i| alike[*i] > best * 0.93 && alike[*i] >= alike[*i - 1] && alike[*i] >= alike[*i + 1])?;
    let (a, b, c) = (alike[at - 1], alike[at], alike[at + 1]);
    let bend = a - 2.0 * b + c;
    Some(rate / (at as f64 + if bend < 0.0 { 0.5 * (a - c) / bend } else { 0.0 }))
}

pub fn heard(sound: &[f32], rate: f64) -> String {
    let peak = sound.iter().fold(0.0, |top: f32, x| top.max(x.abs()));
    if sound.is_empty() || rate <= 0.0 || peak < 0.001 {
        return "silence".into();
    }
    let step = ((rate * 0.01) as usize).max(1);
    let levels: Vec<f64> = sound.chunks(step).map(|c| c.iter().map(|x| f64::from(x * x)).sum::<f64>() / c.len() as f64).collect();
    let top = levels.iter().fold(0.0, |top: f64, x| top.max(*x));
    let wide = levels.len().min(10);
    let loudest = levels.windows(wide).map(|w| w.iter().sum::<f64>() / wide as f64).fold(0.0, f64::max);
    let (first, last) = (levels.iter().position(|x| *x > top * 1e-3).unwrap_or(0), levels.iter().rposition(|x| *x > top * 1e-3).unwrap_or(0));
    let loud = dots(loudest);
    let mut out = format!("{:.2} s", (sound.len() as f64 / rate));
    if first > 4 {
        out += &format!(", silent for the first {:.2} s", first as f64 * 0.01);
    }
    out += &format!(", {loud:.0} dB ({})", if loud < -40.0 { "hard to hear" } else if loud < -24.0 { "quiet" } else if loud < -10.0 { "medium" } else { "loud" });
    let flat = sound.iter().filter(|x| x.abs() >= 0.999).count();
    if flat > 8 {
        out += ", distorted: too loud";
    }
    let high = levels.iter().position(|x| *x > top * 0.8).unwrap_or(0);
    out += if high * 3 > first * 2 + last { ", loudest near its end" } else if levels[(first + last) / 2] < top * 0.25 { ", dies away" } else { ", steady" };
    // a few moments of the part that is heard
    let moments: Vec<&[f32]> = (0..4).map(|k| &sound[((first * 10 + (last - first) * (1 + 2 * k)) * step / 10).min(sound.len() - 1)..]).collect();
    let pitches: Vec<f64> = moments.iter().filter_map(|m| pitch(m, rate)).collect();
    if pitches.len() >= 2 {
        let (from, to) = (pitches[0], pitches[pitches.len() - 1]);
        out += &format!(", {from:.0} Hz ({})", name(from));
        if (to / from - 1.0).abs() > 0.05 {
            out += &format!(" {} to {to:.0} Hz ({})", if to > from { "rising" } else { "falling" }, name(to));
        }
    } else {
        out += ", no clear pitch";
    }
    let bands = spectrum(moments[0], 4096);
    let (mut all, mut sum) = (1e-12, 0.0);
    for (i, power) in bands.iter().enumerate().skip(1) {
        all += power;
        sum += power * log2(i as f64 * rate / 4096.0);
    }
    let middle = two_to(sum / all);
    out += &format!(", {} ({middle:.0} Hz)", if middle < 250.0 { "deep" } else if middle < 900.0 { "warm" } else if middle < 2500.0 { "bright" } else { "sharp" });
    out
}

#[cfg(test)]
mod tests {
    use super::super::{mix, Part, Voice};
    use super::*;

    #[test]
    fn hears() {
        let of = |part: Part| heard(&mix(&[part], 0.0), 44100.0);
        for hz in [60.0, 110.0, 440.0, 1000.0, 2500.0] {
            for voice in [Voice::Sine, Voice::Saw, Voice::Square, Voice::Triangle] {
                let mut part = Part::new(voice, hz, 1.0);
                part.fall = 0.1;
                let said = of(part);
                let got: f64 = said.split(", ").find_map(|s| s.split_once(" Hz")).unwrap().0.parse().unwrap();
                assert!((got / hz - 1.0).abs() < 0.02 && said.contains("steady"), "{hz}: {said}");
            }
        }
        let mut part = Part::new(Voice::Square, 220.0, 0.5);
        part.slide = 3.0;
        assert!(of(part).contains("rising"), "a slide");
        assert!(of(Part::new(Voice::Noise, 0.0, 0.5)).contains("no clear pitch"));
        let mut part = Part::new(Voice::Sine, 440.0, 0.5);
        part.loud = 0.005;
        assert!(of(part).contains("hard to hear"));
        assert_eq!(heard(&[0.0; 4410], 44100.0), "silence");
        assert!(heard(&[0.5; 3], 44100.0).contains(" s"));
        assert!(heard(&[f32::NAN; 3], 44100.0) == "silence");
    }
}
