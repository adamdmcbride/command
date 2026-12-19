// A game: things in a scene, and the rules that move them. The same in the app and in a web page: only the stage, which shows it,
// differs. A scene is plain data, so a game under way is one too: that is how it is saved.
import { CommandCharacters, CommandLand, CommandMinds, CommandModel, CommandPaths, CommandPhysics, CommandSound } from './command.js';
import { person } from './person.js';
import { CommandPowers } from './powers.js';

const NONE = [0, 0, 0, 1];
const turned = (p, q) => {
  const [x, y, z, w] = q;
  const a = 2 * (y * p[2] - z * p[1]), b = 2 * (z * p[0] - x * p[2]), c = 2 * (x * p[1] - y * p[0]);
  return [p[0] + w * a + y * c - z * b, p[1] + w * b + z * a - x * c, p[2] + w * c + x * b - y * a];
};
const back = ([x, y, z, w]) => [-x, -y, -z, w];
const minus = (a, b) => a.map((x, i) => x - b[i]);
const plus = (a, b) => a.map((x, i) => x + b[i]);
const copy = (data) => JSON.parse(JSON.stringify(data));
const SHAPES = ['box', 'ball', 'pill', 'cone', 'lamp', 'person', 'model', 'ground'];
const JOINTS = { ball: 'add_ball_joint', hinge: 'add_hinge', weld: 'add_weld', rope: 'add_rope', rod: 'add_rod' };

class Thing {
  #game; #spec;
  constructor(game, name, spec) {
    this.name = name;
    this.#game = game;
    this.#spec = spec;
  }
  get spec() { return this.#spec; }
  get moves() { return this.body !== undefined && this.#spec.mass > 0; }
  get at() { return this.moves ? this.#game.world.get_transform(this.body).at : this.#spec.at ?? [0, 0, 0]; }
  get turn() { return this.moves ? this.#game.world.get_transform(this.body).turn : this.#spec.turn ?? NONE; }
  get velocity() { return this.moves ? this.#game.world.get_velocity(this.body) : [0, 0, 0]; }
  get spin() { return this.moves ? this.#game.world.get_spin(this.body) : [0, 0, 0]; }
  get on_floor() { return this.#game.world.on_floor(this.body); }
  /// Puts it somewhere.
  move(at, turn = this.turn) {
    [this.#spec.at, this.#spec.turn] = [[...at], [...turn]];
    if (this.body !== undefined) this.#game.world.set_transform(this.body, at, turn);
    this.#game.stage.place(this.node, at, turn);
  }
  set_motion(velocity, spin = [0, 0, 0]) { this.#game.world.set_motion(this.body, velocity, spin); }
  push(push, at = this.at) { this.#game.world.push(this.body, push, at); }
  /// For a walker, each step: metres a second over the ground, and how fast up if it jumps.
  walk(velocity, jump = 0) { this.#game.world.walk(this.body, velocity, jump); }
  /// Drives it through water as a boat, its front at -z: gas and steer from -1 to 1, each step.
  sail(gas, steer, speed) { this.#game.world.sail(this.body, gas, steer, speed); }
  remove() { this.#game.remove(this.name); }
  // --- powers ---
  #powers(what, ...more) {
    if (!this.powers) throw new Error(`${this.name} has no numbers or powers`);
    return this.#game.powers[what](this.powers, ...more);
  }
  /// Begins a power; false: it cannot now.
  use(power) { return this.#powers('use', power); }
  /// { is: ready, short (it cannot pay), active, cooling or blocked; left: seconds }
  power(power) { return this.#powers('state', power); }
  /// While blocked it cannot be used.
  block(power, yes = true) { this.#powers('block', power, yes); }
  /// One of its numbers, with the buffs on it.
  number(name) { return this.#powers('number', name); }
  change(name, by) { return this.#powers('change', name, by); }
  /// Puts a buff on it, for so many seconds if not as long as it says; 0 ends it.
  buff(name, seconds) { this.#powers('buff', name, seconds); }
  /// A walker or person finds its way there. game.js's `arrived(game, thing, there)` hears of it: there is false if it could not.
  go(at) {
    if (!this.#spec.walker && !this.person) throw new Error(`${this.name} cannot go: it is no walker or person`);
    this.#spec.goes = [...at];
    this.sent = false;
  }
  stop() {
    delete this.#spec.goes;
    if (this.agent !== undefined) this.#game.ways.stop(this.agent);
  }
  // --- one with a mind ---
  #minded(what, ...more) {
    if (this.mind === undefined) throw new Error(`${this.name} has no "mind" or "kind"`);
    return this.#game.minds[what](this.mind, ...more);
  }
  /// It has done what its mind told it; worked: whether it could.
  done(worked = true) { this.#minded('finish', worked); }
  /// Puts something in its mind: a number, words, a place, true or false.
  know(fact, value) {
    this.#minded('set_fact', fact, value);
    (this.#spec.facts ??= {})[fact] = value;
  }
  knows(fact) { return this.#minded('fact', fact); }
  /// Why it does what it does, in words.
  get why() { return this.#minded('why'); }
  // --- a person ---
  #person(what, ...more) {
    if (!this.person) throw new Error(`${this.name} is not a person`);
    return this.person.crowd[what](this.person.id, ...more);
  }
  /// What it is doing: stand, walk, run, jump...
  get doing() { return this.#person('state'); }
  /// What its body did since it was last asked: 'step' and the like.
  get happened() { return this.#person('happened'); }
  /// Turns to face a way; null: the way it goes.
  face(way) { this.#person('face', way); }
  /// Turns its head to look at a place; null: ahead.
  look(at) { this.#person('look', at); }
  /// Puts a hand (0 or 1) on a place; null: down again.
  reach(hand, at) { this.#person('reach', hand, at); }
}

export class Game {
  #rules; #things = new Map(); #joints = new Map(); #bodies = new Map(); #crowds = new Map(); #sounds = new Set(); #next = null; #count = 0; #owners = new Map();
  #ground; #agents = new Map(); #thinkers = new Map();

  /// `stage` shows it; `rules` is game.js; `scene` scene.json, or what save() gave.
  constructor(stage, rules, scene) {
    this.stage = stage;
    this.input = stage.input;
    /// Who plays, [{ number, input }, ...]: one, until others come.
    this.players = stage.players ?? [{ number: 0, input: stage.input }];
    this.me = stage.me ?? 0;
    this.#rules = rules;
    this.first = copy(scene);
    this.#build(this.first);
  }

  #build(scene) {
    for (const thing of this.#things.values()) this.stage.remove(thing.node);
    for (const all of [this.#things, this.#joints, this.#bodies, this.#crowds, this.#agents, this.#thinkers]) all.clear();
    this.world = new CommandPhysics();
    this.land = this.ways = this.#ground = this.minds = undefined;
    this.walks = scene.walks;
    if (this.#rules.minds) {
      this.minds = new CommandMinds();
      const wrong = this.minds.read(this.#rules.minds);
      if (wrong) throw new Error(`game.js's minds: ${wrong}`);
    }
    this.powers = new CommandPowers(scene.powers, scene.buffs);
    [this.known, this.#owners] = [{ powers: scene.powers, buffs: scene.buffs }, new Map()];
    this.state = copy(scene.state ?? {});
    this.time = scene.time ?? 0;
    this.#count = scene.count ?? 0;
    if (scene.gravity) this.world.set_gravity(scene.gravity);
    this.gravity = scene.gravity;
    this.stage.sky(this.sky = scene.sky ?? {});
    for (const [name, spec] of Object.entries(scene.things ?? {})) this.add(name, spec);
    for (const [name, spec] of Object.entries(scene.joints ?? {})) this.tie(name, spec);
    if (scene.camera) this.look(scene.camera.from, scene.camera.to);
    if (!scene.under_way) this.#rules.start?.(this);
    this.#follow();
  }

  /// A new thing. spec: one shape of box [x, y, z], ball radius, pill [radius, height], cone [radius, height], model or ground
  /// (a name in game.js's `make`), person (its height), or lamp [strength, reach]; paint { color, roughness, metal, glow, surface }; at; turn; and to be solid, mass (0 never moves).
  /// `solid` { box, ball or pill }: what a model touches with. `walker`: a pill that stays upright. Also friction, bounce, layer, mask, ghost.
  /// `copies`: places ([x, y, z, degrees round, size]), or the name in `make` of what gives them: many of it, one thing.
  /// `kind`: what minds see it as. `mind`: which of the `minds` in game.js it has, `senses` { sight, degrees, hearing, kinds } and what
  /// it knows, `facts`.
  add(name, spec) {
    const thing = this.#make(name, spec);
    if (!thing.moves && (thing.body !== undefined || thing.bodies?.length)) this.#rebuild();
    const { mind, kind = mind, senses: { sight = 20, degrees = 160, hearing = 20, kinds = [] } = {}, facts = {} } = thing.spec;
    if (kind === undefined) return thing;
    if (!this.minds) throw new Error(`${thing.name} has a "mind" or "kind", but game.js has none: export const minds = \`mind ...\``);
    thing.mind = mind === undefined ? this.minds.add_thing(kind, thing.at) : this.minds.add(mind, kind, thing.at);
    this.#thinkers.set(thing.mind, thing);
    if (thing.body !== undefined) this.minds.set_body(thing.mind, thing.body);
    if (mind !== undefined) this.minds.set_senses(thing.mind, sight, degrees, hearing, kinds);
    for (const [fact, value] of Object.entries(facts)) this.minds.set_fact(thing.mind, fact, value);
    return thing;
  }
  #make(name, spec) {
    name ??= `thing ${++this.#count}`;
    if (this.#things.has(name)) throw new Error(`there is a thing named ${name} already`);
    spec = copy(spec);
    const at = spec.at ?? [0, 0, 0], turn = spec.turn ?? NONE, thing = new Thing(this, name, spec);
    const shape = SHAPES.find((kind) => spec[kind] !== undefined);
    if (!shape) throw new Error(`${name} needs a shape: one of ${SHAPES.join(', ')}`);
    if (spec.numbers || spec.powers || spec.buffs) {
      try { thing.powers = this.powers.add(spec); } catch (error) { throw new Error(`${name}: ${error.message}`); }
      this.#owners.set(thing.powers, thing);
    }
    let what = spec, land;
    if (shape === 'model' || shape === 'ground') {
      const make = this.#rules.make?.[spec[shape]];
      if (!make) throw new Error(`${name}: game.js makes no ${spec[shape]} (export const make = { ${spec[shape]}(...) {...} })`);
      if (shape === 'model') {
        const model = new CommandModel();
        make(model, this);
        what = model.mesh();
      } else {
        land = make(this);
        if (land instanceof CommandLand) {
          what = land.mesh();
          this.land = land;
          land = { heights: what.heights, wide: land.wide, cell: land.cell };
        } else what = this.#drawn(land);
        this.#ground = { ...land, at };
      }
    }
    let copies = spec.copies;
    if (typeof copies === 'string') {
      const make = this.#rules.make?.[copies];
      if (!make) throw new Error(`${name}: game.js makes no ${copies} (export const make = { ${copies}(game) { return [[x, y, z], ...] } })`);
      copies = make(this);
    }
    if (shape === 'person') return this.#person(thing, at);
    if (copies) {
      const solid = spec.solid ?? spec;
      if (spec.mass > 0) throw new Error(`${name}: copies cannot move; give them mass 0, or none`);
      thing.node = this.stage.show(what, spec.paint, name, copies);
      this.stage.place(thing.node, at, turn);
      this.#things.set(name, thing);
      thing.bodies = spec.mass === undefined ? [] : copies.map(([x, y, z, round = 0, size = 1]) => {
        const where = plus(at, [x, y, z]), way = [0, Math.sin(round * Math.PI / 360), 0, Math.cos(round * Math.PI / 360)];
        if (solid.box) return this.world.add_box(solid.box.map((a) => a * size), where, 0, way);
        if (solid.ball) return this.world.add_sphere(solid.ball * size, where, 0);
        if (solid.pill) return this.world.add_capsule(...solid.pill.map((a) => a * size), where, 0, way);
        throw new Error(`${name} has a mass, so it needs something to touch with: "solid": {"box": [x, y, z]}, or ball or pill`);
      });
      for (const body of thing.bodies) this.#bodies.set(body, name);
      return thing;
    }
    if (spec.mass !== undefined || land) {
      const solid = spec.solid ?? spec, mass = spec.mass ?? 0;
      let body;
      if (land) body = this.world.add_ground(land.heights, land.wide, land.cell, at, spec.edge ?? true);
      else if (spec.walker) body = this.world.add_walker(...(solid.pill ?? [0.4, 1.8]), at, mass);
      else if (solid.box) body = this.world.add_box(solid.box, at, mass, turn);
      else if (solid.ball) body = this.world.add_sphere(solid.ball, at, mass);
      else if (solid.pill) body = this.world.add_capsule(...solid.pill, at, mass, turn);
      else throw new Error(`${name} has a mass, so it needs something to touch with: "solid": {"box": [x, y, z]}, or ball or pill`);
      if (spec.friction !== undefined || spec.bounce !== undefined) this.world.set_surface(body, spec.friction ?? 0.6, spec.bounce ?? 0);
      if (spec.layer !== undefined || spec.mask !== undefined || spec.ghost) this.world.set_layers(body, spec.layer ?? 1, spec.mask ?? 0xffffffff, spec.ghost ?? false);
      if (spec.motion) this.world.set_motion(body, ...spec.motion);
      thing.body = body;
      this.#bodies.set(body, name);
    }
    thing.node = this.stage.show(what, spec.paint, name);
    this.stage.place(thing.node, at, turn);
    this.#things.set(name, thing);
    return thing;
  }
  /// A person: a walker in the physics, and a body that moves as it does. Those of one height and look are one crowd.
  #person(thing, at) {
    const { spec, name } = thing, height = spec.person, { mass = 70, model = 'person', colours, walk = 1.4, run = 4.2 } = spec;
    const key = JSON.stringify([height, model, colours, walk, run]);
    if (!this.#crowds.has(key)) {
      const crowd = new CommandCharacters(this.world, height, walk, run), made = new CommandModel();
      (this.#rules.make?.[model] ?? ((m) => person(m, height, colours)))(made, this);
      this.#crowds.set(key, { crowd, mesh: made.mesh().map((part) => ({ ...part, ...crowd.weights(part.points) })) });
    }
    const { crowd, mesh } = this.#crowds.get(key);
    const radius = spec.radius ?? 0.17 * height;
    thing.body = this.world.add_walker(radius, height, at, mass);
    if (spec.motion) this.world.set_motion(thing.body, ...spec.motion);
    if (spec.layer !== undefined || spec.mask !== undefined) this.world.set_layers(thing.body, spec.layer ?? 1, spec.mask ?? 0xffffffff);
    thing.spec.mass = mass;
    thing.person = { crowd, id: crowd.add(thing.body, at) };
    thing.node = this.stage.person(mesh, spec.paint, name, crowd.bones);
    this.#bodies.set(thing.body, name);
    this.#things.set(name, thing);
    return thing;
  }
  #drawn({ heights, wide, cell }) {
    const deep = heights.length / wide, points = [], corners = [];
    for (let j = 0; j < deep; j++) {
      for (let i = 0; i < wide; i++) {
        const a = j * wide + i;
        points.push((i - (wide - 1) / 2) * cell, heights[a], (j - (deep - 1) / 2) * cell);
        if (i < wide - 1 && j < deep - 1) corners.push(a, a + wide, a + wide + 1, a, a + wide + 1, a + 1);
      }
    }
    return { points, corners };
  }
  thing(name) {
    const thing = this.#things.get(name);
    if (!thing) throw new Error(`there is no thing named ${name}; there are ${[...this.#things.keys()].slice(0, 20).join(', ')}`);
    return thing;
  }
  has(name) { return this.#things.has(name); }
  /// The names of all things, or those that begin so.
  names(begin = '') { return [...this.#things.keys()].filter((name) => name.startsWith(begin)); }
  remove(name) {
    const thing = this.thing(name);
    for (const [joint, { a, b }] of this.#joints) if (a === name || b === name) this.untie(joint);
    if (!thing.moves && (thing.body !== undefined || thing.bodies?.length)) this.#rebuild();
    if (thing.agent !== undefined) {
      this.ways.remove_agent(thing.agent);
      this.#agents.delete(thing.agent);
    }
    if (thing.mind !== undefined) {
      this.minds.remove(thing.mind);
      this.#thinkers.delete(thing.mind);
    }
    thing.person?.crowd.remove(thing.person.id);
    for (const body of [thing.body, ...(thing.bodies ?? [])]) {
      if (body === undefined) continue;
      this.world.remove(body);
      this.#bodies.delete(body);
    }
    if (thing.powers) {
      this.powers.remove(thing.powers);
      this.#owners.delete(thing.powers);
    }
    this.stage.remove(thing.node);
    this.#things.delete(name);
  }

  /// Ties two things. spec: kind ball, hinge, weld, rope or rod; a, b; at; a hinge's axis and motor [speed, twist]; a rope's or rod's at_b and length.
  tie(name, spec) {
    name ??= `joint ${++this.#count}`;
    spec = copy(spec);
    const call = JOINTS[spec.kind], [a, b] = [this.thing(spec.a), this.thing(spec.b)];
    if (!call) throw new Error(`a joint's kind is one of ${Object.keys(JOINTS).join(', ')}, not ${spec.kind}`);
    const more = { ball: [], weld: [], hinge: [spec.axis], rope: [spec.at_b, spec.length], rod: [spec.at_b, spec.length] }[spec.kind];
    const joint = this.world[call](a.body, b.body, spec.at, ...more);
    if (spec.motor) this.world.set_motor(joint, ...spec.motor);
    // where on the two, so that a save knows where when they have moved
    const on = (thing, at) => turned(minus(at, thing.at), back(thing.turn));
    this.#joints.set(name, { ...spec, joint, on_a: on(a, spec.at), on_b: spec.at_b && on(b, spec.at_b), way: spec.axis && turned(spec.axis, back(a.turn)) });
  }
  untie(name) {
    const joint = this.#joints.get(name);
    if (joint) this.world.remove_joint(joint.joint);
    this.#joints.delete(name);
  }

  /// Things that began to touch in the last step: [[name, name], ...].
  touched() { return this.world.get_began().map((pair) => pair.map((body) => this.#bodies.get(body))); }
  /// The first thing on the way: { thing: name, position, normal }, or null.
  ray(from, to) {
    const hit = this.world.ray(from, to);
    return hit && { thing: this.#bodies.get(hit.body), position: hit.position, normal: hit.normal };
  }
  look(from, to) { this.stage.look(...(this.camera = { from, to }, [from, to])); }
  /// Something to be heard `far` metres off, by those with minds.
  noise(at, far, kind, by) { this.minds?.noise(at, far, kind, by?.mind); }
  /// A sound: one that is ready (jump, coin, hit, shot, laser, blast, hurt, step, click, whoosh, power, win, lose, splash, and wind and
  /// engine, which go on until `stop`), or a name in game.js's `make`: (sound) => {...}. { at, volume, pitch }; at: heard from there.
  play(name, { at, volume = 1, pitch = 1 } = {}) {
    if (!this.#sounds.has(name)) {
      const sound = new CommandSound(), make = this.#rules.make?.[name];
      if (make) make(sound, this);
      else sound.ready(name);
      this.stage.sound(name, sound.samples(), sound.again > 0);
      this.#sounds.add(name);
    }
    this.stage.play(name, { at, volume, pitch });
  }
  stop(name) { this.stage.stop(name); }
  /// Something bursts: explosion, small_explosion, big_explosion, plasma_burst, impact or muzzle.
  burst(name, at, size = 1) { this.stage.burst(name, at, size); }
  /// Words at the top, or (message) large in the middle.
  say(words, message = '') {
    this.stage.words(String(words));
    this.stage.message(String(message));
  }

  step(seconds) {
    this.time += seconds;
    this.powers.step(seconds);
    this.#tell();
    this.#rules.step?.(this, seconds);
    this.#think(seconds);
    this.#tell();
    this.#guide(seconds);
    this.world.step(seconds);
    for (const { crowd } of this.#crowds.values()) crowd.step(seconds, this.camera?.from ?? [0, 0, 0]);
    this.#follow();
    this.input.stepped?.();
    if (this.#next) {
      const scene = this.#next;
      this.#next = null;
      this.#build(scene);
    }
  }
  /// Tells the rules what powers began and ended. What begins because of that and ends at once is told too, but not without end.
  #tell() {
    for (let i = 0, next; i < 1000 && (next = this.powers.next()); i++) this.#rules.power?.(this, this.#owners.get(next[0]), next[1], next[2]);
  }
  /// Those with minds look about; what each then means to do, game.js's `act(game, thing, action, about)` does.
  #think(seconds) {
    if (!this.#thinkers.size) return;
    for (const [id, thing] of this.#thinkers) {
      const { crowd, id: who } = thing.person ?? {}, [x, y, z] = thing.at;
      const ahead = turned([0, 0, -1], crowd ? crowd.place(who).turn : thing.turn);
      this.minds.place(id, crowd ? [x, y + thing.spec.person * 0.42, z] : [x, y, z], ahead);
    }
    this.minds.think(seconds, this.world);
    for (const id of this.minds.started()) {
      const action = this.minds.action(id), thing = this.#thinkers.get(id);
      if (action && thing) this.#rules.act?.(this, thing, action, this.minds.with(id));
    }
  }
  /// What can be walked has changed.
  #rebuild() {
    this.ways = undefined;
    this.#agents.clear();
    for (const thing of this.#things.values()) [thing.agent, thing.sent] = [undefined, false];
  }
  #ways() {
    const { at: [x, y, z], heights, wide, cell } = this.#ground ?? { at: [0, 0, 0], heights: [0], wide: 1, cell: 1 };
    const deep = heights.length / wide, size = [(wide - 1) * cell, (deep - 1) * cell];
    const { corner = [x - size[0] / 2, heights.reduce((low, h) => Math.min(low, h), 0) + y - 1, z - size[1] / 2], size: own = size, cell: fine = 0.5, floors = 2 } = this.walks ?? {};
    if (!(own[0] > 0)) throw new Error('to go somewhere there must be a ground, or "walks": {"corner": [x, y, z], "size": [x, z]} in scene.json');
    this.ways = new CommandPaths(corner, own, fine, floors);
    this.ways.sizes = new Map();
    this.ways.add_physics(this.world);
  }
  /// Those who go somewhere go on.
  #guide(seconds) {
    for (const thing of this.#things.values()) {
      const { spec } = thing;
      if (!spec.goes || thing.sent) continue;
      if (!this.ways) this.#ways();
      thing.sent = true;
      const tall = spec.person ?? (spec.solid ?? spec).pill?.[1] ?? 1.8, radius = spec.person ? spec.radius ?? 0.17 * tall : (spec.solid ?? spec).pill?.[0] ?? 0.4;
      if (thing.agent === undefined) {
        const key = `${radius} ${tall}`, [x, y, z] = thing.at;
        if (!this.ways.sizes.has(key)) this.ways.sizes.set(key, this.ways.add_size(radius, tall));
        thing.agent = this.ways.add_agent(this.ways.sizes.get(key), [x, y - tall / 2, z], spec.walk ?? 1.4);
        if (thing.agent !== undefined) {
          this.ways.set_walker(thing.agent, thing.body);
          this.#agents.set(thing.agent, thing);
        }
      }
      if (thing.agent === undefined) this.#came(thing, false);
      else this.ways.go([thing.agent], spec.goes);
    }
    if (!this.#agents.size) return;
    const { ways } = this; // what is told of an arrival may change the world
    ways.step(seconds, this.world);
    for (const agent of ways.arrived()) {
      const thing = this.#agents.get(agent);
      if (thing?.spec.goes) this.#came(thing, ways.state(agent) === 'arrived');
    }
  }
  #came(thing, there) {
    delete thing.spec.goes;
    this.#rules.arrived?.(this, thing, there);
  }
  #follow() {
    for (const thing of this.#things.values()) {
      if (thing.person) {
        const { crowd, id } = thing.person, { at, turn, fresh } = crowd.place(id);
        this.stage.place(thing.node, at, turn);
        if (fresh) this.stage.pose(thing.node, crowd.skin(id));
      } else if (thing.moves) this.stage.place(thing.node, thing.at, thing.turn);
    }
  }

  // --- saving ---

  /// All of it, as a scene; with a name, kept for later under that name.
  save(name) {
    const things = {}, joints = {};
    for (const thing of this.#things.values()) {
      const spec = things[thing.name] = { ...thing.spec };
      if (thing.powers) Object.assign(spec, this.powers.save(thing.powers));
      if (thing.moves) Object.assign(spec, { at: thing.at, turn: thing.turn, motion: [thing.velocity, thing.spin] });
    }
    for (const [key, { joint, on_a, on_b, way, ...spec }] of this.#joints) {
      const [a, b] = [this.thing(spec.a), this.thing(spec.b)];
      joints[key] = { ...spec, at: plus(turned(on_a, a.turn), a.at) };
      if (on_b) joints[key].at_b = plus(turned(on_b, b.turn), b.at);
      if (way) joints[key].axis = turned(way, a.turn);
    }
    const scene = copy({ under_way: true, time: this.time, count: this.#count, gravity: this.gravity, walks: this.walks, sky: this.sky, camera: this.camera, ...this.known, state: this.state, things, joints });
    if (name !== undefined) this.stage.keep(name, JSON.stringify(scene));
    return scene;
  }
  /// Goes on from a save (its name, or what save() gave) when this step is done. False: there is none.
  load(from) {
    const scene = typeof from === 'string' ? JSON.parse(this.stage.kept(from) ?? 'null') : from;
    if (scene) this.#next = copy(scene);
    return Boolean(scene);
  }
  /// From now on others can come and play, over a network. The game begins again; those who come and go are in `players`, `me` is the
  /// number of the one here.
  host(name = 'Player') { this.#meet({ host: name }); }
  /// Into another's game; without an address, one in the same house.
  join(name = 'Player', address = '') { this.#meet({ join: name, address }); }
  #meet(how) {
    if (!this.stage.meet) throw new Error('others can come in the app, not in a web page');
    this.stage.meet(how);
  }
  /// From the beginning.
  restart() { this.#next = copy(this.first); }
}
