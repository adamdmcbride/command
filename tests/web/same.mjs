// Plays target/tmp/web.json, what the app's engine did, in the page's engine: every answer must be the same bits.
// `same.mjs [WASM]`. ALL=1 lists every model that differs. WRONG=1 changes one number on the way, and must fail.
import { readFileSync } from 'node:fs';
import { start, calls, views } from '../../script/command.js';

const here = new URL('../../', import.meta.url);
await start(readFileSync(process.argv[2] ?? new URL('target/web/command.wasm', here)));
const core = calls();
const scenes = JSON.parse(readFileSync(new URL('target/tmp/web.json', here)));
const bits = new DataView(new ArrayBuffer(4));
const float = (x) => (bits.setUint32(0, x), bits.getFloat32(0));

let count = 0, steps = 0, took = 0, wrong = process.env.WRONG;
const KINDS = { cp: 'physics', cm: 'models', ca: 'people', cn: 'ways', cl: 'lands', ci: 'minds', cf: 'surfaces', cs: 'sounds' };
const SAYS = new Set(['ci_read', 'ci_why', 'ci_trace']);
const failed = {}, played = {};
for (const kind of Object.values(KINDS)) failed[kind] = [], played[kind] = 0;
const words = (at) => {
  const bytes = new Uint8Array(views().whole.buffer, at);
  return new TextDecoder().decode(bytes.slice(0, bytes.indexOf(0)));
};
function play(scene) {
  const ons = {};
  const value = (x, space) => {
    if (Array.isArray(x)) {
      const at = space(x.length);
      views().whole.set(x, at / 4);
      return at;
    }
    if (x?.words !== undefined) {
      const bytes = new TextEncoder().encode(`${x.words}\0`), at = space(Math.ceil(bytes.length / 4));
      new Uint8Array(views().whole.buffer).set(bytes, at);
      return at;
    }
    return x?.on ? ons[x.on] : x?.float === undefined ? x : float(x.float);
  };
  for (const [name, given] of scene.makes) ons[name.slice(0, 2)] = core[name](...given.map((x) => value(x, (length) => core.cw_room(length * 4))));
  let step = 0;
  for (const [name, given, answer, out] of scene.calls) {
    const on = ons[name.slice(0, 2)];
    const rooms = [];
    const space = (length) => {
      const room = [core.cw_room(length * 4), length * 4];
      rooms.push(room);
      return room[0];
    };
    const args = given.map((x) => {
      if (wrong && name === 'cp_add' && x?.float) return wrong = 0, float(x.float ^ 1);
      return value(x, space);
    });
    let at = 0, got;
    if (out) views().whole.fill(0, (at = space(out.length)) / 4, at / 4 + out.length);
    if (name === 'cp_began') got = core.cp_began(on, at, 32);
    else if (SAYS.has(name)) {
      const len = space(1);
      const from = core[name](on, ...args, len);
      got = new TextDecoder().decode(new Uint8Array(views().whole.buffer, from, views().whole[len / 4]).slice());
      if (got !== answer.words) return `${name} at step ${step}: "${got}" here, "${answer.words}" in the app`;
      got = undefined;
    } else if (name === 'cl_read') core.cl_read(on, at, at + 97 * 81 * 4, at + 97 * 81 * 16);
    else if (name === 'cn_arrived') got = core.cn_arrived(on, at, 64);
    else if (name === 'cn_agent') got = core.cn_agent(on, ...args, at, at + 24);
    else if (name === 'ca_weights') core.ca_weights(on, ...args, at, at + 1600);
    else if (name === 'cm_read') core.cm_read(on, args[0], at, at + answer * 12, at + answer * 24, at + answer * 32);
    else if (name === 'cp_step') {
      const from = performance.now();
      core.cp_step(on, ...args);
      took += performance.now() - from;
      step++, steps++;
    } else got = out ? core[name](on, ...args, at) : core[name](on, ...args);
    if (got !== undefined) {
      const same = answer?.words !== undefined ? words(got) === answer.words : answer?.float !== undefined ? Object.is(got, float(answer.float)) : typeof got === 'bigint' ? BigInt.asUintN(64, got).toString() === answer : got >>> 0 === Number(answer);
      if (!same) return `${name} at step ${step}: ${got} here, ${answer} in the app`;
    }
    if (out) {
      const { whole } = views();
      const k = out.findIndex((x, i) => x !== whole[at / 4 + i]);
      if (k >= 0) return `${name} at step ${step}, number ${k} of ${out.length}: ${float(whole[at / 4 + k])} here, ${float(out[k])} in the app`;
    }
    rooms.forEach((room) => core.cw_free(...room));
    count++;
  }
  for (const kind in ons) core[`${kind}_free`](ons[kind]);
}
for (const scene of scenes) {
  const kind = KINDS[scene.makes.at(-1)[0].slice(0, 2)], fault = play(scene);
  played[kind]++;
  if (fault) failed[kind].push(`${scene.name}: ${fault}`);
}
for (const all of Object.values(failed)) (process.env.ALL ? all : all.slice(0, 3)).forEach((text) => console.log(text));
const by = process.versions.bun ? `bun ${process.versions.bun} (Safari's engine)` : `node ${process.versions.node} (Chrome's engine)`;
const told = (kind) => `${kind} ${played[kind] - failed[kind].length} of ${played[kind]}`;
const bad = Object.values(failed).flat().length;
console.log(`${bad ? 'DIFFERENT' : 'SAME'}: ${by}: ${Object.values(KINDS).map(told).join(', ')}; ${steps} steps, ${count} answers; ${took.toFixed(0)} ms stepping`);
process.exit(bad ? 1 : 0);
