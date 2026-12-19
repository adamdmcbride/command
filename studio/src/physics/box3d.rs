//! Box3D's calls (box3d.c), and the threads its tasks run on.
use crate::physics::math::{v, Turn, V};
use std::cell::Cell;
use std::ffi::c_void;
use std::sync::{Mutex, OnceLock};

pub const SPHERE: u32 = 0;
pub const BOX: u32 = 1;
pub const CAPSULE: u32 = 2;
pub const LAND: u32 = 3;
pub const HULL: u32 = 4;
pub const MESH: u32 = 5;

pub type V3 = [f32; 3];
pub fn v3(x: V) -> V3 {
    [x.x, x.y, x.z]
}
pub fn of(x: V3) -> V {
    v(x[0], x[1], x[2])
}
pub fn v4(turn: Turn) -> [f32; 4] {
    [turn.v.x, turn.v.y, turn.v.z, turn.w]
}

/// A body to be. See box3d.c.
#[repr(C)]
pub struct Made {
    pub shape: u32,
    pub size: V3,
    pub mass: f32,
    pub friction: f32,
    pub bounce: f32,
    pub kind: u32,
    pub meets: u32,
    pub ghost: u32,
    pub upright: u32,
    pub points: *const V3,
    pub heights: *const f32,
    pub corners: *const u32,
    pub count: u32,
    pub triangles: u32,
    pub wide: u32,
    pub deep: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Moved {
    pub body: u32,
    pub asleep: u32,
    pub at: V3,
    pub turn: [f32; 4],
    pub velocity: V3,
    pub spin: V3,
}

#[repr(C)]
pub struct Seen {
    pub at: V3,
    pub normal: V3,
    pub part: f32,
    pub body: u32,
}
impl Seen {
    pub const NOTHING: Seen = Seen { at: [0.0; 3], normal: [0.0; 3], part: 0.0, body: u32::MAX };
}

pub type Task = extern "C" fn(*mut c_void);
pub type Enqueue = extern "C" fn(Task, *mut c_void) -> *mut c_void;
pub type Finish = extern "C" fn(*mut c_void);
type BoxEnqueue = extern "C" fn(Task, *mut c_void, *mut c_void, u32) -> *mut c_void;
type BoxFinish = extern "C" fn(*mut c_void, *mut c_void);

extern "C" {
    fn pb_new(workers: u32, enqueue: Option<BoxEnqueue>, finish: Option<BoxFinish>) -> u32;
    fn pb_free(world: u32);
    pub fn pb_gravity(world: u32, gravity: &V3);
    pub fn pb_workers(world: u32, count: u32);
    fn pb_step(world: u32, seconds: f32, substeps: u32);
    pub fn pb_add(world: u32, made: &Made, at: &V3, turn: &[f32; 4], keep: &mut *mut c_void) -> u64;
    pub fn pb_add_flat(world: u32, made: &Made, at: &V3, turn: &[f32; 4], middle: &V3, axes: &[V3; 3]) -> u64;
    pub fn pb_set_mesh(world: u32, body: u64, made: &Made, keep: &mut *mut c_void) -> bool;
    pub fn pb_unkeep(shape: u32, kept: *mut c_void);
    pub fn pb_wake(body: u64);
    pub fn pb_remove(body: u64);
    pub fn pb_place(body: u64, at: &V3, turn: &[f32; 4]);
    pub fn pb_moves(body: u64);
    pub fn pb_motion(body: u64, velocity: &V3, spin: &V3);
    pub fn pb_read_motion(body: u64, velocity: &mut V3, spin: &mut V3);
    pub fn pb_push(body: u64, push: &V3, at: &V3);
    pub fn pb_force(body: u64, force: &V3, twist: &V3);
    pub fn pb_bounds(body: u64, low: &mut V3, high: &mut V3);
    pub fn pb_hull(body: u64, out: &mut [f32; 10]);
    pub fn pb_over(body: u64, from: &V3, far: f32, low: &mut f32, high: &mut f32) -> bool;
    pub fn pb_fast(body: u64, fast: bool);
    pub fn pb_surface(body: u64, friction: f32, bounce: f32);
    pub fn pb_meets(body: u64, kind: u32, meets: u32, ghost: bool);
    pub fn pb_moved(world: u32, out: *mut Moved, most: usize) -> usize;
    pub fn pb_began(world: u32, pairs: *mut [u32; 2], most: usize) -> usize;
    pub fn pb_met(world: u32, ghost: u64, out: *mut u32, most: usize) -> usize;
    pub fn pb_faces(body: u64, out: *mut V3, most: usize) -> usize;
    pub fn pb_floor(body: u64, least: f32, up: &mut V3, on: &mut u32) -> bool;
    pub fn pb_ray(world: u32, from: &V3, way: &V3, grounds: bool, seen: &mut Seen);
    pub fn pb_sweep(world: u32, shape: u32, size: &V3, from: &V3, turn: &[f32; 4], way: &V3, seen: &mut Seen);
    pub fn pb_near(world: u32, low: &V3, high: &V3, out: *mut u32, most: usize) -> usize;
    pub fn pb_planes(body: u64, out: *mut [f32; 4], most: usize) -> usize;
    pub fn pb_triangles(body: u64, low: &V3, high: &V3, out: *mut V3, most: usize) -> usize;
    #[allow(clippy::too_many_arguments)]
    pub fn pb_tie(world: u32, kind: u32, a: u64, b: u64, at_a: &V3, at_b: &V3, axis: &V3, length: f32) -> u64;
    pub fn pb_untie(joint: u64);
    pub fn pb_motor(joint: u64, speed: f32, twist: f32);
    pub fn pb_save(world: u32, data: &mut *const u8, size: &mut usize, here: bool) -> *mut c_void;
    pub fn pb_drop(saved: *mut c_void);
    pub fn pb_load(world: u32, data: *const u8, size: usize, here: bool) -> *mut c_void;
    pub fn pb_drop_slots(slots: *mut c_void);
}

/// All that a call fills of a list; `first`: room to begin with.
pub fn list<T: Copy>(first: usize, fill: impl Fn(*mut T, usize) -> usize) -> Vec<T> {
    let mut out: Vec<T> = Vec::with_capacity(first);
    loop {
        let count = fill(out.as_mut_ptr(), out.capacity());
        if count <= out.capacity() {
            // Safe: it has written that many.
            unsafe { out.set_len(count) };
            return out;
        }
        out.reserve(count);
    }
}

// One thread at a time makes and frees worlds.
static WORLDS: Mutex<()> = Mutex::new(());
pub fn make() -> u32 {
    let _one = WORLDS.lock();
    let threads = !cfg!(target_family = "wasm");
    // Safe: the calls last as long as the program.
    let world = unsafe { pb_new(1, threads.then_some(enqueue as BoxEnqueue), threads.then_some(finish as BoxFinish)) };
    assert!(world != 0, "there is no room for more worlds of physics: 128 at once");
    world
}
pub fn free(world: u32) {
    let _one = WORLDS.lock();
    // Safe: World frees its own, once.
    unsafe { pb_free(world) };
}

static POOL: OnceLock<(Enqueue, Finish)> = OnceLock::new();
thread_local! {
    static ALONE: Cell<bool> = const { Cell::new(true) };
}
/// The game's threads, for every world; without them a world has some of its own while it steps.
#[cfg(not(target_family = "wasm"))]
pub fn set_pool(enqueue: Enqueue, finish: Finish) {
    let _ = POOL.set((enqueue, finish));
}
pub fn step(world: u32, seconds: f32, substeps: u32, alone: bool) {
    ALONE.set(alone);
    unsafe { pb_step(world, seconds, substeps) };
}
extern "C" fn enqueue(task: Task, with: *mut c_void, _: *mut c_void, _: u32) -> *mut c_void {
    if ALONE.get() {
        task(with);
        return std::ptr::null_mut();
    }
    if let Some((enqueue, _)) = POOL.get() {
        return enqueue(task, with);
    }
    let with = with as usize;
    Box::into_raw(Box::new(std::thread::spawn(move || task(with as *mut c_void)))).cast()
}
extern "C" fn finish(job: *mut c_void, _: *mut c_void) {
    if let Some((_, finish)) = POOL.get() {
        finish(job);
    } else {
        // Safe: it is what `enqueue` gave.
        let job: Box<std::thread::JoinHandle<()>> = unsafe { Box::from_raw(job.cast()) };
        let _ = job.join();
    }
}
