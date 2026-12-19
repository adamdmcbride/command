// The engine's physics and modelling in JavaScript, in the app and in a web page. The classes and their calls are the ones games use in the app. A place is [x, y, z] or anything with x, y and z; a turn is [x, y, z, w].
let core, memory, room, floats, whole;
const ROOM = 256; // bytes kept for a call's numbers

/// Starts the engine. `wasm`: command.wasm's address, or its bytes.
export async function start(wasm = new URL('./command.wasm', import.meta.url)) {
  if (core) return;
  let fault = '';
  const page = { fault: (at, length) => { fault = new TextDecoder().decode(new Uint8Array(memory.buffer, at, length)); console.error(fault); } };
  let made;
  if (wasm instanceof ArrayBuffer || ArrayBuffer.isView(wasm)) {
    made = await WebAssembly.instantiate(wasm, { page });
  } else {
    const answer = await fetch(wasm);
    if (!answer.ok) throw new Error(`${wasm}: ${answer.status}`);
    // a server that does not know the type still works, a little slower
    made = answer.headers.get('content-type')?.startsWith('application/wasm')
      ? await WebAssembly.instantiateStreaming(answer, { page })
      : await WebAssembly.instantiate(await answer.arrayBuffer(), { page });
  }
  memory = made.instance.exports.memory;
  made.instance.exports.cw_start();
  use(made.instance.exports);
}
/// The engine's calls, and its memory.
export function use(calls, buffer) {
  if (buffer) memory = { buffer };
  room = calls.cw_room(ROOM);
  core = calls;
  Math.sin = core.cn_sin; // the same to the last bit on every machine
  Math.cos = core.cn_cos;
}

/// The plain calls (cp_ for physics, cm_ for models, cw_ for memory), for tests.
export const calls = () => core;
/// The engine's memory as 32-bit numbers; it moves when it grows, so ask each time.
export function views() {
  if (floats?.buffer !== memory.buffer) [floats, whole] = [new Float32Array(memory.buffer), new Uint32Array(memory.buffer)];
  return { floats, whole };
}

// Writes numbers into the room, `slot` numbers in, and returns where.
function put(slot, numbers) {
  views().floats.set(numbers, room / 4 + slot);
  return room + slot * 4;
}
const three = (p) => Array.isArray(p) || ArrayBuffer.isView(p) ? [p[0], p[1], p[2]] : [p.x, p.y, p.z];
const four = (q) => Array.isArray(q) || ArrayBuffer.isView(q) ? [q[0], q[1], q[2], q[3]] : [q.x, q.y, q.z, q.w];
const ask = (good, text) => { if (!good) throw new Error(text); };
const NONE = [0, 0, 0, 1];

// Lends the engine a long list for one call.
function lend(numbers, call) {
  const bytes = numbers.length * 4, at = core.cw_room(bytes);
  views().floats.set(numbers, at / 4);
  try { return call(at); } finally { core.cw_free(at, bytes); }
}

const worlds = new FinalizationRegistry((world) => core.cp_free(world));

export class CommandPhysics {
  #world;
  constructor() {
    ask(core, 'call start() first, and wait for it');
    this.#world = core.cp_new();
    worlds.register(this, this.#world);
  }
  #body(size, at, turn, mass) { return core.cp_add(this.#world, put(0, size), put(3, three(at)), put(6, four(turn)), mass) >>> 0; }
  set_gravity(gravity) { core.cp_gravity(this.#world, put(0, three(gravity))); }
  add_box(size, at, mass, turn = NONE) {
    const s = three(size);
    ask(s.every((x) => x > 0), 'a box needs a size above 0 each way');
    return this.#body(s.map((x) => x * 0.5), at, turn, mass);
  }
  add_sphere(radius, at, mass) {
    ask(radius > 0, 'a sphere needs a radius above 0');
    return this.#body([radius, 0, 0], at, NONE, mass);
  }
  add_capsule(radius, height, at, mass, turn = NONE) {
    ask(radius > 0 && height > radius * 2, 'a capsule needs a radius above 0 and a height above twice that');
    return this.#body([radius, 0, height * 0.5 - radius], at, turn, mass);
  }
  /// edge: walkers stop at its edge.
  add_ground(heights, wide, cell, at, edge = true) {
    ask(wide >= 2 && heights.length % wide === 0 && heights.length / wide >= 2 && cell > 0, 'ground needs rows of `wide` heights, at least 2 by 2');
    const id = lend(heights, (list) => core.cp_add_land(this.#world, list, wide, heights.length / wide, cell, put(0, three(at)))) >>> 0;
    ask(id !== 0xffffffff, 'ground needs heights that are numbers');
    if (!edge) core.cp_open(this.#world, id);
    return id;
  }
  /// A lump round these points ([x, y, z, x, ...], 44 of them at the most).
  add_hull(points, at, mass, turn = NONE) {
    const id = lend(points, (list) => core.cp_add_hull(this.#world, list, points.length / 3, put(0, three(at)), put(3, four(turn)), mass)) >>> 0;
    ask(id !== 0xffffffff, 'a hull needs points that are numbers');
    return id;
  }
  /// A surface that never moves: points [x, y, z, x, ...] and three corners a triangle, as three.js has them.
  add_mesh(points, corners, at, turn = NONE) {
    const id = lend(points, (list) => lend(new Float32Array(Uint32Array.from(corners).buffer), (which) =>
      core.cp_add_mesh(this.#world, list, points.length / 3, which, corners.length, put(0, three(at)), put(3, four(turn))))) >>> 0;
    ask(id !== 0xffffffff, 'a mesh needs triangles');
    return id;
  }
  /// Another surface for a mesh's body; false if it is none.
  set_mesh(body, points, corners) {
    return lend(points, (list) => lend(new Float32Array(Uint32Array.from(corners).buffer), (which) =>
      core.cp_set_mesh(this.#world, body, list, points.length / 3, which, corners.length))) !== 0;
  }
  add_walker(radius, height, at, mass) {
    ask(radius > 0 && height > radius * 2 && mass > 0, 'a walker needs a radius and a mass above 0 and a height above twice the radius');
    return core.cp_add_walker(this.#world, radius, height, put(0, three(at)), mass) >>> 0;
  }
  walk(walker, velocity, jump = 0) { core.cp_walk(this.#world, walker, put(0, three(velocity)), jump); }
  on_floor(walker) { return core.cp_on_floor(this.#world, walker) !== 0; }
  set_layers(body, layer, mask, ghost = false) { core.cp_meets(this.#world, body, layer, mask, ghost); }
  #tie(kind, a, b, at_a, at_b, axis, length) {
    const joint = core.cp_tie(this.#world, kind, a, b, put(0, three(at_a)), put(3, three(at_b)), put(6, three(axis)), length) >>> 0;
    ask(joint !== 0xffffffff, 'a joint needs two different bodies');
    return joint;
  }
  add_ball_joint(a, b, at) { return this.#tie(0, a, b, at, at, [0, 0, 0], 0); }
  add_hinge(a, b, at, axis) { return this.#tie(1, a, b, at, at, axis, 0); }
  add_weld(a, b, at) { return this.#tie(2, a, b, at, at, [0, 0, 0], 0); }
  add_rope(a, b, at_a, at_b, length) { return this.#tie(3, a, b, at_a, at_b, [0, 0, 0], length); }
  add_rod(a, b, at_a, at_b, length) { return this.#tie(4, a, b, at_a, at_b, [0, 0, 0], length); }
  set_motor(joint, speed, twist) { core.cp_motor(this.#world, joint, speed, twist); }
  remove_joint(joint) { core.cp_untie(this.#world, joint); }
  // Cloth, ropes and jelly have numbers of their own.
  #soft(id) {
    ask(id >>> 0 !== 0xffffffff, 'it could not be made of that');
    return id >>> 0;
  }
  #sheet(call, points, corners, ...how) {
    return this.#soft(lend(points, (list) => lend(new Float32Array(Uint32Array.from(corners).buffer), (which) => call(this.#world, list, points.length / 3, which, corners.length, ...how))));
  }
  /// Cloth: points [x, y, z, x, ...] in the world and three corners a triangle; kilograms a square metre; stiff 0 to 1.
  add_cloth(points, corners, weight = 0.2, stiff = 0.1) { return this.#sheet(core.cp_add_cloth, points, corners, weight, stiff); }
  /// Jelly: a closed mesh, in the same way.
  add_jelly(points, corners, mass, firm = 0.5) { return this.#sheet(core.cp_add_jelly, points, corners, mass, firm); }
  /// A rope that bends, between places on two bodies (-1: none).
  add_line(from, to, a = -1, b = -1, slack = 1, radius = 0.03) {
    const [p, q] = [three(from), three(to)];
    return this.#soft(core.cp_add_line(this.#world, put(0, p), put(3, q), Math.hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) * slack, radius, 0.1, a, b));
  }
  /// Holds what of it is near a place to a body, or (-1) there.
  pin(soft, at, radius, body = -1) { core.cp_soft_pin(this.#world, soft, put(0, three(at)), radius, body, put(3, [0, 0, 0, ...NONE])); }
  unpin(soft) { core.cp_soft_unpin(this.#world, soft); }
  cut(line, part) { core.cp_soft_cut(this.#world, line, part); }
  /// Where its points are: [x, y, z, x, ...].
  get_points(soft) {
    const many = core.cp_soft_count(this.#world, soft) * 3;
    return given(many * 4, Float32Array, (at) => core.cp_soft_read(this.#world, soft, at));
  }
  remove_soft(soft) { core.cp_soft_remove(this.#world, soft); }
  set_wind(wind) { core.cp_wind(this.#world, 0, put(0, three(wind))); }
  /// A sea, which has no bottom but what ground there is, with waves so high.
  set_sea(level, waves = 0) { core.cp_sea(this.#world, level, waves, 1, 0, 0); }
  /// Fills the hollow of the ground at a place with water, as high as the place.
  fill(at) { return core.cp_fill(this.#world, put(0, three(at))) !== 0; }
  /// So many cubic metres more water at a place on ground; below 0 takes it away. A spring: each step.
  pour(at, amount) { return core.cp_pour(this.#world, put(0, three(at)), amount) !== 0; }
  /// So many metres of rain on all the ground.
  rain(deep) { core.cp_rain(this.#world, deep); }
  /// Other heights for ground, as many: dug.
  set_ground(body, heights) { return lend(heights, (list) => core.cp_set_land(this.#world, body, list, heights.length)) !== 0; }
  /// The water at a place: { top, depth, flow }, or null.
  water_at(at) {
    const [x, , z] = three(at);
    if (!core.cp_water(this.#world, x, z, room)) return null;
    const { floats } = views(), i = room / 4;
    return { top: floats[i], depth: floats[i + 1], flow: [floats[i + 2], floats[i + 3], floats[i + 4]] };
  }
  /// How much of a body is under water, 0 to 1.
  in_water(body) { return core.cp_wet(this.#world, body); }
  /// Drives a body in water as a boat, its front at -z: each step.
  sail(body, gas, steer = 0, speed = 8) { core.cp_sail(this.#world, body, gas, steer, speed); }
  remove(body) { core.cp_remove(this.#world, body); }
  set_surface(body, friction, bounce) { core.cp_surface(this.#world, body, friction, bounce); }
  step(seconds) { core.cp_step(this.#world, seconds); }
  has(body) { return core.cp_get(this.#world, body, room) !== 0; }
  #get(body, first, count) {
    ask(core.cp_get(this.#world, body, room), 'no such body');
    return Array.from(views().floats.subarray(room / 4 + first, room / 4 + first + count));
  }
  get_transform(body) {
    const all = this.#get(body, 0, 7);
    return { at: all.slice(0, 3), turn: all.slice(3) };
  }
  get_velocity(body) { return this.#get(body, 7, 3); }
  get_spin(body) { return this.#get(body, 10, 3); }
  set_motion(body, velocity, spin) { core.cp_set_motion(this.#world, body, put(0, three(velocity)), put(3, three(spin))); }
  set_transform(body, at, turn = NONE) { core.cp_place(this.#world, body, put(0, three(at)), put(3, four(turn))); }
  push(body, push, at) { core.cp_push(this.#world, body, put(0, three(push)), put(3, three(at))); }
  /// The first body on the way: { body, position, normal }, or null.
  ray(from, to) {
    const body = core.cp_ray(this.#world, put(0, three(from)), put(3, three(to)), room + 24) >>> 0;
    if (body === 0xffffffff) return null;
    const out = Array.from(views().floats.subarray(room / 4 + 6, room / 4 + 12));
    return { body, position: out.slice(0, 3), normal: out.slice(3) };
  }
  #sweep(size, from, turn, to) {
    const body = core.cp_sweep(this.#world, put(0, size), put(3, three(from)), put(6, four(turn)), put(10, three(to)), room + 52) >>> 0;
    if (body === 0xffffffff) return null;
    const out = Array.from(views().floats.subarray(room / 4 + 13, room / 4 + 20));
    return { body, position: out.slice(0, 3), normal: out.slice(3, 6), part: out[6] };
  }
  /// The first body in the way of a shape, but for what it is in already: as ray, and what part of the way it gets.
  sweep_box(size, from, to, turn = NONE) { return this.#sweep(three(size).map((x) => x * 0.5), from, turn, to); }
  sweep_sphere(radius, from, to) { return this.#sweep([radius, 0, 0], from, NONE, to); }
  sweep_capsule(radius, height, from, to) { return this.#sweep([radius, 0, Math.max(height * 0.5 - radius, 0)], from, NONE, to); }
  set_fast(body, fast = true) { core.cp_fast(this.#world, body, fast); }
  /// Everything in the world as bytes, for load, here or in another page with the same build.
  save() {
    const many = core.cp_keep(this.#world);
    return given(many, Uint8Array, (at) => core.cp_saved(this.#world, at, many));
  }
  load(saved) {
    const at = core.cw_room(saved.length);
    new Uint8Array(memory.buffer).set(saved, at);
    try { return core.cp_load(this.#world, at, saved.length) !== 0; } finally { core.cw_free(at, saved.length); }
  }
  /// The pairs of bodies that began to touch in the last step: [[a, b], ...].
  get_began() {
    const count = core.cp_began(this.#world, 0, 0);
    return lend(new Float32Array(count * 2), (at) => {
      core.cp_began(this.#world, at, count);
      const { whole } = views();
      return Array.from({ length: count }, (_, i) => [whole[at / 4 + i * 2], whole[at / 4 + i * 2 + 1]]);
    });
  }
  /// For the engine's other calls.
  get_handle() { return this.#world; }
  get_count() { return core.cp_count(this.#world); }
  get_awake() { return core.cp_awake(this.#world); }
  /// One number for everything's place and motion: the same here and in the app.
  get_hash() { return BigInt.asUintN(64, core.cp_hash(this.#world)); }
}

const models = new FinalizationRegistry((model) => core.cm_free(model));
const radians = (degrees) => degrees * (Math.PI / 180);

export class CommandModel {
  #model;
  #paints = [];
  constructor() {
    ask(core, 'call start() first, and wait for it');
    this.#model = core.cm_new();
    models.register(this, this.#model);
  }
  #change(kind, p, w = 0) {
    ask(core.cm_parts(this.#model) > 0, 'start with a shape: box, ball, cylinder, cone, ring, sheet, prism, lathe or pipe');
    core.cm_do(this.#model, kind, ...three(p), w);
  }
  #shape(kind, a, b, c, d) { core.cm_shape(this.#model, kind, a, b, c, d); }
  box(size) { this.#shape(0, ...three(size), 0); }
  ball(radius, sides = 24) { this.#shape(1, radius, sides, 0, 0); }
  cylinder(radius, height, sides = 24) { this.#shape(2, radius, radius, height, sides); }
  cone(low, high, height, sides = 24) { this.#shape(2, low, high, height, sides); }
  ring(radius, thickness, sides = 24) { this.#shape(3, radius, thickness, sides, 0); }
  sheet(size, across = 1, along = 1) { this.#shape(4, size[0], size[1], across, along); }
  prism(outline, height) {
    ask(outline.length >= 3, "a prism's outline has 3 places or more");
    lend(outline.flat(), (at) => core.cm_prism(this.#model, at, outline.length, height));
  }
  lathe(outline, sides = 24) {
    ask(outline.length >= 2, "a lathe's outline has 2 places or more, each [radius, height]");
    lend(outline.flat(), (at) => core.cm_lathe(this.#model, at, outline.length, sides));
  }
  pipe(path, sides = 12) {
    ask(path.length >= 2, "a pipe's path has 2 places or more, each [x, y, z, radius]");
    lend(path.flat(), (at) => core.cm_pipe(this.#model, at, path.length, sides));
  }
  move(by) { this.#change(0, by); }
  turn(axis, degrees) { this.#change(1, axis, radians(degrees)); }
  scale(by) {
    ask(three(by).every((x) => x !== 0), 'a scale of 0 leaves nothing');
    this.#change(2, by);
  }
  mirror(axis) { this.#change(3, axis); }
  bevel(width, steps = 1) { this.#change(5, [width, steps, 0]); }
  smooth(times = 1) { this.#change(6, [times, 0, 0]); }
  bumps(far, size, seed = 1) { this.#change(7, [far, size, seed]); }
  taper(top) { this.#change(8, [top, 0, 0]); }
  twist(degrees) { this.#change(9, [radians(degrees), 0, 0]); }
  pull(way, far, size = 1) {
    ask(core.cm_parts(this.#model) > 0, 'start with a shape');
    core.cm_pull(this.#model, put(0, three(way)), far, size);
  }
  repeat(count, step, axis = [0, 1, 0], degrees = 0) {
    ask(core.cm_parts(this.#model) > 0, 'start with a shape');
    core.cm_repeat(this.#model, Math.max(count, 1), put(0, three(step)), put(3, three(axis)), radians(degrees));
  }
  #join(how) {
    ask(core.cm_parts(this.#model) >= 2, 'joining takes two parts: start another shape first');
    const wrong = core.cm_join(this.#model, how);
    ask(wrong !== 1, 'the second part was left out: joining takes shapes with an inside, or a sheet');
    if (wrong === 2) console.warn('the joined part has cracks: move one of the two a little');
  }
  cut() { this.#join(0); }
  add() { this.#join(1); }
  keep() { this.#join(2); }
  group() { this.#join(3); }
  /// color: [red, green, blue] or [red, green, blue, alpha], 0 to 1.
  paint(color, roughness = 0.7, metal = 0, glow = 0) { core.cm_paint(this.#model, this.#paints.push({ color, roughness, metal, glow })); }
  set_sharp_angle(degrees) { core.cm_angle(this.#model, degrees); }
  /// What to draw, a paint at a time: { paint, points, normals, uvs, corners }. Triangles run anticlockwise seen from
  /// outside, as WebGL has them (the app's run clockwise). `paint` is null where none was set.
  mesh() {
    if (core.cm_parts(this.#model) === 0) this._make?.();
    const count = core.cm_draw(this.#model);
    return Array.from({ length: count }, (_, i) => {
      core.cm_drawn(this.#model, i, room);
      const [paint, points, corners] = views().whole.slice(room / 4, room / 4 + 3);
      const bytes = (points * 8 + corners) * 4, at = core.cw_room(bytes);
      try {
        core.cm_read(this.#model, i, at, at + points * 12, at + points * 24, at + points * 32);
        const { floats, whole } = views(), f = at / 4;
        const drawn = {
          paint: paint > 0 ? this.#paints[paint - 1] : null,
          points: floats.slice(f, f + points * 3),
          normals: floats.slice(f + points * 3, f + points * 6),
          uvs: floats.slice(f + points * 6, f + points * 8),
          corners: whole.slice(f + points * 8, f + points * 8 + corners),
        };
        for (let k = 0; k < corners; k += 3) [drawn.corners[k + 1], drawn.corners[k + 2]] = [drawn.corners[k + 2], drawn.corners[k + 1]];
        return drawn;
      } finally { core.cw_free(at, bytes); }
    });
  }
}

// --- words, for calls that take them ---

const spell = (text) => Uint8Array.from(unescape(encodeURIComponent(text)), (letter) => letter.charCodeAt(0));
/// Lends the engine some words for one call: where they are (a 0 follows), and how many bytes.
export function lendText(text, call) {
  const bytes = spell(text), at = core.cw_room(bytes.length + 1), all = new Uint8Array(memory.buffer);
  all.set(bytes, at);
  all[at + bytes.length] = 0;
  try { return call(at, bytes.length); } finally { core.cw_free(at, bytes.length + 1); }
}
export const unspell = (bytes) => decodeURIComponent(escape(Array.from(bytes, (byte) => String.fromCharCode(byte)).join('')));
/// Words the engine gives, that end with a 0.
function said(at) {
  if (!at) return null;
  const all = new Uint8Array(memory.buffer);
  return unspell(all.subarray(at, all.indexOf(0, at)));
}
/// Room for so many bytes, and a copy of what the engine wrote there.
export function given(bytes, Kind, call) {
  const at = core.cw_room(bytes);
  try {
    call(at);
    return new Kind(memory.buffer, at, bytes / Kind.BYTES_PER_ELEMENT).slice();
  } finally { core.cw_free(at, bytes); }
}

// --- sounds ---

const sounds = new FinalizationRegistry((sound) => core.cs_free(sound));

export class CommandSound {
  #sound = core.cs_new();
  /// Seconds apart it repeats; 0: it does not.
  again = 0;
  constructor() { sounds.register(this, this.#sound); }
  #said() {
    let many;
    const all = given(400, Uint8Array, (at) => { many = core.cs_said(this.#sound, at, 400); });
    return unspell(all.subarray(0, many));
  }
  tone(voice, hz, seconds) {
    ask(lendText(voice, (at, many) => core.cs_tone(this.#sound, at, many, hz, seconds)), `no voice ${voice}: sine, square, saw, triangle, string, bell or noise`);
  }
  tune(voice, notes, beat = 0.25) {
    const wrong = lendText(voice, (at, many) => lendText(notes, (tune, long) => core.cs_tune(this.#sound, at, many, tune, long, beat)));
    ask(wrong !== 1, `no voice ${voice}: sine, square, saw, triangle, string, bell or noise`);
    ask(wrong !== 2, `a word of the tune is no note: ${wrong === 2 && this.#said()}`);
  }
  ready(name, seed = 1) {
    ask(lendText(name, (at, many) => core.cs_ready(this.#sound, at, many, seed)), `no sound ${name}`);
    this.again = lendText(name, (at, many) => core.cs_ready_again(at, many));
  }
  #change(kind, x, y = 0) { ask(core.cs_do(this.#sound, kind, x, y), 'start a part first: tone, tune or ready'); }
  start_at(seconds) { this.#change(0, seconds); }
  slide(times) { this.#change(1, times); }
  wobble(often, half_steps) { this.#change(2, often, half_steps); }
  swell(rise, fall) { this.#change(3, rise, fall); }
  louder(times) { this.#change(4, times); }
  low(from, to = 0) { this.#change(5, from, to > 0 ? to : from); }
  high(hz) { this.#change(6, hz); }
  rough(much) { this.#change(7, much); }
  echo(after, much) { this.#change(8, after, much); }
  room(seconds, much) { this.#change(9, seconds, much); }
  /// 44100 a second.
  samples() {
    const many = core.cs_make(this.#sound, this.again);
    return given(many * 4, Float32Array, (at) => core.cs_read(this.#sound, at));
  }
  /// What it is like, in words.
  heard() {
    const samples = this.samples();
    lend(samples, (at) => core.cs_heard(this.#sound, at, samples.length, 44100));
    return this.#said();
  }
}

// --- land ---

const lands = new FinalizationRegistry((land) => core.cl_free(land));
const ALL = [-1e6, 1e6];

export class CommandLand {
  #land; #many;
  /// What kinds 0 to 4 look like: grass, rock, sand, earth, snow.
  colours = [[0.28, 0.45, 0.18], [0.42, 0.38, 0.34], [0.76, 0.68, 0.48], [0.46, 0.35, 0.23], [0.92, 0.94, 0.97]];
  /// Flat land, its middle at 0, 0; places on it are [x, z].
  constructor([wide, deep], metres = 1) {
    ask(wide > 0 && deep > 0 && metres > 0, 'a land has a size and metres between its points above 0');
    ask(wide * deep / (metres * metres) < 5e6, 'over 5 million points: put them further apart');
    this.cell = metres;
    this.#land = core.cl_new(wide, deep, metres);
    lands.register(this, this.#land);
    const size = given(16, Uint32Array, (at) => core.cl_size(this.#land, at));
    // the engine's counts are 4 bytes in a page and 8 in the app
    this.wide = size[0];
    this.deep = size[1] || size[2];
    this.#many = this.wide * this.deep;
  }
  #shape(what, a, b, seed) { core.cl_shape(this.#land, what, a, b, seed); }
  hills(height, size, seed = 1) { this.#shape(0, height, size, seed); }
  ridges(height, size, seed = 1) { this.#shape(1, height, size, seed); }
  island(beach, depth) { this.#shape(2, beach, depth, 0); }
  terrace(step) { this.#shape(3, step, 0, 0); }
  erode(rain = 1, seed = 1) { this.#shape(4, rain, 0, seed); }
  #touch(what, at, radius, by) { return core.cl_touch(this.#land, what, at[0], at[1], radius, by); }
  raise(at, radius, by) { this.#touch(0, at, radius, by); }
  flatten(at, radius) { return this.#touch(1, at, radius, 0); }
  smooth(at, radius, times = 3) { this.#touch(2, at, radius, times); }
  paint(at, radius, kind) { this.#touch(3, at, radius, kind); }
  #path(places, width, depth, kind) {
    ask(places.length >= 2, 'a road or river has 2 places or more');
    lend(places.flat(), (at) => core.cl_path(this.#land, at, places.length, width, depth, kind));
  }
  road(places, width, kind = 3) { this.#path(places, width, 0, kind); }
  river(places, width, depth, kind = 2) { this.#path(places, width, Math.max(depth, 0.01), kind); }
  paint_where(kind, slope = [0, 90], height = ALL) { core.cl_paint_where(this.#land, kind, put(0, slope), put(2, height)); }
  scatter(count, apart, kind = -1, steepest = 90, height = ALL, seed = 1) {
    let found;
    const all = given(Math.max(count, 1) * 12, Float32Array, (at) => { found = core.cl_scatter(this.#land, count, apart, kind, steepest, put(0, height), seed, at); });
    return Array.from({ length: found }, (_, i) => Array.from(all.subarray(i * 3, i * 3 + 3)));
  }
  height(at) { return core.cl_height(this.#land, at[0], at[1]); }
  /// To draw: each point's place, normal and colour, and corners, as CommandModel.mesh() has them.
  mesh() {
    const n = this.#many, { wide, deep, cell } = this;
    const all = given(Math.ceil((n * 17) / 8) * 8, Float32Array, (at) => core.cl_read(this.#land, at, at + n * 4, at + n * 16));
    const kinds = new Uint8Array(all.buffer, n * 16, n);
    const points = new Float32Array(n * 3), colours = new Float32Array(n * 3), corners = new Uint32Array((wide - 1) * (deep - 1) * 6);
    let corner = 0;
    for (let z = 0; z < deep; z++) {
      for (let x = 0; x < wide; x++) {
        const i = z * wide + x;
        points.set([(x - (wide - 1) / 2) * cell, all[i], (z - (deep - 1) / 2) * cell], i * 3);
        const shade = 0.94 + ((Math.imul(i, 2654435761) >>> 20) / 4096) * 0.12; // no two places quite alike
        const colour = this.colours[kinds[i]] ?? this.colours[0];
        for (let k = 0; k < 3; k++) colours[i * 3 + k] = colour[k] * shade;
        if (x + 1 < wide && z + 1 < deep) for (const k of [i, i + wide, i + wide + 1, i, i + wide + 1, i + 1]) corners[corner++] = k;
      }
    }
    return { points, normals: all.slice(n, n * 4), colours, corners, heights: all.slice(0, n) };
  }
}

// --- people ---

const crowds = new FinalizationRegistry((crowd) => core.ca_free(crowd));

/// People of one height, who stand, walk, run, jump and put their feet on the ground.
export class CommandCharacters {
  #crowd = core.ca_new(); #world; #bones;
  constructor(physics, height = 1.75, walk = 1.4, run = 4.2) {
    crowds.register(this, this.#crowd);
    this.#world = physics;
    this.#fine(height > 0 && core.ca_person(this.#crowd, height));
    this.#fine(core.ca_moves(this.#crowd, walk, run));
    this.#bones = core.ca_bones(this.#crowd);
  }
  #fine(good) { ask(good, good || said(core.ca_wrong(this.#crowd))); }
  get bones() { return this.#bones; }
  /// For each point of a mesh, four bones and how much each moves it.
  weights(points) {
    const many = points.length / 3;
    const all = lend(points, (at) => given(many * 32, Float32Array, (out) => core.ca_weights(this.#crowd, at, many, out, out + many * 16)));
    const bones = new Int32Array(all.buffer, 0, many * 4);
    return { bones, weights: all.subarray(many * 4) };
  }
  add(walker, at) {
    const id = core.ca_add(this.#crowd, put(0, three(at)), put(3, [0, 0, 0]));
    core.ca_walker(this.#crowd, id, walker);
    return id;
  }
  remove(id) { core.ca_remove(this.#crowd, id); }
  #aim(id, what, at) { core.ca_aim(this.#crowd, id, what, at ? put(0, three(at)) : 0); }
  face(id, way) { this.#aim(id, 0, way); }
  look(id, at) { this.#aim(id, 1, at); }
  reach(id, hand, at) { this.#aim(id, 2 + hand, at); }
  state(id) { return said(core.ca_state(this.#crowd, id)); }
  /// What happened since it was last asked: 'step' and the like.
  happened(id) {
    const all = [];
    for (let what; (what = said(core.ca_took(this.#crowd, id))) !== null;) all.push(what);
    return all;
  }
  step(seconds, eye) { core.ca_update(this.#crowd, seconds, put(0, three(eye)), this.#world.get_handle()); }
  /// Where its feet are and how it is turned, and whether its pose changed.
  place(id) {
    const fresh = core.ca_place(this.#crowd, id, room), all = Array.from(views().floats.subarray(room / 4, room / 4 + 7));
    return { at: all.slice(0, 3), turn: all.slice(3), fresh: Boolean(fresh) };
  }
  /// How each bone moves the points of its mesh: seven numbers a bone, a place and a turn.
  skin(id) { return given(this.#bones * 28, Float32Array, (at) => core.ca_skin(this.#crowd, id, at)); }
}

// --- surfaces ---

/// What something is made of, as square pictures that meet themselves on every side: { side, metres, colour, facing, shine, glow },
/// three bytes a dot (facing: two). For pages; the app makes the same by CommandSurface.
export function surface(name, color, worn = 0.3, seed = 1, side = 512) {
  const made = lendText(name, (at, many) => {
    const own = core.cw_room(24);
    if (color) new Float64Array(memory.buffer, own, 3).set(color.slice(0, 3));
    try { return core.cf_make(at, many, color ? own : 0, worn, seed, side); } finally { core.cw_free(own, 24); }
  });
  ask(made, `no surface ${name}`);
  try {
    const read = (which) => {
      const many = core.cf_read(made, which, 0);
      return many ? given(many, Uint8Array, (at) => core.cf_read(made, which, at)) : null;
    };
    return { side, metres: core.cf_metres(made), colour: read(0), facing: read(1), shine: read(2), glow: read(3) };
  } finally { core.cf_free(made); }
}

// --- paths ---

const grounds = new FinalizationRegistry((ways) => core.cn_free(ways));
const NOBODY = 0xffffffff;
const heard = (first, count) => Array.from(views().floats.subarray(room / 4 + first, room / 4 + first + count));
const sorted = (from, to) => [three(from).map((x, i) => Math.min(x, three(to)[i])), three(from).map((x, i) => Math.max(x, three(to)[i]))];
/// Lists of whole numbers the engine gives: its call says how many, and writes them if there is room.
function listed(call) {
  const count = call(0, 0);
  return count ? Array.from(given(count * 4, Uint32Array, (at) => call(at, count))) : [];
}

/// Where one can walk, the ways there, and crowds that go them.
export class CommandPaths {
  #ways;
  static STATES = ['idle', 'thinking', 'going', 'queueing', 'crossing', 'arrived', 'lost'];
  /// A ground from its low corner; size: [along x, along z].
  constructor(corner, [wide, deep], cell = 0.25, floors = 2) {
    ask(cell > 0 && wide >= cell && deep >= cell && wide * deep / (cell * cell) <= 1 << 24 && floors >= 1 && floors <= 8,
      'a ground needs a size, cells smaller than that, at most 16 million of them, and 1 to 8 floors');
    this.#ways = core.cn_new(put(0, three(corner)), Math.ceil(wide / cell), Math.ceil(deep / cell), cell, floors);
    grounds.register(this, this.#ways);
  }
  /// For the engine's other calls.
  get_handle() { return this.#ways; }
  add_size(radius, height, slope = 45, step = 0.4) {
    ask(slope >= 0 && slope < 90, 'a slope is 0 to 89 degrees');
    const id = core.cn_add_size(this.#ways, radius, height, Math.sin(radians(slope)) / Math.cos(radians(slope)), step) >>> 0;
    ask(id !== NOBODY, 'a size needs a radius above 0 and at most 17 cells, and a height above 0');
    return id;
  }
  set_heights(heights) { ask(lend(heights, (at) => core.cn_heights(this.#ways, at, heights.length)), 'heights must be one number for each cell, rows along x'); }
  /// All in it that is solid and does not move.
  add_physics(physics) { core.cn_add_world(this.#ways, physics.get_handle()); }
  add_box(size, at, turn = NONE) { return core.cn_add_box(this.#ways, put(0, three(size).map((x) => x * 0.5)), put(3, three(at)), put(6, four(turn))) >>> 0; }
  remove_box(box) { core.cn_remove(this.#ways, box); }
  set_wall(from, to, wall = true) {
    const [low, high] = sorted(from, to);
    core.cn_set_wall(this.#ways, put(0, low), put(3, high), wall);
  }
  set_cost(from, to, cost) {
    ask(cost >= 1 && cost <= 255, 'a cost is 1 to 255');
    const [low, high] = sorted(from, to);
    core.cn_set_cost(this.#ways, put(0, low), put(3, high), cost);
  }
  add_link(from, to, both = true, kind = 0) { return core.cn_add_link(this.#ways, put(0, three(from)), put(3, three(to)), both, kind) >>> 0; }
  remove_link(link) { core.cn_remove_link(this.#ways, link); }
  /// The places to go through, or none if there is no way. `near`: as far as one gets, then.
  find(size, from, to, near = false) {
    const count = core.cn_find(this.#ways, size, put(0, three(from)), put(3, three(to)), room + 24);
    if (!near && !new Uint8Array(memory.buffer)[room + 24]) return [];
    return Array.from({ length: count }, (_, i) => { core.cn_found(this.#ways, i, room); return heard(0, 3); });
  }
  is_clear(size, from, to) { return Boolean(core.cn_clear(this.#ways, size, put(0, three(from)), put(3, three(to)))); }
  /// Someone who goes about; nothing if there is no room there.
  add_agent(size, at, speed) {
    const id = core.cn_add_agent(this.#ways, size, put(0, three(at)), speed) >>> 0;
    return id === NOBODY ? undefined : id;
  }
  remove_agent(agent) { core.cn_remove_agent(this.#ways, agent); }
  set_walker(agent, walker) { core.cn_set_agent(this.#ways, agent, -1, walker); }
  set_speed(agent, speed) { core.cn_set_agent(this.#ways, agent, Math.max(speed, 0), NOBODY); }
  go(agents, to) {
    const at = core.cw_room(agents.length * 4);
    views().whole.set(agents, at / 4);
    try { core.cn_go(this.#ways, at, agents.length, put(0, three(to))); } finally { core.cw_free(at, agents.length * 4); }
  }
  stop(agent) { core.cn_stop(this.#ways, agent); }
  /// How many places it may look at in a step.
  set_budget(places) { core.cn_budget(this.#ways, Math.max(places, 1)); }
  step(seconds, physics) { core.cn_step(this.#ways, physics?.get_handle() ?? 0, seconds); }
  #agent(agent) {
    const state = core.cn_agent(this.#ways, agent, room, room + 24);
    ask(state >= 0, 'no such agent');
    return state;
  }
  position(agent) { this.#agent(agent); return heard(0, 3); }
  velocity(agent) { this.#agent(agent); return heard(3, 3); }
  state(agent) { return CommandPaths.STATES[this.#agent(agent)]; }
  /// The link it is on, or -1.
  link(agent) { this.#agent(agent); return views().whole[room / 4 + 6] | 0; }
  /// The agents whose journey ended in the last step.
  arrived() { return listed((at, most) => core.cn_arrived(this.#ways, at, most)); }
  get count() { return core.cn_count(this.#ways); }
}

// --- minds ---

const heads = new FinalizationRegistry((mind) => core.ci_free(mind));

/// Plans written as text, eyes and ears, and why they did what they did.
export class CommandMinds {
  #mind = core.ci_new();
  constructor() { heads.register(this, this.#mind); }
  // the words the last call gave
  #said() {
    const count = core.ci_said(this.#mind, 0, 0);
    return count ? unspell(given(count, Uint8Array, (at) => core.ci_said(this.#mind, at, count))) : '';
  }
  #words(call) { call(room); return this.#said(); }
  #value(call) {
    switch (call(room, room + 8, room + 24, room + 32)) {
      case 1: return new Float64Array(memory.buffer, room, 1)[0];
      case 2: return this.#said();
      case 3: return heard(2, 3);
      default: return null;
    }
  }
  /// What is wrong with the plans; nothing if all is well.
  read(text) { return lendText(text, (at, many) => this.#words((length) => core.ci_read(this.#mind, at, many, length))); }
  add(plan, kind, at) {
    const id = lendText(plan, (a, n) => lendText(kind, (b, m) => core.ci_add(this.#mind, a, n, b, m, put(0, three(at))))) >>> 0;
    ask(plan && id !== NOBODY, `there is no mind called ${plan}`);
    return id;
  }
  /// Something to be seen, that has no mind.
  add_thing(kind, at) { return lendText(kind, (b, m) => core.ci_add(this.#mind, 0, 0, b, m, put(0, three(at)))) >>> 0; }
  remove(id) { core.ci_remove(this.#mind, id); }
  place(id, at, facing = [0, 0, 0]) { core.ci_place(this.#mind, id, put(0, three(at)), put(3, three(facing))); }
  set_body(id, body) { core.ci_body(this.#mind, id, body); }
  set_senses(id, sight, degrees, hearing, kinds = []) {
    lendText(kinds.join('\n'), (at, many) => core.ci_senses(this.#mind, id, sight, Math.cos(radians(degrees * 0.5)), hearing, at, many));
  }
  /// A number, words, a place, true, false or null.
  set_fact(id, fact, value) {
    const kind = value === null || value === undefined || value === false ? 0 : typeof value === 'string' ? 2 : typeof value === 'object' ? 3 : 1;
    lendText(fact, (a, n) => lendText(kind === 2 ? value : '', (b, m) =>
      core.ci_set(this.#mind, id, a, n, kind, kind === 1 ? Number(value) : 0, put(0, kind === 3 ? three(value) : [0, 0, 0]), b, m)));
  }
  fact(id, fact) { return lendText(fact, (a, n) => this.#value((...out) => core.ci_get(this.#mind, id, a, n, ...out))); }
  noise(at, far, kind, by = NOBODY) { lendText(kind, (a, n) => core.ci_noise(this.#mind, put(0, three(at)), far, a, n, by)); }
  /// `physics`, `paths`: what eyes cannot see through.
  think(seconds, physics, paths) { core.ci_think(this.#mind, seconds, physics?.get_handle() ?? 0, paths?.get_handle() ?? 0); }
  /// Those that now do something else.
  started() { return listed((at, most) => core.ci_started(this.#mind, at, most)); }
  /// The name of what it does, or nothing.
  action(id) { return this.#words((length) => core.ci_act(this.#mind, id, room + 8, length)); }
  /// What goes with that, by name.
  with(id) {
    const all = {};
    core.ci_act(this.#mind, id, room + 8, room);
    for (let i = 0, count = views().whole[room / 4 + 2]; i < count; i++) {
      const name = this.#words((length) => core.ci_with_name(this.#mind, id, i, length));
      all[name] = this.#value((...out) => core.ci_with(this.#mind, id, i, ...out));
    }
    return all;
  }
  finish(id, worked = true) { core.ci_finish(this.#mind, id, worked); }
  why(id) { return this.#words((length) => core.ci_why(this.#mind, id, length)); }
  trace(id) { return this.#words((length) => core.ci_trace(this.#mind, id, length)); }
}
