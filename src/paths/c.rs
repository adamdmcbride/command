//! Paths and crowds for C, for the engine's binding. Every `Ways` pointer is one `cn_new` gave and `cn_free` has not taken.
use super::{crowd::{Crowd, State}, find::{Paths, NO_LINK}, Link, Map, Size};
use crate::physics::{math::{v, Turn, V}, touch::Shape, World};

#[derive(Clone)]
pub struct Ways {
    pub(crate) paths: Paths,
    crowd: Crowd,
    found: Vec<V>,
}

unsafe fn read(p: *const f32) -> V {
    v(*p, *p.add(1), *p.add(2))
}
unsafe fn write(p: *mut f32, x: V) {
    std::ptr::copy_nonoverlapping([x.x, x.y, x.z].as_ptr(), p, 3);
}

/// Null if there can be no such ground.
#[no_mangle]
pub unsafe extern "C" fn cn_new(at: *const f32, wide: usize, deep: usize, cell: f32, layers: usize) -> *mut Ways {
    Map::new(read(at), wide, deep, cell, layers).map_or(std::ptr::null_mut(), |map| {
        Box::into_raw(Box::new(Ways { paths: Paths::new(map), crowd: Crowd::new(), found: Vec::new() }))
    })
}
#[no_mangle]
pub unsafe extern "C" fn cn_free(ways: *mut Ways) {
    if !ways.is_null() {
        drop(Box::from_raw(ways));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cn_copy(ways: *const Ways) -> *mut Ways {
    Box::into_raw(Box::new((*ways).clone()))
}
#[no_mangle]
pub unsafe extern "C" fn cn_become(ways: *mut Ways, other: *const Ways) {
    (*ways).clone_from(&*other);
}
#[no_mangle]
pub unsafe extern "C" fn cn_heights(ways: *mut Ways, heights: *const f32, count: usize) -> bool {
    (*ways).paths.map.set_heights(std::slice::from_raw_parts(heights, count).to_vec())
}
/// Returns the size's number, or u32::MAX.
#[no_mangle]
pub unsafe extern "C" fn cn_add_size(ways: *mut Ways, radius: f32, height: f32, slope: f32, step: f32) -> u32 {
    (*ways).paths.map.add_size(Size { radius, height, slope, step }).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cn_add_world(ways: *mut Ways, world: *const World) {
    (*ways).paths.map.add_world(&*world);
}
/// half: half its size.
#[no_mangle]
pub unsafe extern "C" fn cn_add_box(ways: *mut Ways, half: *const f32, at: *const f32, turn: *const f32) -> u32 {
    (*ways).paths.map.add(Shape::Box(read(half)), read(at), Turn { v: read(turn), w: *turn.add(3) }, None)
}
#[no_mangle]
pub unsafe extern "C" fn cn_remove(ways: *mut Ways, solid: u32) {
    (*ways).paths.map.remove(solid);
}
#[no_mangle]
pub unsafe extern "C" fn cn_set_wall(ways: *mut Ways, low: *const f32, high: *const f32, wall: bool) {
    (*ways).paths.map.set_wall(read(low), read(high), wall);
}
#[no_mangle]
pub unsafe extern "C" fn cn_set_cost(ways: *mut Ways, low: *const f32, high: *const f32, cost: u32) {
    (*ways).paths.map.set_cost(read(low), read(high), cost.min(255) as u8);
}
#[no_mangle]
pub unsafe extern "C" fn cn_add_link(ways: *mut Ways, from: *const f32, to: *const f32, both: bool, kind: u32) -> u32 {
    (*ways).paths.map.add_link(Link { from: read(from), to: read(to), both, kind })
}
#[no_mangle]
pub unsafe extern "C" fn cn_remove_link(ways: *mut Ways, link: u32) {
    (*ways).paths.map.remove_link(link);
}
/// Finds a way; `cn_found` gives it. Returns how many places it has. `whole`: whether it gets there.
#[no_mangle]
pub unsafe extern "C" fn cn_find(ways: *mut Ways, size: u32, from: *const f32, to: *const f32, whole: *mut bool) -> usize {
    let route = (*ways).paths.find(size, read(from), read(to));
    *whole = route.as_ref().is_some_and(|route| route.whole);
    let found: Vec<V> = route.map(|route| route.points.iter().map(|point| point.at).collect()).unwrap_or_default();
    let count = found.len();
    (*ways).found = found;
    count
}
#[no_mangle]
pub unsafe extern "C" fn cn_found(ways: *const Ways, i: usize, out: *mut f32) {
    write(out, (&(*ways).found)[i]);
}
#[no_mangle]
pub unsafe extern "C" fn cn_clear(ways: *mut Ways, size: u32, from: *const f32, to: *const f32) -> bool {
    (*ways).paths.map.size(size).is_some() && (*ways).paths.map.clear(size, read(from), read(to))
}
/// Returns the agent, or u32::MAX if there is no place near for it to be.
#[no_mangle]
pub unsafe extern "C" fn cn_add_agent(ways: *mut Ways, size: u32, at: *const f32, speed: f32) -> u32 {
    let ways = &mut *ways;
    ways.crowd.add(&mut ways.paths, size, read(at), speed).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cn_remove_agent(ways: *mut Ways, id: u32) {
    let ways = &mut *ways;
    ways.crowd.remove(&mut ways.paths, id);
}
#[no_mangle]
pub unsafe extern "C" fn cn_set_agent(ways: *mut Ways, id: u32, speed: f32, walker: u32) {
    if let Some(agent) = (*ways).crowd.agent_mut(id) {
        if speed >= 0.0 {
            agent.speed = speed;
        }
        if walker != u32::MAX {
            agent.walker = walker;
        }
    }
}
#[no_mangle]
pub unsafe extern "C" fn cn_go(ways: *mut Ways, ids: *const u32, count: usize, to: *const f32) {
    let ways = &mut *ways;
    if count > 0 {
        ways.crowd.go(&mut ways.paths, std::slice::from_raw_parts(ids, count), read(to));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cn_stop(ways: *mut Ways, id: u32) {
    let ways = &mut *ways;
    ways.crowd.stop(&mut ways.paths, id);
}
/// world: the physics whose walkers move, or null.
#[no_mangle]
pub unsafe extern "C" fn cn_step(ways: *mut Ways, world: *mut World, dt: f32) {
    let ways = &mut *ways;
    ways.crowd.step(&mut ways.paths, world.as_mut(), dt);
}
#[no_mangle]
pub unsafe extern "C" fn cn_budget(ways: *mut Ways, places: usize) {
    (*ways).crowd.budget = places.max(1);
}
/// out: at (3), velocity (3). Returns its state, or -1 if there is none. link: the one it is on, or u32::MAX.
#[no_mangle]
pub unsafe extern "C" fn cn_agent(ways: *const Ways, id: u32, out: *mut f32, link: *mut u32) -> i32 {
    let Some(agent) = (*ways).crowd.agent(id) else { return -1 };
    write(out, agent.at);
    write(out.add(3), agent.velocity);
    *link = agent.cross;
    match agent.state {
        State::Idle => 0,
        State::Thinking => 1,
        State::Going => 2,
        State::Queueing => 3,
        State::Crossing => 4,
        State::Arrived => 5,
        State::Lost => 6,
    }
}
#[no_mangle]
pub unsafe extern "C" fn cn_arrived(ways: *const Ways, out: *mut u32, most: usize) -> usize {
    let all = (*ways).crowd.arrived();
    all.iter().take(most).enumerate().for_each(|(i, id)| *out.add(i) = *id);
    all.len()
}
#[no_mangle]
pub unsafe extern "C" fn cn_count(ways: *const Ways) -> usize {
    (*ways).crowd.count()
}
#[no_mangle]
pub unsafe extern "C" fn cn_hash(ways: *const Ways) -> u64 {
    (*ways).crowd.hash()
}

/// u32::MAX is no link.
const _: () = assert!(NO_LINK == u32::MAX);
