// A walk among people who take the road, go round the great stones in their way, and greet whom they see.
// The arrows walk, shift runs, space jumps.
import { CommandLand } from 'engine/command.js';

const SPOTS = [[-9, -9], [9, -9], [9, 9], [-9, 9]]; // where they go, one after another
const TALL = 1.75;
const STONE = { surface: 'stone' };
const between = (spot) => SPOTS[spot].map((x, i) => x + (SPOTS[(spot + 1) % 4][i] - x) * 0.3);
const far = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]);

export const minds = `
mind villager
	all
		if sees == hero
		every 12
			all
				do greet at=$seen_at
				wait 2
	do walk
`;

export const make = {
  land() {
    const land = new CommandLand([64, 64], 0.5);
    land.hills(2, 14, 3);
    land.flatten([4, -5], 3);
    land.paint_where(1, [24, 90]);
    land.road([...SPOTS, SPOTS[0]], 1.5);
    return land;
  },
  forest: ({ land }) => land.scatter(70, 3, 0, 30)
    .filter(([x, , z]) => far([x, z], [0, 0]) > 4 && far([x, z], [4, -5]) > 4 && SPOTS.every((_, i) => far([x, z], between(i)) > 4))
    .map(([x, y, z], i) => [x, y + 1.4, z, i * 137, 0.8 + 0.1 * (i % 5)]),
  tree(model) {
    model.paint([0.35, 0.24, 0.16]);
    model.cylinder(0.18, 1.2, 7);
    model.move([0, -0.8, 0]);
    model.paint([0.16, 0.36, 0.2]);
    for (let i = 0; i < 3; i++) {
      model.cone(1.2 - i * 0.3, 0, 1.5, 8);
      model.move([0, 0.2 + i * 0.8, 0]);
    }
  },
};

export function start(game) {
  const on_land = ([x, z], up = 0) => [x, game.land.height([x, z]) + up, z];
  for (let i = 0; i < 4; i++) game.add(`stone ${i}`, { box: i % 2 ? [5, 2.4, 1.2] : [1.2, 2.4, 5], at: on_land(between(i)), mass: 0, paint: STONE });
  for (let i = 0; i < 5; i++) game.add(`stair ${i}`, { box: [2.4, 0.3, 0.9], at: [4, game.land.height([4, -3]) + 0.02 + i * 0.1, -3 - i * 0.9], mass: 0, paint: STONE });
  game.add('hero', { person: TALL, at: on_land([0, 2], TALL / 2), kind: 'hero' });
  for (let i = 0; i < 8; i++) {
    const round = i * Math.PI / 4, out = 6 + i * 0.5;
    game.add(`villager ${i}`, {
      person: TALL, at: on_land([Math.sin(round) * out, -Math.cos(round) * out], TALL / 2), walk: 1.4,
      colours: i % 2 ? { shirt: [0.2, 0.45, 0.6] } : undefined, mind: 'villager', senses: { sight: 6, degrees: 200, kinds: ['hero'] },
    });
    game.state.next[`villager ${i}`] = i % 4;
  }
}

/// What the villagers mean to do.
export function act(game, thing, action, { at }) {
  if (action === 'greet') {
    game.state.greeted++;
    thing.stop();
    thing.look(at);
    thing.done();
  } else {
    thing.look(null);
    onward(game, thing);
  }
}
export function arrived(game, thing) {
  game.state.next[thing.name] = (game.state.next[thing.name] + 1) % SPOTS.length;
  onward(game, thing);
}
function onward(game, thing) {
  const [x, z] = SPOTS[game.state.next[thing.name]];
  thing.go([x, game.land.height([x, z]), z]);
}

export function step(game) {
  const { input, state } = game, hero = game.thing('hero'), [x, z] = input.way(), fast = input.held('run') ? 4.2 : 1.4;
  const jumps = input.just('jump') && hero.on_floor;
  hero.walk([x * fast, 0, z * fast], jumps ? 5 : 0);
  if (jumps) game.play('jump', { volume: 0.5 });
  for (const what of hero.happened) {
    if (what !== 'step') continue;
    state.steps++;
    game.play('step', { volume: 0.5 });
  }
  const [a, b, c] = hero.at;
  game.look([a + 1.2, b + 1.6, c + 5], [a, b + 0.2, c]);
  game.say(`${hero.doing}    steps ${state.steps}    greeted ${state.greeted}`);
}
