//! Sounds ready to use by name, a little different for each seed.
use super::{Change, Dice, Note, Part, Voice};
use crate::numbers::two_to;

pub const NAMES: [&str; 23] = ["jump", "coin", "hit", "shot", "laser", "blast", "hurt", "step", "click", "whoosh", "power", "win", "lose",
    "splash", "wind", "engine", "knock", "clang", "clink", "thud", "shatter", "crumble", "splinter"];

/// The sounds that go on: repeat them this many seconds apart.
pub fn again(name: &str) -> f64 {
    match name {
        "wind" => 6.0,
        "engine" => 1.0,
        _ => 0.0,
    }
}

pub fn ready(name: &str, seed: u32) -> Option<Vec<Part>> {
    use Voice::*;
    let mut dice = Dice::new(seed);
    dice.roll();
    let mut pieces = Dice::new(seed.wrapping_add(77));
    let mut vary = |half_steps: f64| two_to(dice.roll() * half_steps / 12.0);
    let v = vary(3.0);
    let long = vary(2.0);
    let part = |voice, hz: f64, seconds: f64, slide: f64, loud: f64, changes: &[Change]| {
        let mut part = Part::new(voice, hz * v, seconds * long);
        (part.slide, part.loud, part.seed) = (slide, loud, seed);
        part.changes = changes.to_vec();
        part
    };
    let tune = |voice, notes: &[(f64, f64, f64)], loud: f64, changes: &[Change]| {
        let mut made = part(voice, 440.0, 0.1, 1.0, loud, changes);
        made.notes = notes.iter().map(|&(at, long, hz)| Note { at, long, hz: hz * v }).collect();
        made
    };
    let mut parts = match name {
        "jump" => vec![part(Square, 220.0, 0.22, 2.6, 0.35, &[Change::Low(3000.0, 5000.0)])],
        "coin" => vec![tune(Square, &[(0.0, 0.08, 988.0), (0.08, 0.4, 1319.0)], 0.35, &[Change::Low(6000.0, 6000.0)])],
        "hit" => vec![part(Noise, 0.0, 0.12, 1.0, 0.8, &[Change::Low(5000.0, 400.0)]), part(Sine, 160.0, 0.16, 0.35, 0.8, &[])],
        "shot" => vec![
            part(Noise, 0.0, 0.35, 1.0, 1.0, &[Change::Low(9000.0, 300.0), Change::Rough(0.2)]),
            part(Sine, 180.0, 0.2, 0.25, 0.9, &[]),
            part(Noise, 0.0, 0.015, 1.0, 0.6, &[Change::High(2500.0)]),
        ],
        "laser" => vec![part(Saw, 1400.0, 0.28, 0.12, 0.45, &[Change::Low(7000.0, 1500.0)])],
        "blast" => vec![
            part(Noise, 0.0, 1.6, 1.0, 1.0, &[Change::Low(2500.0, 80.0), Change::Rough(0.3), Change::Room(1.2, 0.3)]),
            part(Sine, 90.0, 0.9, 0.3, 1.0, &[Change::Rough(0.1)]),
            part(Noise, 0.0, 0.05, 1.0, 0.7, &[Change::High(1200.0)]),
        ],
        "hurt" => vec![part(Saw, 420.0, 0.22, 0.4, 0.5, &[Change::Low(2600.0, 900.0)]), part(Noise, 0.0, 0.08, 1.0, 0.4, &[])],
        "step" => vec![part(Noise, 0.0, 0.07, 1.0, 0.5, &[Change::Low(1400.0, 350.0)]), part(Sine, 95.0, 0.06, 0.6, 0.5, &[])],
        "click" => vec![part(Sine, 1300.0, 0.03, 0.6, 0.4, &[]), part(Noise, 0.0, 0.008, 1.0, 0.25, &[Change::High(3000.0)])],
        "whoosh" => {
            let mut air = part(Noise, 0.0, 0.45, 1.0, 0.9, &[Change::Low(700.0, 3500.0), Change::High(250.0)]);
            air.rise = air.notes[0].long * 0.5;
            air.fall = air.rise;
            vec![air]
        }
        "power" => vec![tune(Square, &[(0.0, 0.1, 392.0), (0.08, 0.1, 523.0), (0.16, 0.1, 659.0), (0.24, 0.1, 784.0), (0.32, 0.5, 1047.0)],
            0.3, &[Change::Low(5000.0, 5000.0), Change::Echo(0.11, 0.3)])],
        "win" => vec![
            tune(Bell, &[(0.0, 0.5, 523.0), (0.14, 0.5, 659.0), (0.28, 0.5, 784.0), (0.42, 1.4, 1047.0)], 0.4, &[Change::Room(1.5, 0.3)]),
            tune(Triangle, &[(0.42, 1.2, 523.0), (0.42, 1.2, 659.0)], 0.25, &[]),
        ],
        "lose" => vec![tune(Triangle, &[(0.0, 0.35, 392.0), (0.3, 0.35, 370.0), (0.6, 0.35, 349.0), (0.9, 1.2, 330.0)], 0.5,
            &[Change::Low(2500.0, 900.0), Change::Room(1.2, 0.25)])],
        "splash" => vec![part(Noise, 0.0, 0.7, 1.0, 0.8, &[Change::Low(6000.0, 700.0), Change::High(350.0)]),
            part(Sine, 300.0, 0.18, 2.4, 0.3, &[])],
        "wind" => {
            let mut air = part(Noise, 0.0, 8.0, 1.0, 1.2, &[Change::Low(420.0, 420.0), Change::High(90.0)]);
            air.notes[0].long = 8.0;
            (air.rise, air.fall) = (2.0, 2.0);
            let mut gust = air.clone();
            (gust.at, gust.seed, gust.loud) = (2.0, seed.wrapping_add(99), 0.5);
            gust.notes[0].long = 5.0;
            (gust.rise, gust.fall) = (2.5, 2.5);
            gust.changes = vec![Change::Low(900.0, 900.0), Change::High(300.0)];
            vec![air, gust]
        }
        "engine" => {
            // whole turns a second, so that the end meets the start
            let turns = (48.0 * v).round();
            let mut low = part(Saw, 0.0, 1.0, 1.0, 0.3, &[Change::Low(500.0, 500.0), Change::Rough(0.2)]);
            low.notes[0] = Note { at: 0.0, long: 1.25, hz: turns };
            (low.rise, low.fall) = (0.25, 0.25);
            let mut half = low.clone();
            (half.voice, half.loud) = (Square, 0.2);
            half.notes[0].hz = turns / 2.0;
            vec![low, half]
        }
        "knock" => vec![part(Wood, 210.0, 0.3, 1.0, 0.9, &[]), part(Sine, 120.0, 0.09, 0.6, 0.35, &[])],
        "clang" => vec![part(Metal, 390.0, 1.8, 1.0, 0.8, &[])],
        "clink" => vec![part(Glass, 1700.0, 0.8, 1.0, 0.6, &[])],
        "thud" => vec![part(Sine, 85.0, 0.22, 0.5, 0.9, &[]), part(Noise, 0.0, 0.1, 1.0, 0.6, &[Change::Low(900.0, 150.0)])],
        // a crack, then pieces falling, each smaller and later than the last
        "shatter" => {
            let mut made = vec![part(Noise, 0.0, 0.16, 1.0, 0.9, &[Change::High(1800.0)]), part(Noise, 0.0, 0.5, 1.0, 0.25, &[Change::High(4500.0)])];
            falling(&mut made, &mut pieces, 26, 0.9, || part(Glass, 1900.0, 0.22, 1.0, 0.5, &[]));
            made
        }
        "crumble" => {
            let mut made = vec![part(Noise, 0.0, 0.9, 1.0, 1.0, &[Change::Low(900.0, 120.0), Change::Rough(0.2)]), part(Sine, 70.0, 0.4, 0.5, 0.7, &[])];
            falling(&mut made, &mut pieces, 22, 1.2, || part(Stone, 330.0, 0.1, 1.0, 0.8, &[Change::Low(3500.0, 1500.0)]));
            made
        }
        "splinter" => {
            let mut made = vec![part(Noise, 0.0, 0.05, 1.0, 0.9, &[Change::High(900.0)]), part(Wood, 150.0, 0.25, 1.0, 0.9, &[])];
            falling(&mut made, &mut pieces, 12, 0.5, || part(Wood, 420.0, 0.12, 1.0, 0.7, &[]));
            made
        }
        _ => return None,
    };
    parts.iter_mut().zip(0..).for_each(|(part, i)| part.seed = part.seed.wrapping_add(i * 31));
    Some(parts)
}

/// So many pieces that land within so many seconds, after bfxr2's Fractr.
fn falling(parts: &mut Vec<Part>, dice: &mut Dice, many: u32, seconds: f64, piece: impl Fn() -> Part) {
    for i in 0..many {
        let far = (f64::from(i) + 0.5 + dice.roll() * 0.5) / f64::from(many);
        let mut one = piece();
        one.at = 0.012 + seconds * far * far.sqrt();
        one.notes[0].hz *= two_to(dice.roll() * 0.9 + far * 0.4);
        one.notes[0].long *= two_to(dice.roll() * 0.6 - far * 0.5);
        one.loud *= (1.0 - 0.75 * far) * (0.65 + 0.35 * dice.roll());
        parts.push(one);
    }
}

#[cfg(test)]
mod tests {
    use super::super::{heard, mix};
    use super::*;

    #[test]
    fn all_of_them_sound() {
        for name in NAMES {
            for seed in 0..5 {
                let sound = mix(&ready(name, seed).unwrap(), again(name));
                let peak = sound.iter().fold(0.0, |top: f32, x| top.max(x.abs()));
                assert!(peak > 0.08 && peak <= 0.971 && sound.iter().all(|x| x.is_finite()), "{name} {seed} {peak}");
                println!("{name} {seed}: {}", heard(&sound, 44100.0));
            }
            assert_ne!(mix(&ready(name, 1).unwrap(), 0.0), mix(&ready(name, 2).unwrap(), 0.0), "{name}");
            assert_eq!(mix(&ready(name, 1).unwrap(), 0.0), mix(&ready(name, 1).unwrap(), 0.0), "{name}");
        }
    }
}
