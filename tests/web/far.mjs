// Whether a page draws less of a crowd of people far off, out of view, and in the shadows, by itself.
import { readFileSync } from 'node:fs';
import { CommandModel, start } from '../../script/command.js';
import { person } from '../../script/person.js';
import { Crowd } from '../../web/crowd.js';
import { BufferAttribute, BufferGeometry, MeshBasicMaterial, PerspectiveCamera } from '../../web/three/three.webgpu.js';

await start(readFileSync(new URL('../../target/web/command.wasm', import.meta.url)));
const made = new CommandModel();
person(made);
const crowd = new Crowd(made.mesh().map(({ points, corners, normals }) => {
  const shape = new BufferGeometry(), many = points.length / 3;
  shape.setAttribute('position', new BufferAttribute(Float32Array.from(points), 3)).setIndex(new BufferAttribute(Uint32Array.from(corners), 1));
  if (normals) shape.setAttribute('normal', new BufferAttribute(normals, 3));
  return [shape, { bones: new Float32Array(many * 4), weights: Float32Array.from({ length: many * 4 }, (_, i) => Number(i % 4 === 0)) }, new MeshBasicMaterial()];
}), 1);
for (let i = 0; i < 100; i++) crowd.place(crowd.add(), [i % 10 - 5, 0, Math.floor(i / 10) - 5]);
const camera = new PerspectiveCamera(75, 16 / 9, 0.05, 400);
const from = (far, turned = 1) => {
  camera.position.set(0, far * 0.6, far * 0.8);
  camera.lookAt(0, turned * far * 0.6 * (1 - turned), far * 0.8 * (1 - turned) + (turned > 0 ? 0 : far));
  crowd.sort(camera, 1080, (place) => place.length() < 4);
  return crowd.triangles;
};
const near = from(15), far = from(90), away = from(15, -1);
console.log(JSON.stringify({ near, far, away }));
const good = near.seen > 0 && far.seen > 0 && far.seen < near.seen / 4 && far.shadows > 0 && far.shadows < near.shadows / 4 && near.shadows < near.seen && away.seen === 0 && away.shadows > 0;
console.log(good ? 'FAR_PASS' : 'FAR_FAIL');
process.exit(good ? 0 : 1);
