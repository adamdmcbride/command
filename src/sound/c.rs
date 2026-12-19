//! For C. A sound is a list of parts; what is done is done to the last one started (all of them, for a ready sound).
use super::{heard, mix, notes, ready, Change, Part, Voice};

pub struct Sound {
    parts: Vec<Part>,
    /// The first of the parts last started.
    last: usize,
    said: Vec<u8>,
    made: Vec<f32>,
}

unsafe fn text<'a>(at: *const u8, many: usize) -> &'a str {
    if many == 0 {
        return "";
    }
    std::str::from_utf8(std::slice::from_raw_parts(at, many)).unwrap_or("")
}

#[no_mangle]
pub extern "C" fn cs_new() -> *mut Sound {
    Box::into_raw(Box::new(Sound { parts: Vec::new(), last: 0, said: Vec::new(), made: Vec::new() }))
}
#[no_mangle]
pub unsafe extern "C" fn cs_free(sound: *mut Sound) {
    drop(Box::from_raw(sound));
}
/// Whether there is such a voice.
#[no_mangle]
pub unsafe extern "C" fn cs_tone(sound: *mut Sound, voice: *const u8, many: usize, hz: f64, seconds: f64) -> bool {
    let Some(voice) = Voice::named(text(voice, many)) else { return false };
    let sound = &mut *sound;
    sound.last = sound.parts.len();
    sound.parts.push(Part { seed: sound.last as u32 + 1, ..Part::new(voice, hz, seconds) });
    true
}
/// 0 done, 1 no such voice, 2 a word is not a note: cs_said gives it.
#[no_mangle]
pub unsafe extern "C" fn cs_tune(sound: *mut Sound, voice: *const u8, many: usize, tune: *const u8, long: usize, beat: f64) -> u32 {
    let Some(voice) = Voice::named(text(voice, many)) else { return 1 };
    let sound = &mut *sound;
    match notes::read(text(tune, long), beat) {
        Ok(notes) => {
            sound.last = sound.parts.len();
            sound.parts.push(Part { notes, seed: sound.last as u32 + 1, ..Part::new(voice, 0.0, 0.0) });
            0
        }
        Err(word) => {
            sound.said = word.into_bytes();
            2
        }
    }
}
#[no_mangle]
pub unsafe extern "C" fn cs_ready(sound: *mut Sound, name: *const u8, many: usize, seed: u32) -> bool {
    let sound = &mut *sound;
    let Some(parts) = ready::ready(text(name, many), seed) else {
        sound.said = ready::NAMES.join(", ").into_bytes();
        return false;
    };
    sound.last = sound.parts.len();
    sound.parts.extend(parts);
    true
}
/// Seconds apart a ready sound that goes on repeats, else 0.
#[no_mangle]
pub unsafe extern "C" fn cs_ready_again(name: *const u8, many: usize) -> f64 {
    ready::again(text(name, many))
}
/// kind: 0 start at, 1 slide to a pitch that is x times the first, 2 wobble (times a second, half steps), 3 swell (rise, fall),
/// 4 louder (times), 5 low (from, to), 6 high, 7 rough, 8 echo (after, much), 9 room (long, much). Whether there was a part.
#[no_mangle]
pub unsafe extern "C" fn cs_do(sound: *mut Sound, kind: u32, x: f64, y: f64) -> bool {
    let sound = &mut *sound;
    let last = &mut sound.parts[sound.last..];
    for part in &mut *last {
        match kind {
            0 => part.at = x.max(0.0),
            1 => part.slide = x.max(0.001),
            2 => part.wobble = (x, y),
            3 => (part.rise, part.fall) = (x.max(0.0005), y.max(0.0)),
            4 => part.loud *= x,
            5 => part.changes.push(Change::Low(x.max(10.0), y.max(10.0))),
            6 => part.changes.push(Change::High(x)),
            7 => part.changes.push(Change::Rough(x)),
            8 => part.changes.push(Change::Echo(x, y)),
            _ => part.changes.push(Change::Room(x, y)),
        }
    }
    !last.is_empty()
}
/// How many samples there are, 44100 a second: cs_read copies them. again: as for mix.
#[no_mangle]
pub unsafe extern "C" fn cs_make(sound: *mut Sound, again: f64) -> usize {
    let sound = &mut *sound;
    sound.made = mix(&sound.parts, again);
    sound.made.len()
}
#[no_mangle]
pub unsafe extern "C" fn cs_read(sound: *const Sound, out: *mut f32) {
    let made = &(*sound).made;
    std::ptr::copy_nonoverlapping(made.as_ptr(), out, made.len());
}
/// What those samples sound like: how many bytes it takes to say; cs_said copies them.
#[no_mangle]
pub unsafe extern "C" fn cs_heard(sound: *mut Sound, samples: *const f32, many: usize, rate: f64) -> usize {
    let samples = if many == 0 { &[] } else { std::slice::from_raw_parts(samples, many) };
    (*sound).said = heard(samples, rate).into_bytes();
    (*sound).said.len()
}
#[no_mangle]
pub unsafe extern "C" fn cs_said(sound: *const Sound, out: *mut u8, most: usize) -> usize {
    let said = &(*sound).said;
    let many = said.len().min(most);
    std::ptr::copy_nonoverlapping(said.as_ptr(), out, many);
    many
}
