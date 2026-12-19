// What a game sounds like in a page. Browsers let nothing sound before a key or a touch.
export class Sounds {
  #out; #ear; #made = new Map(); #going = new Map();
  constructor() {
    const wake = () => {
      this.#out ??= new AudioContext();
      this.#out.resume();
    };
    for (const what of ['keydown', 'pointerdown']) addEventListener(what, wake);
  }
  /// `samples`: 44100 a second. `again`: it goes on until it is stopped.
  add(name, samples, again) { this.#made.set(name, { samples, again }); }
  play(name, { at, volume, pitch }) {
    const made = this.#made.get(name), out = this.#out;
    if (!made || out?.state !== 'running' || (made.again && this.#going.has(name))) return;
    if (!made.buffer) {
      made.buffer = out.createBuffer(1, made.samples.length, 44100);
      made.buffer.copyToChannel(made.samples, 0);
    }
    const loud = out.createGain(), from = out.createBufferSource();
    loud.gain.value = volume;
    Object.assign(from, { buffer: made.buffer, loop: made.again });
    from.playbackRate.value = pitch;
    from.connect(loud);
    if (at) {
      const place = new PannerNode(out, { positionX: at[0], positionY: at[1], positionZ: at[2], refDistance: 12 });
      loud.connect(place).connect(out.destination);
    } else loud.connect(out.destination);
    from.start();
    if (made.again) this.#going.set(name, from);
  }
  stop(name) {
    this.#going.get(name)?.stop();
    this.#going.delete(name);
  }
  stopAll() { for (const name of [...this.#going.keys()]) this.stop(name); }
  /// Where it is heard from, and the way it looks.
  listen([x, y, z], [i, j, k]) {
    const ear = this.#out?.listener;
    if (!ear?.positionX) return;
    Object.entries({ positionX: x, positionY: y, positionZ: z, forwardX: i, forwardY: j, forwardZ: k }).forEach(([name, value]) => { ear[name].value = value; });
  }
}
