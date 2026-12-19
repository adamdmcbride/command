// Plays the examples whose rules are JavaScript by their own tests (examples/*/tests), as a page would: with the page's engine, without a page.
import { existsSync, readdirSync, readFileSync } from 'node:fs';
import { CommandPhysics, start } from '../../script/command.js';
import { Game } from '../../script/game.js';

// a game takes in the engine's own files by this name
const own = (name) => new URL(`../../script/${name.slice(7)}`, import.meta.url);
if (globalThis.Bun) Bun.plugin({ name: 'engine', setup: (build) => build.onResolve({ filter: /^engine\// }, (asked) => ({ path: Bun.fileURLToPath(own(asked.path)) })) });
else (await import('node:module')).registerHooks({ resolve: (name, context, next) => next(name.startsWith('engine/') ? own(name).href : name, context) });

await start(readFileSync(new URL('../../target/web/command.wasm', import.meta.url)));
const examples = new URL('../../examples/', import.meta.url);
let failed = 0, played = 0;
for (const name of readdirSync(examples)) {
  const here = new URL(`${name}/`, examples);
  if (!existsSync(new URL('game.js', here))) continue;
  const rules = await import(new URL('game.js', here)), scene = JSON.parse(readFileSync(new URL('scene.json', here)));
  for (const test of readdirSync(new URL('tests/', here)).filter((file) => file.endsWith('.play.json'))) {
    const held = new Set(), pressed = new Set(), kept = new Map();
    const on = (key) => Number(held.has(key));
    const input = {
      held: (key) => held.has(key), just: (key) => pressed.has(key), stepped: () => pressed.clear(),
      way() { const way = [on('right') - on('left'), on('down') - on('up')], far = Math.max(Math.hypot(...way), 1); return way.map((x) => x / far); },
    };
    const its = { input, keep: (key, text) => kept.set(key, text), kept: (key) => kept.get(key) };
    const game = new Game(new Proxy(its, { get: (all, key) => all[key] ?? (() => ({})) }), rules, scene);
    const thing = (key) => game.thing(key);
    const wait = (steps = 1) => { for (let i = 0; i < steps; i++) game.step(1 / 60); };
    Object.defineProperty(globalThis, 'state', { configurable: true, get: () => game.state });
    Object.assign(globalThis, { game, thing });
    for (const [i, step] of JSON.parse(readFileSync(new URL(`tests/${test}`, here))).steps.entries()) {
      if (step.wait) wait(step.wait);
      if (step.press) { held.add(step.press); pressed.add(step.press); wait(step.frames); held.delete(step.press); }
      if (step.eval) (0, eval)(step.eval);
      if (step.expect && !(0, eval)(step.expect)) { failed++; console.log(`${name} ${test}, step ${i + 1}: expected ${step.expect}`); }
    }
    played++;
  }
}
const expect = (good, text) => { if (!good) { failed++; console.log(text); } };
{
  // a rope holds a ball, until it is cut
  const world = new CommandPhysics(), ball = world.add_sphere(0.2, [0, 1, 0], 2), rope = world.add_line([0, 3, 0], [0, 1, 0], -1, ball);
  const cloth = world.add_cloth([-1, 5, 0, 1, 5, 0, -1, 4, 0, 1, 4, 0], [0, 1, 3, 0, 3, 2]);
  world.pin(cloth, [-1, 5, 0], 0.1);
  for (let i = 0; i < 60; i++) world.step(1 / 60);
  expect(Math.abs(world.get_transform(ball).at[1] - 1) < 0.2, 'the rope does not hold');
  expect(world.get_points(cloth).length === 12 && world.get_points(cloth)[1] === 5, 'the cloth is not held');
  world.cut(rope, 0.5);
  for (let i = 0; i < 60; i++) world.step(1 / 60);
  expect(world.get_transform(ball).at[1] < -1, 'the rope is not cut');
}
{
  const world = new CommandPhysics();
  const bowl = world.add_mesh([-9, 0, -9, 9, 0, -9, 9, 0, 9, -9, 0, 9], [0, 2, 1, 0, 3, 2], [0, 1, 0]);
  const lump = world.add_hull([0, 1, 0, 1, -1, 0, -1, -1, 1, -1, -1, -1], [0, 4, 0], 2);
  const hit = world.sweep_sphere(0.5, [5, 9, 5], [5, -9, 5]);
  expect(hit.body === bowl && Math.abs(hit.part - 7.5 / 18) < 0.01, `a swept ball should meet the mesh, not ${JSON.stringify(hit)}`);
  for (let i = 0; i < 40; i++) world.step(1 / 60);
  const saved = world.save();
  const go = () => { for (let i = 0; i < 100; i++) world.step(1 / 60); return world.get_hash(); };
  const once = go();
  expect(world.load(saved) && go() === once, 'a loaded world should go the same way again');
  saved[200] ^= 1;
  expect(!world.load(saved), 'a spoilt save should be refused');
  expect(world.get_transform(lump).at[1] > 1.2, 'a hull should lie on a mesh');
}
console.log(failed || !played ? 'GAMES_FAIL' : `GAMES_PASS: ${played} tests`);
process.exit(failed || !played ? 1 : 0);
