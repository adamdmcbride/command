use super::{Done, Powers};
use serde_json::{json, Value};

/// With the last answer, or what was wrong.
#[derive(Clone)]
pub struct Held {
    powers: Powers,
    said: String,
}

unsafe fn text(from: *const u8, count: usize) -> String {
    if count == 0 { String::new() } else { String::from_utf8_lossy(std::slice::from_raw_parts(from, count)).into_owned() }
}
unsafe fn read(from: *const u8, count: usize) -> Done<Value> {
    serde_json::from_str(&text(from, count)).map_err(|error| error.to_string())
}
/// Keeps what was wrong.
fn keep<T>(said: &mut String, done: Done<T>) -> Option<T> {
    done.map_err(|error| *said = error).ok()
}

#[no_mangle]
pub extern "C" fn cb_new() -> *mut Held {
    Box::into_raw(Box::new(Held { powers: Powers::default(), said: String::new() }))
}
#[no_mangle]
pub unsafe extern "C" fn cb_free(held: *mut Held) {
    drop(Box::from_raw(held));
}
#[no_mangle]
pub unsafe extern "C" fn cb_copy(held: *const Held) -> *mut Held {
    Box::into_raw(Box::new((*held).clone()))
}
#[no_mangle]
pub unsafe extern "C" fn cb_become(held: *mut Held, other: *const Held) {
    (*held).clone_from(&*other);
}
/// The last answer, or what was wrong: how long it is; as much as there is room for is written.
#[no_mangle]
pub unsafe extern "C" fn cb_said(held: *const Held, out: *mut u8, room: usize) -> usize {
    let said = (*held).said.as_bytes();
    if room > 0 {
        std::ptr::copy_nonoverlapping(said.as_ptr(), out, said.len().min(room));
    }
    said.len()
}
#[no_mangle]
pub unsafe extern "C" fn cb_define(held: *mut Held, of: *const u8, count: usize) -> bool {
    let held = &mut *held;
    let done = read(of, count).and_then(|of| held.powers.define(&of));
    keep(&mut held.said, done).is_some()
}
/// 0: it could not.
#[no_mangle]
pub unsafe extern "C" fn cb_add(held: *mut Held, of: *const u8, count: usize) -> u32 {
    let held = &mut *held;
    let done = read(of, count).and_then(|of| held.powers.add(&of));
    keep(&mut held.said, done).unwrap_or(0)
}
#[no_mangle]
pub unsafe extern "C" fn cb_remove(held: *mut Held, id: u32) {
    (*held).powers.remove(id);
}
/// The answer is JSON.
#[no_mangle]
pub unsafe extern "C" fn cb_save(held: *mut Held, id: u32) -> bool {
    let held = &mut *held;
    let done = held.powers.save(id);
    keep(&mut held.said, done).map(|all| held.said = all.to_string()).is_some()
}
/// 1: it began. 0: it could not now. -1: wrong.
#[no_mangle]
pub unsafe extern "C" fn cb_use(held: *mut Held, id: u32, name: *const u8, count: usize) -> i32 {
    let held = &mut *held;
    let done = held.powers.start(id, &text(name, count));
    keep(&mut held.said, done).map_or(-1, i32::from)
}
#[no_mangle]
pub unsafe extern "C" fn cb_block(held: *mut Held, id: u32, name: *const u8, count: usize, yes: bool) -> bool {
    let held = &mut *held;
    let done = held.powers.block(id, &text(name, count), yes);
    keep(&mut held.said, done).is_some()
}
/// The seconds left of what it is, which is the answer; below 0: wrong.
#[no_mangle]
pub unsafe extern "C" fn cb_is(held: *mut Held, id: u32, name: *const u8, count: usize) -> f64 {
    let held = &mut *held;
    let done = held.powers.is(id, &text(name, count));
    keep(&mut held.said, done).map_or(-1.0, |(is, left)| {
        held.said = is.into();
        left
    })
}
/// Not a number: wrong.
#[no_mangle]
pub unsafe extern "C" fn cb_number(held: *mut Held, id: u32, name: *const u8, count: usize) -> f64 {
    let held = &mut *held;
    let done = held.powers.number(id, &text(name, count));
    keep(&mut held.said, done).unwrap_or(f64::NAN)
}
#[no_mangle]
pub unsafe extern "C" fn cb_change(held: *mut Held, id: u32, name: *const u8, count: usize, by: f64) -> bool {
    let held = &mut *held;
    let done = held.powers.change(id, &text(name, count), by);
    keep(&mut held.said, done).is_some()
}
/// Seconds below 0: as long as the buff says.
#[no_mangle]
pub unsafe extern "C" fn cb_buff(held: *mut Held, id: u32, name: *const u8, count: usize, seconds: f64) -> bool {
    let held = &mut *held;
    let done = held.powers.buff(id, &text(name, count), (seconds >= 0.0).then_some(seconds));
    keep(&mut held.said, done).is_some()
}
#[no_mangle]
pub unsafe extern "C" fn cb_step(held: *mut Held, seconds: f64) {
    (*held).powers.step(seconds);
}
/// Whose power began or ended; 0: no more. The answer is [its name, whether it began].
#[no_mangle]
pub unsafe extern "C" fn cb_next(held: *mut Held) -> u32 {
    let held = &mut *held;
    held.powers.news().map_or(0, |(id, name, began)| {
        held.said = json!([name, began]).to_string();
        id
    })
}
