# The rules, in JavaScript

`scene.json` is what there is; `game.js` is what happens. The same files run in the app and in a web page (`build` with `"kind": "page"` makes
one file that plays in any browser). In `eval` and `expect`: `state`, `thing('hero').at`, `game`.

## scene.json

`things`, each with a name (`names('coin')` finds all that begin so) and one shape: `box` [x, y, z], `ball` radius, `pill` [radius, height], `cone`
[radius, height], `lamp` [strength, reach], `person` height, or `model` or `ground`, a name in `make`. Metres; y is up, the front is -z. Then:
- `at` [x, y, z], its middle; `turn` [x, y, z, w], a quaternion; `paint` {color [0..1 x3, alpha], roughness, metal, glow}, or {surface, worn 0..1, seed, color}: a picture made by
  the engine: wood planks brick tiles stone cobbles concrete metal rust plates grass dirt sand snow marble leather cloth lava
- `copies`: places [x, y, z, degrees round, size], or a name in `make` of what gives them: many of it, drawn together; with mass 0, each solid
- `mass`: kilograms makes it solid and move, 0 solid and still; none, only seen. A model with a mass needs `solid` {box, ball or pill}.
- `person`: a walker in clothes: `colours` {shirt, skin, trousers}, `walk`, `run` metres a second; mass 70. `walker`: true, only the pill. `friction`, `bounce`, `motion` [velocity, spin], `ghost` (notices touches, stops nothing), `layer`, `mask`

- `numbers` {health: 100, mana: {at: 20, most: 50, gains: 2 a second}}: each from 0 to its most; `powers` [names]

`powers`: {dash: {cost: {mana: 10}, lasts: 0.5, cools: 2, buffs: ["swift"]}}: it costs, goes on, then cools. `buffs`: {swift: {number: "speed",
times: 2}, poison: {number: "health", gains: -5, lasts: 4, stacks: true}}: `add`, `times` and `gains` a second change a number while it lasts (no
`lasts`: as long as its power, or until ended).
`joints`: {kind, a, b, at}: kind `ball`, `weld`, `hinge` (and `axis`, `motor` [speed, twist]), `rope` or `rod` (and `at_b`, `length`).
`sky`: {back, ambient, sun (colours), ambientEnergy, sunEnergy, tip, round (the sun, degrees), filmed}. `gravity` [0, -9.81, 0]. `camera` {from, to}.
`state`: your own numbers and words: `game.state`. It is saved, so keep everything that matters there, not in variables of game.js.

## game.js

```js
export function start(game) {}           // at the beginning and after restart, not after load
export function step(game, seconds) {}   // 60 times a second, before things move
export function power(game, thing, name, event) {}   // a power of it has begun ('begin') or ended ('end'): fire, play, push...
export const make = {                    // models and land that scene.json names
  tree(model) { model.paint([0.4, 0.3, 0.2]); model.cylinder(0.2, 2); },   // as CommandModel, with lists for vectors
  hills(game) { return { heights: [...], wide: 65, cell: 0.75 }; },        // rows along x; its middle is at `at`
  island() { const land = new CommandLand([120, 120]); land.hills(3, 30); land.island(25, 4); return land; },   // or a land
  ping(sound) { sound.tone('bell', 660, 0.4); },                           // a sound to play
};
```
- `game.thing(name)`: `at`, `turn`, `velocity`, `spin`, `on_floor`; `move(at, turn)`, `push([x, y, z], at)`, `set_motion(velocity, spin)`,
  `walk([x, 0, z], jump)` each step, `remove()`. `game.add(name, spec)` (name null: it gets one), `game.has(name)`, `game.names(begin)`, `game.remove(name)`
- A thing with numbers or powers: `use('dash')` (false: not now), `power('dash')` {is: ready short active cooling blocked, left}, `block('dash', true)`,
  `number('speed')` with its buffs, `change('health', -10)`, `buff('poison', seconds)` (0 ends it). All of it is saved.
- `game.tie(name, spec)`, `game.untie(name)`; `game.touched()`: pairs of names that began to touch; `game.ray(from, to)`: {thing, position, normal} or null
- `game.input`: `way()` [right, down], `held(action)`, `just(action)`: pressed since the last step
- Played together over a network: `game.host(name)` begins the game again as one that others can come to; `game.join(name, address)` is into theirs (no
  address: one in this house). Who plays is in `game.players`, [{number, input}]: make each his thing when he is there, remove it when not, and move it
  by his `input`, for `game.input` is nobody's then. `game.me`: the number of the one here, for the camera only. Alone it is one player, so write it
  once. Everyone's own moves show at once. All must come out the same on every machine: no clock; all values in `state` or variables.
- `game.look(from, to)` the camera; `game.say(words, large)`; `game.time` seconds
- `game.save(name)`, `game.load(name)` (false: no such save), `game.restart()`. A save is a scene: things where they are, moving as they were.
- Split it into files with `import { x } from './enemies.js'`. Errors show in `play`. Chance: keep a seed in `state`, not Math.random.

- `game.play(name, {at, volume, pitch})`, `game.stop(name)`: jump coin hit shot laser blast hurt step click whoosh power win lose splash, wind and
  engine (go on until stopped), or your own in `make`. `game.burst(name, at, size)`: explosion small_explosion big_explosion huge_explosion plasma_burst impact muzzle dust splash crackle pickup teleport
- A person also has `doing` (idle, move, jump...), `happened` (a list: step...), `face(way)`, `look(at)`, `reach(hand 0 or 1, at)`; null undoes each
- A person or walker finds its way with `go([x, y, z])`, round what is solid; `stop()` ends that. `export function arrived(game, thing, there)` hears
  when its journey ends (there: false if it could not). `walk`: its speed. Where there is no ground, scene.json's `walks` {corner, size} says where.
- Minds: `export const minds` is a text of plans. A thing has one with `mind` (a plan's name), `senses` {sight, degrees, hearing, kinds}, `facts`; `kind`
  is what others see it as, with a mind or not. `export function act(game, thing, action, about)` does what a plan means to `do`; `thing.done(worked)`
  when that is over. `thing.know(fact, value)`, `thing.knows(fact)`, `thing.why`; `game.noise(at, far, kind, by)`. How plans are written:

```
mind guard
	all
		if sees == hero
		do chase to=$seen_at
	do stroll
```

- `import { CommandLand } from 'engine/command.js'`: hills ridges island terrace erode, raise flatten smooth, paint_where road river,
  scatter (where trees go), height([x, z]); kinds 0 to 4: grass rock sand earth snow. `game.land` is the one scene.json's ground made.

The page draws with WebGPU, or WebGL in a browser that has none. Its bursts are simpler than the app's.
Not here yet: pictures and models from files, weather, cars. For those, make the game `"kind": "3d"` (GDScript, app only).
