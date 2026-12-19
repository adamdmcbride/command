// A game's page: three.js draws what the engine's physics moves, and keys, mouse and touch become actions.
import {
  AmbientLight, BoxGeometry, BufferAttribute, BufferGeometry, CapsuleGeometry, Color, CustomToneMapping, CylinderGeometry,
  DirectionalLight, Group, InstancedMesh, Matrix4, Mesh, NoToneMapping, PCFShadowMap, PerspectiveCamera, PointLight, Quaternion, Scene,
  SphereGeometry, SRGBColorSpace, Vector3, WebGPURenderer,
} from './three/three.webgpu.js';
import { start } from '../script/command.js';
import { Game } from '../script/game.js';
import { Bursts } from './bursts.js';
import { Crowd, SHADOWS } from './crowd.js';
import { film, Look, sky as skyColour } from './look.js';
import { Sounds } from './sound.js';
import { surfaceMaterial } from './surface.js';

const STEP = 1 / 60;
const SUN_REACH = 24; // metres around what the game looks at that cast shadows
const color = (c) => new Color().setRGB(c[0], c[1], c[2], SRGBColorSpace);

/// Keys; a drag, which is a stick; and a tap or click, which is 'act'.
class Input {
  #held = new Set();
  #pressed = new Set();
  #fingers = new Map();
  #tap;
  /// `keys`: which key is which action, { KeyA: 'left' }; a tap does `tap`.
  constructor(page, keys, tap) {
    this.#tap = tap;
    addEventListener('keydown', (e) => {
      const name = keys[e.code];
      if (!name || e.metaKey || e.ctrlKey || e.altKey) return;
      e.preventDefault();
      if (!e.repeat) this.press(name);
    });
    addEventListener('keyup', (e) => this.#held.delete(keys[e.code]));
    addEventListener('blur', () => { this.#held.clear(); this.#fingers.clear(); });
    page.addEventListener('pointerdown', (e) => {
      page.setPointerCapture(e.pointerId);
      this.#fingers.set(e.pointerId, { x: e.clientX, y: e.clientY, way: [0, 0], far: 0, since: e.timeStamp });
    });
    page.addEventListener('pointermove', (e) => {
      const finger = this.#fingers.get(e.pointerId);
      if (!finger) return;
      finger.way = [(e.clientX - finger.x) / 60, (e.clientY - finger.y) / 60];
      finger.far = Math.max(finger.far, Math.hypot(...finger.way));
    });
    page.addEventListener('pointerup', (e) => {
      const finger = this.#fingers.get(e.pointerId);
      if (finger && finger.far < 0.2 && e.timeStamp - finger.since < 400 && this.#tap) this.#pressed.add(this.#tap);
      this.#fingers.delete(e.pointerId);
    });
    page.addEventListener('pointercancel', (e) => this.#fingers.delete(e.pointerId));
  }
  press(name) { this.#held.add(name); this.#pressed.add(name); }
  release(name) { this.#held.delete(name); }
  held(name) { return this.#held.has(name); }
  /// Pressed since the last step.
  just(name) { return this.#pressed.has(name); }
  /// [right, down], no longer than 1.
  way() {
    const on = (name) => (this.#held.has(name) ? 1 : 0);
    let way = [on('right') - on('left'), on('down') - on('up')];
    for (const finger of this.#fingers.values()) if (finger.far >= 0.2) way = way.map((x, i) => x + finger.way[i]);
    const far = Math.max(Math.hypot(...way), 1);
    return way.map((x) => x / far);
  }
  stepped() { this.#pressed.clear(); }
}

class Stage {
  input;
  #scene = new Scene();
  #camera = new PerspectiveCamera(75, 1, 0.05, 400);
  #renderer;
  #sun = new DirectionalLight();
  #sunTurn = new Quaternion();
  #focus = new Vector3();
  #way = new Vector3();
  #ambient = new AmbientLight();
  #kept = new Map(); // materials and geometries
  #crowds = new Map(); // of people with one mesh
  #bursts = new Bursts(this.#scene);
  #sounds = new Sounds();
  #words;
  #message;

  #name;
  constructor({ name, keys, tap }) {
    this.#name = name;
    const canvas = document.createElement('canvas');
    this.#words = Object.assign(document.createElement('div'), { className: 'words' });
    this.#message = Object.assign(document.createElement('div'), { className: 'message' });
    document.body.append(canvas, this.#words, this.#message);
    // WebGPU, or WebGL where the browser has none
    this.#renderer = new WebGPURenderer({ canvas, antialias: true, forceWebGL: location.hash === '#webgl' });
    this.#renderer.library.addToneMapping(film, CustomToneMapping);
    this.#renderer.shadowMap.enabled = true;
    this.#renderer.shadowMap.type = PCFShadowMap;
    this.#scene.add(this.#sun, this.#sun.target, this.#ambient);
    this.input = new Input(canvas, keys, tap);
    addEventListener('resize', () => this.#size());
    this.#size();
  }
  /// Before anything is drawn.
  async ready() { await this.#renderer.init(); }
  /// What draws it: WebGPU or WebGL.
  get drawnBy() { return this.#renderer.backend.isWebGPUBackend ? 'WebGPU' : 'WebGL'; }
  #size() {
    const aspect = innerWidth / innerHeight;
    this.#renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.#renderer.setSize(innerWidth, innerHeight);
    // as the app on a wide screen; on a tall one, wide enough to see what is beside you
    this.#camera.fov = Math.atan(Math.tan((75 / 2) * Math.PI / 180) * Math.max(1, 0.75 / aspect)) * 360 / Math.PI;
    this.#camera.aspect = aspect;
    this.#camera.updateProjectionMatrix();
  }
  /// Colours are [red, green, blue], 0 to 1; light as strong as the app's energy; `tip` and `round` the sun's turn in degrees;
  /// `filmed`: with a film curve.
  sky({ back = [0.62, 0.78, 0.92], ambient = [0.75, 0.82, 0.95], ambientEnergy = 0.5, sun = [1, 1, 1], sunEnergy = 1, tip = -45, round = 40, filmed = false }) {
    this.#scene.background = color(back);
    skyColour.value.copy(this.#scene.background);
    this.#renderer.toneMapping = filmed ? CustomToneMapping : NoToneMapping;
    this.#ambient.color = color(ambient);
    this.#ambient.intensity = ambientEnergy * Math.PI;
    this.#sun.color = color(sun);
    this.#sun.intensity = sunEnergy * Math.PI;
    this.#sun.castShadow = true;
    this.#sun.shadow.mapSize.set(2048, 2048);
    this.#sun.shadow.normalBias = 0.03;
    Object.assign(this.#sun.shadow.camera, { left: -SUN_REACH, right: SUN_REACH, top: SUN_REACH, bottom: -SUN_REACH, near: 1, far: 120 });
    this.#sun.shadow.camera.layers.enable(SHADOWS);
    const degrees = Math.PI / 180;
    this.#sunTurn.setFromAxisAngle(new Vector3(0, 1, 0), round * degrees).multiply(new Quaternion().setFromAxisAngle(new Vector3(1, 0, 0), tip * degrees));
  }
  #keep(what, make) {
    const key = JSON.stringify(what);
    if (!this.#kept.has(key)) this.#kept.set(key, make());
    return this.#kept.get(key);
  }
  #paint(paint, colours = false) {
    if (paint?.surface) {
      const { surface, color, worn, seed } = paint;
      return this.#keep({ surface, color, worn, seed }, () => surfaceMaterial(paint));
    }
    const { color: c = [1, 1, 1], roughness = 0.8, metal = 0, glow = 0 } = paint ?? {};
    return this.#keep({ c, roughness, metal, glow, colours }, () => new Look({
      vertexColors: colours,
      color: color(c), roughness, metalness: metal, emissive: color(c), emissiveIntensity: glow,
      transparent: c.length > 3 && c[3] < 1, opacity: c[3] ?? 1,
    }));
  }
  #shape(shape) {
    return this.#keep(shape, () => {
      const { box, ball, pill, cone } = shape;
      if (box) return new BoxGeometry(...box);
      if (ball) return new SphereGeometry(ball, 32, 20);
      if (pill) return new CapsuleGeometry(pill[0], pill[1] - 2 * pill[0], 8, 24);
      return new CylinderGeometry(0, cone[0], cone[1], 32);
    });
  }
  /// Something to see: { box: size }, { ball: radius }, { pill: [radius, height] }, { cone: [radius, height] }, a CommandModel's
  /// mesh(), { points, corners }, or a lamp: [strength, reach], which casts no shadows.
  show(what, paint, name, copies) {
    let node;
    if (what.lamp) {
      node = new PointLight(color(paint?.color ?? [1, 1, 1]), what.lamp[0] * Math.PI, what.lamp[1], 1);
      this.#scene.add(node);
      return node;
    }
    if (Array.isArray(what)) {
      node = new Group();
      for (const part of what) node.add(new Mesh(this.#mesh(part), this.#paint(part.paint)));
    } else node = new Mesh(what.points ? this.#mesh(what) : this.#shape(what), this.#paint(paint, Boolean(what.colours)));
    if (copies) node = this.#many(node, copies);
    node.traverse((part) => { part.castShadow = part.receiveShadow = true; });
    this.#scene.add(node);
    return node;
  }
  /// The same, at many places: [x, y, z, degrees round, size].
  #many(one, places) {
    const all = new Group(), place = new Matrix4(), at = new Vector3(), turn = new Quaternion(), size = new Vector3(), up = new Vector3(0, 1, 0);
    one.traverse((part) => {
      if (!part.geometry) return;
      const many = new InstancedMesh(part.geometry, part.material, places.length);
      places.forEach(([x, y, z, round = 0, big = 1], i) => many.setMatrixAt(i, place.compose(at.set(x, y, z), turn.setFromAxisAngle(up, round * Math.PI / 180), size.set(big, big, big))));
      all.add(many);
    });
    return all;
  }
  /// A person: a mesh whose points follow bones. All of one mesh and paint are drawn together.
  person(parts, paint, name, count) {
    if (!this.#crowds.has(parts)) {
      const crowd = new Crowd(parts.map((part) => [this.#mesh(part), part, this.#paint(part.paint ?? paint)]), count);
      this.#scene.add(crowd.node);
      this.#crowds.set(parts, crowd);
    }
    return this.#crowds.get(parts).add(parts);
  }
  pose(who, skin) { who.crowd.pose(who, skin); }
  sound(name, samples, again) { this.#sounds.add(name, samples, again); }
  play(name, how) { this.#sounds.play(name, how); }
  stop(name) { this.#sounds.stop(name); }
  burst(name, at, size) { this.#bursts.add(name, at, size); }
  #mesh({ points, normals, uvs, colours, corners }) {
    const mesh = new BufferGeometry();
    mesh.setAttribute('position', new BufferAttribute(Float32Array.from(points), 3));
    if (colours) {
      const c = new Color(); // three.js takes these as light, not as a picture has them
      const light = Float32Array.from(colours);
      for (let i = 0; i < light.length; i += 3) c.setRGB(light[i], light[i + 1], light[i + 2], SRGBColorSpace).toArray(light, i);
      mesh.setAttribute('color', new BufferAttribute(light, 3));
    }
    if (uvs) mesh.setAttribute('uv', new BufferAttribute(uvs, 2));
    mesh.setIndex(new BufferAttribute(Uint32Array.from(corners), 1));
    if (normals) mesh.setAttribute('normal', new BufferAttribute(normals, 3));
    else mesh.computeVertexNormals();
    return mesh;
  }
  place(node, at, turn) {
    if (node.crowd) return node.crowd.place(node, at, turn);
    node.position.fromArray(at);
    if (turn) node.quaternion.fromArray(turn);
  }
  remove(node) {
    if (node.crowd) {
      node.crowd.remove(node);
      if (node.crowd.empty) {
        this.#crowds.delete(node.mesh);
        this.#scene.remove(node.crowd.node);
        node.crowd.dispose();
      }
      return;
    }
    this.#scene.remove(node);
    const kept = new Set(this.#kept.values());
    node.traverse((part) => { if (part.geometry && !kept.has(part.geometry)) part.geometry.dispose(); });
  }
  keep(name, text) { localStorage.setItem(`${this.#name}: ${name}`, text); }
  kept(name) { return localStorage.getItem(`${this.#name}: ${name}`); }
  look(from, to) {
    this.#camera.position.fromArray(from);
    this.#focus.fromArray(to);
    this.#camera.lookAt(this.#focus);
    this.#sounds.listen(from, this.#camera.getWorldDirection(this.#way).toArray());
  }
  words(text) { if (this.#words.textContent !== text) this.#words.textContent = text; }
  message(text) { if (this.#message.textContent !== text) this.#message.textContent = text; }
  step(seconds) { this.#bursts.step(seconds); }
  draw() {
    // the sun follows by whole dots of its shadow, so that shadows' edges keep still
    const dot = SUN_REACH * 2 / 2048, back = this.#sunTurn.clone().invert();
    const at = this.#focus.clone().applyQuaternion(back);
    at.set(Math.round(at.x / dot) * dot, Math.round(at.y / dot) * dot, at.z).applyQuaternion(this.#sunTurn);
    this.#sun.target.position.copy(at);
    this.#sun.position.copy(at).add(new Vector3(0, 0, 60).applyQuaternion(this.#sunTurn));
    const near = new Vector3(), lit = (place, reach) => {
      near.copy(place).sub(this.#sun.target.position).applyQuaternion(back);
      return Math.max(Math.abs(near.x), Math.abs(near.y)) < SUN_REACH + reach;
    };
    for (const crowd of this.#crowds.values()) crowd.sort(this.#camera, this.#renderer.domElement.height, lit);
    this.#renderer.render(this.#scene, this.#camera);
  }
  /// The drawing's own numbers, for measuring.
  get renderer() { return this.#renderer; }
}

/// Plays a game: its rules (game.js), its scene, and its `name`, `keys`, `tap`; and the engine, command.wasm.
export async function play(rules, scene, about, engine) {
  try {
    await start(engine);
    const stage = new Stage(about);
    await stage.ready();
    const game = new Game(stage, rules, scene);
    let last = performance.now(), owed = 0;
    const loop = (now) => {
      owed = Math.min(owed + (now - last) / 1000, 0.1);
      last = now;
      for (; owed >= STEP; owed -= STEP) {
        game.step(STEP);
        stage.step(STEP);
      }
      stage.draw();
      requestAnimationFrame(loop);
    };
    stage.draw();
    requestAnimationFrame(loop);
    Object.assign(globalThis, { game, stage }); // for tests and measuring
  } catch (error) {
    document.body.append(Object.assign(document.createElement('div'), { className: 'message', textContent: `This game could not start.\n${error.message}` }));
    throw error;
  }
}
