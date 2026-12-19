// The stage in the app: what is shown goes to the engine (binding/command_game.cpp), and keys come from it.
import { use } from './command.js';
import { Game } from './game.js';

const { core, files } = globalThis;
delete globalThis.core;
delete globalThis.files;
use(core, core.memory);
// who plays, in a game that is played together: { me, seed, players }
const match = files.match && JSON.parse(files.match);
const places = new Float32Array(core.places); // eight numbers a node: place, turn, and 1 when they changed
let next = 0;
const free = [];

class Input {
  #held = new Set();
  #pressed = new Set();
  set(held, pressed) {
    this.#held = new Set(held.split(',').filter(Boolean));
    for (const name of pressed.split(',').filter(Boolean)) this.#pressed.add(name);
  }
  held(name) { return this.#held.has(name); }
  /// Pressed since the last step.
  just(name) { return this.#pressed.has(name); }
  /// [right, down], no longer than 1, of the actions left, right, up and down.
  way() {
    const on = (name) => (this.#held.has(name) ? 1 : 0);
    const way = [on('right') - on('left'), on('down') - on('up')], far = Math.max(Math.hypot(...way), 1);
    return way.map((x) => x / far);
  }
  stepped() { this.#pressed.clear(); }
}

function whose() { throw new Error("when others play too, keys are a player's: game.players[0].input.held('left')"); }
if (match) {
  let seed = match.seed | 0;
  Math.random = () => { // mulberry32: the same for all
    seed = (seed + 0x6d2b79f5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

const tell = (what, ...lists) => core.tell(JSON.stringify(what), ...lists);
/// One part of a mesh: for each kind of number it has, that of every point.
function mesh(id, name, { points, normals, colours, bones, weights, corners }, paint) {
  const lists = [points, normals, colours, bones, weights].map((list) => list ?? []);
  const numbers = new Float32Array(lists.reduce((sum, list) => sum + list.length, 0));
  let at = 0;
  for (const list of lists) {
    numbers.set(list, at);
    at += list.length;
  }
  tell({ do: 'mesh', id, name, paint, count: points.length / 3, normals: Boolean(normals), colours: Boolean(colours), skinned: Boolean(bones) }, numbers, Uint32Array.from(corners));
}

const stage = {
  input: match ? { held: whose, just: whose, way: whose } : new Input(),
  players: match?.players.map((number) => ({ number, input: new Input() })),
  me: match?.me,
  meet: (how) => tell({ do: 'meet', ...how }),
  sky: (sky) => tell({ do: 'sky', ...sky }),
  show(what, paint, name, copies) {
    const id = free.pop() ?? next++;
    if (id >= places.length / 8) throw new Error(`more than ${places.length / 8} things to show`);
    if (Array.isArray(what)) {
      for (const part of what) mesh(id, name, part, part.paint ?? paint);
      if (what.length === 0) mesh(id, name, { points: [], corners: [] });
    } else if (what.points) mesh(id, name, what, paint);
    else tell({ do: 'show', id, name, paint, box: what.box, ball: what.ball, pill: what.pill, cone: what.cone, lamp: what.lamp });
    if (copies) tell({ do: 'copies', id }, Float32Array.from(copies.flatMap(([x, y, z, round = 0, size = 1]) => [x, y, z, round, size])));
    return id;
  },
  person(parts, paint, name, bones) {
    const id = this.show([], paint, name);
    tell({ do: 'bones', id, bones });
    for (const part of parts) mesh(id, name, part, part.paint ?? paint);
    return id;
  },
  pose(id, skin) { tell({ do: 'pose', id }, skin); },
  sound(name, samples, again) { tell({ do: 'sound', name, again }, samples); },
  play: (name, how) => tell({ do: 'play', name, ...how }),
  stop: (name) => tell({ do: 'stop', name }),
  burst: (name, at, size) => tell({ do: 'burst', name, at, size }),
  place(id, at, turn = [0, 0, 0, 1]) {
    places.set(at, id * 8);
    places.set(turn, id * 8 + 3);
    places[id * 8 + 7] = 1;
  },
  remove(id) {
    tell({ do: 'remove', id });
    places[id * 8 + 7] = 0;
    free.push(id);
  },
  look: (from, to) => tell({ do: 'look', from, to }),
  words: (text) => said('words', text),
  message: (text) => said('message', text),
  keep: (name, text) => { files[`save ${name}`] = text; tell({ do: 'keep', name, text }); },
  kept: (name) => files[`save ${name}`],
};
const last = {};
function said(where, text) {
  if (last[where] !== text) tell({ do: where, text });
  last[where] = text;
}

export function begin(rules) {
  const game = new Game(stage, rules, JSON.parse(files['scene.json'] ?? '{}'));
  globalThis.game = game;
  Object.defineProperty(globalThis, 'state', { get: () => game.state });
  globalThis.thing = (name) => game.thing(name);
  globalThis.step = match ? (seconds, orders) => {
    for (const [number, order] of JSON.parse(orders)) {
      const player = game.players.find((one) => one.number === number);
      if (order === 'joined' && !player) game.players.push({ number, input: new Input() });
      else if (order === 'left') game.players = game.players.filter((one) => one !== player);
      else if (player && typeof order?.held === 'string' && typeof order.just === 'string') player.input.set(order.held, order.just);
    }
    game.step(seconds);
    for (const { input } of game.players) input.stepped();
  } : (seconds, held, pressed) => {
    stage.input.set(held, pressed);
    game.step(seconds);
  };
  // all that has to be the same for all who play, in words
  globalThis.whole = () => {
    const all = { time: game.time };
    for (const [name, value] of Object.entries(game.state)) all[`state.${name}`] = JSON.stringify(value);
    for (const name of game.names()) all[`thing('${name}')`] = JSON.stringify([game.thing(name).at, game.thing(name).velocity]);
    all.world = String(game.world.get_hash());
    return all;
  };
}
