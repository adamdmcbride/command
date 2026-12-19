//! Minds for C, for the engine's binding. Every `Mind` pointer is one `ci_new` gave and `ci_free` has not taken. Texts are UTF-8 with
//! their length; those given back live until the next call that gives one.
use super::{Minds, Senses, Value};
use crate::paths::c::Ways;
use crate::physics::World;
use crate::vector::single::{v, V};

#[derive(Clone)]
pub struct Mind {
    minds: Minds,
    said: String,
}

unsafe fn read(p: *const f32) -> V {
    v(*p, *p.add(1), *p.add(2))
}
unsafe fn text<'a>(from: *const u8, len: usize) -> std::borrow::Cow<'a, str> {
    if len == 0 { "".into() } else { String::from_utf8_lossy(std::slice::from_raw_parts(from, len)) }
}
unsafe fn say(mind: *mut Mind, said: String, len: *mut usize) -> *const u8 {
    let mind = &mut *mind;
    mind.said = said;
    *len = mind.said.len();
    mind.said.as_ptr()
}
/// kind: 0 nothing, 1 number, 2 text, 3 place.
unsafe fn give(mind: *mut Mind, value: &Value, number: *mut f64, place: *mut f32, words: *mut *const u8, len: *mut usize) -> u32 {
    match value {
        Value::No => 0,
        Value::Number(n) => {
            *number = *n;
            1
        }
        Value::Text(text) => {
            *words = say(mind, text.clone(), len);
            2
        }
        Value::Place(p) => {
            std::ptr::copy_nonoverlapping([p.x, p.y, p.z].as_ptr(), place, 3);
            3
        }
    }
}

#[no_mangle]
pub extern "C" fn ci_new() -> *mut Mind {
    Box::into_raw(Box::new(Mind { minds: Minds::new(), said: String::new() }))
}
#[no_mangle]
pub unsafe extern "C" fn ci_free(mind: *mut Mind) {
    drop(Box::from_raw(mind));
}
#[no_mangle]
pub unsafe extern "C" fn ci_copy(mind: *const Mind) -> *mut Mind {
    Box::into_raw(Box::new((*mind).clone()))
}
#[no_mangle]
pub unsafe extern "C" fn ci_become(mind: *mut Mind, other: *const Mind) {
    (*mind).clone_from(&*other);
}
/// Returns what is wrong with the text; nothing if all is well.
#[no_mangle]
pub unsafe extern "C" fn ci_read(mind: *mut Mind, from: *const u8, count: usize, len: *mut usize) -> *const u8 {
    let wrong = (*mind).minds.read(&text(from, count)).err().unwrap_or_default();
    say(mind, wrong, len)
}
/// A mind with the tree of that name, or, with no name, a thing without a mind. u32::MAX if there is no such tree.
#[no_mangle]
pub unsafe extern "C" fn ci_add(mind: *mut Mind, tree: *const u8, tree_len: usize, kind: *const u8, kind_len: usize, at: *const f32) -> u32 {
    let (minds, kind) = (&mut (*mind).minds, text(kind, kind_len));
    if tree_len == 0 { minds.add_thing(&kind, read(at)) } else { minds.add(&text(tree, tree_len), &kind, read(at)).unwrap_or(u32::MAX) }
}
#[no_mangle]
pub unsafe extern "C" fn ci_remove(mind: *mut Mind, id: u32) {
    (*mind).minds.remove(id);
}
#[no_mangle]
pub unsafe extern "C" fn ci_place(mind: *mut Mind, id: u32, at: *const f32, facing: *const f32) {
    if let Some(thing) = (*mind).minds.change(id) {
        thing.at = read(at);
        let facing = read(facing);
        if facing.len2() > 1e-9 {
            thing.facing = facing;
        }
    }
}
#[no_mangle]
pub unsafe extern "C" fn ci_body(mind: *mut Mind, id: u32, body: u32) {
    if let Some(thing) = (*mind).minds.change(id) {
        thing.body = body;
    }
}
/// kinds: with a line for each.
#[no_mangle]
pub unsafe extern "C" fn ci_senses(mind: *mut Mind, id: u32, sight: f32, cos: f32, hearing: f32, kinds: *const u8, len: usize) {
    if let Some(thing) = (*mind).minds.change(id) {
        thing.senses = Senses { sight, cos, hearing, kinds: text(kinds, len).lines().map(str::to_string).collect() };
    }
}
#[no_mangle]
pub unsafe extern "C" fn ci_set(mind: *mut Mind, id: u32, fact: *const u8, fact_len: usize, kind: u32, number: f64, place: *const f32, words: *const u8, len: usize) {
    let value = match kind {
        1 => Value::Number(number),
        2 => Value::Text(text(words, len).into_owned()),
        3 => Value::Place(read(place)),
        _ => Value::No,
    };
    (*mind).minds.set(id, &text(fact, fact_len), value);
}
#[no_mangle]
pub unsafe extern "C" fn ci_get(mind: *mut Mind, id: u32, fact: *const u8, fact_len: usize, number: *mut f64, place: *mut f32, words: *mut *const u8, len: *mut usize) -> u32 {
    let value = (*mind).minds.get(id, &text(fact, fact_len));
    give(mind, &value, number, place, words, len)
}
#[no_mangle]
pub unsafe extern "C" fn ci_noise(mind: *mut Mind, at: *const f32, far: f32, kind: *const u8, len: usize, by: u32) {
    (*mind).minds.noise(read(at), far, &text(kind, len), by);
}
/// world, ways: what is in the way of eyes; either may be null.
#[no_mangle]
pub unsafe extern "C" fn ci_think(mind: *mut Mind, dt: f32, world: *const World, ways: *mut Ways) {
    let world = world.as_ref();
    let map = ways.as_mut().map(|ways| {
        ways.paths.map.fresh();
        &ways.paths.map
    });
    (*mind).minds.think(dt, &|from, to, own, other| {
        map.is_none_or(|map| map.sees(from, to)) && world.is_none_or(|world| {
            // one's own body, or that of who is looked at, is not in the way: the ones told of, or what moves and is at either end
            let mut at = from;
            for _ in 0..4 {
                let Some(hit) = world.ray(at, to) else { return true };
                let theirs = (hit.at - from).len().min((hit.at - to).len()) < 1.0 && world.body(hit.body).is_some_and(|body| body.inverse_mass > 0.0);
                if hit.body != own && hit.body != other && !theirs {
                    return false;
                }
                at = hit.at + (to - from).unit() * 0.05;
            }
            false
        })
    });
}
#[no_mangle]
pub unsafe extern "C" fn ci_started(mind: *const Mind, out: *mut u32, most: usize) -> usize {
    let all = (*mind).minds.started();
    all.iter().take(most).enumerate().for_each(|(i, id)| *out.add(i) = *id);
    all.len()
}
/// The name of what a mind does; nothing if it does nothing. `with`: how many values go with it.
#[no_mangle]
pub unsafe extern "C" fn ci_act(mind: *mut Mind, id: u32, with: *mut usize, len: *mut usize) -> *const u8 {
    let act = (*mind).minds.act(id);
    *with = act.map_or(0, |act| act.with.len());
    let name = act.map(|act| act.name.clone()).unwrap_or_default();
    say(mind, name, len)
}
#[no_mangle]
pub unsafe extern "C" fn ci_with_name(mind: *mut Mind, id: u32, i: usize, len: *mut usize) -> *const u8 {
    let name = (*mind).minds.act(id).and_then(|act| act.with.get(i)).map(|with| with.0.clone()).unwrap_or_default();
    say(mind, name, len)
}
#[no_mangle]
pub unsafe extern "C" fn ci_with(mind: *mut Mind, id: u32, i: usize, number: *mut f64, place: *mut f32, words: *mut *const u8, len: *mut usize) -> u32 {
    let value = (*mind).minds.act(id).and_then(|act| act.with.get(i)).map_or(Value::No, |with| with.1.clone());
    give(mind, &value, number, place, words, len)
}
/// The text last given back, again: copied, as much as there is room for. Returns how long it is.
#[no_mangle]
pub unsafe extern "C" fn ci_said(mind: *const Mind, out: *mut u8, most: usize) -> usize {
    let said = &(*mind).said;
    if most > 0 {
        std::ptr::copy_nonoverlapping(said.as_ptr(), out, said.len().min(most));
    }
    said.len()
}
#[no_mangle]
pub unsafe extern "C" fn ci_finish(mind: *mut Mind, id: u32, worked: bool) {
    (*mind).minds.finish(id, worked);
}
#[no_mangle]
pub unsafe extern "C" fn ci_why(mind: *mut Mind, id: u32, len: *mut usize) -> *const u8 {
    let said = (*mind).minds.why(id);
    say(mind, said, len)
}
#[no_mangle]
pub unsafe extern "C" fn ci_trace(mind: *mut Mind, id: u32, len: *mut usize) -> *const u8 {
    let said = (*mind).minds.trace(id);
    say(mind, said, len)
}
