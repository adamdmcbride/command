//! Tunes as text: "C4 E4 G4*2 - A4+C5": a note a beat, *2 for two beats, - for none, + for together.
use super::Note;
use crate::numbers::{log2, two_to};

pub fn hz(name: &str) -> Option<f64> {
    let mut rest = name.chars();
    let mut half = match rest.next()?.to_ascii_uppercase() {
        'C' => 0,
        'D' => 2,
        'E' => 4,
        'F' => 5,
        'G' => 7,
        'A' => 9,
        'B' => 11,
        _ => return None,
    };
    let mut rest = rest.as_str();
    if let Some(r) = rest.strip_prefix('#') {
        (half, rest) = (half + 1, r);
    } else if let Some(r) = rest.strip_prefix('b') {
        (half, rest) = (half - 1, r);
    }
    let octave: i32 = rest.parse().ok().filter(|o| (0..=8).contains(o))?;
    Some(440.0 * two_to(f64::from(half - 9 + 12 * (octave - 4)) / 12.0))
}

/// The nearest note's name.
pub fn name(hz: f64) -> String {
    let half = (12.0 * log2(hz / 440.0)).round() as i32 + 57;
    let names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
    format!("{}{}", names[half.rem_euclid(12) as usize], half.div_euclid(12))
}

/// The notes of a tune, or the word that is not one.
pub fn read(tune: &str, beat: f64) -> Result<Vec<Note>, String> {
    let (mut notes, mut at) = (Vec::new(), 0.0);
    for word in tune.split_whitespace().filter(|w| *w != "|") {
        let (names, beats) = word.split_once('*').unwrap_or((word, "1"));
        let beats: f64 = beats.parse().ok().filter(|b| *b > 0.0 && *b <= 64.0).ok_or_else(|| word.to_string())?;
        if names != "-" {
            for name in names.split('+') {
                let hz = hz(name).ok_or_else(|| word.to_string())?;
                notes.push(Note { at, long: beats * beat, hz });
            }
        }
        at += beats * beat;
    }
    Ok(notes)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tunes() {
        assert!((hz("C4").unwrap() - 261.6256).abs() < 0.001 && (hz("Bb3").unwrap() - 233.0819).abs() < 0.001);
        assert_eq!((name(261.0).as_str(), name(466.0).as_str()), ("C4", "A#4"));
        let notes = read("C4 - | E4+G4*2 A4", 0.5).unwrap();
        assert_eq!(notes.iter().map(|n| (n.at, n.long)).collect::<Vec<_>>(), [(0.0, 0.5), (1.0, 1.0), (1.0, 1.0), (2.0, 0.5)]);
        for (tune, bad) in [("C4 H2", "H2"), ("C", "C"), ("C4*x", "C4*x"), ("é4", "é4"), ("C4*0", "C4*0")] {
            assert_eq!(read(tune, 1.0).err().as_deref(), Some(bad));
        }
    }
}
