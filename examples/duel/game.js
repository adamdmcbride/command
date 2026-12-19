// A mage and an ogre. Arrows walk, shift dashes, space sets the ogre on fire.

export function power(game, thing, name, event) {
  if (event !== 'begin') return;
  game.play(name === 'fire' ? 'shot' : 'whoosh', { at: thing.at });
  if (name !== 'fire' || !game.has('ogre')) return;
  const ogre = game.thing('ogre');
  ogre.change('health', -5);
  ogre.buff('burn');
  game.burst('small_explosion', ogre.at);
}

export function step(game) {
  const mage = game.thing('mage'), [x, z] = game.input.way(), speed = mage.number('speed');
  mage.walk([x * speed, 0, z * speed]);
  if (game.input.just('dash')) mage.use('dash');
  if (game.input.just('fire')) mage.use('fire');
  if (game.has('ogre') && game.thing('ogre').number('health') <= 0) {
    game.remove('ogre');
    game.play('win');
  }
  const ogre = game.has('ogre') ? `ogre ${Math.ceil(game.thing('ogre').number('health'))}` : 'You win';
  game.say(`mana ${Math.floor(mage.number('mana'))}   dash ${mage.power('dash').is}   ${ogre}`);
}
