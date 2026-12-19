# Effects

Explosions, weapons, trails, shields, marks on the ground, flames, bent air, lights and orbs. C++ in the engine; no art files. Each class is a
node that works alone: add it to the scene and call it. Those in one world share what they draw: one draw for each kind (sprite, line, orb,
flame, trail, shield, scar, haze, debris, and for weather fall and ground), and none for a kind that is not in use. The same seed gives the same effect.

```gdscript
var blasts := CommandBlasts.new()
func _ready() -> void: add_child(blasts)
func _on_hit(at: Vector3) -> void: blasts.play("explosion", at)
```

- `CommandBlasts`: `play(name, at, up, scale, tint, seed)` returns a number for `move`, `set_strength`, `stop`; `muzzle`, `impact`, `debris`, `burn`,
  `smoke`; `load_text(text)` / `load_file(path)` take new effects and return what is wrong with them, a line for each fault. The form is at the top of `effects.fx`.
- `CommandShots`: `bolt`, `plasma`, `big`, `missile` `(at, velocity, color, size, life)`; `beam`, `lightning` `(from, to, color, size, life)`. They fly by
  themselves, or the game moves them: `move`, `move_many`, `aim`. `remove`, `has`, `place`. They bring their own lights.
- `CommandTrails`: `add(color, width, life, SMOKE or GLOW)`, then `extend(id, at)` each frame, `finish(id)`.
- `CommandShields`: `add(at, radius, color, weak)`, `hit(id, where, power)`, `set_strength(id, 0..1)`, `move`, `remove`.
- `CommandScars`: `add(at, size, normal, life, soot, glow, cooling)`, `set_most(count)`, `set_picture(texture RID)`.
- `CommandFlames`: `add(at, way, radius, length, JET or ROCKET, color, outer)`, `move`, `move_many`, `set_power`, `remove`.
- `CommandHaze`: `add(at, size, way, strength)`, `pop(at, size, life, strength)`. `CommandLights`: `add`, `flash`, `move`, `release(id, fade)`, `set_most`.
  `CommandOrbs`: `add(at, radius, color, second)`, `set_energy`, `move`, `remove`.
- `CommandWeather`: `turn(name, seconds)` into `drizzle`, `rain`, `storm`, `snow`, `blizzard`, `windy` or your own, `end(seconds)`, `strike(at)`, `load_text`
  (the form is at the top of `weather.fx`), `state()`, `wind()`, signal `struck(at)` for thunder, `set_floor(height)`. Smoke and trails go by its wind.
  So does every `CommandPlantMaterial`. A shader of your own: `global uniform vec4 command_wind`, `command_blown`, `command_ground`, as in
  `demo/examples/grass.gdshader`; they are always there. One weather for a world; wet ground and snow lie on all that faces up.
- A world that is not in metres: `CommandWorld.set_metre(8)` (units to a metre), once, before anything is made; all the effects, the weather
  and the world's patterns follow. Places, speeds and a shield's radius are given in the game's own units; every other size (a shell, a beam, a trail, a light's range) in metres.
- On and off: `any.all_enabled = false` hides everything, `shields.enabled = false` one kind. What is hidden costs no drawing and goes on unseen.
- Shells the game moves streak by how far they really went. `shots.set_beams(thickness, brightness, widest, brightest)`: how all beams look, and the most
  they may be, whatever they are asked to be.
- All: `set_sun(direction, color, sky)` (how smoke is lit), `set_wind`, `set_seed`, `clear_all`, `prepare` (makes all ready while loading), `counts()`, and `material(kind)`: give that to
  `RenderingServer.material_set_param` to use your own `puff_map` (4 by 4 puffs) or `noise_map`, or your own shader.

Colours are linear and over 1: turn on glow. `../../build.sh` puts it all in the program. Tests, in `demo/`: `res://tests/logic.tscn` (`--headless --fixed-fps 60`);
`res://tests/run.tscn --disable-render-loop --fixed-fps 60 -- test` (pictures; `test blind` must fail; `bench` times).

Run the logic scene directly to exercise process frame zero. Studio preview
loads the main scene through its driver a frame later. Effects sharing a world
must advance exactly once on their first process frame in either case.
Check the native effect clock separately from simulation hashes when comparing
preview and exported images.

Limits: smoke trails and puffs are sorted among their own kind, not with other see-through things. Debris hops on level ground at the height
it came from. At most 64 real lights by default, the ones that matter most in the picture.
