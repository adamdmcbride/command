// Makes three.js colour things as the app does: Godot's materials scatter light as Burley's do, lose none of it to their shine, and
// shine with the sky's colour; and its film curve.
import { MeshStandardNodeMaterial, PhysicalLightingModel, Color } from './three/three.webgpu.js';
import { Fn, diffuseContribution, float, modelViewMatrix, normalGeometry, normalView, normalViewGeometry, positionGeometry, positionViewDirection, roughness, texture, uniform, vec2, vec3, vec4 } from './three/three.tsl.js';

/// The colour of the sky, for what shines.
export const sky = uniform(new Color());

// Godot's TONE_MAPPER_FILMIC
const curve = (x) => (x * (0.88 * x + 0.06) + 0.002) / (x * (0.88 * x + 0.6) + 0.06) - 0.01 / 0.3;
export const film = /*@__PURE__*/ Fn(([x]) => x.mul(x.mul(0.88).add(0.06)).add(0.002).div(x.mul(x.mul(0.88).add(0.6)).add(0.06)).sub(0.01 / 0.3).div(curve(1)).clamp());

const nothing = { addAssign() {} };

class Lighting extends PhysicalLightingModel {
  direct(input, builder) {
    const { lightDirection, lightColor, reflectedLight } = input;
    super.direct({ ...input, reflectedLight: { ...reflectedLight, directDiffuse: nothing } }, builder);
    const half = lightDirection.add(positionViewDirection).normalize(), across = positionViewDirection.dot(half).clamp();
    const lit = normalView.dot(lightDirection).clamp(), facing = normalView.dot(positionViewDirection).clamp();
    const grazing = across.mul(across).mul(roughness).mul(2).sub(0.5);
    const edge = (x) => grazing.mul(float(1).sub(x).pow(5)).add(1);
    reflectedLight.directDiffuse.addAssign(lit.mul(lightColor).mul(diffuseContribution).div(Math.PI).mul(edge(facing)).mul(edge(lit)));
  }
  indirectDiffuse(builder) {
    const { irradiance, reflectedLight } = builder.context;
    reflectedLight.indirectDiffuse.addAssign(irradiance.mul(diffuseContribution).div(Math.PI));
  }
  indirectSpecular(builder) {
    builder.context.radiance.addAssign(sky);
    super.indirectSpecular(builder);
  }
}

export class Look extends MeshStandardNodeMaterial {
  setupLightingModel() { return new Lighting(); }
}

/// What something is made of (CommandSurface's pictures), laid on from three sides, so a model needs no places for it.
export function surfaceLook({ colour, facing, shine, glow }, metres) {
  const at = positionGeometry.div(metres), much = normalGeometry.abs().pow(6).toVar(), part = much.div(much.x.add(much.y).add(much.z));
  const sides = [[vec2(at.z, at.y.negate()), part.x], [vec2(at.x, at.z), part.y], [vec2(at.x, at.y.negate()), part.z]];
  const laid = (picture) => sides.map(([place, share]) => texture(picture, place).mul(share)).reduce((sum, one) => sum.add(one));
  const made = new Look(), shines = laid(shine);
  made.colorNode = vec4(laid(colour).rgb, 1);
  made.roughnessNode = shines.g;
  made.metalnessNode = shines.b;
  made.aoNode = shines.r;
  if (glow) made.emissiveNode = laid(glow).rgb.mul(3);
  // the bumps lean the surface: each side's picture lies another way
  const leans = [(b) => vec3(0, b.y, b.x), (b) => vec3(b.x, 0, b.y.negate()), (b) => vec3(b.x, b.y, 0)];
  const lean = sides.map(([place, share], i) => leans[i](texture(facing, place).xy.mul(2).sub(1)).mul(share)).reduce((sum, one) => sum.add(one));
  made.normalNode = normalViewGeometry.add(modelViewMatrix.mul(vec4(lean, 0)).xyz).normalize();
  return made;
}
