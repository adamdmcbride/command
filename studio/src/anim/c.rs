//! The same for C, for the engine's binding. Places are 7 numbers: x y z, then a turn x y z w. Text given back is good until
//! the next call. Every `Anim` pointer is one `ca_new` gave and `ca_free` has not taken.
use super::body::{moves, Rig};
use super::clip::{Clip, Event};
use super::crowd::{Character, Crowd, Kind};
use super::machine::{usual, Machine};
use super::pick::people;
use super::retarget::retarget;
use super::{Bone, Place, Skeleton};
use crate::physics::math::{v, Turn, V};
use super::crowd::Moment;
use crate::physics::World;
use std::ffi::{c_char, CStr, CString};

pub struct Anim {
    crowd: Crowd,
    bones: Vec<Bone>,
    said: CString,
}

unsafe fn read(p: *const f32) -> V {
    v(*p, *p.add(1), *p.add(2))
}
unsafe fn read_place(p: *const f32) -> Place {
    Place { at: read(p), turn: Turn { v: read(p.add(3)), w: *p.add(6) }.unit() }
}
unsafe fn write(p: *mut f32, place: Place) {
    let (a, t) = (place.at, place.turn);
    [a.x, a.y, a.z, t.v.x, t.v.y, t.v.z, t.w].iter().enumerate().for_each(|(i, x)| *p.add(i) = *x);
}
unsafe fn words(p: *const c_char) -> String {
    CStr::from_ptr(p).to_string_lossy().into_owned()
}

impl Anim {
    fn say(&mut self, text: &str) -> *const c_char {
        self.said = CString::new(text.replace('\0', "")).unwrap_or_default();
        self.said.as_ptr()
    }
    fn done(&mut self, result: Result<(), String>) -> bool {
        if let Err(wrong) = &result {
            self.say(wrong);
        }
        result.is_ok()
    }
    /// A new skeleton: everything else starts over.
    fn start(&mut self, skeleton: Skeleton, front: V) -> Result<(), String> {
        let rig = Rig::find(&skeleton, front);
        let wrong = rig.as_ref().err().cloned();
        let (threads, near) = (self.crowd.most_threads, self.crowd.near);
        self.crowd = Crowd::new(Kind { skeleton, rig: rig.ok(), ..Kind::default() });
        (self.crowd.most_threads, self.crowd.near) = (threads, near);
        wrong.map_or(Ok(()), Err)
    }
    fn states(&mut self, text: &str) -> Result<(), String> {
        let machine = Machine::read(text, &self.crowd.kind.clips, &self.crowd.kind.skeleton)?;
        self.crowd.set_machine(machine);
        Ok(())
    }
    /// A clip takes the place of one of its name.
    fn clip(&mut self, mut clip: Clip) {
        clip.thin(&self.crowd.kind.skeleton);
        let clips = &mut self.crowd.kind.clips;
        match clips.iter_mut().find(|old| old.name == clip.name) {
            Some(old) => *old = clip,
            None => clips.push(clip),
        }
    }
    unsafe fn with(&mut self, id: u32, change: impl FnOnce(&mut Character)) {
        if let Some(one) = self.crowd.change(id as usize) {
            change(one);
        }
    }
}

#[no_mangle]
pub extern "C" fn ca_new() -> *mut Anim {
    Box::into_raw(Box::new(Anim { crowd: Crowd::new(Kind::default()), bones: Vec::new(), said: CString::default() }))
}
#[no_mangle]
pub unsafe extern "C" fn ca_free(a: *mut Anim) {
    drop(Box::from_raw(a));
}
#[no_mangle]
pub unsafe extern "C" fn ca_keep_first(a: *mut Anim, count: usize) {
    (*a).crowd.keep_first(count);
}
#[no_mangle]
pub unsafe extern "C" fn ca_copy(a: *const Anim) -> *mut Moment {
    Box::into_raw(Box::new((*a).crowd.moment()))
}
#[no_mangle]
pub unsafe extern "C" fn ca_become(a: *mut Anim, to: *const Moment) {
    (*a).crowd.go_back(&*to);
}
#[no_mangle]
pub unsafe extern "C" fn ca_forget(moment: *mut Moment) {
    drop(Box::from_raw(moment));
}
/// What went wrong in the last call that returned false.
#[no_mangle]
pub unsafe extern "C" fn ca_wrong(a: *const Anim) -> *const c_char {
    (*a).said.as_ptr()
}
#[no_mangle]
pub unsafe extern "C" fn ca_set(a: *mut Anim, threads: usize, near: f32) {
    ((*a).crowd.most_threads, (*a).crowd.near) = (threads, near.max(0.0));
}
#[no_mangle]
pub unsafe extern "C" fn ca_person(a: *mut Anim, height: f32) -> bool {
    let result = (*a).start(Skeleton::person(height), v(0.0, 0.0, -1.0));
    (*a).done(result)
}
/// One more bone for `ca_ready`; `parent` below 0: none.
#[no_mangle]
pub unsafe extern "C" fn ca_bone(a: *mut Anim, name: *const c_char, parent: i32, rest: *const f32, thick: f32) -> usize {
    (*a).bones.push(Bone { name: words(name), parent: usize::try_from(parent).ok(), rest: read_place(rest), thick });
    (*a).bones.len() - 1
}
/// Makes the skeleton of the bones given. False if it is none; `legs` says whether it found legs to walk on.
#[no_mangle]
pub unsafe extern "C" fn ca_ready(a: *mut Anim, front: *const f32, legs: *mut bool) -> bool {
    let bones = std::mem::take(&mut (*a).bones);
    let result = Skeleton::new(bones).map(|skeleton| *legs = (*a).start(skeleton, read(front)).is_ok());
    (*a).done(result)
}
/// Makes the usual clips and states.
#[no_mangle]
pub unsafe extern "C" fn ca_moves(a: *mut Anim, walk: f32, run: f32) -> bool {
    let a = &mut *a;
    let Some(rig) = a.crowd.kind.rig.clone() else {
        return a.done(Err("no legs to walk on: name the bones at their ends foot.L and foot.R, each below a shin, a thigh and the hips".into()));
    };
    for clip in moves(&a.crowd.kind.skeleton, &rig, walk, run) {
        a.clip(clip);
    }
    if rig.legs.len() == 2 && rig.arms.len() == 2 {
        a.crowd.kind.clips.retain(|clip| !clip.name.starts_with("recorded "));
        // a body whose bones do not match goes on as it was made
        a.crowd.kind.clips.extend(people(&a.crowd.kind.skeleton, &rig).unwrap_or_default());
    }
    let result = a.states(&usual(walk, run));
    a.done(result)
}
/// `places`: 7 numbers for each bone, frame after frame. `root`: the bone whose way over the ground is root motion; below 0: none.
/// After bones given with `ca_bone`, the places are those of the skeleton they make.
#[no_mangle]
pub unsafe extern "C" fn ca_clip(a: *mut Anim, name: *const c_char, places: *const f32, frames: usize, seconds: f32, loops: bool, root: i32) -> bool {
    let a = &mut *a;
    let (bones, theirs) = (a.crowd.kind.skeleton.bones.len(), std::mem::take(&mut a.bones));
    let other = !theirs.is_empty();
    let count = frames * if other { theirs.len() } else { bones };
    let places: Vec<Place> = (0..count).map(|i| read_place(places.add(i * 7))).collect();
    let places = if other { Skeleton::new(theirs).and_then(|theirs| retarget(&theirs, &a.crowd.kind.skeleton, &places)) } else { Ok(places) };
    let result = places.and_then(|places| Clip::new(&words(name), seconds, loops, bones, places)).map(|mut clip| {
        if let Some(root) = usize::try_from(root).ok().filter(|root| *root < bones) {
            clip.take_root(root);
        }
        if let Some(rig) = &a.crowd.kind.rig {
            clip.find_planted(&a.crowd.kind.skeleton, rig);
        }
        a.clip(clip);
    });
    a.done(result)
}
/// A clip of poses told in text.
#[no_mangle]
pub unsafe extern "C" fn ca_poses(a: *mut Anim, name: *const c_char, text: *const c_char) -> bool {
    let a = &mut *a;
    let kind = &a.crowd.kind;
    let mut stands = kind.skeleton.pose();
    if let Some(idle) = kind.clips.iter().find(|clip| clip.name == "idle") {
        idle.lay(0.0, 1.0, None, &mut stands);
    }
    let result = super::poses::read(&words(name), &words(text), &kind.skeleton, kind.rig.as_ref(), &stands).map(|clip| a.clip(clip));
    a.done(result)
}
#[no_mangle]
pub unsafe extern "C" fn ca_act(a: *mut Anim, id: u32, name: *const c_char, speed: f32) -> bool {
    let name = words(name);
    let clip = (*a).crowd.kind.clips.iter().position(|clip| clip.name == name);
    if clip.is_none() && !name.is_empty() {
        return (*a).done(Err(format!("no clip {name}")));
    }
    (*a).with(id, |one| one.act(clip, speed.max(0.01)));
    true
}
#[no_mangle]
pub unsafe extern "C" fn ca_acting(a: *mut Anim, id: u32) -> *const c_char {
    let clip = (*a).crowd.get(id as usize).and_then(Character::acting);
    let name = clip.map_or(String::new(), |clip| (&(*a).crowd.kind.clips)[clip].name.clone());
    (*a).say(&name)
}
#[no_mangle]
pub unsafe extern "C" fn ca_event(a: *mut Anim, clip: *const c_char, at: f32, name: *const c_char) -> bool {
    let (clip, name) = (words(clip), words(name));
    let found = (*a).crowd.kind.clips.iter_mut().find(|one| one.name == clip).map(|one| one.events.push(Event { at, name }));
    (*a).done(found.ok_or(format!("no clip {clip}")))
}
#[no_mangle]
pub unsafe extern "C" fn ca_states(a: *mut Anim, text: *const c_char) -> bool {
    let result = (*a).states(&words(text));
    (*a).done(result)
}
#[no_mangle]
pub unsafe extern "C" fn ca_clip_names(a: *mut Anim) -> *const c_char {
    let names: Vec<&str> = (*a).crowd.kind.clips.iter().map(|clip| clip.name.as_str()).collect();
    let names = names.join("\n");
    (*a).say(&names)
}
#[no_mangle]
pub unsafe extern "C" fn ca_bones(a: *const Anim) -> usize {
    (*a).crowd.kind.skeleton.bones.len()
}
#[no_mangle]
pub unsafe extern "C" fn ca_find(a: *const Anim, name: *const c_char) -> i32 {
    (*a).crowd.kind.skeleton.find(&words(name)).map_or(-1, |i| i as i32)
}
#[no_mangle]
pub unsafe extern "C" fn ca_rest(a: *const Anim, bone: usize, out: *mut f32) {
    let skeleton = &(*a).crowd.kind.skeleton;
    if let Some(place) = skeleton.rest.get(bone) {
        write(out, *place);
    }
}
/// The same told from its parent.
#[no_mangle]
pub unsafe extern "C" fn ca_rest_local(a: *const Anim, bone: usize, out: *mut f32) {
    let skeleton = &(*a).crowd.kind.skeleton;
    if let Some(bone) = skeleton.bones.get(bone) {
        write(out, bone.rest);
    }
}
/// Four bones and weights for each point.
#[no_mangle]
pub unsafe extern "C" fn ca_weights(a: *const Anim, points: *const f32, count: usize, bones: *mut i32, weights: *mut f32) {
    for i in 0..count {
        for (k, (bone, weight)) in (*a).crowd.kind.skeleton.weights(read(points.add(i * 3))).into_iter().enumerate() {
            *bones.add(i * 4 + k) = i32::from(bone);
            *weights.add(i * 4 + k) = weight;
        }
    }
}
#[no_mangle]
pub unsafe extern "C" fn ca_add(a: *mut Anim, at: *const f32, facing: *const f32) -> u32 {
    (*a).crowd.add(read(at), read(facing)) as u32
}
#[no_mangle]
pub unsafe extern "C" fn ca_remove(a: *mut Anim, id: u32) {
    (*a).crowd.remove(id as usize);
}
#[no_mangle]
pub unsafe extern "C" fn ca_has(a: *const Anim, id: u32) -> bool {
    (*a).crowd.get(id as usize).is_some()
}
#[no_mangle]
pub unsafe extern "C" fn ca_walker(a: *mut Anim, id: u32, body: u32) {
    (*a).with(id, |one| one.walker = Some(body));
}
#[no_mangle]
pub unsafe extern "C" fn ca_drive(a: *mut Anim, id: u32, at: *const f32, velocity: *const f32, floor: bool) {
    let (at, velocity) = (read(at), read(velocity));
    (*a).with(id, |one| (one.walker, one.rooted, one.at, one.velocity, one.floor) = (None, false, at, velocity, floor));
}
#[no_mangle]
pub unsafe extern "C" fn ca_rooted(a: *mut Anim, id: u32, on: bool) {
    (*a).with(id, |one| one.rooted = on);
}
/// what: 0 face a direction, 1 look at a place, 2 and 3 a hand on a place. `at` null: no more.
#[no_mangle]
pub unsafe extern "C" fn ca_aim(a: *mut Anim, id: u32, what: u32, at: *const f32) {
    let to = if at.is_null() { None } else { Some(read(at)) };
    (*a).with(id, |one| match what {
        0 => one.face = to,
        1 => one.look = to,
        _ => one.hands[(what as usize - 2) & 1] = to,
    });
}
#[no_mangle]
pub unsafe extern "C" fn ca_set_value(a: *mut Anim, id: u32, name: *const c_char, x: f32) -> bool {
    let name = words(name);
    let result = (*a).crowd.kind.machine.value(&name).ok_or(format!("no state asks for {name}"));
    let result = result.map(|i| (*a).with(id, |one| one.values[i] = x));
    (*a).done(result)
}
#[no_mangle]
pub unsafe extern "C" fn ca_value(a: *const Anim, id: u32, name: *const c_char) -> f32 {
    let i = (*a).crowd.kind.machine.value(&words(name));
    i.zip((*a).crowd.get(id as usize)).map_or(0.0, |(i, one)| one.values[i])
}
#[no_mangle]
pub unsafe extern "C" fn ca_update(a: *mut Anim, dt: f32, eye: *const f32, world: *const World) {
    (*a).crowd.update(dt, read(eye), world.as_ref());
}
#[no_mangle]
pub unsafe extern "C" fn ca_count(a: *const Anim) -> usize {
    (*a).crowd.count()
}
/// Where it stands. Returns whether it was posed anew.
#[no_mangle]
pub unsafe extern "C" fn ca_place(a: *const Anim, id: u32, out: *mut f32) -> bool {
    (*a).crowd.get(id as usize).is_some_and(|one| {
        write(out, one.place((*a).crowd.front()));
        one.fresh
    })
}
/// A bone, told from where its character stands.
#[no_mangle]
pub unsafe extern "C" fn ca_model(a: *const Anim, id: u32, bone: usize, out: *mut f32) {
    if let Some(place) = (*a).crowd.get(id as usize).and_then(|one| one.model.get(bone)) {
        write(out, *place);
    }
}
/// What a character plays: its clip, how far through it is, how many times a second. False if there is more to see than that.
#[no_mangle]
pub unsafe extern "C" fn ca_playing(a: *const Anim, id: u32, clip: *mut u32, phase: *mut f32, pace: *mut f32) -> bool {
    let Some(one) = (*a).crowd.get(id as usize) else { return false };
    let playing = one.playing();
    (*clip, *phase, *pace) = (playing.0 as u32, playing.1, playing.2);
    (*a).crowd.plain(id as usize)
}
/// A clip as poses evenly spaced (of a long recording only its first: no one far off plays it), as `ca_skin` tells them. Returns how many frames there are; writes none if `out` is null.
#[no_mangle]
pub unsafe extern "C" fn ca_tape(a: *const Anim, clip: usize, out: *mut f32, seconds: *mut f32, loops: *mut bool) -> usize {
    let kind = &(*a).crowd.kind;
    let Some(clip) = kind.clips.get(clip) else { return 0 };
    (*seconds, *loops) = (clip.seconds, clip.loops);
    let (frames, bones) = (if clip.name.starts_with("recorded ") { 1 } else { clip.frames() }, kind.skeleton.bones.len());
    let (mut pose, mut model, mut skin) = (kind.skeleton.pose(), Vec::new(), vec![Place::NONE; bones]);
    for frame in (0..frames).filter(|_| !out.is_null()) {
        clip.lay(clip.time(frame), 1.0, None, &mut pose);
        kind.skeleton.model(&pose, &mut model);
        kind.skeleton.skin(&model, &mut skin);
        skin.iter().enumerate().for_each(|(i, place)| write(out.add((frame * bones + i) * 7), *place));
    }
    frames
}
/// Every bone's place, told from its parent.
#[no_mangle]
pub unsafe extern "C" fn ca_pose(a: *const Anim, id: u32, out: *mut f32) {
    let Some(one) = (*a).crowd.get(id as usize) else { return };
    for (i, bone) in (*a).crowd.kind.skeleton.bones.iter().enumerate() {
        write(out.add(i * 7), bone.parent.map_or(one.model[i], |p| one.model[i].on(one.model[p].back())));
    }
}
/// How each bone moves the points of a model that rests where its character stands: 7 numbers a bone.
#[no_mangle]
pub unsafe extern "C" fn ca_skin(a: *const Anim, id: u32, out: *mut f32) {
    let Some(one) = (*a).crowd.get(id as usize) else { return };
    let mut skin = vec![Place::NONE; one.model.len()];
    (*a).crowd.kind.skeleton.skin(&one.model, &mut skin);
    skin.iter().enumerate().for_each(|(i, place)| write(out.add(i * 7), *place));
}
#[no_mangle]
pub unsafe extern "C" fn ca_moved(a: *const Anim, id: u32, out: *mut f32) {
    if let Some(one) = (*a).crowd.get(id as usize) {
        write(out, one.moved);
    }
}
#[no_mangle]
pub unsafe extern "C" fn ca_state(a: *mut Anim, id: u32) -> *const c_char {
    let name = (*a).crowd.state(id as usize).unwrap_or("").to_string();
    (*a).say(&name)
}
#[no_mangle]
pub unsafe extern "C" fn ca_trace(a: *mut Anim, id: u32) -> *const c_char {
    let text = (*a).crowd.get(id as usize).map_or(String::new(), |one| one.trace.join("\n"));
    (*a).say(&text)
}
/// One event of a character, and it is gone; null if there is none.
#[no_mangle]
pub unsafe extern "C" fn ca_took(a: *mut Anim, id: u32) -> *const c_char {
    let Some((clip, event)) = (*a).crowd.change(id as usize).filter(|one| !one.events.is_empty()).map(|one| one.events.remove(0)) else { return std::ptr::null() };
    let clips = &(*a).crowd.kind.clips;
    let name = clips.get(clip as usize).and_then(|clip| clip.events.get(event as usize)).map_or(String::new(), |event| event.name.clone());
    (*a).say(&name)
}
#[no_mangle]
pub unsafe extern "C" fn ca_hash(a: *const Anim) -> u64 {
    (*a).crowd.hash()
}
