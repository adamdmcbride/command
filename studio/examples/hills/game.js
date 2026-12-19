// Over the hills and the rope bridge, past the mill, to the flag. Arrows walk, space jumps. The things are in scene.json.
const WIDE = 65, CELL = 0.75;
const clamp = (x, low, high) => Math.max(low, Math.min(high, x));

/// The hills, with a ditch across the middle.
function height(x, z) {
  const hills = Math.sin(x * 0.35) * Math.cos(z * 0.3) * 0.8 * clamp(Math.abs(x) * 0.25 - 1, 0, 1);
  const ditch = clamp(4 - Math.abs(x), 0, 1.5) / 1.5;
  return hills + (-4 - hills) * ditch;
}

export const make = {
  hills() {
    const heights = [];
    for (let j = 0; j < WIDE; j++) for (let i = 0; i < WIDE; i++) heights.push(height(i * CELL - 24, j * CELL - 24));
    return { heights, wide: WIDE, cell: CELL };
  },
  mill(model) {
    model.paint([0.72, 0.68, 0.6], 0.95);
    model.cylinder(1.2, 4, 12);
    model.taper(0.75);
    model.bevel(0.05, 2);
    // the doorway, with a round top
    model.box([0.7, 1.1, 1]);
    model.cylinder(0.35, 1);
    model.turn([1, 0, 0], 90);
    model.move([0, 0.55, 0]);
    model.add();
    model.move([0, -1.45, -1.1]);
    model.cut();
    // windows all round
    model.box([0.32, 0.45, 1]);
    model.bevel(0.06);
    model.move([0, 0.7, -1]);
    model.repeat(4, [0, 0, 0], [0, 1, 0], 90);
    model.cut();
    // the floor you see through the doorway's frame
    model.paint([0.35, 0.22, 0.13], 0.8);
    model.box([0.66, 1.4, 0.08]);
    model.move([0, -1.3, -0.72]);
    for (let i = 0; i < 4; i++) {
      model.ring(1.02, 0.07, 12);
      model.scale([1, 0.6, 1]);
      model.move([0, 2 - i * 0.02, 0]);
    }
    // the roof
    model.paint([0.55, 0.2, 0.15], 0.7);
    model.lathe([[1.25, 0], [1.3, 0.08], [0.75, 0.6], [0.35, 1.2], [0, 1.7]], 12);
    model.set_sharp_angle(35);
    model.move([0, 2, 0]);
    // the hub, and four sails of frame and slats
    model.paint([0.2, 0.2, 0.22], 0.35, 0.8);
    model.cylinder(0.12, 0.9);
    model.bevel(0.03, 2);
    model.turn([1, 0, 0], 90);
    model.move([0, 1.55, -1.2]);
    model.ball(0.2);
    model.move([0, 1.55, -1.62]);
    model.paint([0.45, 0.32, 0.2], 0.8);
    model.box([0.09, 2.3, 0.07]);
    model.box([0.5, 0.05, 0.05]);
    model.move([0.25, -0.75, 0]);
    model.repeat(7, [0, 0.28, 0]);
    model.group();
    model.move([0, 1.15, 0]);
    model.repeat(4, [0, 0, 0], [0, 0, -1], 90);
    model.move([0, 1.55, -1.6]);
  },
};

export function step(game) {
  const hero = game.thing('hero'), flag = game.thing('flag').at, [x, z] = game.input.way();
  hero.walk([x * 4, 0, z * 4], game.input.just('jump') ? 5 : 0);
  const at = hero.at;
  if (Math.hypot(at[0] - flag[0], at[2] - flag[2]) < 1.5) game.state.won = true;
  game.say(game.state.won ? 'You made it!' : 'Reach the flag');
  game.look([at[0] - 3, at[1] + 5, at[2] + 9], [at[0] + 2, at[1], at[2]]);
}
