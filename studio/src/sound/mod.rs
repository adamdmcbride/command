//! Sounds made by code: parts, each a voice with changes done to it, mixed.
mod c;
mod heard;
mod notes;
mod ready;

pub use heard::heard;
pub const RATE: f64 = 44100.0;
/// No sound is longer than this, in seconds.
pub const MOST: f64 = 120.0;

use crate::numbers::{log2, sine, sine_cosine, two_to};

pub struct Dice(pub u32);
impl Dice {
    pub fn new(seed: u32) -> Dice {
        Dice(seed.wrapping_mul(0x9e37_79b9) ^ 0x6d2b_79f5 | 1)
    }
    /// -1 to 1.
    pub fn roll(&mut self) -> f64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 17;
        self.0 ^= self.0 << 5;
        f64::from(self.0) / 2_147_483_648.0 - 1.0
    }
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Voice {
    Sine,
    Square,
    Saw,
    Triangle,
    String,
    Bell,
    Noise,
    Wood,
    Metal,
    Glass,
    Stone,
}
impl Voice {
    pub fn named(name: &str) -> Option<Voice> {
        Some(match name {
            "sine" => Voice::Sine,
            "square" => Voice::Square,
            "saw" => Voice::Saw,
            "triangle" => Voice::Triangle,
            "string" => Voice::String,
            "bell" => Voice::Bell,
            "noise" => Voice::Noise,
            "wood" => Voice::Wood,
            "metal" => Voice::Metal,
            "glass" => Voice::Glass,
            "stone" => Voice::Stone,
            _ => return None,
        })
    }
}

/// How a struck thing rings: each of its tones against the lowest, how much quieter and how much shorter (in halvings) each is than the one
/// before it, and how loud the knock itself is. After increpare's bfxr2 (MIT), Clonkr.
fn struck(voice: Voice) -> Option<([f64; 8], f64, f64, f64)> {
    Some(match voice {
        Voice::Wood => ([1.0, 2.17, 3.04, 4.61, 5.43, 6.8, 8.7, 10.3], 0.9, 0.3, 0.5),
        Voice::Metal => ([1.0, 1.48, 2.06, 2.63, 3.52, 4.89, 6.3, 8.13], 0.45, 0.16, 0.2),
        Voice::Glass => ([1.0, 2.32, 4.25, 6.63, 9.38, 12.4, 15.8, 18.1], 0.6, 0.25, 0.2),
        Voice::Stone => ([1.0, 1.63, 2.42, 3.3, 4.36, 5.4, 6.9, 8.2], 0.5, 0.2, 1.2),
        _ => return None,
    })
}

/// Done to a part's sound, in order.
#[derive(Clone, Copy)]
pub enum Change {
    /// Keeps what is below, sliding from one to the other.
    Low(f64, f64),
    /// Keeps what is above.
    High(f64),
    Rough(f64),
    Echo(f64, f64),
    Room(f64, f64),
}

#[derive(Clone)]
pub struct Note {
    pub at: f64,
    pub long: f64,
    pub hz: f64,
}

#[derive(Clone)]
pub struct Part {
    pub voice: Voice,
    pub notes: Vec<Note>,
    pub at: f64,
    /// What the pitch is multiplied by, by the end.
    pub slide: f64,
    /// Times a second, and how many half steps.
    pub wobble: (f64, f64),
    pub rise: f64,
    /// 0: dies away over the whole note.
    pub fall: f64,
    pub loud: f64,
    pub seed: u32,
    pub changes: Vec<Change>,
}

impl Part {
    pub fn new(voice: Voice, hz: f64, long: f64) -> Part {
        Part {
            voice,
            notes: vec![Note { at: 0.0, long, hz }],
            at: 0.0,
            slide: 1.0,
            wobble: (0.0, 0.0),
            rise: 0.004,
            fall: 0.0,
            loud: 0.5,
            seed: 1,
            changes: Vec::new(),
        }
    }

    pub fn draw(&self) -> Vec<f64> {
        let end = self.notes.iter().fold(0.0, |end: f64, n| end.max(n.at + n.long));
        let mut out = vec![0.0; count(end)];
        for (i, note) in self.notes.iter().enumerate() {
            let start = count(note.at);
            for (o, s) in out[start..].iter_mut().zip(self.play(note, self.seed.wrapping_add(i as u32 * 7919))) {
                *o += s;
            }
        }
        for change in &self.changes {
            change.make(&mut out);
        }
        out
    }

    fn play(&self, note: &Note, seed: u32) -> Vec<f64> {
        let many = count(note.long);
        let mut dice = Dice::new(seed);
        if let Some((tones, quieter, shorter, knock)) = struck(self.voice) {
            dice.roll();
            let mut out = vec![0.0; many];
            let all: f64 = (0..8).map(|i| two_to(-quieter * f64::from(i))).sum();
            for (i, tone) in tones.iter().enumerate() {
                let hz = note.hz * tone * (1.0 + dice.roll() * 0.012);
                if hz > RATE * 0.43 {
                    break;
                }
                // turned and shrunk a little each sample: 50 dB quieter at its end
                let fade = two_to(-8.3 * two_to(shorter * i as f64) / many.max(1) as f64);
                let (s, c) = sine_cosine(hz / RATE);
                let (mut x, mut y) = (two_to(-quieter * i as f64) / all, 0.0);
                for o in &mut out {
                    *o += y;
                    (x, y) = ((x * c - y * s) * fade, (x * s + y * c) * fade);
                }
            }
            let mut hit = knock * 0.5;
            let quick = two_to(-1.0 / (0.0012 * RATE));
            for o in out.iter_mut().take(count(0.02)) {
                *o += dice.roll() * hit;
                hit *= quick;
            }
            // its end comes to nothing, however short
            let end = many.min(count(0.01));
            out.iter_mut().rev().take(end).zip(0..).for_each(|(o, i)| *o *= f64::from(i) / end as f64);
            out.iter_mut().for_each(|o| *o *= self.loud * 1.6);
            return out;
        }
        let mut turns = 0.0;
        let mut held = dice.roll();
        // a string: a burst of noise going round a loop of one wave's length, losing its edge each time
        let loop_long = RATE / note.hz.clamp(20.0, RATE / 4.0) - 0.5;
        let mut string: Vec<f64> = match self.voice {
            Voice::String => (0..loop_long as usize + 2).map(|_| dice.roll()).collect(),
            _ => Vec::new(),
        };
        let (mut spot, mut before) = (0, 0.0);
        let step = two_to(log2(self.slide) / many.max(1) as f64);
        let mut hz = note.hz;
        (0..many)
            .map(|i| {
                let t = i as f64 / RATE;
                let mut now = hz;
                hz *= step;
                if self.wobble.1 != 0.0 {
                    now *= two_to(self.wobble.1 / 12.0 * sine(t * self.wobble.0));
                }
                let dt = (now / RATE).clamp(0.0, 0.5);
                let whole = turns;
                turns += dt;
                let at = whole - whole.floor();
                let left = (note.long - t) / note.long;
                let wave = match self.voice {
                    Voice::Sine => sine(at),
                    Voice::Triangle => 1.0 - 4.0 * (at - 0.5).abs(),
                    Voice::Saw => 0.6 * (2.0 * at - 1.0 - edge(at, dt)),
                    Voice::Square => {
                        let other = if at < 0.5 { at + 0.5 } else { at - 0.5 };
                        0.5 * (if at < 0.5 { 1.0 } else { -1.0 } + edge(at, dt) - edge(other, dt))
                    }
                    Voice::Bell => sine(at + 0.35 * left * left * sine(whole * 3.51)),
                    Voice::Noise if note.hz <= 0.0 => dice.roll(),
                    Voice::Noise => {
                        if turns.floor() > whole.floor() {
                            held = dice.roll();
                        }
                        held
                    }
                    Voice::String => {
                        let many = string.len();
                        let part = loop_long - loop_long.floor();
                        let old = string[(spot + 1) % many] * part + string[(spot + 2) % many] * (1.0 - part);
                        let new = 0.998 * 0.5 * (old + before);
                        before = old;
                        string[spot] = new;
                        spot = (spot + 1) % many;
                        new * 1.5
                    }
                    Voice::Wood | Voice::Metal | Voice::Glass | Voice::Stone => 0.0, // made above
                };
                wave * self.shape(t, note.long) * self.loud
            })
            .collect()
    }

    /// How loud a note is, t seconds in.
    fn shape(&self, t: f64, long: f64) -> f64 {
        let rise = self.rise.min(long);
        let up = if t < rise { sine(0.25 * t / rise) } else { 1.0 };
        if self.fall <= 0.0 {
            let left = 1.0 - t / long;
            return up * left * left;
        }
        let fall = self.fall.min(long);
        up * if t > long - fall { sine(0.25 * (long - t) / fall) } else { 1.0 }
    }
}

/// Rounds the jump of a saw or a square, which otherwise whistles.
fn edge(at: f64, dt: f64) -> f64 {
    if dt <= 0.0 {
        0.0
    } else if at < dt {
        let x = at / dt;
        x + x - x * x - 1.0
    } else if at > 1.0 - dt {
        let x = (at - 1.0) / dt;
        x * x + x + x + 1.0
    } else {
        0.0
    }
}

fn count(seconds: f64) -> usize {
    (seconds.clamp(0.0, MOST) * RATE) as usize
}

/// A filter that keeps low, or high.
struct Filter(f64, f64);
impl Filter {
    fn step(&mut self, x: f64, hz: f64, high: bool) -> f64 {
        let turns = hz.clamp(10.0, RATE * 0.45) / RATE * 0.5;
        let g = sine(turns) / sine(turns + 0.25);
        let k = std::f64::consts::SQRT_2;
        let a = 1.0 / (1.0 + g * (g + k));
        let top = (x - self.0 * (g + k) - self.1) * a;
        let band = g * top + self.0;
        let low = g * band + self.1;
        self.0 = g * top + band;
        self.1 = g * band + low;
        if high { top } else { low }
    }
}

impl Change {
    fn make(self, out: &mut Vec<f64>) {
        let many = out.len().max(1) as f64;
        match self {
            Change::Low(from, to) => {
                let (mut filter, step) = (Filter(0.0, 0.0), two_to(log2(to / from) / many));
                let mut hz = from;
                for x in out {
                    *x = filter.step(*x, hz, false);
                    hz *= step;
                }
            }
            Change::High(hz) => {
                let mut filter = Filter(0.0, 0.0);
                out.iter_mut().for_each(|x| *x = filter.step(*x, hz, true));
            }
            Change::Rough(much) => {
                let k = 1.0 + 20.0 * much.max(0.0);
                let top = k / (1.0 + k);
                out.iter_mut().for_each(|x| *x = *x * k / (1.0 + (*x * k).abs()) / top * 0.8);
            }
            Change::Echo(after, much) => {
                let (gap, much) = (count(after.max(0.01)), much.clamp(0.0, 0.9));
                let more = (log2(0.01) / log2(much.max(0.02))).ceil() as usize * gap;
                out.resize((out.len() + more).min(count(MOST)), 0.0);
                for i in gap..out.len() {
                    out[i] += out[i - gap] * much;
                }
            }
            Change::Room(long, much) => {
                let long = long.clamp(0.1, 10.0);
                out.resize((out.len() + count(long)).min(count(MOST)), 0.0);
                let mut wet = vec![0.0; out.len()];
                for gap in [1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617] {
                    let back = two_to(-9.97 * gap as f64 / RATE / long); // 60 dB quieter after `long`
                    let mut dull = 0.0;
                    let mut ring = vec![0.0; gap];
                    for (i, (w, x)) in wet.iter_mut().zip(out.iter()).enumerate() {
                        let old = ring[i % gap];
                        dull = old * 0.8 + dull * 0.2;
                        ring[i % gap] = x * 0.03 + dull * back;
                        *w += old;
                    }
                }
                for gap in [556, 441, 341, 225] {
                    let mut ring = vec![0.0; gap];
                    for (i, w) in wet.iter_mut().enumerate() {
                        let old = ring[i % gap];
                        let new = *w + old * 0.5;
                        ring[i % gap] = new;
                        *w = old - new * 0.5;
                    }
                }
                let much = much.clamp(0.0, 1.0);
                out.iter_mut().zip(wet).for_each(|(x, w)| *x = *x * (1.0 - much * 0.5) + w * much * 3.0);
            }
        }
    }
}

/// All the parts together. again: 0 for once, else it is as long as that and what goes past its end goes on at its start, so that it
/// repeats with no seam. Never louder than full.
pub fn mix(parts: &[Part], again: f64) -> Vec<f32> {
    let repeat = if again > 0.0 { count(again).max(1) } else { 0 };
    let mut out = vec![0.0_f64; repeat];
    for part in parts {
        let at = count(part.at);
        let sound = part.draw();
        if repeat > 0 {
            for (i, sample) in sound.into_iter().enumerate() {
                out[(at + i) % repeat] += sample;
            }
        } else {
            out.resize(out.len().max((at + sound.len()).min(count(MOST))), 0.0);
            for (to, sample) in out[at..].iter_mut().zip(sound) {
                *to += sample;
            }
        }
    }
    if again <= 0.0 {
        let keep = out.iter().rposition(|x| x.abs() > 0.0003).map_or(0, |i| i + 1);
        out.truncate(keep);
        let many = out.len();
        for i in 0..many.min(64) {
            out[many - 1 - i] *= i as f64 / 64.0; // no click at the end
        }
    }
    let peak = out.iter().fold(0.0, |top: f64, x| top.max(x.abs()));
    let by = if peak > 0.97 { 0.97 / peak } else { 1.0 };
    out.into_iter().map(|x| (x * by) as f32).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn filters_keep_their_side() {
        let power = |hz: f64, change| {
            let mut part = Part::new(Voice::Sine, hz, 0.5);
            part.fall = 0.01;
            part.changes.push(change);
            part.draw().iter().map(|x| x * x).sum::<f64>()
        };
        assert!(power(200.0, Change::Low(800.0, 800.0)) > 50.0 * power(5000.0, Change::Low(800.0, 800.0)));
        assert!(power(5000.0, Change::High(800.0)) > 50.0 * power(100.0, Change::High(800.0)));
    }
    #[test]
    fn shorter_parts_do_not_truncate_earlier_ones() {
        let long = Part::new(Voice::Sine, 220.0, 0.5);
        let mut short = Part::new(Voice::Sine, 440.0, 0.1);
        short.at = 0.1;
        let parts = [long, short];
        let alone = mix(&parts[..1], 0.0);
        let both = mix(&parts, 0.0);
        assert_eq!(both.len(), alone.len());
        assert_ne!(both, alone);
    }

    #[test]
    fn tails_come_round() {
        let mut part = Part::new(Voice::Noise, 0.0, 3.0);
        (part.rise, part.fall) = (1.0, 1.0);
        let out = mix(&[part], 2.0);
        assert_eq!(out.len(), 88200);
        let power = |from: usize| out[from..from + 8820].iter().map(|x| x * x).sum::<f32>();
        let (seam, middle) = (power(17640), power(60000));
        assert!((seam / middle - 1.0).abs() < 0.2, "{seam} {middle}");
        assert!((out[0] - out[88199]).abs() < 1.5);
    }
    #[test]
    fn silence_and_odd_numbers() {
        assert!(mix(&[], 0.0).is_empty());
        for hz in [0.0, -5.0, 1e9] {
            for voice in [Voice::Saw, Voice::String, Voice::Bell, Voice::Noise] {
                assert!(mix(&[Part::new(voice, hz, 0.05)], 0.0).iter().all(|x| x.is_finite()));
            }
        }
        let mut part = Part::new(Voice::Square, 100.0, 0.1);
        part.changes = vec![Change::Room(1.0, 1.0), Change::Echo(0.0, 5.0), Change::Rough(9.0), Change::Low(1.0, 1e9)];
        assert!(mix(&[part], 0.0).iter().all(|x| x.abs() <= 1.0));
    }
}
