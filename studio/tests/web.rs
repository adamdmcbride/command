//! Plays scenes through the calls a web page makes, and writes every call and its answer to target/tmp/web.json, for web/same.mjs
//! to play again in a page's engine and compare, bit for bit.
use serde_json::{json, Value};
use std::ffi::{c_char, c_void, CStr};

type On = *mut c_void;
extern "C" {
    fn cp_new() -> On;
    fn cp_free(on: On);
    fn cp_add(on: On, size: *const f32, at: *const f32, turn: *const f32, mass: f32) -> u32;
    fn cp_remove(on: On, id: u32);
    fn cp_surface(on: On, id: u32, friction: f32, bounce: f32);
    fn cp_step(on: On, dt: f32);
    fn cp_get(on: On, id: u32, out: *mut u32) -> bool;
    fn cp_set_motion(on: On, id: u32, velocity: *const f32, spin: *const f32);
    fn cp_place(on: On, id: u32, at: *const f32, turn: *const f32);
    fn cp_push(on: On, id: u32, push: *const f32, at: *const f32);
    fn cp_ray(on: On, from: *const f32, to: *const f32, out: *mut u32) -> u32;
    fn cp_began(on: On, out: *mut u32, most: usize) -> usize;
    fn cp_awake(on: On) -> usize;
    fn cp_hash(on: On) -> u64;
    fn cp_add_land(on: On, heights: *const f32, wide: usize, deep: usize, cell: f32, at: *const f32) -> u32;
    fn cp_sea(on: On, level: f32, high: f32, metre: f32, x: f32, z: f32);
    fn cp_fill(on: On, at: *const f32) -> bool;
    fn cp_pour(on: On, at: *const f32, amount: f32) -> bool;
    fn cp_rain(on: On, deep: f32);
    fn cp_sail(on: On, id: u32, gas: f32, steer: f32, speed: f32);
    fn cp_wet(on: On, id: u32) -> f32;
    fn cp_water(on: On, x: f32, z: f32, out: *mut u32) -> bool;
    fn cp_add_walker(on: On, radius: f32, height: f32, at: *const f32, mass: f32) -> u32;
    fn cp_walk(on: On, id: u32, speed: *const f32, jump: f32);
    fn cp_on_floor(on: On, id: u32) -> bool;
    fn cp_meets(on: On, id: u32, kind: u32, meets: u32, ghost: bool);
    fn cp_tie(on: On, kind: u32, a: u32, b: u32, at_a: *const f32, at_b: *const f32, axis: *const f32, length: f32) -> u32;
    fn cp_untie(on: On, joint: u32);
    fn cp_motor(on: On, joint: u32, speed: f32, twist: f32);
    fn cp_add_hull(on: On, points: *const f32, count: usize, at: *const f32, turn: *const f32, mass: f32) -> u32;
    fn cp_add_mesh(on: On, points: *const f32, count: usize, corners: *const u32, corner_count: usize, at: *const f32, turn: *const f32) -> u32;
    fn cp_fast(on: On, id: u32, fast: bool);
    fn cp_sweep(on: On, size: *const f32, from: *const f32, turn: *const f32, to: *const f32, out: *mut u32) -> u32;
    fn cp_wind(on: On, weather: bool, wind: *const f32);
    fn cp_add_cloth(on: On, points: *const f32, count: usize, corners: *const u32, corner_count: usize, weight: f32, stiff: f32) -> u32;
    fn cp_add_jelly(on: On, points: *const f32, count: usize, corners: *const u32, corner_count: usize, mass: f32, firm: f32) -> u32;
    fn cp_add_line(on: On, from: *const f32, to: *const f32, length: f32, radius: f32, stiff: f32, a: u32, b: u32) -> u32;
    fn cp_soft_pin(on: On, id: u32, at: *const f32, radius: f32, body: u32, frame: *const f32) -> u32;
    fn cp_soft_tear(on: On, id: u32, times: f32);
    fn cp_soft_cut(on: On, id: u32, part: f32);
    fn cp_soft_count(on: On, id: u32) -> usize;
    fn cp_soft_read(on: On, id: u32, out: *mut u32);
    fn ca_new() -> On;
    fn ca_free(on: On);
    fn ca_set(on: On, threads: usize, near: f32);
    fn ca_person(on: On, height: f32) -> bool;
    fn ca_moves(on: On, walk: f32, run: f32) -> bool;
    fn ca_clip(on: On, name: *const c_char, places: *const f32, frames: usize, seconds: f32, loops: bool, root: i32) -> bool;
    fn ca_bones(on: On) -> usize;
    fn ca_weights(on: On, points: *const f32, count: usize, out: *mut u32, weights: *mut u32);
    fn ca_states(on: On, text: *const c_char) -> bool;
    fn ca_wrong(on: On) -> *const c_char;
    fn ca_add(on: On, at: *const f32, facing: *const f32) -> u32;
    fn ca_remove(on: On, id: u32);
    fn ca_walker(on: On, id: u32, body: u32);
    fn ca_drive(on: On, id: u32, at: *const f32, velocity: *const f32, floor: bool);
    fn ca_rooted(on: On, id: u32, on: bool);
    fn ca_aim(on: On, id: u32, what: u32, at: *const f32);
    fn ca_update(on: On, dt: f32, eye: *const f32, world: On);
    fn ca_place(on: On, id: u32, out: *mut u32) -> bool;
    fn ca_skin(on: On, id: u32, out: *mut u32);
    fn ca_state(on: On, id: u32) -> *const c_char;
    fn ca_trace(on: On, id: u32) -> *const c_char;
    fn ca_took(on: On, id: u32) -> *const c_char;
    fn ca_hash(on: On) -> u64;
    fn cl_new(wide: f32, deep: f32, cell: f32) -> On;
    fn cl_free(on: On);
    fn cl_shape(on: On, what: u32, a: f32, b: f32, seed: u32);
    fn cl_touch(on: On, what: u32, x: f32, z: f32, radius: f32, by: f32) -> f32;
    fn cl_path(on: On, path: *const f32, count: usize, width: f32, depth: f32, paint: i32);
    fn cl_paint_where(on: On, kind: u32, slope: *const f32, height: *const f32);
    fn cl_read(on: On, heights: *mut u32, normals: *mut u32, kinds: *mut u32);
    fn cl_scatter(on: On, count: usize, apart: f32, paint: i32, steepest: f32, height: *const f32, seed: u32, out: *mut u32) -> usize;
    fn ci_new() -> On;
    fn ci_free(on: On);
    fn ci_read(on: On, from: *const c_char, count: usize, len: *mut usize) -> *const u8;
    fn ci_add(on: On, tree: *const c_char, tree_len: usize, kind: *const c_char, kind_len: usize, at: *const f32) -> u32;
    fn ci_place(on: On, id: u32, at: *const f32, facing: *const f32);
    fn ci_senses(on: On, id: u32, sight: f32, cos: f32, hearing: f32, kinds: *const c_char, len: usize);
    fn ci_set(on: On, id: u32, fact: *const c_char, fact_len: usize, kind: u32, number: f64, place: *const f32, words: *const c_char, len: usize);
    fn ci_noise(on: On, at: *const f32, far: f32, kind: *const c_char, len: usize, by: u32);
    fn ci_think(on: On, dt: f32, world: On, ways: On);
    fn ci_finish(on: On, id: u32, worked: bool);
    fn ci_why(on: On, id: u32, len: *mut usize) -> *const u8;
    fn ci_trace(on: On, id: u32, len: *mut usize) -> *const u8;
    fn cs_new() -> On;
    fn cs_free(on: On);
    fn cs_ready(on: On, name: *const c_char, many: usize, seed: u32) -> bool;
    fn cs_tune(on: On, voice: *const c_char, many: usize, tune: *const c_char, long: usize, beat: f64) -> u32;
    fn cs_do(on: On, kind: u32, x: f64, y: f64) -> bool;
    fn cs_make(on: On, again: f64) -> usize;
    fn cs_read(on: On, out: *mut u32);
    fn cn_new(at: *const f32, wide: usize, deep: usize, cell: f32, layers: usize) -> On;
    fn cn_free(on: On);
    fn cn_add_size(on: On, radius: f32, height: f32, slope: f32, step: f32) -> u32;
    fn cn_add_world(on: On, world: On);
    fn cn_add_box(on: On, half: *const f32, at: *const f32, turn: *const f32) -> u32;
    fn cn_remove(on: On, solid: u32);
    fn cn_set_cost(on: On, low: *const f32, high: *const f32, cost: u32);
    fn cn_add_link(on: On, from: *const f32, to: *const f32, both: bool, kind: u32) -> u32;
    fn cn_add_agent(on: On, size: u32, at: *const f32, speed: f32) -> u32;
    fn cn_remove_agent(on: On, id: u32);
    fn cn_set_agent(on: On, id: u32, speed: f32, walker: u32);
    fn cn_find(on: On, size: u32, from: *const f32, to: *const f32, whole: *mut u32) -> usize;
    fn cn_found(on: On, i: usize, out: *mut u32);
    fn cn_go(on: On, ids: *const u32, count: usize, to: *const f32);
    fn cn_stop(on: On, id: u32);
    fn cn_step(on: On, world: On, dt: f32);
    fn cn_agent(on: On, id: u32, out: *mut u32, link: *mut u32) -> i32;
    fn cn_arrived(on: On, out: *mut u32, most: usize) -> usize;
    fn cn_hash(on: On) -> u64;
    fn cm_new() -> On;
    fn cm_free(on: On);
    fn cm_shape(on: On, kind: u32, a: f32, b: f32, c: f32, d: f32);
    fn cm_prism(on: On, outline: *const f32, count: usize, height: f32);
    fn cm_lathe(on: On, outline: *const f32, count: usize, sides: u32);
    fn cm_pipe(on: On, path: *const f32, count: usize, sides: u32);
    fn cm_paint(on: On, paint: u32);
    fn cm_do(on: On, kind: u32, x: f32, y: f32, z: f32, w: f32);
    fn cm_pull(on: On, way: *const f32, far: f32, size: f32);
    fn cm_repeat(on: On, count: u32, step: *const f32, axis: *const f32, angle: f32);
    fn cm_join(on: On, how: u32);
    fn cm_draw(on: On) -> usize;
    fn cm_drawn(on: On, i: usize, out: *mut u32);
    fn cm_read(on: On, i: usize, points: *mut u32, normals: *mut u32, uvs: *mut u32, corners: *mut u32);
}

/// What is handed over, and how it is written down: a number as its bits, a list of numbers as a list of bits.
trait Give {
    type C;
    fn note(&self) -> Value;
    fn give(&self) -> Self::C;
}
macro_rules! plain {
    ($($t:ty),*) => { $(impl Give for $t {
        type C = $t;
        fn note(&self) -> Value { json!(self) }
        fn give(&self) -> $t { *self }
    })* };
}
plain!(u32, i32, f64, usize, bool);
impl Give for &CStr {
    type C = *const c_char;
    fn note(&self) -> Value {
        json!({ "words": self.to_str().unwrap() })
    }
    fn give(&self) -> *const c_char {
        self.as_ptr()
    }
}
/// The scene's physics, or none.
#[derive(Clone, Copy)]
struct World(On);
impl Give for World {
    type C = On;
    fn note(&self) -> Value {
        if self.0.is_null() { json!(0) } else { json!({ "on": "cp" }) }
    }
    fn give(&self) -> On {
        self.0
    }
}
impl Give for Vec<u32> {
    type C = *const u32;
    fn note(&self) -> Value {
        json!(self)
    }
    fn give(&self) -> *const u32 {
        self.as_ptr()
    }
}
impl Give for f32 {
    type C = f32;
    fn note(&self) -> Value {
        json!({ "float": self.to_bits() })
    }
    fn give(&self) -> f32 {
        *self
    }
}
impl<const N: usize> Give for [f32; N] {
    type C = *const f32;
    fn note(&self) -> Value {
        json!(self.iter().map(|x| x.to_bits()).collect::<Vec<_>>())
    }
    fn give(&self) -> *const f32 {
        self.as_ptr()
    }
}
impl Give for Vec<f32> {
    type C = *const f32;
    fn note(&self) -> Value {
        json!(self.iter().map(|x| x.to_bits()).collect::<Vec<_>>())
    }
    fn give(&self) -> *const f32 {
        self.as_ptr()
    }
}

trait Answer {
    fn note(&self) -> Value;
}
impl Answer for () {
    fn note(&self) -> Value {
        Value::Null
    }
}
impl Answer for u32 {
    fn note(&self) -> Value {
        json!(self)
    }
}
impl Answer for i32 {
    fn note(&self) -> Value {
        json!(*self as u32)
    }
}
impl Answer for *const c_char {
    fn note(&self) -> Value {
        if self.is_null() { json!(0) } else { json!({ "words": unsafe { CStr::from_ptr(*self) }.to_str().unwrap() }) }
    }
}
impl Answer for f32 {
    fn note(&self) -> Value {
        json!({ "float": self.to_bits() })
    }
}
impl Answer for usize {
    fn note(&self) -> Value {
        json!(self)
    }
}
impl Answer for bool {
    fn note(&self) -> Value {
        json!(u32::from(*self))
    }
}
impl Answer for u64 {
    fn note(&self) -> Value {
        json!(self.to_string())
    }
}

/// What was made, by the first two letters of its calls.
struct Scene {
    ons: Vec<(&'static str, On)>,
    makes: Vec<Value>,
    calls: Vec<Value>,
}

/// Makes a call and notes it with its answer. Arguments are worked out twice: no dice in them.
macro_rules! call {
    ($scene:expr, $name:ident ( $($arg:expr),* )) => {{
        let answer = unsafe { $name($scene.on(stringify!($name)), $(Give::give(&($arg))),*) };
        $scene.calls.push(json!([stringify!($name), [$(Give::note(&($arg))),*], Answer::note(&answer)]));
        answer
    }};
}
/// The same for a call that also writes so many numbers.
macro_rules! look {
    ($scene:expr, $name:ident ( $($arg:expr),* ), $count:expr) => {{
        let mut out = vec![0_u32; $count];
        let answer = unsafe { $name($scene.on(stringify!($name)), $(Give::give(&($arg)),)* out.as_mut_ptr()) };
        $scene.calls.push(json!([stringify!($name), [$(Give::note(&($arg))),*], Answer::note(&answer), out]));
        out
    }};
}

impl Scene {
    fn new() -> Scene {
        Scene { ons: vec![], makes: vec![], calls: vec![] }
    }
    fn world() -> Scene {
        Scene::new().with("cp_new", vec![], unsafe { cp_new() })
    }
    fn with(mut self, new: &'static str, given: Vec<Value>, on: On) -> Scene {
        self.ons.push((&new[..2], on));
        self.makes.push(json!([new, given]));
        self
    }
    fn on(&self, call: &str) -> On {
        self.ons.iter().find(|(kind, _)| call.starts_with(kind)).unwrap().1
    }
    fn physics(&self) -> World {
        World(self.on("cp"))
    }
    fn block(&mut self, size: [f32; 3], at: [f32; 3], mass: f32) -> u32 {
        call!(self, cp_add(size.map(|x| x * 0.5), at, [0.0_f32, 0.0, 0.0, 1.0], mass))
    }
    fn step(&mut self) {
        call!(self, cp_step(1.0_f32 / 60.0));
        call!(self, cp_hash());
    }
    /// Everything that can be asked.
    fn look(&mut self, bodies: u32) {
        call!(self, cp_awake());
        (0..bodies).for_each(|id| {
            look!(self, cp_get(id), 13);
        });
        look!(self, cp_ray([0.3_f32, 30.0, 0.2], [0.4_f32, -30.0, 0.1]), 6);
        look!(self, cp_ray([-30.0_f32, 1.1, 0.2], [30.0_f32, 0.9, -0.3]), 6);
        let mut began = vec![0_u32; 64];
        let count = unsafe { cp_began(self.on("cp"), began.as_mut_ptr(), 32) };
        self.calls.push(json!(["cp_began", [32], count, began]));
    }
    fn done(self, name: &str) -> Value {
        for (kind, on) in &self.ons {
            unsafe {
                match *kind {
                    "cp" => cp_free(*on),
                    "cm" => cm_free(*on),
                    "ca" => ca_free(*on),
                    "cl" => cl_free(*on),
                    "ci" => ci_free(*on),
                    "cs" => cs_free(*on),
                    _ => cn_free(*on),
                }
            }
        }
        json!({ "name": name, "makes": self.makes, "calls": self.calls })
    }
}

struct Dice(u32);
impl Dice {
    fn roll(&mut self, low: f32, high: f32) -> f32 {
        self.0 = self.0.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        low + (high - low) * ((self.0 >> 8) as f32 / 16_777_216.0)
    }
}

fn knockdown() -> Value {
    let mut s = Scene::world();
    s.block([40.0, 1.0, 40.0], [0.0, -0.5, 0.0], 0.0);
    for row in 0..5_u8 {
        for i in 0..5 - row {
            let x = (f32::from(i) - f32::from(4 - row) / 2.0) * 1.05;
            let id = s.block([1.0; 3], [x, 0.5 + f32::from(row), 0.0], 1.0);
            call!(s, cp_surface(id, 0.8_f32, 0.0_f32));
        }
    }
    let mut ball = None;
    for step in 0..700_u32 {
        if step % 120 == 10 && step < 600 {
            if let Some(ball) = ball {
                call!(s, cp_remove(ball));
            }
            let id = call!(s, cp_add([0.5_f32, 0.0, 0.0], [0.0_f32, 1.0, 9.0], [0.0_f32, 0.0, 0.0, 1.0], 4.0_f32));
            call!(s, cp_set_motion(id, [(step as f32 - 250.0) * 0.01, 3.3, -27.8], [0.0_f32; 3]));
            ball = Some(id);
        }
        s.step();
    }
    s.look(21);
    s.done("knockdown")
}

fn hills() -> Value {
    let mut s = Scene::world();
    let height = |x: f32, z: f32| {
        let ditch = (4.0 - x.abs()).clamp(0.0, 1.5) / 1.5;
        let hills = (x * 0.35).sin() * (z * 0.3).cos() * 0.8 * (x.abs() * 0.25 - 1.0).clamp(0.0, 1.0);
        hills + (-4.0 - hills) * ditch
    };
    let heights: Vec<f32> = (0..65 * 65_u16).map(|i| height(f32::from(i % 65) * 0.75 - 24.0, f32::from(i / 65) * 0.75 - 24.0)).collect();
    call!(s, cp_add_land(heights, 65_usize, 65_usize, 0.75_f32, [0.0_f32; 3]));
    let posts = [-4.3, 4.3].map(|x| s.block([0.4, 0.3, 2.6], [x, 0.0, 0.0], 0.0));
    let back = [0.0_f32, 0.0, 1.0];
    let mut last = posts[0];
    for i in 0..10_u8 {
        let x = -4.0 + (f32::from(i) + 0.5) * 0.8;
        let plank = s.block([0.76, 0.12, 2.4], [x, 0.05, 0.0], 20.0);
        call!(s, cp_tie(1_u32, last, plank, [x - 0.4, 0.05, 0.0], [x - 0.4, 0.05, 0.0], back, 0.0_f32));
        last = plank;
    }
    call!(s, cp_tie(1_u32, last, posts[1], [4.0_f32, 0.05, 0.0], [4.0_f32, 0.05, 0.0], back, 0.0_f32));
    let post = s.block([0.5, 4.0, 0.5], [9.0, 1.7, 4.0], 0.0);
    let sail = s.block([4.0, 0.4, 0.1], [9.0, 3.5, 3.5], 10.0);
    let cross = s.block([0.4, 4.0, 0.1], [9.0, 3.5, 3.4], 10.0);
    call!(s, cp_tie(2_u32, sail, cross, [9.0_f32, 3.5, 3.45], [9.0_f32, 3.5, 3.45], [0.0_f32; 3], 0.0_f32));
    let hinge = call!(s, cp_tie(1_u32, post, sail, [9.0_f32, 3.5, 3.5], [9.0_f32, 3.5, 3.5], back, 0.0_f32));
    call!(s, cp_motor(hinge, 1.5_f32, 400.0_f32));
    let hook = call!(s, cp_add([0.15_f32, 0.0, 0.0], [5.5_f32, 5.0, -2.0], [0.0_f32, 0.0, 0.0, 1.0], 0.0_f32));
    let weight = call!(s, cp_add([0.5_f32, 0.0, 0.0], [7.0_f32, 4.0, -2.0], [0.0_f32, 0.0, 0.0, 1.0], 5.0_f32));
    call!(s, cp_tie(3_u32, hook, weight, [5.5_f32, 5.0, -2.0], [7.0_f32, 4.0, -2.0], [0.0_f32; 3], 2.5_f32));
    for i in 0..24_u8 {
        s.block([0.6; 3], [8.0 + f32::from(i % 3) * 0.7, 3.0 + f32::from(i / 6) * 0.7, -5.0 - f32::from(i / 3 % 2) * 0.7], 2.0);
    }
    let hero = call!(s, cp_add_walker(0.35_f32, 1.7_f32, [-14.0, height(-14.0, 0.0) + 1.2, 0.0], 70.0_f32));
    for step in 0..900_u32 {
        let way = match step {
            60..=264 | 340..=600 => [4.0_f32, 0.0, 0.0],
            601..=700 => [1.0, 0.0, -3.0],
            _ => [0.0; 3],
        };
        call!(s, cp_walk(hero, way, if step % 130 == 20 { 5.0_f32 } else { 0.0 }));
        s.step();
        call!(s, cp_on_floor(hero));
    }
    s.look(hero + 1);
    s.done("hills")
}

/// A dam that goes, over land that goes down to a sea, with a boat, crates and a swimmer.
fn flood() -> Value {
    let mut s = Scene::world();
    let heights: Vec<f32> = (0..49 * 81_u16).map(|i| {
        let (x, z) = (f32::from(i % 49) - 24.0, f32::from(i / 49) - 40.0);
        (x * x * 0.03).min(9.0) + z * 0.12 + (x * 0.8).sin() * (z * 0.5).cos() * 0.3
    }).collect();
    call!(s, cp_add_land(heights, 49_usize, 81_usize, 1.0_f32, [0.0_f32; 3]));
    call!(s, cp_sea(-1.5_f32, 0.9_f32, 1.0_f32, -24.0_f32, -40.0_f32));
    let dam = s.block([50.0, 12.0, 2.0], [0.0, 1.0, 10.0], 0.0);
    call!(s, cp_fill([0.0_f32, 5.0, 25.0]));
    let boat = s.block([1.8, 1.0, 4.0], [0.0, 5.5, 25.0], 1500.0);
    let hero = call!(s, cp_add_walker(0.35_f32, 1.7_f32, [3.0_f32, 6.0, 20.0], 70.0_f32));
    for i in 0..12_u8 {
        s.block([0.8; 3], [f32::from(i) - 6.0, if i % 2 == 0 { 6.0 } else { 3.0 }, f32::from(i) * 4.0 - 30.0], 250.0);
    }
    for step in 0..700_u32 {
        if step == 100 {
            call!(s, cp_remove(dam));
        }
        if step % 3 == 0 {
            call!(s, cp_rain(0.0005_f32));
            call!(s, cp_pour([0.0_f32, 0.0, 30.0], 0.4_f32));
        }
        call!(s, cp_sail(boat, 1.0_f32, ((step / 50 % 3) as f32 - 1.0) * 0.5, 8.0_f32));
        call!(s, cp_walk(hero, [0.5_f32, 0.0, -1.0], if step % 130 == 20 { 4.0_f32 } else { 0.0 }));
        s.step();
        call!(s, cp_wet(hero));
        look!(s, cp_water(0.3_f32, step as f32 * 0.1 - 40.0), 5);
    }
    s.look(hero + 13);
    s.done("flood")
}

fn pile(seed: u32, count: u32, steps: u32) -> Value {
    let mut s = Scene::world();
    let mut dice = Dice(seed.wrapping_mul(2_654_435_761));
    s.block([60.0, 1.0, 60.0], [0.0, -0.5, 0.0], 0.0);
    let wide = (count as f32).sqrt() * 0.6;
    for i in 0..count {
        let size = dice.roll(0.15, 0.8);
        let shape = match i % 3 {
            0 => [size, dice.roll(0.1, 0.8), dice.roll(0.1, 0.8)],
            1 => [size, 0.0, 0.0],
            _ => [size * 0.6, 0.0, dice.roll(0.1, 0.7)],
        };
        let at = [dice.roll(-wide, wide), dice.roll(0.5, 14.0), dice.roll(-wide, wide)];
        let turn = [dice.roll(-1.0, 1.0), dice.roll(-1.0, 1.0), dice.roll(-1.0, 1.0), dice.roll(-1.0, 1.0)];
        let (mass, friction, bounce) = (dice.roll(0.05, 30.0), dice.roll(0.0, 1.5), dice.roll(0.0, 0.9));
        let id = call!(s, cp_add(shape, at, turn, mass));
        call!(s, cp_surface(id, friction, bounce));
        if i % 7 == 6 {
            let (tilt, length) = (dice.roll(0.1, 1.0), dice.roll(0.2, 2.0));
            call!(s, cp_tie(i % 5, id - 1, id, at, at, [0.0_f32, tilt, 1.0], length));
        }
        if i % 11 == 10 {
            call!(s, cp_meets(id, 1_u32 << (i % 3), u32::MAX >> (i % 3), i % 2 == 0));
        }
    }
    for step in 0..steps {
        if step % 40 == 39 {
            let id = 1 + (dice.roll(0.0, count as f32) as u32).min(count - 1);
            let d: [f32; 3] = std::array::from_fn(|_| dice.roll(-1.0, 1.0));
            match step / 40 % 5 {
                0 => call!(s, cp_push(id, [d[0] * 90.0, 40.0, d[1] * 90.0], [d[2], 1.0, 0.0])),
                1 => call!(s, cp_remove(id)),
                2 => call!(s, cp_place(id, [d[0] * 3.0, 9.0, -0.0], [0.0_f32, 0.0, 1.0, d[1]])),
                3 => call!(s, cp_set_motion(id, [d[0] * 60.0, 0.0, -0.0], [0.0_f32, d[1] * 40.0, 0.0])),
                _ => call!(s, cp_untie(((d[0] + 1.0) * 5.0) as u32)),
            }
        }
        s.step();
    }
    s.look(count + 1);
    s.done(&format!("pile of {count}, {seed}"))
}

/// Hulls that fall on a bowl of triangles.
fn bowl() -> Value {
    const NONE: [f32; 4] = [0.0, 0.0, 0.0, 1.0];
    let mut s = Scene::world();
    let mut dice = Dice(77);
    let points: Vec<f32> = (0..21 * 21_u16).flat_map(|i| {
        let (x, z) = (f32::from(i % 21) - 10.0, f32::from(i / 21) - 10.0);
        [x, (x * x + z * z) * 0.06, z]
    }).collect();
    let corners: Vec<u32> = (0..400_u32).flat_map(|i| {
        let a = i / 20 * 21 + i % 20;
        [a, a + 21, a + 22, a, a + 22, a + 1]
    }).collect();
    call!(s, cp_add_mesh(points, 441_usize, corners, 2400_usize, [0.0_f32; 3], NONE));
    for i in 0..60_usize {
        let count = if i % 10 == 9 { 4 } else { 4 + i };
        let flat = if i % 10 == 9 { 0.0 } else { 1.0 };
        let lump: Vec<f32> = (0..count).flat_map(|_| [dice.roll(-0.6, 0.6), dice.roll(-0.5, 0.5) * flat, dice.roll(-0.7, 0.7)]).collect();
        let at = [dice.roll(-5.0, 5.0), dice.roll(4.0, 14.0), dice.roll(-5.0, 5.0)];
        let id = call!(s, cp_add_hull(lump, count, at, NONE, 2.0_f32));
        call!(s, cp_fast(id, i % 3 == 0));
    }
    for step in 0..400 {
        s.step();
        let across = (step % 7) as f32 - 3.0;
        for size in [[0.4_f32, 0.0, 0.0], [0.3, 0.2, 0.5], [0.3, 0.0, 0.6]] {
            look!(s, cp_sweep(size, [across, 20.0, 1.0], [0.0_f32, 0.6, 0.0, 0.8], [1.0_f32, -5.0, across]), 7);
        }
    }
    s.look(61);
    s.done("bowl")
}

fn model(name: &str, make: impl Fn(&mut Scene)) -> Value {
    let mut s = Scene::new().with("cm_new", vec![], unsafe { cm_new() });
    make(&mut s);
    let count = call!(s, cm_draw());
    for i in 0..count {
        let about = look!(s, cm_drawn(i), 3);
        let (points, corners) = (about[1] as usize, about[2] as usize);
        let mut out = vec![0_u32; points * 8 + corners];
        let (p, rest) = out.split_at_mut(points * 3);
        let (n, rest) = rest.split_at_mut(points * 3);
        let (uv, c) = rest.split_at_mut(points * 2);
        unsafe { cm_read(s.on("cm"), i, p.as_mut_ptr(), n.as_mut_ptr(), uv.as_mut_ptr(), c.as_mut_ptr()) };
        s.calls.push(json!(["cm_read", [i], points, out]));
    }
    s.done(name)
}

const LATHE: u32 = 100;
const PRISM: u32 = 101;
const PIPE: u32 = 102;

fn start(s: &mut Scene, kind: u32) {
    match kind {
        LATHE => call!(s, cm_lathe([1.25_f32, 0.0, 1.3, 0.08, 0.75, 0.6, 0.35, 1.2, 0.0, 1.7], 5_usize, 12_u32)),
        PRISM => call!(s, cm_prism([-1.0_f32, -1.0, -1.0, 1.0, 0.3, 0.2, 1.0, 1.0, 1.2, -0.7], 5_usize, 0.9_f32)),
        PIPE => call!(s, cm_pipe([0.0_f32, 0.0, 0.0, 0.3, 0.5, 1.0, 0.0, 0.4, 1.5, 1.2, 0.7, 0.1], 3_usize, 9_u32)),
        0 => call!(s, cm_shape(0_u32, 1.0_f32, 1.4_f32, 0.8_f32, 0.0_f32)),
        1 => call!(s, cm_shape(1_u32, 0.9_f32, 24.0_f32, 0.0_f32, 0.0_f32)),
        2 => call!(s, cm_shape(2_u32, 1.1_f32, 0.6_f32, 1.7_f32, 24.0_f32)),
        3 => call!(s, cm_shape(3_u32, 1.0_f32, 0.2_f32, 24.0_f32, 0.0_f32)),
        _ => call!(s, cm_shape(4_u32, 3.0_f32, 2.0_f32, 12.0_f32, 9.0_f32)),
    }
}

fn modelling() -> Vec<Value> {
    let shapes = [0, 1, 2, 3, 4, LATHE, PRISM, PIPE];
    let mut all = Vec::new();
    for shape in shapes {
        all.push(model(&format!("model: shape {shape}"), |s| start(s, shape)));
        // turn, scale, mirror, bevel, smooth, bumps, taper, twist
        for (kind, x, y, z, w) in [(1, 0.3, 1.0, 0.2, 0.7), (2, 1.2, 0.7, -1.1, 0.0), (3, 1.0, 0.0, 0.0, 0.0), (5, 0.06, 2.0, 0.0, 0.0), (6, 2.0, 0.0, 0.0, 0.0),
            (7, 0.1, 0.5, 3.0, 0.0), (8, 0.6, 0.0, 0.0, 0.0), (9, 0.8, 0.0, 0.0, 0.0)] {
            all.push(model(&format!("model: shape {shape}, change {kind}"), |s| {
                start(s, shape);
                call!(s, cm_do(0_u32, 0.1_f32, 0.2_f32, 0.3_f32, 0.0_f32));
                call!(s, cm_do(kind as u32, x as f32, y as f32, z as f32, w as f32));
            }));
        }
        for how in 0..4_u32 {
            all.push(model(&format!("model: shape {shape}, joined {how}"), |s| {
                call!(s, cm_paint(1_u32));
                start(s, shape);
                call!(s, cm_paint(2_u32));
                call!(s, cm_shape(2_u32, 0.35_f32, 0.35_f32, 4.0_f32, 12.0_f32));
                call!(s, cm_do(1_u32, 1.0_f32, 0.0_f32, 0.0_f32, 1.570_796_4_f32));
                call!(s, cm_repeat(4_u32, [0.0_f32, 0.1, 0.0], [0.0_f32, 1.0, 0.0], 0.8_f32));
                call!(s, cm_join(how));
                call!(s, cm_pull([0.0_f32, 1.0, 0.0], 0.3_f32, 0.8_f32));
            }));
        }
    }
    all
}

const DT: f32 = 1.0 / 60.0;

/// Hills to walk on.
fn hilly(s: &mut Scene, wide: u16, cell: f32, dice: &mut Dice) -> Vec<f32> {
    let (a, b) = (dice.roll(0.3, 0.6), dice.roll(0.3, 0.6));
    let half = f32::from(wide - 1) * cell * 0.5;
    let at = |i: u16| f32::from(i) * cell - half;
    let heights: Vec<f32> = (0..wide * wide).map(|i| (at(i % wide) * a).sin() * 0.5 + (at(i / wide) * b).cos() * 0.5).collect();
    call!(s, cp_add_land(heights.clone(), usize::from(wide), usize::from(wide), cell, [0.0_f32; 3]));
    heights
}

fn told(s: &mut Scene, people: u32) {
    let bones = call!(s, ca_bones());
    for id in 0..people {
        look!(s, ca_place(id), 7);
        call!(s, ca_state(id));
        call!(s, ca_trace(id));
        if id % 3 == 0 {
            look!(s, ca_skin(id), bones * 7);
        }
        while !call!(s, ca_took(id)).is_null() {}
    }
}

/// People on hills: walking, running, jumping, looking and reaching about.
fn people(seed: u32) -> Value {
    let mut s = Scene::world().with("ca_new", vec![], unsafe { ca_new() });
    let mut dice = Dice(seed.wrapping_mul(2_654_435_761));
    hilly(&mut s, 41, 0.5, &mut dice);
    call!(s, ca_set(1_usize, 12.0_f32));
    let (tall, walk, run) = (dice.roll(1.2, 2.1), dice.roll(1.1, 1.6), dice.roll(3.5, 5.0));
    call!(s, ca_person(tall));
    call!(s, ca_moves(walk, run));
    if seed.is_multiple_of(2) {
        // a clip of its own: everyone waves their bones about
        let bones = call!(s, ca_bones());
        let mut places = Vec::new();
        for _ in 0..12 * bones {
            let turn: [f32; 4] = [dice.roll(-0.2, 0.2), dice.roll(-0.2, 0.2), dice.roll(-0.2, 0.2), 1.0];
            places.extend([dice.roll(-0.05, 0.05), dice.roll(0.0, 0.2), 0.0]);
            places.extend(turn);
        }
        call!(s, ca_clip(c"wave", places, 12_usize, 1.5_f32, true, 0_i32));
        if !call!(s, ca_states(c"wave: clip wave\n")) {
            call!(s, ca_wrong());
        }
    }
    let points: Vec<f32> = (0..300).map(|_| dice.roll(-0.9, 1.8)).collect();
    let mut out = vec![0_u32; 800];
    let (bones, weights) = out.split_at_mut(400);
    unsafe { ca_weights(s.on("ca"), points.as_ptr(), 100, bones.as_mut_ptr(), weights.as_mut_ptr()) };
    s.calls.push(json!(["ca_weights", [Give::note(&points), 100], Value::Null, out]));
    let count = 9 + seed % 5;
    let mut walkers = Vec::new();
    for i in 0..count {
        let at: [f32; 3] = [dice.roll(-8.0, 8.0), 2.0, dice.roll(-8.0, 8.0)];
        let id = call!(s, ca_add(at, [0.0_f32; 3]));
        if i % 4 == 3 {
            call!(s, ca_rooted(id, true));
            continue;
        }
        walkers.push(call!(s, cp_add_walker(0.3_f32, 1.75_f32, at, 70.0_f32)));
        call!(s, ca_walker(id, walkers[walkers.len() - 1]));
    }
    let mut eye = [0.0_f32; 3];
    for step in 0..300_u32 {
        if step % 25 == 0 {
            for walker in &walkers {
                let (way, jump) = ([dice.roll(-4.0, 4.0), 0.0, dice.roll(-4.0, 4.0)], if dice.roll(0.0, 1.0) < 0.1 { 5.0_f32 } else { 0.0 });
                call!(s, cp_walk(*walker, way, jump));
            }
            let id = (dice.roll(0.0, count as f32) as u32).min(count - 1);
            let d: [f32; 3] = [dice.roll(-3.0, 3.0), dice.roll(0.5, 2.0), dice.roll(-3.0, 3.0)];
            call!(s, ca_aim(id, step / 25 % 4, d));
            eye = [d[0] * 3.0, 2.0, d[2] * 3.0];
            if step == 200 {
                call!(s, ca_remove(0_u32));
            }
            if step % 100 == 0 {
                call!(s, ca_drive(count - 1, d, [d[2], 0.0, d[0]], step == 100));
            }
        }
        call!(s, cp_step(DT));
        let world = s.physics();
        call!(s, ca_update(DT, eye, world));
        call!(s, ca_hash());
        if step % 60 == 59 {
            told(&mut s, count);
        }
    }
    s.done(&format!("people, {seed}"))
}

/// People going round things; `walk`: as walkers on hills.
fn ways(seed: u32, walk: bool) -> Value {
    let (corner, cells, cell, layers) = ([-20.0_f32, -3.0, -20.0], 160_usize, 0.25_f32, 2_usize);
    let given = vec![Give::note(&corner), json!(cells), json!(cells), Give::note(&cell), json!(layers)];
    let mut s = Scene::world().with("cn_new", given, unsafe { cn_new(corner.as_ptr(), cells, cells, cell, layers) });
    let mut dice = Dice(seed.wrapping_mul(2_654_435_761));
    if walk {
        hilly(&mut s, 81, 0.5, &mut dice);
    } else {
        s.block([40.0, 1.0, 40.0], [0.0, -0.5, 0.0], 0.0);
    }
    let size = call!(s, cn_add_size(0.35_f32, 1.75_f32, 1.0_f32, 0.4_f32));
    for _ in 0..14 {
        let at: [f32; 3] = [dice.roll(-16.0, 16.0), 0.5, dice.roll(-16.0, 16.0)];
        s.block([dice.roll(0.5, 5.0), 3.0, dice.roll(0.5, 5.0)], at, 0.0);
    }
    let world = s.physics();
    call!(s, cn_add_world(world));
    let gate = call!(s, cn_add_box([4.0_f32, 2.0, 0.3], [0.0_f32, 1.0, 2.0], [0.0_f32, 0.0, 0.0, 1.0]));
    call!(s, cn_set_cost([-6.0_f32, -2.0, -6.0], [0.0_f32, 2.0, 0.0], 9_u32));
    call!(s, cn_add_link([-12.0_f32, 0.0, 0.0], [12.0_f32, 0.0, 0.0], seed.is_multiple_of(2), 3_u32));
    let mut agents = Vec::new();
    for _ in 0..40 {
        let at: [f32; 3] = [dice.roll(-17.0, 17.0), 0.0, dice.roll(-17.0, 17.0)];
        let speed = dice.roll(1.0, 4.0);
        let agent = call!(s, cn_add_agent(size, at, speed));
        if agent == u32::MAX {
            continue;
        }
        if walk {
            let walker = call!(s, cp_add_walker(0.3_f32, 1.75_f32, [at[0], 2.0, at[2]], 70.0_f32));
            call!(s, cn_set_agent(agent, -1.0_f32, walker));
        }
        agents.push(agent);
    }
    let none = World(std::ptr::null_mut());
    for step in 0..360_u32 {
        if step % 120 == 0 {
            for (i, some) in agents.chunks(14).enumerate() {
                let to: [f32; 3] = [dice.roll(-17.0, 17.0), 0.0, dice.roll(-17.0, 17.0)];
                call!(s, cn_go(some.to_vec(), some.len(), to));
                if i == 0 {
                    call!(s, cn_stop(some[1]));
                    let found = look!(s, cn_find(size, [-15.0_f32, 0.0, 15.0], to), 1);
                    assert!(found[0] <= 1);
                }
            }
            let count = s.calls.iter().rev().find(|call| call[0] == "cn_find").unwrap()[2].as_u64().unwrap() as usize;
            for i in 0..count {
                look!(s, cn_found(i), 3);
            }
        }
        if step == 150 {
            call!(s, cn_remove(gate));
            call!(s, cn_remove_agent(agents[3]));
        }
        call!(s, cn_step(if walk { world } else { none }, DT));
        if walk {
            s.step();
        }
        call!(s, cn_hash());
        if step % 60 == 59 {
            for id in &agents {
                let mut out = [0_u32; 7];
                let (at, link) = out.split_at_mut(6);
                let state = unsafe { cn_agent(s.on("cn"), *id, at.as_mut_ptr(), link.as_mut_ptr()) };
                s.calls.push(json!(["cn_agent", [id], Answer::note(&state), out]));
            }
            let mut out = vec![0_u32; 64];
            let count = unsafe { cn_arrived(s.on("cn"), out.as_mut_ptr(), 64) };
            s.calls.push(json!(["cn_arrived", [64], count, out]));
        }
    }
    s.done(&format!("ways, {seed}"))
}

fn land(seed: u32) -> Value {
    let mut s = Scene::new().with("cl_new", vec![json!(48), json!(40), json!(0.5)], unsafe { cl_new(48.0, 40.0, 0.5) });
    let mut dice = Dice(seed.wrapping_mul(2_654_435_761));
    let (tall, size) = (dice.roll(2.0, 8.0), dice.roll(8.0, 30.0));
    call!(s, cl_shape(seed % 2, tall, size, seed));
    call!(s, cl_shape(4_u32, 0.5_f32, 0.0_f32, seed));
    call!(s, cl_shape(2_u32 + seed % 2, 3.0_f32, 2.0_f32, 0_u32));
    for what in 0..4_u32 {
        let (x, z) = (dice.roll(-20.0, 20.0), dice.roll(-16.0, 16.0));
        call!(s, cl_touch(what, x, z, 6.0_f32, 2.0_f32));
    }
    let path: Vec<f32> = (0..8).map(|_| dice.roll(-18.0, 18.0)).collect();
    call!(s, cl_path(path.clone(), 4_usize, 2.0_f32, (seed % 2) as f32, 3_i32));
    call!(s, cl_paint_where(1_u32, [20.0_f32, 90.0], [-100.0_f32, 100.0]));
    let mut out = vec![0_u32; 97 * 81 * 4 + (97 * 81_usize).div_ceil(4)];
    let (heights, rest) = out.split_at_mut(97 * 81);
    let (normals, kinds) = rest.split_at_mut(97 * 81 * 3);
    unsafe { cl_read(s.on("cl"), heights.as_mut_ptr(), normals.as_mut_ptr(), kinds.as_mut_ptr()) };
    s.calls.push(json!(["cl_read", [], Value::Null, out]));
    look!(s, cl_scatter(60_usize, 2.0_f32, 0_i32, 30.0_f32, [-100.0_f32, 100.0], seed), 180);
    s.done(&format!("land, {seed}"))
}

const PLANS: &CStr = c"mind guard\n\tall\n\t\tif sees == thing\n\t\tdo chase to=$seen_at\n\tall\n\t\tif heard_ago < 1.5\n\t\tdo look to=$heard_at\n\tevery 1\n\t\tchance 40\n\t\tdo hum\n\tall\n\t\tif hp > 3\n\t\tset hp = 2\n\t\twait 0.7\n\tdo stroll\n";

fn minds(seed: u32) -> Value {
    let mut s = Scene::world().with("ci_new", vec![], unsafe { ci_new() });
    let mut dice = Dice(seed.wrapping_mul(2_654_435_761));
    /// What it says, in words.
    macro_rules! said {
        ($name:ident ( $($arg:expr),* )) => {{
            let mut len = 0;
            let at = unsafe { $name(s.on("ci"), $(Give::give(&$arg),)* &mut len) };
            let words = String::from_utf8(unsafe { std::slice::from_raw_parts(at, len) }.to_vec()).unwrap();
            s.calls.push(json!([stringify!($name), [$(Give::note(&$arg)),*], { "words": words }]));
            words
        }};
    }
    assert_eq!(said!(ci_read(PLANS, PLANS.count_bytes())), "");
    for _ in 0..8 {
        let at: [f32; 3] = [dice.roll(-10.0, 10.0), 1.0, dice.roll(-10.0, 10.0)];
        s.block([2.0, 3.0, 0.5], at, 0.0);
    }
    let count = 10;
    for i in 0..count {
        let at: [f32; 3] = [dice.roll(-10.0, 10.0), 1.0, dice.roll(-10.0, 10.0)];
        let id = call!(s, ci_add(c"guard", if i % 3 == 0 { 0_usize } else { 5 }, c"thing", 5_usize, at));
        call!(s, ci_senses(id, 7.0_f32, 0.3_f32, 9.0_f32, c"thing", 5_usize));
        call!(s, ci_set(id, c"hp", 2_usize, 1_u32, f64::from(i), [0.0_f32; 3], c"", 0_usize));
    }
    let (world, none) = (s.physics(), World(std::ptr::null_mut()));
    for step in 0..300_u32 {
        let id = step % count;
        let at: [f32; 3] = [dice.roll(-10.0, 10.0), 1.0, dice.roll(-10.0, 10.0)];
        match step % 11 {
            0 => call!(s, ci_place(id, at, [at[2], 0.0, at[0]])),
            5 => call!(s, ci_noise(at, 6.0_f32, c"bang", 4_usize, id)),
            7 => call!(s, ci_finish(id, step % 2 == 0)),
            _ => {}
        }
        call!(s, ci_think(DT, world, none));
        if step % 30 == 29 {
            (0..count).for_each(|id| {
                said!(ci_why(id));
            });
        }
    }
    let traces: Vec<String> = (0..count).map(|id| said!(ci_trace(id))).collect();
    assert!(traces.iter().any(|trace| trace.contains("chase")) && traces.iter().any(|trace| trace.contains("hum")), "{traces:?}");
    s.done(&format!("minds, {seed}"))
}

fn sound(name: &CStr, seed: u32) -> Value {
    let mut s = Scene::new().with("cs_new", vec![], unsafe { cs_new() });
    call!(s, cs_ready(name, name.count_bytes(), seed));
    call!(s, cs_tune(c"string", 6_usize, c"C4 E4*2 -", 9_usize, 0.1_f64));
    for (kind, x, y) in [(1, 1.3, 0.0), (2, 5.0, 0.4), (5, 4000.0, 900.0), (6, 120.0, 0.0), (7, 0.2, 0.0), (8, 0.1, 0.3), (9, 0.3, 0.2)] {
        if seed.is_multiple_of(2) {
            call!(s, cs_do(kind as u32, x, y));
        }
    }
    let count = call!(s, cs_make(0.0_f64));
    look!(s, cs_read(), count);
    s.done(&format!("sound: {}, {seed}", name.to_str().unwrap()))
}

fn surface(name: &str) -> Value {
    const SIDE: usize = 32;
    let made = command::surface::make(name, None, 0.4, 3, SIDE).unwrap();
    let calls: Vec<Value> = [&made.color, &made.facing, &made.shine, &made.glow].iter().enumerate().filter(|(_, dots)| !dots.is_empty())
        .map(|(which, dots)| json!(["cf_read", [which], dots.len(), dots.chunks(4).map(|four| u32::from_le_bytes(four.try_into().unwrap())).collect::<Vec<u32>>()])).collect();
    let given = json!([{ "words": name }, name.len(), 0, 0.4, 3, SIDE]);
    json!({ "name": format!("surface: {name}"), "makes": [["cf_make", given]], "calls": calls })
}

/// Cloth in the wind, a weight on a rope, and jelly, with things falling on them.
fn softs(seed: u32) -> Value {
    let mut dice = Dice(seed);
    let mut s = Scene::world();
    s.block([40.0, 1.0, 40.0], [0.0, -0.5, 0.0], 0.0);
    let wind = [dice.roll(-6.0, 6.0), 0.0, dice.roll(-6.0, 6.0)];
    call!(s, cp_wind(false, wind));
    const WIDE: u32 = 14;
    let points: Vec<f32> = (0..WIDE * WIDE).flat_map(|i| [(i % WIDE) as f32 * 0.1 - 0.6, 2.5, (i / WIDE) as f32 * 0.1]).collect();
    let corners: Vec<u32> = (0..WIDE * WIDE).filter(|i| i % WIDE + 1 < WIDE && i / WIDE + 1 < WIDE).flat_map(|i| [i, i + 1, i + WIDE, i + 1, i + WIDE + 1, i + WIDE]).collect();
    let cloth = call!(s, cp_add_cloth(points, (WIDE * WIDE) as usize, corners, corners.len(), 0.2_f32, 0.2_f32));
    let here = [0.0_f32, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0];
    call!(s, cp_soft_pin(cloth, [-0.6_f32, 2.5, 0.0], 0.05_f32, u32::MAX, here));
    call!(s, cp_soft_pin(cloth, [0.7_f32, 2.5, 0.0], 0.05_f32, u32::MAX, here));
    call!(s, cp_soft_tear(cloth, 1.5_f32));
    let weight = s.block([0.4; 3], [3.0, 2.0, 0.0], 8.0);
    let rope = call!(s, cp_add_line([2.0_f32, 4.0, 0.0], [3.0_f32, 2.0, 0.0], 2.5_f32, 0.03_f32, 0.1_f32, u32::MAX, weight));
    let points: Vec<f32> = (0..8_u32).flat_map(|i| [-2.0 + (i & 1) as f32 * 0.6, 1.0 + (i >> 1 & 1) as f32 * 0.6, (i >> 2) as f32 * 0.6]).collect();
    let corners: Vec<u32> = vec![0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5];
    let jelly = call!(s, cp_add_jelly(points, 8_usize, corners, 36_usize, 10.0_f32, 0.4_f32));
    for _ in 0..6 {
        let (size, at) = (dice.roll(0.2, 0.5), [dice.roll(-2.2, 0.8), dice.roll(3.0, 6.0), dice.roll(0.0, 1.0)]);
        s.block([size; 3], at, size * 4.0);
    }
    for step in 0..180 {
        if step == 120 {
            call!(s, cp_soft_cut(rope, 0.5_f32));
        }
        s.step();
    }
    for id in [cloth, rope, jelly] {
        let count = call!(s, cp_soft_count(id));
        look!(s, cp_soft_read(id), count * 3);
    }
    s.look(8);
    s.done("softs")
}

#[test]
fn writes_what_the_page_must_match() {
    let mut scenes = vec![knockdown(), hills(), flood(), bowl(), pile(1, 900, 240)];
    scenes.extend((2..42).map(|seed| pile(seed, 40 + seed * 2, 300)));
    scenes.extend(modelling());
    scenes.extend((1..9).map(softs));
    scenes.extend((1..13).map(people));
    scenes.extend((1..13).map(|seed| ways(seed, seed.is_multiple_of(2))));
    scenes.extend((1..9).map(land));
    scenes.extend((1..9).map(minds));
    for name in [c"jump", c"coin", c"hit", c"shot", c"laser", c"blast", c"hurt", c"step", c"click", c"whoosh", c"power", c"win"] {
        scenes.extend((1..3).map(|seed| sound(name, seed)));
    }
    scenes.extend(command::surface::NAMES.map(surface));
    for scene in &scenes {
        let answers: Vec<&Value> = scene["calls"].as_array().unwrap().iter().filter(|call| ["cp_hash", "ca_hash", "cn_hash"].iter().any(|name| call[0] == *name)).map(|call| &call[2]).collect();
        assert!(answers.is_empty() || answers.iter().any(|answer| *answer != answers[0]), "nothing moves in {}", scene["name"]);
    }
    std::fs::write(concat!(env!("CARGO_TARGET_TMPDIR"), "/web.json"), json!(scenes).to_string()).unwrap();
}
