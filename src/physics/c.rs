//! The same physics for C, for the engine's binding. Places are x y z, turns x y z w.
//! Every `World` pointer is one `cp_new` gave and `cp_free` has not taken.
use crate::physics::{joint::Kind, land::Land, math::{v, Turn, V}, touch::Shape, water::{Sea, Waves}, World};

unsafe fn read(p: *const f32) -> V {
    v(*p, *p.add(1), *p.add(2))
}
unsafe fn write(p: *mut f32, x: V) {
    *p = x.x;
    *p.add(1) = x.y;
    *p.add(2) = x.z;
}

fn shaped(size: V) -> Shape {
    if size.y > 0.0 { Shape::Box(size) } else if size.z > 0.0 { Shape::Capsule(size.x, size.z) } else { Shape::Sphere(size.x) }
}

#[no_mangle]
pub extern "C" fn cp_new() -> *mut World {
    Box::into_raw(Box::new(World::new(v(0.0, -9.8, 0.0))))
}
#[no_mangle]
pub unsafe extern "C" fn cp_free(world: *mut World) {
    drop(Box::from_raw(world));
}
#[no_mangle]
pub unsafe extern "C" fn cp_gravity(world: *mut World, gravity: *const f32) {
    (*world).gravity = read(gravity);
}
/// size: half sizes of a box; or the radius, 0 and half the straight length of a capsule, or 0 for a sphere.
#[no_mangle]
pub unsafe extern "C" fn cp_add(world: *mut World, size: *const f32, at: *const f32, turn: *const f32, mass: f32) -> u32 {
    (*world).add(shaped(read(size)), read(at), Turn { v: read(turn), w: *turn.add(3) }, mass)
}
#[no_mangle]
pub unsafe extern "C" fn cp_remove(world: *mut World, id: u32) {
    (*world).remove(id);
}
#[no_mangle]
pub unsafe extern "C" fn cp_surface(world: *mut World, id: u32, friction: f32, bounce: f32) {
    if let Some(mut body) = (*world).change(id) {
        body.friction = friction;
        body.bounce = bounce;
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_step(world: *mut World, dt: f32) {
    (*world).step(dt);
}
/// out: at (3), turn (4), velocity (3), spin (3).
#[no_mangle]
pub unsafe extern "C" fn cp_get(world: *const World, id: u32, out: *mut f32) -> bool {
    let Some(body) = (*world).body(id) else { return false };
    write(out, body.at);
    write(out.add(3), body.turn.v);
    *out.add(6) = body.turn.w;
    write(out.add(7), body.velocity);
    write(out.add(10), body.spin);
    true
}
#[no_mangle]
pub unsafe extern "C" fn cp_set_motion(world: *mut World, id: u32, velocity: *const f32, spin: *const f32) {
    if let Some(mut body) = (*world).change(id) {
        body.velocity = read(velocity);
        body.spin = read(spin);
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_place(world: *mut World, id: u32, at: *const f32, turn: *const f32) {
    if let Some(mut body) = (*world).change(id) {
        body.at = read(at);
        body.turn = Turn { v: read(turn), w: *turn.add(3) }.unit();
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_push(world: *mut World, id: u32, push: *const f32, at: *const f32) {
    (*world).push(id, read(push), read(at));
}
/// out: at (3), normal (3). Returns the body, or u32::MAX for none.
#[no_mangle]
pub unsafe extern "C" fn cp_ray(world: *const World, from: *const f32, to: *const f32, out: *mut f32) -> u32 {
    (*world).ray(read(from), read(to)).map_or(u32::MAX, |hit| {
        write(out, hit.at);
        write(out.add(3), hit.normal);
        hit.body
    })
}
#[no_mangle]
pub unsafe extern "C" fn cp_began(world: *const World, pairs: *mut u32, most: usize) -> usize {
    let world = &*world;
    for (i, (a, b)) in world.began().iter().take(most).enumerate() {
        *pairs.add(i * 2) = *a;
        *pairs.add(i * 2 + 1) = *b;
    }
    world.began().len()
}
#[no_mangle]
pub unsafe extern "C" fn cp_count(world: *const World) -> usize {
    (*world).count()
}
#[no_mangle]
pub unsafe extern "C" fn cp_awake(world: *const World) -> usize {
    (*world).awake()
}
#[no_mangle]
pub unsafe extern "C" fn cp_hash(world: *const World) -> u64 {
    (*world).hash()
}
/// Returns the body, or u32::MAX if the grid is no ground.
#[no_mangle]
pub unsafe extern "C" fn cp_add_land(world: *mut World, heights: *const f32, wide: usize, deep: usize, cell: f32, at: *const f32) -> u32 {
    let heights = std::slice::from_raw_parts(heights, wide * deep).to_vec();
    Land::new(wide, deep, cell, heights).map_or(u32::MAX, |land| (*world).add_land(land, read(at)))
}
/// Lets walkers fall off a land's edge.
#[no_mangle]
pub unsafe extern "C" fn cp_open(world: *mut World, land: u32) {
    (*world).open(land);
}
#[no_mangle]
pub unsafe extern "C" fn cp_add_walker(world: *mut World, radius: f32, height: f32, at: *const f32, mass: f32) -> u32 {
    (*world).add_walker(radius, height, read(at), mass)
}
#[no_mangle]
pub unsafe extern "C" fn cp_walk(world: *mut World, id: u32, speed: *const f32, jump: f32) {
    (*world).walk(id, read(speed), jump);
}
#[no_mangle]
pub unsafe extern "C" fn cp_on_floor(world: *const World, id: u32) -> bool {
    (*world).standing(id)
}
#[no_mangle]
pub unsafe extern "C" fn cp_meets(world: *mut World, id: u32, kind: u32, meets: u32, ghost: bool) {
    if let Some(mut body) = (*world).change(id) {
        (body.kind, body.meets, body.ghost) = (kind, meets, ghost);
    }
}
/// kind: 0 ball, 1 hinge, 2 weld, 3 rope, 4 rod. Returns the joint, or u32::MAX.
#[no_mangle]
pub unsafe extern "C" fn cp_tie(world: *mut World, kind: u32, a: u32, b: u32, at_a: *const f32, at_b: *const f32, axis: *const f32, length: f32) -> u32 {
    let kind = match kind {
        0 => Kind::Ball,
        1 => Kind::Hinge,
        2 => Kind::Weld,
        3 => Kind::Rope(length),
        _ => Kind::Rod(length),
    };
    (*world).tie(kind, a, b, read(at_a), read(at_b), read(axis)).unwrap_or(u32::MAX)
}
#[no_mangle]
pub unsafe extern "C" fn cp_untie(world: *mut World, joint: u32) {
    (*world).untie(joint);
}
#[no_mangle]
pub unsafe extern "C" fn cp_motor(world: *mut World, joint: u32, speed: f32, twist: f32) {
    if let Some(joint) = (*world).joint(joint) {
        (joint.motor_speed, joint.motor_twist) = (speed, twist);
    }
}
/// A lump round these points (x y z each), 44 at the most; a flat one becomes a thin box. Returns the body, or u32::MAX if a point is no number.
#[no_mangle]
pub unsafe extern "C" fn cp_add_hull(world: *mut World, points: *const [f32; 3], count: usize, at: *const f32, turn: *const f32, mass: f32) -> u32 {
    let points = if count > 0 { std::slice::from_raw_parts(points, count) } else { &[] };
    (*world).add_hull(points, read(at), Turn { v: read(turn), w: *turn.add(3) }, mass).unwrap_or(u32::MAX)
}
/// A surface that never moves: three corners a triangle, going round to the left as seen from outside. Returns the body, or u32::MAX if it is none.
#[no_mangle]
pub unsafe extern "C" fn cp_add_mesh(world: *mut World, points: *const [f32; 3], count: usize, corners: *const u32, corner_count: usize, at: *const f32, turn: *const f32) -> u32 {
    if count == 0 || corner_count == 0 {
        return u32::MAX;
    }
    let (points, corners) = (std::slice::from_raw_parts(points, count), std::slice::from_raw_parts(corners, corner_count));
    (*world).add_mesh(points, corners, read(at), Turn { v: read(turn), w: *turn.add(3) }).unwrap_or(u32::MAX)
}
/// Another surface for the body of a mesh, in the same place; what lies on it wakes. False, and nothing changes, if it is none.
/// For one all gone, remove the body.
#[no_mangle]
pub unsafe extern "C" fn cp_set_mesh(world: *mut World, id: u32, points: *const [f32; 3], count: usize, corners: *const u32, corner_count: usize) -> bool {
    count > 0 && corner_count > 0 && (*world).set_mesh(id, std::slice::from_raw_parts(points, count), std::slice::from_raw_parts(corners, corner_count))
}
/// Whether it stops at moving things too, however fast it is.
#[no_mangle]
pub unsafe extern "C" fn cp_fast(world: *mut World, id: u32, fast: bool) {
    (*world).set_fast(id, fast);
}
/// The first body in the way of a shape (its size as in cp_add) from one place to another, but for what it is in already.
/// out: where they touch (3), normal (3), and what part of the way it gets. Returns the body, or u32::MAX for none.
#[no_mangle]
pub unsafe extern "C" fn cp_sweep(world: *const World, size: *const f32, from: *const f32, turn: *const f32, to: *const f32, out: *mut f32) -> u32 {
    (*world).sweep(shaped(read(size)), read(from), Turn { v: read(turn), w: *turn.add(3) }, read(to)).map_or(u32::MAX, |hit| {
        write(out, hit.at);
        write(out.add(3), hit.normal);
        *out.add(6) = hit.part;
        hit.body
    })
}
/// Everything in the world as bytes, which last until the next save.
#[no_mangle]
pub unsafe extern "C" fn cp_save(world: *mut World, size: *mut usize) -> *const u8 {
    let world = &mut *world;
    let saved = world.save();
    *size = saved.len();
    saved.as_ptr()
}
/// The bytes of the last save, for who cannot read another's memory: up to `most` of them to `out`. Returns how many there are.
#[no_mangle]
pub unsafe extern "C" fn cp_saved(world: *const World, out: *mut u8, most: usize) -> usize {
    let saved = (*world).saved();
    std::ptr::copy_nonoverlapping(saved.as_ptr(), out, saved.len().min(most));
    saved.len()
}
/// Saves, for cp_saved; returns how many bytes.
#[no_mangle]
pub unsafe extern "C" fn cp_keep(world: *mut World) -> usize {
    (*world).save().len()
}
/// Puts it back. False, and nothing changes, if the bytes are from another build or no save.
#[no_mangle]
pub unsafe extern "C" fn cp_load(world: *mut World, bytes: *const u8, size: usize) -> bool {
    let world = &mut *world;
    size > 0 && world.load(std::slice::from_raw_parts(bytes, size))
}
/// The sea: its level, how high its highest wave goes, how many units make a metre, and what its waves count their places from (x, z).
#[no_mangle]
pub unsafe extern "C" fn cp_sea(world: *mut World, level: f32, high: f32, metre: f32, x: f32, z: f32) {
    if (level + high + metre + x + z).is_finite() {
        (*world).set_sea(Some(Sea { level, high: high.max(0.0), metre, x, z }));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_no_sea(world: *mut World) {
    (*world).set_sea(None);
}
/// The seconds its waves have gone on.
#[no_mangle]
pub unsafe extern "C" fn cp_sea_time(world: *const World) -> f64 {
    (*world).water.time
}
/// A wave's top above the sea's level. much: 0 to 1, less where it is shallow.
#[no_mangle]
pub extern "C" fn cp_wave(x: f32, z: f32, time: f64, high: f32, metre: f32, much: f32) -> f32 {
    Waves::new(time, high, metre).at(x, z, much).0
}
/// Six waves: which way they go (degrees), length, height and sharpness.
#[cfg(not(target_family = "wasm"))]
#[no_mangle]
pub extern "C" fn cp_waves() -> *const [f32; 4] {
    crate::physics::water::BANDS.as_ptr()
}
/// So many cubic metres of water at a place on ground; below 0 takes it away. False if there is no ground.
#[no_mangle]
pub unsafe extern "C" fn cp_pour(world: *mut World, at: *const f32, amount: f32) -> bool {
    (*world).pour(read(at), amount)
}
/// Fills the hollow at a place, as high as the place.
#[no_mangle]
pub unsafe extern "C" fn cp_fill(world: *mut World, at: *const f32) -> bool {
    (*world).fill(read(at))
}
#[no_mangle]
pub unsafe extern "C" fn cp_rain(world: *mut World, deep: f32) {
    if deep.is_finite() {
        (*world).rain(deep);
    }
}
/// Other heights for ground, as many.
#[no_mangle]
pub unsafe extern "C" fn cp_set_land(world: *mut World, id: u32, heights: *const f32, count: usize) -> bool {
    (*world).set_land(id, std::slice::from_raw_parts(heights, count).to_vec())
}
/// out: the water's top, how deep it is, and how fast it goes (3). False where it is dry.
#[no_mangle]
pub unsafe extern "C" fn cp_water(world: *const World, x: f32, z: f32, out: *mut f32) -> bool {
    let Some((top, depth, speed)) = (*world).water_at(x, z) else { return false };
    *out = top;
    *out.add(1) = depth;
    write(out.add(2), speed);
    true
}
/// How much of a body is under water, 0 to 1.
#[no_mangle]
pub unsafe extern "C" fn cp_wet(world: *const World, id: u32) -> f32 {
    (*world).body(id).map_or(0.0, |body| body.wet())
}
/// Drives a body in water as a boat, once a step: gas and steer from -1 to 1.
#[no_mangle]
pub unsafe extern "C" fn cp_sail(world: *mut World, id: u32, gas: f32, steer: f32, speed: f32) {
    (*world).sail(id, gas, steer, speed);
}
/// Ground for water alone, for land that can be dug, whose own bodies (cp_flow_past) do not hold it back.
#[no_mangle]
pub unsafe extern "C" fn cp_add_flow(world: *mut World, heights: *const f32, wide: usize, deep: usize, cell: f32, at: *const f32) {
    if let Some(land) = Land::new(wide, deep, cell, std::slice::from_raw_parts(heights, wide * deep).to_vec()) {
        (*world).add_flow(&land, read(at));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cp_flow_past(world: *mut World, id: u32) {
    (*world).water.passed.push(id);
}
#[no_mangle]
pub unsafe extern "C" fn cp_flow_dig(world: *mut World, at: *const f32, radius: f32, fill: bool) {
    let at = read(at);
    (*world).water.flows.iter_mut().filter(|flow| flow.body == u32::MAX).for_each(|flow| flow.dig(at, radius, fill));
}
#[no_mangle]
pub unsafe extern "C" fn cp_flows(world: *const World) -> usize {
    (*world).water.flows.len()
}
/// out: cells along x and z, how wide one is, where the first's middle is (x, z). Returns whether its water moves.
#[no_mangle]
pub unsafe extern "C" fn cp_flow_size(world: *const World, which: usize, out: *mut f32) -> bool {
    let world = &*world;
    let flow = &world.water.flows[which];
    [flow.wide as f32, flow.deep as f32, flow.cell, flow.x, flow.z].into_iter().enumerate().for_each(|(i, x)| *out.add(i) = x);
    flow.moving()
}
/// What is drawn of it: water.rs's `Flow::read`.
#[no_mangle]
pub unsafe extern "C" fn cp_flow_read(world: *const World, which: usize, out: *mut f32, tiles: *mut u8) {
    let world = &*world;
    let flow = &world.water.flows[which];
    let count = flow.wide.div_ceil(16) * flow.deep.div_ceil(16);
    flow.read(world.water.sea.map(|sea| sea.level), std::slice::from_raw_parts_mut(out, flow.wide * flow.deep * 4), std::slice::from_raw_parts_mut(tiles, count));
}
/// out: seven numbers for each thing at the water's top: where, how fast, and how wide it is. Returns how many there are.
#[no_mangle]
pub unsafe extern "C" fn cp_floating(world: *const World, out: *mut f32, most: usize) -> usize {
    let world = &*world;
    let floating = &world.water.floating;
    for (i, (at, velocity, wide)) in floating.iter().take(most).enumerate() {
        write(out.add(i * 7), *at);
        write(out.add(i * 7 + 3), *velocity);
        *out.add(i * 7 + 6) = *wide;
    }
    floating.len()
}
/// out: four numbers for each thing that fell in during the last step: where, and how hard. Returns how many there are.
#[no_mangle]
pub unsafe extern "C" fn cp_splashes(world: *const World, out: *mut f32, most: usize) -> usize {
    let world = &*world;
    let splashes = &world.water.splashes;
    for (i, (at, hard)) in splashes.iter().take(most).enumerate() {
        write(out.add(i * 4), *at);
        *out.add(i * 4 + 3) = *hard;
    }
    splashes.len()
}
/// Threads for every world's steps: `enqueue` starts a task and returns what `finish` waits for.
#[cfg(not(target_family = "wasm"))]
#[no_mangle]
pub extern "C" fn cp_pool(enqueue: crate::physics::box3d::Enqueue, finish: crate::physics::box3d::Finish) {
    crate::physics::box3d::set_pool(enqueue, finish);
}
