// Knock the crates over with five balls. Arrows aim, space fires, R starts again.
const WIN = 6, ROWS = 5;
const PALETTE = [[0.85, 0.35, 0.2], [0.95, 0.65, 0.2], [0.3, 0.65, 0.85], [0.6, 0.4, 0.8], [0.3, 0.75, 0.4]];
const home = (row, i) => [(i - (ROWS - row - 1) / 2) * 1.05, 0.5 + row, 0];

export function start(game) {
  for (let row = 0; row < ROWS; row++) {
    for (let i = 0; i < ROWS - row; i++) {
      game.add(`crate ${row} ${i}`, { box: [1, 1, 1], at: home(row, i), mass: 1, friction: 0.8, paint: { color: PALETTE[row], roughness: 0.7 } });
    }
  }
}

function fire(game) {
  const { state } = game;
  if (state.balls === 0 || state.wait > 0) return;
  if (game.has('ball')) game.remove('ball');
  state.balls--;
  state.wait = 1.5;
  const way = [Math.sin(state.aim), 0.12, -Math.cos(state.aim)], far = Math.hypot(...way);
  game.add('ball', { ball: 0.5, at: [0, 1, 9], mass: 4, motion: [way.map((x) => x / far * 28), [0, 0, 0]], paint: { color: [0.85, 0.1, 0.1], roughness: 0.25, metal: 0.5 } });
}

export function step(game, seconds) {
  const { state, input } = game;
  if (input.just('restart') || (state.over && input.just('fire'))) return game.restart();
  if (!state.over) {
    state.aim = Math.max(-0.5, Math.min(0.5, state.aim + input.way()[0] * 0.9 * seconds));
    if (input.just('fire')) fire(game);
    const s = Math.sin(-state.aim / 2) * Math.SQRT1_2, c = Math.cos(-state.aim / 2) * Math.SQRT1_2;
    game.thing('arrow').move([Math.sin(state.aim) * 2, 1, 9 - Math.cos(state.aim) * 2], [-c, s, s, c]);
  }
  state.wait = Math.max(0, state.wait - seconds);
  for (const name of game.names('crate')) {
    const { at, turn } = game.thing(name), [, row, i] = name.split(' ').map(Number);
    const moved = Math.hypot(...at.map((x, axis) => x - home(row, i)[axis])), tilt = 2 * (turn[0] ** 2 + turn[2] ** 2);
    if (!state.down[name] && (moved > 0.9 || tilt > 0.3)) {
      state.down[name] = true;
      state.score++;
    }
  }
  if (!state.over && state.balls === 0 && (state.settle -= seconds) <= 0) {
    state.over = state.score >= WIN ? 'You win' : 'Game over';
    game.remove('arrow');
  }
  game.say(`Score: ${state.score}    Balls left: ${state.balls}`, state.over && `${state.over}\nPress R to play again`);
}
