// A CommandSurface's pictures, made by the engine, for three.js.
import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping, SRGBColorSpace } from './three/three.webgpu.js';
import { surface } from '../script/command.js';
import { surfaceLook } from './look.js';

function picture(bytes, per, side, coloured) {
  const dots = new Uint8Array(side * side * 4).fill(255);
  for (let i = 0; i < side * side; i++) for (let k = 0; k < per; k++) dots[i * 4 + k] = bytes[i * per + k];
  const made = new DataTexture(dots, side, side);
  Object.assign(made, { wrapS: RepeatWrapping, wrapT: RepeatWrapping, magFilter: LinearFilter, minFilter: LinearMipmapLinearFilter, generateMipmaps: true, anisotropy: 4, needsUpdate: true });
  if (coloured) made.colorSpace = SRGBColorSpace;
  return made;
}
export function surfaceMaterial({ surface: name, color, worn, seed }) {
  const made = surface(name, color, worn, seed), of = (bytes, per, coloured) => picture(bytes, per, made.side, coloured);
  return surfaceLook({ colour: of(made.colour, 3, true), facing: of(made.facing, 2, false), shine: of(made.shine, 3, false), glow: made.glow && of(made.glow, 3, true) }, made.metres);
}
