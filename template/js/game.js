// Walk about an island with the arrows, jump with space, take the coins. The things are in scene.json; what else there is, in JAVASCRIPT.md.
import { CommandLand } from 'engine/command.js';

export const make = {
  island() {
    const land = new CommandLand([120, 120]);
    land.hills(3, 30, 7);
    land.raise([0, 0], 70, 6);
    land.erode();
    land.island(25, 4); // the sea is at height 0
    land.paint_where(1, [30, 90]); // cliffs of rock
    land.paint_where(2, [0, 90], [-100, 0.7]); // beaches
    return land;
  },
  /// Where the trees are: x, y, z, degrees round, size.
  forest: (game) => game.land.scatter(60, 4, 0, 25, [1, 100]).filter(([x, , z]) => Math.hypot(x, z - 8) > 10).map(([x, y, z], i) => [x, y, z, i * 137, 0.8 + (i % 7) / 10]),
  tree(model) {
    model.paint([0.35, 0.24, 0.15], 0.9);
    model.cylinder(0.18, 2, 8);
    model.move([0, 1, 0]);
    model.paint([0.16, 0.4, 0.17], 0.9);
    for (let i = 0; i < 3; i++) {
      model.cone(1.5 - i * 0.35, 0, 1.8, 9);
      model.move([0, 2.2 + i * 1.1, 0]);
    }
  },
};

export function start(game) {
  for (const name of [...game.names('coin'), ...game.names('crate'), 'wall', 'hero']) {
    const thing = game.thing(name), [x, y, z] = thing.at;
    thing.move([x, game.land.height([x, z]) + (name === 'hero' ? 1 : 0.6), z]);
  }
}

export function step(game, seconds) {
  const hero = game.thing('hero'), { state, input } = game, [x, z] = input.way();
  state.round += x * seconds * 2.5;
  const ahead = [Math.sin(state.round), 0, -Math.cos(state.round)], jumps = input.just('jump') && hero.on_floor;
  hero.walk(ahead.map((a) => a * -z * 4.2), jumps ? 5 : 0);
  if (jumps) game.play('jump');
  const at = hero.at;
  for (const name of game.names('coin')) {
    const coin = game.thing(name).at;
    if (Math.hypot(at[0] - coin[0], at[2] - coin[2]) < 1) {
      game.remove(name);
      game.play(++state.coins === 3 ? 'win' : 'coin');
    }
  }
  game.say(`Coins: ${state.coins} of 3`, state.coins === 3 ? 'You have them all!' : '');
  game.look([at[0] - ahead[0] * 6, at[1] + 2.5, at[2] - ahead[2] * 6], [at[0], at[1] + 0.8, at[2]]);
}
