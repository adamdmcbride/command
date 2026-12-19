// A person of any height, standing as CommandCharacters' bones rest: feet at 0, arms half down, facing -z.
// colours: { shirt, skin, trousers }.
export function person(model, H = 1.75, colours = {}) {
  const shirt = colours.shirt ?? [0.85, 0.36, 0.2];
  const skin = colours.skin ?? [0.87, 0.66, 0.52];
  const trousers = colours.trousers ?? [0.2, 0.26, 0.38];
  model.paint(trousers, 0.9);
  tube(model, H, [0, 0.47, 0, 0.055,  0, 0.50, 0, 0.073,  0, 0.54, 0, 0.076,  0, 0.585, 0, 0.066]);
  model.scale([1.25, 1, 0.92]);
  limb(model, H, [0.057, 0.53, 0, 0.056,  0.057, 0.46, 0, 0.055,  0.056, 0.38, -0.003, 0.046,  0.055, 0.31, -0.007, 0.038,  0.055, 0.28, -0.008, 0.037, 0.055, 0.25, -0.007, 0.036,  0.055, 0.16, 0.002, 0.034,  0.055, 0.055, 0.01, 0.031]);
  model.paint(shirt, 0.9);
  tube(model, H, [0, 0.54, 0, 0.07,  0, 0.545, 0, 0.0765,  0, 0.60, 0, 0.07,  0, 0.66, 0, 0.07,  0, 0.71, 0, 0.079,  0, 0.765, 0, 0.081,  0, 0.80, 0, 0.066,  0, 0.825, 0, 0.034]);
  model.scale([1.3, 1, 0.86]);
  limb(model, H, [0.085, 0.785, 0, 0.03,  0.105, 0.795, 0, 0.036,  0.125, 0.79, 0, 0.037,  0.15, 0.763, 0, 0.033,  0.19, 0.721, 0, 0.029,  0.2, 0.711, 0, 0.029]);
  model.paint(skin, 0.7);
  limb(model, H, [0.185, 0.726, 0, 0.022,  0.21, 0.70, 0, 0.023,  0.225, 0.685, 0, 0.024,  0.24, 0.67, 0, 0.023,  0.28, 0.627, -0.002, 0.021,  0.325, 0.58, -0.005, 0.016, 0.342, 0.562, -0.006, 0.021,  0.36, 0.543, -0.006, 0.019,  0.372, 0.53, -0.006, 0.008]);
  tube(model, H, [0, 0.80, 0, 0.034,  0, 0.84, 0, 0.029,  0, 0.885, 0, 0.03]);
  model.ball(0.066 * H, 24);
  model.scale([0.88, 1.15, 1.0]);
  model.move([0, 0.925, -0.004].map((x) => x * H));
  model.ball(0.012 * H, 10);
  model.move([0, 0.918, -0.07].map((x) => x * H));
  model.paint([0.1, 0.09, 0.1], 0.3);
  model.ball(0.008 * H, 10);
  model.move([0.022, 0.936, -0.06].map((x) => x * H));
  model.mirror([1, 0, 0]);
  model.paint([0.23, 0.14, 0.09], 0.8);
  model.ball(0.07 * H, 24);
  model.scale([0.9, 1.0, 1.0]);
  model.move([0, 0.95, 0.012].map((x) => x * H));
  model.paint([0.16, 0.13, 0.12], 0.6);
  limb(model, H, [0.055, 0.024, 0.032, 0.014,  0.055, 0.032, 0.024, 0.03,  0.055, 0.032, -0.01, 0.03,  0.055, 0.026, -0.06, 0.026,  0.055, 0.022, -0.095, 0.02,  0.055, 0.02, -0.104, 0.008]);
}

/// A pipe through places: x, y, z and thickness, as parts of its height.
function tube(model, H, numbers) {
  const path = [];
  for (let i = 0; i < numbers.length; i += 4) path.push(numbers.slice(i, i + 4).map((x) => x * H));
  model.pipe(path, 16);
}
/// The same on both sides.
function limb(model, H, numbers) {
  tube(model, H, numbers);
  model.mirror([1, 0, 0]);
}
