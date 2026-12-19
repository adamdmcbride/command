//! The rules of games, in JavaScript (QuickJS-ng), for the app. A web page runs the same files itself.
#![allow(clippy::missing_safety_doc)]
use crate::arena::Arena;
use rquickjs::loader::{ImportAttributes, Loader, Resolver};
use rquickjs::module::Declared;
use rquickjs::prelude::{Coerced, Opt, Rest};
use rquickjs::{ArrayBuffer, BigInt, CatchResultExt, Context, Ctx, Function, Module, Object, Runtime, TypedArray};
use std::cell::{Cell, RefCell};
use std::collections::{BTreeMap, HashMap, VecDeque};
use std::rc::Rc;
use std::time::{Duration, Instant};

/// Lent to one call at a time.
const MEMORY: usize = 32 << 20;
/// Its end is for words the engine gives.
const WORDS: usize = 64 << 10;
const THINGS: usize = 16384;
pub(crate) const OURS: [(&str, &str); 5] = [
    ("engine/command.js", include_str!("../script/command.js")),
    ("engine/game.js", include_str!("../script/game.js")),
    ("engine/person.js", include_str!("../script/person.js")),
    ("engine/powers.js", include_str!("../script/powers.js")),
    ("engine/app.js", include_str!("../script/app.js")),
];
const START: &str = "import { begin } from 'engine/app.js'; import * as rules from 'game/game.js'; begin(rules);";

/// Something to show: what, as JSON, and a mesh's points and corners.
#[derive(Clone, Default)]
pub struct Told {
    pub what: String,
    pub points: Vec<f32>,
    pub corners: Vec<u32>,
}

type Files = Rc<HashMap<String, String>>;

struct Finder(Files);
impl Finder {
    fn text(&self, name: &str) -> Option<&str> {
        OURS.iter().find(|(known, _)| *known == name).map(|(_, text)| *text)
            .or_else(|| name.strip_prefix("game/").and_then(|name| self.0.get(name).map(String::as_str)))
    }
}
impl Resolver for Finder {
    fn resolve<'js>(&mut self, _: &Ctx<'js>, base: &str, name: &str, _: Option<ImportAttributes<'js>>) -> rquickjs::Result<String> {
        let mut parts: Vec<&str> = if name.starts_with('.') { base.rsplit_once('/').map_or("", |(folder, _)| folder).split('/').collect() } else { Vec::new() };
        for part in name.split('/') {
            match part {
                "." => {}
                ".." => drop(parts.pop()),
                part => parts.push(part),
            }
        }
        let place = parts.join("/");
        if self.text(&place).is_some() { Ok(place) } else { Err(rquickjs::Error::new_resolving(base.to_string(), name.to_string())) }
    }
}
impl Loader for Finder {
    fn load<'js>(&mut self, ctx: &Ctx<'js>, name: &str, _: Option<ImportAttributes<'js>>) -> rquickjs::Result<Module<'js, Declared>> {
        Module::declare(ctx.clone(), name, self.text(name).unwrap_or_default())
    }
}

pub struct Script {
    context: Context,
    together: Option<Together>, // dropped after the context, whose memory it has
    told: Rc<RefCell<VecDeque<Told>>>,
    end: Rc<Cell<Instant>>,
    places: *mut f32,
}

// --- a game played together: its steps are played again when they were otherwise ---

struct Together {
    arena: Arena,
    natives: Natives,
    shown: Rc<RefCell<Display>>,
    undone: RefCell<VecDeque<Told>>,
}
impl Drop for Together {
    fn drop(&mut self) {
        let natives = self.natives.borrow();
        // Safe: only JavaScript had them, and it is gone.
        unsafe {
            natives.now.iter().chain(&natives.gone).for_each(|(kind, native)| (NATIVES[*kind].free)(*native));
            self.arena.free();
        }
    }
}
/// What of the engine's a script has made.
#[derive(Default)]
struct Made {
    now: Vec<(usize, *mut u8)>,
    gone: Vec<(usize, *mut u8)>, // in steps that did not come to be
}
type Natives = Rc<RefCell<Made>>;
struct Native {
    new: &'static str,
    copy: unsafe extern "C" fn(*mut u8) -> *mut u8,
    back: unsafe extern "C" fn(*mut u8, *mut u8),
    forget: unsafe extern "C" fn(*mut u8),
    free: unsafe extern "C" fn(*mut u8),
}
macro_rules! natives {
    ($($new:literal $copy:ident $back:ident $forget:ident $free:ident;)*) => {
        mod natives { extern "C" { $(pub fn $copy(_: *mut u8) -> *mut u8; pub fn $back(_: *mut u8, _: *mut u8); pub fn $free(_: *mut u8);)* pub fn cp_forget(_: *mut u8); pub fn ca_forget(_: *mut u8); } }
        const NATIVES: &[Native] = &[$(Native { new: $new, copy: natives::$copy, back: natives::$back, forget: natives::$forget, free: natives::$free }),*];
    };
}
natives! {
    "cp_new" cp_moment cp_go_back cp_forget cp_free;
    "ca_new" ca_copy ca_become ca_forget ca_free;
    "ci_new" ci_copy ci_become ci_free ci_free;
    "cb_new" cb_copy cb_become cb_free cb_free;
    "cn_new" cn_copy cn_become cn_free cn_free;
}

/// What is shown, and what was done to that lately, so that it can be undone.
#[derive(Default)]
struct Display {
    things: HashMap<u64, Vec<Told>>,
    faces: HashMap<String, Told>, // the last words, look and sky
    deeds: VecDeque<(u64, Option<Vec<Told>>)>, // a thing shown, or what one that was taken away looked like
    before: usize, // deeds that are forgotten
    marks: BTreeMap<usize, usize>, // how many have kept the display after so many deeds
}
impl Display {
    fn note(&mut self, told: &Told) {
        if told.what.starts_with("{\"do\":\"pose\"") {
            return;
        }
        let what: serde_json::Value = serde_json::from_str(&told.what).unwrap_or_default();
        let id = what["id"].as_u64().unwrap_or(0);
        match what["do"].as_str().unwrap_or("") {
            "show" | "mesh" | "copies" | "bones" => {
                self.things.entry(id).or_default().push(told.clone());
                self.deeds.push_back((id, None));
            }
            "remove" => {
                let looks = self.things.remove(&id).unwrap_or_default();
                self.deeds.push_back((id, Some(looks)));
            }
            face @ ("words" | "message" | "look" | "sky") => {
                self.faces.insert(face.to_string(), told.clone());
            }
            _ => {}
        }
    }
    /// What has to be told for things to be shown as they were.
    fn undo(&mut self, mark: usize, faces: &HashMap<String, Told>) -> VecDeque<Told> {
        let mut told = VecDeque::new();
        while self.before + self.deeds.len() > mark {
            let Some((id, looks)) = self.deeds.pop_back() else { break };
            if let Some(looks) = looks {
                told.extend(looks.iter().cloned());
                self.things.insert(id, looks);
            } else if self.things.remove(&id).is_some() {
                told.push_back(Told { what: format!("{{\"do\":\"remove\",\"id\":{id}}}"), ..Told::default() });
            }
        }
        for (face, was) in faces {
            if self.faces.get(face).is_none_or(|now| now.what != was.what) {
                told.push_back(was.clone());
            }
        }
        self.faces.clone_from(faces);
        told
    }
}
/// A game as it was.
pub struct Kept {
    heap: Vec<u8>,
    natives: Vec<(usize, *mut u8, *mut u8)>,
    places: Vec<f32>,
    faces: HashMap<String, Told>,
    mark: usize,
    shown: Rc<RefCell<Display>>,
}
impl Drop for Kept {
    fn drop(&mut self) {
        // Safe: nobody else has them.
        self.natives.iter().for_each(|(kind, _, copy)| unsafe { (NATIVES[*kind].forget)(*copy) });
        let shown = &mut *self.shown.borrow_mut();
        if let Some(count) = shown.marks.get_mut(&self.mark) {
            *count -= 1;
            if *count == 0 {
                shown.marks.remove(&self.mark);
            }
        }
        let first = shown.marks.keys().next().copied().unwrap_or(usize::MAX);
        while shown.before < first && shown.deeds.pop_front().is_some() {
            shown.before += 1;
        }
    }
}
impl Script {
    /// None unless it is played together.
    pub fn keep(&self) -> Option<Kept> {
        let together = self.together.as_ref()?;
        // Safe: it runs nothing now.
        let natives = together.natives.borrow().now.iter().map(|(kind, native)| (*kind, *native, unsafe { (NATIVES[*kind].copy)(*native) })).collect();
        let places = unsafe { std::slice::from_raw_parts(self.places, THINGS * 8) }.to_vec();
        let shown = &mut *together.shown.borrow_mut();
        let mark = shown.before + shown.deeds.len();
        *shown.marks.entry(mark).or_default() += 1;
        Some(Kept { heap: together.arena.kept(), natives, places, faces: shown.faces.clone(), mark, shown: Rc::clone(&together.shown) })
    }
    pub fn go_back(&self, to: &Kept) {
        let Some(together) = &self.together else { return };
        // Safe: it runs nothing now, and it is this game's.
        unsafe {
            together.arena.go_back(&to.heap);
            to.natives.iter().for_each(|(kind, native, copy)| (NATIVES[*kind].back)(*native, *copy));
        }
        let made = &mut *together.natives.borrow_mut();
        let gone = made.now.split_off(to.natives.len().min(made.now.len()));
        made.gone.extend(gone);
        let places = unsafe { std::slice::from_raw_parts_mut(self.places, THINGS * 8) };
        for (now, was) in places.chunks_exact_mut(8).zip(to.places.chunks_exact(8)) {
            if now != was {
                now.copy_from_slice(was);
                now[7] = 1.0;
            }
        }
        together.undone.borrow_mut().extend(together.shown.borrow_mut().undo(to.mark, &to.faces));
    }
}

/// An error as one line: what, and where in the game's own files.
fn plain(error: impl std::fmt::Display) -> String {
    let text = error.to_string();
    let mut lines = text.lines();
    let what = lines.next().unwrap_or("").trim_start_matches("Error: ").to_string();
    let place = lines.filter(|line| !line.contains("engine/") || line.contains("game/game.js")).find_map(|line| line.split_once("game/").map(|(_, rest)| rest.trim_end_matches(')').to_string()));
    if what.contains("interrupted") {
        return "it did not end in 10 seconds: perhaps an endless loop".into();
    }
    place.map_or(what.clone(), |place| format!("{what} | at res://{place}"))
}

macro_rules! copied {
    ($list:expr) => {
        // nothing else runs while it is copied
        unsafe { $list.as_slice() }.to_vec()
    };
}

impl Script {
    /// `files`: the game's .js and .json files by name; "save NAME": what it kept; "match": who plays, if it is played together.
    pub fn new(files: HashMap<String, String>) -> Result<Script, String> {
        let files = Rc::new(files);
        let natives = files.get("match").is_some_and(|text| !text.is_empty()).then(Natives::default);
        let arena = natives.as_ref().map(|_| Arena::new().ok_or("not enough memory")).transpose()?;
        let runtime = arena.map_or_else(Runtime::new, Runtime::new_with_alloc).map_err(plain)?;
        runtime.set_loader(Finder(Rc::clone(&files)), Finder(Rc::clone(&files)));
        runtime.set_max_stack_size(4 << 20);
        let end = Rc::new(Cell::new(Instant::now() + Duration::from_secs(10)));
        let late = Rc::clone(&end);
        runtime.set_interrupt_handler(Some(Box::new(move || Instant::now() > late.get())));
        let context = Context::full(&runtime).map_err(plain)?;
        let told = Rc::new(RefCell::new(VecDeque::new()));
        let place = Cell::new(std::ptr::null_mut());
        context.with(|ctx| -> Result<(), String> {
            let make = || -> rquickjs::Result<()> {
                let core = Object::new(ctx.clone())?;
                let memory = ArrayBuffer::new(ctx.clone(), vec![0_u64; MEMORY / 8])?;
                let places = ArrayBuffer::new(ctx.clone(), vec![0.0_f32; THINGS * 8])?;
                let start = |buffer: &ArrayBuffer| buffer.as_raw().map_or(std::ptr::null_mut(), |raw| raw.as_ptr().cast::<u8>());
                place.set(start(&places).cast::<f32>());
                engine_calls(&ctx, &core, start(&memory) as usize, natives.as_ref())?;
                big_calls(&ctx, &core)?;
                room(&ctx, &core)?;
                let out = Rc::clone(&told);
                core.set("tell", Function::new(ctx.clone(), move |what: String, points: Opt<TypedArray<'_, f32>>, corners: Opt<TypedArray<'_, u32>>| {
                    let points = points.0.map(|list| copied!(list)).unwrap_or_default();
                    let corners = corners.0.map(|list| copied!(list)).unwrap_or_default();
                    out.borrow_mut().push_back(Told { what, points, corners });
                })?)?;
                core.set("memory", memory)?;
                core.set("places", places)?;
                let given = Object::new(ctx.clone())?;
                for (name, text) in files.iter().filter(|(name, _)| !name.ends_with(".js")) {
                    given.set(name.as_str(), text.as_str())?;
                }
                let globals = ctx.globals();
                let console = Object::new(ctx.clone())?;
                for name in ["log", "warn", "error"] {
                    console.set(name, Function::new(ctx.clone(), |all: Rest<Coerced<String>>| println!("{}", all.0.into_iter().map(|one| one.0).collect::<Vec<_>>().join(" ")))?)?;
                }
                globals.set("core", core)?;
                globals.set("files", given)?;
                globals.set("console", console)
            };
            make().catch(&ctx).map_err(plain)?;
            Module::evaluate(ctx.clone(), "start", START).and_then(|promise| promise.finish::<()>()).catch(&ctx).map_err(plain)
        })?;
        let together = arena.zip(natives).map(|(arena, natives)| Together { arena, natives, shown: Rc::default(), undone: RefCell::default() });
        Ok(Script { context, together, told, end, places: place.get() })
    }

    fn run<T>(&self, work: impl for<'js> FnOnce(&Ctx<'js>) -> rquickjs::Result<T>) -> Result<T, String> {
        self.end.set(Instant::now() + Duration::from_secs(10));
        self.context.with(|ctx| work(&ctx).catch(&ctx).map_err(plain))
    }
    pub fn step(&self, seconds: f64, held: &str, pressed: &str) -> Result<(), String> {
        self.run(|ctx| ctx.globals().get::<_, Function>("step")?.call((seconds, held, pressed)))
    }
    /// What an expression is, as JSON.
    pub fn eval(&self, code: &str) -> Result<String, String> {
        self.run(|ctx| ctx.eval::<Coerced<String>, _>(format!("JSON.stringify(({code}\n)) ?? 'null'")).map(|text| text.0))
    }
    pub fn next(&self) -> Option<Told> {
        if let Some(told) = self.together.as_ref().and_then(|together| together.undone.borrow_mut().pop_front()) {
            return Some(told);
        }
        let told = self.told.borrow_mut().pop_front();
        if let (Some(together), Some(told)) = (&self.together, &told) {
            together.shown.borrow_mut().note(told);
        }
        told
    }
}

/// For looking at one file alone: whatever it takes in is taken to be there.
struct Anything;
impl Resolver for Anything {
    fn resolve<'js>(&mut self, _: &Ctx<'js>, _: &str, name: &str, _: Option<ImportAttributes<'js>>) -> rquickjs::Result<String> {
        Ok(name.into())
    }
}
impl Loader for Anything {
    fn load<'js>(&mut self, ctx: &Ctx<'js>, name: &str, _: Option<ImportAttributes<'js>>) -> rquickjs::Result<Module<'js, Declared>> {
        Module::declare(ctx.clone(), name, "")
    }
}

/// Whether a file could run at all.
pub fn check(name: &str, text: &str) -> Result<(), String> {
    let runtime = Runtime::new().map_err(plain)?;
    runtime.set_loader(Anything, Anything);
    let context = Context::full(&runtime).map_err(plain)?;
    context.with(|ctx| Module::declare(ctx.clone(), format!("game/{name}"), text).map(|_| ()).catch(&ctx).map_err(plain))
}

fn big(ctx: Ctx<'_>, x: u64) -> rquickjs::Result<BigInt<'_>> {
    BigInt::from_i64(ctx, x as i64)
}

/// Memory is lent and given back in turn, last first, as command.js does.
fn room<'js>(ctx: &Ctx<'js>, core: &Object<'js>) -> rquickjs::Result<()> {
    let top = Rc::new(Cell::new(8_usize));
    let same = Rc::clone(&top);
    core.set("cw_room", Function::new(ctx.clone(), move |bytes: f64| -> rquickjs::Result<f64> {
        let at = top.get();
        let end = (at + bytes as usize + 7) & !7;
        if end > MEMORY - WORDS {
            return Err(rquickjs::Error::new_from_js_message("list", "engine's memory", "too long a list for one call"));
        }
        top.set(end);
        Ok(at as f64)
    })?)?;
    core.set("cw_free", Function::new(ctx.clone(), move |at: f64, _: f64| same.set(at as usize))?)
}

fn take(args: &[f64], i: &mut usize) -> f64 {
    let x = args.get(*i).copied().unwrap_or(0.0);
    *i += 1;
    x
}
unsafe fn words(said: *const std::ffi::c_char, base: usize) -> f64 {
    if said.is_null() {
        return 0.0;
    }
    let said = std::ffi::CStr::from_ptr(said).to_bytes();
    let many = said.len().min(WORDS - 1);
    let at = MEMORY - WORDS;
    std::ptr::copy_nonoverlapping(said.as_ptr(), (base + at) as *mut u8, many);
    *((base + at + many) as *mut u8) = 0;
    at as f64
}
// w: a world or a model. p: a place in the lent memory. f: a number. u: a whole one. z: a count. t: yes or no. o: nothing. d: a fine number.
// i: a whole one that may be below 0. s: words, which are copied to the lent memory's end.
macro_rules! given {
    ($a:ident $i:ident $b:ident w) => { take($a, &mut $i) as usize as *mut u8 };
    ($a:ident $i:ident $b:ident p) => { match take($a, &mut $i) as usize { 0 => std::ptr::null_mut(), at => ($b + at) as *mut u8 } };
    ($a:ident $i:ident $b:ident f) => { take($a, &mut $i) as f32 };
    ($a:ident $i:ident $b:ident d) => { take($a, &mut $i) };
    ($a:ident $i:ident $b:ident u) => { take($a, &mut $i) as i64 as u32 };
    ($a:ident $i:ident $b:ident i) => { take($a, &mut $i) as i32 };
    ($a:ident $i:ident $b:ident z) => { take($a, &mut $i) as usize };
    ($a:ident $i:ident $b:ident t) => { take($a, &mut $i) != 0.0 };
}
macro_rules! kind {
    (w) => { *mut u8 }; (p) => { *mut u8 }; (f) => { f32 }; (u) => { u32 }; (z) => { usize }; (t) => { bool }; (o) => { () }; (d) => { f64 }; (i) => { i32 };
    (s) => { *const std::ffi::c_char };
}
macro_rules! got {
    ($e:expr, $base:ident s) => { words($e, $base) };
    ($e:expr, $base:ident o) => {{ $e; 0.0 }};
    ($e:expr, $base:ident d) => { $e };
    ($e:expr, $base:ident t) => { f64::from($e) };
    ($e:expr, $base:ident u) => { f64::from($e) };
    ($e:expr, $base:ident i) => { f64::from($e) };
    ($e:expr, $base:ident f) => { f64::from($e) };
    ($e:expr, $base:ident $other:ident) => { $e as usize as f64 };
}
macro_rules! calls {
    ($($name:ident($($k:ident)*) $r:ident;)*) => {
        $(extern "C" { #[allow(improper_ctypes)] fn $name($(_: kind!($k)),*) -> kind!($r); })*
        fn engine_calls<'js>(ctx: &Ctx<'js>, core: &Object<'js>, base: usize, natives: Option<&Natives>) -> rquickjs::Result<()> {
            $({
            let natives = natives.cloned();
            let kind = NATIVES.iter().position(|one| one.new == stringify!($name));
            // what may come back when a step is played again is not freed before the end
            let stays = natives.is_some() && stringify!($name).ends_with("_free") && stringify!($name) != "cf_free";
            core.set(stringify!($name), Function::new(ctx.clone(), move |args: Rest<Coerced<f64>>| -> f64 {
                if stays {
                    return 0.0;
                }
                let args: Vec<f64> = args.0.into_iter().map(|x| x.0).collect();
                let _args = &args[..];
                #[allow(unused_mut, unused_variables)]
                let mut i = 0;
                let made = unsafe { got!($name($(given!(_args i base $k)),*), base $r) };
                if let (Some(kind), Some(natives)) = (kind, &natives) {
                    natives.borrow_mut().now.push((kind, made as usize as *mut u8));
                }
                made
            })?)?;
            })*
            Ok(())
        }
    };
}
macro_rules! big_calls {
    ($($name:ident)*) => {
        $(extern "C" { fn $name(_: *mut u8) -> u64; })*
        fn big_calls<'js>(ctx: &Ctx<'js>, core: &Object<'js>) -> rquickjs::Result<()> {
            $(core.set(stringify!($name), Function::new(ctx.clone(), |ctx: Ctx<'js>, of: f64| big(ctx, unsafe { $name(of as usize as *mut u8) }))?)?;)*
            Ok(())
        }
    };
}

// Every call of the core's that a script can make: build.rs lists them.
include!(concat!(env!("OUT_DIR"), "/calls.rs"));

// --- for C ---

/// A game's script being made ready, then running, and what it last said.
#[derive(Default)]
pub struct Held {
    files: HashMap<String, String>,
    script: Option<Script>,
    said: String,
    told: Told,
}
unsafe fn text(from: *const u8, length: usize) -> String {
    String::from_utf8_lossy(std::slice::from_raw_parts(from, length)).into_owned()
}
#[no_mangle]
pub extern "C" fn cg_new() -> *mut Held {
    Box::into_raw(Box::default())
}
#[no_mangle]
pub unsafe extern "C" fn cg_free(held: *mut Held) {
    drop(Box::from_raw(held));
}
#[no_mangle]
pub unsafe extern "C" fn cg_file(held: *mut Held, name: *const u8, name_length: usize, body: *const u8, length: usize) {
    (*held).files.insert(text(name, name_length), text(body, length));
}
/// The calls below say no when it went wrong; `cg_said` is what, or the answer.
#[no_mangle]
pub unsafe extern "C" fn cg_start(held: *mut Held) -> bool {
    (*held).script = None;
    match Script::new((*held).files.clone()) {
        Ok(script) => (*held).script = Some(script),
        Err(error) => (*held).said = error,
    }
    (*held).script.is_some()
}
/// A game that is played together as it is now; null for another.
#[no_mangle]
pub unsafe extern "C" fn cg_keep(held: *const Held) -> *mut Kept {
    (*held).script.as_ref().and_then(Script::keep).map_or(std::ptr::null_mut(), |kept| Box::into_raw(Box::new(kept)))
}
#[no_mangle]
pub unsafe extern "C" fn cg_go_back(held: *const Held, to: *const Kept) {
    if let Some(script) = &(*held).script {
        script.go_back(&*to);
    }
}
#[no_mangle]
pub unsafe extern "C" fn cg_forget(kept: *mut Kept) {
    if !kept.is_null() {
        drop(Box::from_raw(kept));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cg_step(held: *mut Held, seconds: f64, keys: *const u8, length: usize, pressed: *const u8, pressed_length: usize) -> bool {
    let Some(script) = &(*held).script else { return true };
    match script.step(seconds, &text(keys, length), &text(pressed, pressed_length)) {
        Ok(()) => true,
        Err(error) => {
            (*held).said = error;
            false
        }
    }
}
#[no_mangle]
pub unsafe extern "C" fn cg_eval(held: *mut Held, code: *const u8, length: usize) -> bool {
    let found = (*held).script.as_ref().map_or(Err("no game is running".into()), |script| script.eval(&text(code, length)));
    let good = found.is_ok();
    (*held).said = found.unwrap_or_else(|error| error);
    good
}
#[no_mangle]
pub unsafe extern "C" fn cg_check(held: *mut Held, name: *const u8, name_length: usize, body: *const u8, length: usize) -> bool {
    let found = check(&text(name, name_length), &text(body, length));
    let good = found.is_ok();
    (*held).said = found.err().unwrap_or_default();
    good
}
#[no_mangle]
pub unsafe extern "C" fn cg_said(held: *const Held, length: *mut usize) -> *const u8 {
    let said = &(*held).said;
    *length = said.len();
    said.as_ptr()
}
#[repr(C)]
pub struct Shown {
    what: *const u8,
    length: usize,
    points: *const f32,
    point_numbers: usize,
    corners: *const u32,
    corner_count: usize,
}
/// The next thing to show; good until the next call.
#[no_mangle]
pub unsafe extern "C" fn cg_next(held: *mut Held, out: *mut Shown) -> bool {
    let Some(told) = (*held).script.as_ref().and_then(Script::next) else { return false };
    (*held).told = told;
    let told = &(*held).told;
    *out = Shown { what: told.what.as_ptr(), length: told.what.len(), points: told.points.as_ptr(), point_numbers: told.points.len(), corners: told.corners.as_ptr(), corner_count: told.corners.len() };
    true
}
/// Eight numbers a node: its place, its turn, and 1 when it changed.
#[no_mangle]
pub unsafe extern "C" fn cg_places(held: *const Held, count: *mut usize) -> *mut f32 {
    *count = THINGS;
    (*held).script.as_ref().map_or(std::ptr::null_mut(), |script| script.places)
}
