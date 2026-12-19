// People of one mesh, drawn together: one draw a paint however many they are. Where each one's bones are is kept in a picture, a row a
// person, two dots (a place and a turn) a bone, the person's own first; the graphics chip moves the points. Only those in view are drawn,
// small ones with fewer triangles, and only those whose shadow can be seen are in the shadows.
import {
  BufferAttribute, DataTexture, DynamicDrawUsage, FloatType, Frustum, Group, InstancedBufferAttribute, InstancedBufferGeometry, Matrix4, Mesh, RGBAFormat, Sphere, Vector3,
} from './three/three.webgpu.js';
import { attribute, Fn, int, ivec2, normalGeometry, positionGeometry, textureLoad, transformNormalToView, vec3 } from './three/three.tsl.js';

const turned = (turn, p) => p.add(turn.xyz.cross(turn.xyz.cross(p).add(p.mul(turn.w))).mul(2));

const SMALL = 20; // dots high on the screen
export const SHADOWS = 1; // the layer of what is only in the shadows

/// Corners of a shape of fewer triangles: the points of one bone in a cube `cell` wide become the first of them.
const simpler = ({ attributes: { position, bone }, index }, cell) => {
  const first = new Map(), out = new Map(); // (the same triangle once)
  const to = Array.from({ length: position.count }, (_, i) => {
    const key = [position.getX(i), position.getY(i), position.getZ(i)].map((x) => Math.floor(x / cell)).concat(bone.getX(i)).join();
    if (!first.has(key)) first.set(key, i);
    return first.get(key);
  });
  for (let i = 0; i < index.count; i += 3) {
    const [a, b, c] = [0, 1, 2].map((k) => to[index.getX(i + k)]);
    if (a !== b && b !== c && c !== a) out.set([[a, b, c], [b, c, a], [c, a, b]].find(([x, y, z]) => x < y && x < z).join(), [a, b, c]);
  }
  return new BufferAttribute(Uint32Array.from([...out.values()].flat()), 1);
};

export class Crowd {
  node = new Group();
  #parts; #wide; #dots; #picture; #all = []; #high = 0;
  // seen near, seen far off, and the same in the shadows: the rows of who is
  #sets = [0, 1, 2, 3].map((n) => ({ far: n % 2 === 1, shadow: n > 1, rows: null, meshes: [] }));
  /// parts: [geometry, { bones, weights }, material] each.
  constructor(parts, bones) {
    this.#parts = parts;
    this.#wide = (bones + 1) * 2;
    for (const [geometry, part] of parts) {
      geometry.setAttribute('bone', new BufferAttribute(Float32Array.from(part.bones), 4));
      geometry.setAttribute('much', new BufferAttribute(Float32Array.from(part.weights), 4));
      geometry.computeBoundingBox();
      this.#high = Math.max(this.#high, geometry.boundingBox.max.y);
    }
    // a cube is less than a dot across where that shape is used
    for (const part of parts) part.push(simpler(part[0], this.#high / SMALL));
    this.#room(8);
  }
  #room(rows) {
    const before = this.#dots;
    this.#clear();
    this.#dots = new Float32Array(this.#wide * rows * 4);
    if (before) this.#dots.set(before);
    this.#picture = new DataTexture(this.#dots, this.#wide, rows, RGBAFormat, FloatType);
    const at = (x) => textureLoad(this.#picture, ivec2(x, int(attribute('row', 'float'))));
    /// What the bones, then the person's own place and turn, make of a point; or of a way, which has no place.
    const moved = (p, placed) => Fn(() => {
      const bone = attribute('bone', 'vec4'), much = attribute('much', 'vec4'), sum = vec3(0).toVar();
      for (const c of ['x', 'y', 'z', 'w']) {
        const x = int(bone[c]).mul(2).add(2), part = turned(at(x.add(1)), p);
        sum.addAssign((placed ? part.add(at(x).xyz) : part).mul(much[c]));
      }
      const own = turned(at(int(1)), sum);
      return placed ? own.add(at(int(0)).xyz) : own;
    })();
    for (const set of this.#sets) {
      set.rows = new InstancedBufferAttribute(new Float32Array(rows), 1).setUsage(DynamicDrawUsage);
      set.meshes = this.#parts.map(([geometry, , paint, fewer]) => {
        const many = new InstancedBufferGeometry();
        for (const [name, points] of Object.entries(geometry.attributes)) many.setAttribute(name, points);
        many.setAttribute('row', set.rows).setIndex(set.far ? fewer : geometry.index);
        many.instanceCount = 0;
        const material = paint.clone();
        material.positionNode = moved(positionGeometry, true);
        material.normalNode = transformNormalToView(moved(normalGeometry, false)).toVarying().normalize();
        const mesh = new Mesh(many, material);
        mesh.frustumCulled = mesh.visible = false;
        mesh.castShadow = set.shadow;
        mesh.receiveShadow = !set.shadow;
        if (set.shadow) mesh.layers.set(SHADOWS);
        this.node.add(mesh);
        return mesh;
      });
    }
  }
  #clear() {
    this.#picture?.dispose();
    for (const { geometry, material } of this.node.children) geometry.dispose(), material.dispose();
    this.node.clear();
  }
  /// Before each drawing. `dots`: how many the picture is high. `lit(place, reach)`: whether a shadow from there can be seen.
  sort(camera, dots, lit) {
    camera.updateMatrixWorld();
    const view = new Frustum().setFromProjectionMatrix(new Matrix4().multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse), camera.coordinateSystem);
    const size = this.#high * dots * camera.projectionMatrix.elements[5] / 2, ball = new Sphere(new Vector3(), this.#high), eye = camera.getWorldPosition(new Vector3());
    const counts = [0, 0, 0, 0];
    for (const who of this.#all) {
      ball.center.fromArray(this.#dots, this.#start(who)).y += this.#high / 2;
      const far = size / eye.distanceTo(ball.center) < SMALL ? 1 : 0;
      if (view.intersectsSphere(ball)) this.#sets[far].rows.array[counts[far]++] = who.row;
      if (lit(ball.center, this.#high)) this.#sets[far + 2].rows.array[counts[far + 2]++] = who.row;
    }
    this.#sets.forEach(({ rows, meshes }, i) => {
      rows.needsUpdate = counts[i] > 0;
      for (const mesh of meshes) mesh.visible = counts[i] > 0, mesh.geometry.instanceCount = counts[i];
    });
  }
  /// Triangles as last sorted: what is seen, and in the shadows.
  get triangles() {
    const of = (shadow) => this.#sets.filter((set) => set.shadow === shadow).flatMap((set) => set.meshes).reduce((sum, { geometry }) => sum + geometry.index.count / 3 * geometry.instanceCount, 0);
    return { seen: of(false), shadows: of(true) };
  }
  get empty() { return this.#all.length === 0; }
  add(mesh) {
    const who = { crowd: this, mesh, row: this.#all.length };
    this.#all.push(who);
    if (this.#all.length * this.#wide * 4 > this.#dots.length) this.#room(this.#all.length * 2);
    return who;
  }
  #start({ row }) { return row * this.#wide * 4; }
  place(who, at, turn = [0, 0, 0, 1]) {
    const i = this.#start(who);
    this.#dots.set(at, i);
    this.#dots.set(turn, i + 4);
    this.#picture.needsUpdate = true;
  }
  pose(who, skin) {
    for (let i = this.#start(who) + 8, k = 0; k < skin.length; i += 8, k += 7) {
      for (let n = 0; n < 3; n++) this.#dots[i + n] = skin[k + n];
      for (let n = 0; n < 4; n++) this.#dots[i + 4 + n] = skin[k + 3 + n];
    }
    this.#picture.needsUpdate = true;
  }
  /// The last takes its row.
  remove(who) {
    const last = this.#all.pop(), from = this.#start(last);
    if (last !== who) {
      this.#dots.copyWithin(this.#start(who), from, from + this.#wide * 4);
      last.row = who.row;
      this.#all[who.row] = last;
      this.#picture.needsUpdate = true;
    }
  }
  dispose() {
    this.#clear();
    for (const [geometry] of this.#parts) geometry.dispose();
  }
}
