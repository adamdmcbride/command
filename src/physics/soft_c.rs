//! Cloth, ropes and jelly for C, as c.rs. A soft one's number is u32::MAX when it could not be made.
use crate::physics::{box3d::V3, math::{v, Turn, V}, World};

unsafe fn read(p: *const f32) -> V {
    v(*p, *p.add(1), *p.add(2))
}
/// Three numbers of a place, four of a turn.
unsafe fn place(p: *const f32) -> (V, Turn) {
    (read(p), Turn { v: read(p.add(3)), w: *p.add(6) }.unit())
}
unsafe fn three<'a>(points: *const f32, count: usize) -> &'a [V3] {
    std::slice::from_raw_parts(points.cast(), count)
}

/// wind: the game's (0) or the weather's (1), in metres a second.
#[no_mangle]
pub unsafe extern "C" fn cp_wind(world: *mut World, weather: bool, wind: *const f32) {
    let wind = read(wind);
    if wind.len2().is_finite() {
        *(if weather { &mut (*world).air } else { &mut (*world).wind }) = wind;
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_add_cloth(world: *mut World, points: *const f32, count: usize, corners: *const u32, corner_count: usize, weight: f32, stiff: f32) -> u32 {
    (*world).add_cloth(three(points, count), std::slice::from_raw_parts(corners, corner_count), weight, stiff).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cp_add_jelly(world: *mut World, points: *const f32, count: usize, corners: *const u32, corner_count: usize, mass: f32, firm: f32) -> u32 {
    (*world).add_jelly(three(points, count), std::slice::from_raw_parts(corners, corner_count), mass, firm).unwrap_or(u32::MAX)
}
/// a, b: the bodies its ends are tied to, or u32::MAX.
#[no_mangle]
pub unsafe extern "C" fn cp_add_line(world: *mut World, from: *const f32, to: *const f32, length: f32, radius: f32, stiff: f32, a: u32, b: u32) -> u32 {
    (*world).add_line(read(from), read(to), length, radius, stiff, [a, b]).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_remove(world: *mut World, id: u32) {
    (*world).remove_soft(id);
}
/// How many drawn points it has; 0 if there is none.
#[no_mangle]
pub unsafe extern "C" fn cp_soft_count(world: *const World, id: u32) -> usize {
    (*world).soft(id).map_or(0, |soft| soft.drawn_count())
}
/// Where they are: three numbers each.
#[no_mangle]
pub unsafe extern "C" fn cp_soft_read(world: *const World, id: u32, out: *mut f32) {
    if let Some(soft) = (*world).soft(id) {
        for (i, p) in soft.drawn().enumerate() {
            out.add(i * 3).copy_from_nonoverlapping([p.x, p.y, p.z].as_ptr(), 3);
        }
    }
}
/// Which triangles of a cloth, or links of a rope, are torn: 1 each. Returns how many there are of those; `out` may be null.
#[no_mangle]
pub unsafe extern "C" fn cp_soft_torn(world: *const World, id: u32, out: *mut u8) -> usize {
    let Some(soft) = (*world).soft(id) else { return 0 };
    if !out.is_null() {
        soft.torn().iter().enumerate().for_each(|(i, torn)| *out.add(i) = (*torn).into());
    }
    soft.torn().iter().filter(|torn| **torn).count()
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_asleep(world: *const World, id: u32) -> bool {
    (*world).soft(id).is_none_or(|soft| soft.asleep())
}
/// body: u32::MAX to hold it to `frame`, a place and a turn, which cp_soft_hold moves. Returns the pin's number, or u32::MAX.
#[no_mangle]
pub unsafe extern "C" fn cp_soft_pin(world: *mut World, id: u32, at: *const f32, radius: f32, body: u32, frame: *const f32) -> u32 {
    (*world).pin(id, read(at), radius, body, place(frame)).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_hold(world: *mut World, id: u32, pin: u32, frame: *const f32) {
    (*world).hold(id, pin, place(frame));
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_unpin(world: *mut World, id: u32) {
    (*world).unpin(id);
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_cut(world: *mut World, id: u32, part: f32) {
    (*world).cut(id, part);
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_limb(world: *mut World, id: u32, limb: u32, from: *const f32, to: *const f32, radius: f32) {
    (*world).set_limb(id, limb, [read(from), read(to)], radius);
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_ignore(world: *mut World, id: u32, body: u32) {
    (*world).ignore(id, body);
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_push(world: *mut World, id: u32, push: *const f32, at: *const f32, radius: f32) {
    (*world).push_soft(id, read(push), read(at), radius);
}
#[no_mangle]
pub unsafe extern "C" fn cp_soft_tear(world: *mut World, id: u32, times: f32) {
    if let Some(soft) = (*world).soft_mut(id) {
        soft.tear = times;
    }
}
