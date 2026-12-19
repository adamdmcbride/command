// What things can do, the numbers they have, and what changes those for a while. Games reach it through a thing: use, number, change, buff.
import { calls, given, lendText, unspell } from './command.js';

const all = new FinalizationRegistry((powers) => calls().cb_free(powers));

export class CommandPowers {
  #powers = calls().cb_new();
  /// powers: {dash: {cost: {mana: 10}, lasts, cools, buffs: [names]}}; buffs: {slow: {number, add, times, gains, lasts, stacks}}.
  constructor(powers = {}, buffs = {}) {
    all.register(this, this.#powers);
    this.#fine(lendText(JSON.stringify({ powers, buffs }), (at, many) => calls().cb_define(this.#powers, at, many)));
  }
  #said() {
    const many = calls().cb_said(this.#powers, 0, 0);
    return many ? unspell(given(many, Uint8Array, (at) => calls().cb_said(this.#powers, at, many))) : '';
  }
  #fine(good) { if (!good) throw new Error(this.#said()); }
  /// {numbers, powers: [names]}, or what save() gave.
  add({ numbers, powers, buffs, told }) {
    const id = lendText(JSON.stringify({ numbers, powers, buffs, told }), (at, many) => calls().cb_add(this.#powers, at, many));
    this.#fine(id);
    return id;
  }
  remove(id) { calls().cb_remove(this.#powers, id); }
  use(id, name) {
    const did = lendText(name, (at, many) => calls().cb_use(this.#powers, id, at, many));
    this.#fine(did >= 0);
    return did > 0;
  }
  block(id, name, yes = true) { this.#fine(lendText(name, (at, many) => calls().cb_block(this.#powers, id, at, many, yes))); }
  /// { is: ready, short, active, cooling or blocked; left: seconds }
  state(id, name) {
    const left = lendText(name, (at, many) => calls().cb_is(this.#powers, id, at, many));
    this.#fine(left >= 0);
    return { is: this.#said(), left };
  }
  number(id, name) {
    const x = lendText(name, (at, many) => calls().cb_number(this.#powers, id, at, many));
    this.#fine(!Number.isNaN(x));
    return x;
  }
  change(id, name, by) {
    this.#fine(lendText(name, (at, many) => calls().cb_change(this.#powers, id, at, many, by)));
    return this.number(id, name);
  }
  buff(id, name, seconds = -1) { this.#fine(lendText(name, (at, many) => calls().cb_buff(this.#powers, id, at, many, seconds))); }
  step(seconds) { calls().cb_step(this.#powers, seconds); }
  /// The next power that began or ended: [whose, its name, 'begin' or 'end'], or null.
  next() {
    const id = calls().cb_next(this.#powers);
    if (!id) return null;
    const [name, began] = JSON.parse(this.#said());
    return [id, name, began ? 'begin' : 'end'];
  }
  save(id) {
    this.#fine(calls().cb_save(this.#powers, id));
    return JSON.parse(this.#said());
  }
}
