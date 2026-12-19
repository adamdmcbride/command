// Explosions and hits, simpler than the app's: balls of fire that fade to smoke, and sparks that fall.
import { Color, IcosahedronGeometry, InstancedMesh, Matrix4, MeshBasicMaterial, Vector3 } from './three/three.webgpu.js';

const KINDS = { // how big, how long, sparks, and colour
  explosion: [1, 0.9, 24, [1, 0.5, 0.15]], small_explosion: [0.5, 0.6, 12, [1, 0.55, 0.2]], big_explosion: [2, 1.4, 48, [1, 0.45, 0.1]],
  plasma_burst: [1, 0.6, 20, [0.3, 0.6, 1]], impact: [0.3, 0.35, 10, [1, 0.8, 0.4]], muzzle: [0.25, 0.12, 4, [1, 0.8, 0.4]],
};
const MOST = 1024;

export class Bursts {
  #bits = []; #drawn = {}; #place = new Matrix4(); #at = new Vector3();
  constructor(scene) {
    for (const [name, opacity] of [['smoke', 0.28], ['fire', 0.75]]) {
      const mesh = new InstancedMesh(new IcosahedronGeometry(1, 2), new MeshBasicMaterial({ transparent: true, opacity, depthWrite: false }), MOST);
      mesh.setColorAt(0, new Color()); // before it is first drawn, or it is drawn without colours
      mesh.count = 0;
      mesh.frustumCulled = false;
      scene.add(this.#drawn[name] = mesh);
    }
  }
  add(name, at, size) {
    const [big, long, sparks, colour] = KINDS[name] ?? KINDS.explosion, far = big * size;
    const any = () => Math.random() * 2 - 1;
    const bit = (kind, speed, width, life, grow, fall, c) => {
      const way = new Vector3(any(), any(), any()).normalize();
      this.#bits.push({ kind, at: new Vector3(...at).addScaledVector(way, far * 0.3), way: way.multiplyScalar(speed * Math.random()), width, life, age: 0, grow, fall, colour: new Color(...c) });
    };
    for (let i = 0; i < 10; i++) bit('fire', far * 2.5, far * 0.6, long * 0.5, 0.6, 0, colour);
    for (let i = 0; i < 6 && big > 0.3; i++) bit('smoke', far * 1.5, far * 0.7, long * 2, 1.2, -1.2, [0.12, 0.11, 0.1]);
    for (let i = 0; i < sparks; i++) bit('fire', far * 9, far * 0.06, long, -0.8, 9.8, colour);
    if (this.#bits.length > MOST) this.#bits.splice(0, this.#bits.length - MOST);
  }
  step(seconds) {
    const many = { fire: 0, smoke: 0 };
    this.#bits = this.#bits.filter((bit) => (bit.age += seconds) < bit.life);
    for (const bit of this.#bits) {
      bit.way.y -= bit.fall * seconds;
      bit.at.addScaledVector(bit.way, seconds);
      const old = bit.age / bit.life, width = Math.max(bit.width * (1 + bit.grow * old) * (1 - old * old), 0.001);
      const mesh = this.#drawn[bit.kind], i = many[bit.kind]++;
      mesh.setMatrixAt(i, this.#place.makeScale(width, width, width).setPosition(bit.at));
      mesh.setColorAt(i, bit.colour);
    }
    for (const [kind, mesh] of Object.entries(this.#drawn)) {
      mesh.count = many[kind];
      mesh.instanceMatrix.needsUpdate = true;
      if (mesh.instanceColor) mesh.instanceColor.needsUpdate = true;
    }
  }
}
