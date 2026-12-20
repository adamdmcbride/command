# How to use what is built in. `lookup` gives the section whose heading names what is asked for.

## Models: CommandModel, CommandSurface, CommandDetail

`CommandModel` makes 3D models from code. Write `models/NAME.gd`, look at it with the `model` tool (four sides, size, triangles), fix, look
again. Every shape is about its own middle; 1 unit = 1 metre, y is up, the front is -z. `paint` goes before the shapes it colours.

```gdscript
extends CommandModel
func _make() -> void:
	paint(Color(0.6, 0.6, 0.65), 0.4, 0.9)         # colour, roughness, metal, glow
	box(Vector3(2, 1, 1))                          # starts a part
	bevel(0.08, 2)                                 # each change is to the last part
	cylinder(0.3, 2.0)                             # starts another
	turn(Vector3.RIGHT, 90)
	cut()                                          # the last part cut out of the one before
```
```gdscript
$Mesh.mesh = preload("res://models/NAME.gd").new().mesh()
```

Shapes: `box(size)`, `ball(radius, sides)`, `cylinder(radius, height, sides)`, `cone(low, high, height, sides)`, `ring(radius, thickness, sides)`,
`sheet(size, across, along)`, `prism(outline, height)` (Vector2s in x and z), `lathe(outline, sides)` (Vector2(radius, height), bottom to top),
`pipe(path, sides)` (Vector4(x, y, z, radius)).
Changes: `move(by)`, `turn(axis, degrees)`, `scale(by)`, `mirror(axis)` (keeps both), `repeat(count, step, axis, degrees)`, `bevel(width, steps)`,
`smooth(times)` (rounds it), `bumps(far, size, seed)`, `taper(top)`, `twist(degrees)` (a metre), `pull(way, far, size)` (the faces looking that way;
pulled again the same way they go on: an inset is `pull(UP, 0, 0.8)`, then `pull(UP, -0.2)` sinks it).
Some faces only: `slice(way, far)` adds edges all round, `pick(AABB, way)` picks the faces whose middle is in a box, and then `pull`, `move`, `turn`, `scale`,
`bevel` and `dye()` (the paint set last) are done to those alone, until `pick_all()` or another shape. A window in a wall: four slices, pick, pull in, dye.
From a .glb: `take(mesh)` starts a part from any mesh; `tidy(faces)` remakes the last part as about so many even faces, for messy ones an AI made.
Joining the last two parts: `cut()`, `add()`, `keep()` (where both are), `group()` (only so that the next change is to both).
`set_sharp_angle(degrees)`: edges that turn more look sharp (30).

What has character, such as a creature: the `make` tool has this Mac's AI make a .glb from words or a picture, in about two minutes. Look at it
from all sides; another `seed` makes another one. It makes pictures and sounds too.

`CommandSurface` makes what it is made of: `paint_with(CommandSurface.make("brick"))`, or any mesh's `material_override`. It fits any shape.
Surfaces: wood, planks, brick, tiles, stone, cobbles, concrete, metal, rust, plates, grass, dirt, sand, snow, marble, leather, cloth, lava.
`make(name, color, worn, seed)`: another colour (`Color.RED`), worn 0 new to 1 old. Make each once and keep it. On a CommandGround:
`set_layer_textures(0, made.albedo_texture, made.normal_texture)`.

Big models (over 100,000 triangles, such as a scan or one an AI made) are drawn only as fine as can be seen, with no work on them:

```gdscript
CommandDetail.all($Statue)   # a scene from a .glb: each big mesh in it. Once, at the start
```

Or `CommandDetail.new()`, with `mesh` set, in place of a MeshInstance3D. Not for what bends.

## Paint and parts: CommandGarage

Any model, of whatever make, changed in a call a line: `model` with `"file":"models/chest.glb"` and `"do"`:
```gdscript
parts()                                        # what it is made of: names, places, sizes
split('chest', Plane(0, 1, 0, 0.5), 'lid')     # what is above half a metre is a part of its own
paint('lid', 'dark red')
recolor('brown', 'steel blue')                 # all that is of one colour, wherever
brush(Vector3(0, 0.3, -0.4), 0.1, 'gold')      # a dab on what is near a place
finish('lid', 0.2, 1.0)                        # shiny metal
swap('wheel', 'res://models/cart.glb:wheel')   # as big, in the same place; keeps the paint
```
Each `do` is a new version of the .glb, seen at once in the running game; `undo()` brings the last back. The same in a game:
`garage.open("res://models/x.glb").paint("lid", "red").save()`. `parts` are found by name, role or side ("left wheel").

## Sounds: CommandSound

`CommandSound` makes sounds from code, and says what they are like, since you cannot hear: `heard()` gives a line such as
`0.22 s, -19 dB (medium), steady, 260 Hz (C4) rising to 404 Hz (G#4), warm`. Every game should have sounds.

```gdscript
func sound(name: String) -> AudioStream:          # make each once, when the game starts
	var made := CommandSound.new()
	made.ready(name)
	return made.stream()
```
Ready: jump, coin, hit, shot, laser, blast, hurt, step, click, whoosh, power, win, lose, splash, wind, engine (those two go on for ever),
things hit (knock, clang, clink, thud: wood, metal, glass, soft) and broken (splinter, shatter, crumble: wood, glass, stone).
`ready(name, seed)`: another seed, a little different: make three of a step.

Your own, in `sounds/NAME.gd`; check it with `play`'s `{"eval":"load('res://sounds/NAME.gd').new().heard()"}`:

```gdscript
extends CommandSound
func _make() -> void:
	tone("noise", 0, 0.3)                          # starts a part: voice, Hz (noise: 0), seconds
	low(5000, 200)                                 # each change is to the last part
	tone("sine", 180, 0.2)
	slide(0.3)                                     # ends at 0.3 of its pitch
	tune("string", "C4 E4 G4*2 - A4+C5", 0.25)     # 0.25 s a note; *2 twice as long, - a rest, + together
	start_at(0.5)
	room(1.5, 0.3)
```

Voices: sine, square, saw, triangle, string, bell, noise; struck, with seconds to ring: wood, metal, glass, stone. Changes: `start_at(seconds)`, `slide(times)`, `wobble(times a second, half steps)`,
`swell(rise, fall)` (seconds; without it a note dies away), `louder(times)` (1 = half of full), `low(from, to)` and `high(hz)` (keep what is
below, above), `rough(0 to 1)`, `echo(after, much)`, `room(seconds, much)`.
`stream(again)`: an AudioStreamWAV; `again` seconds apart it repeats, with no seam: for music, as long as its tune.
`CommandSound.hear(stream)`: what a wav file is like. In a 3D game play them all through one `CommandVoices`, however many there are;
with `voices.set_walls(true)` they are dull behind walls, come round corners, and ring in halls.

## Menus: CommandMenu

`CommandMenu` is a game's title, pause (Esc) and end screens, and its settings. Every finished game has one; a test starts with `{"click":"Play"}`.

```gdscript
var menu := CommandMenu.new()
func _ready() -> void:
	menu.title = "Gem Yard"
	menu.words = "Gather six gems. Arrows walk, space jumps."
	add_child(menu)
func won() -> void:
	menu.over("You win!", "Score %d" % score)      # and Play again, which makes the main scene anew
```
Music goes on the bus "Music": `player.bus = "Music"`.

## The HUD: CommandHud

`CommandHud` is what a player reads over the game, in the corners and at the edges of any screen, with the notch kept clear.

```gdscript
var hud := CommandHud.new()
add_child(hud)
hud.put("score", "Gems 3 of 6")                        # words, changed by the next put of that name; "" takes them away
hud.put("time", "1:20", "top right", 26)               # places: top left, top, top right, left, middle, right, bottom left, bottom, bottom right
hud.put("bonus", "+10", "top", 22, Color.GOLD)         # omit the color on the next update to use the theme again
hud.bar("Health", 0.7, Color.CRIMSON, "bottom left")   # 0 to 1
hud.say("You found the key")                           # news, that fades
```

## Things that break: CommandRubble

`CommandRubble` cuts a model into pieces with solid insides, which fall in a `CommandPhysics` and in time are gone. One for each model, many smashes.

```gdscript
var rubble := CommandRubble.new()
func _ready() -> void:
	add_child(rubble)
	rubble.make(preload("res://models/crate.gd").new(), world, 16)   # once, at the start: the model, not its mesh
func smash(crate: int) -> void:
	rubble.smash(world.get_transform(crate), hero_position)          # from where the blow came; then a speed and a mass
	world.remove(crate)                                              # and hide the whole one
```

## Conversations, quests, stories: CommandTalk

Write them in ink (Inkle's language) in `.ink` files: knots, choices, variables, conditions. `CommandTalk` runs them; the game draws them.

```ink
VAR swords = 0
-> smith
=== smith ===
{swords > 0: Back again? | What do you want?}
* [A sword.] Here. Mind the edge. #gives sword
  ~ swords += 1
  -> smith
+ [Nothing.] -> END
```

```gdscript
var talk := CommandTalk.new()
talk.start("res://talk/smith.ink")
var line := talk.say()              # again for each line; talk.tags() are that line's
for answer in talk.choices(): ...   # when say() gives "": a button each, then talk.choose(which). None: it is over
talk.go("smith")                    # to a knot; talk.value("swords"), talk.set_value("swords", 2): its variables
```

## Land to dig: CommandEarth

`CommandEarth` is land with caves, that can be dug and filled anywhere: give it a `CommandLand`'s heights, wait for `is_drawn(at)`, then `dig(at, radius)`.
Godot's bodies stand on it; with `set_physics(world)`, a CommandPhysics' do too, and fall where it is dug from under them.

## Big worlds: CommandPlaces

Make each thing a scene of its own (house, tree, camp) and `put` it in a `CommandPlaces`: only those near the camera are in memory, the rest are drawn
simply. Which are here goes by where the camera is, the same each time. What must go on out of sight (time, other people's plans) is kept elsewhere.

## Cars: CommandCar

```gdscript
@onready var car: CommandCar = $Car
func _ready() -> void:
	car.make(world, preload("res://models/car.gd").new().mesh())   # the body only: wheels go to its corners by themselves
func _physics_process(delta: float) -> void:
	car.drive(Input.get_axis("down", "up"), Input.get_axis("left", "right"), Input.get_action_strength("brake"))
	world.step(delta)
```

`car.upright()` after a roll. `car.get_speed()`: metres a second. A place to drive: `CommandLand.road`.

## Cameras in 3D: CommandCamera

`CommandCamera` follows, stays out of walls, shakes and plays shots. Do not write your own.
Games seen from above (strategy, cities): `CommandStrategyCamera`, whose `place_under(pixel)` is the ground that was clicked. Photo mode: `CommandPhoto`.
Players' own keys, with a menu for them: `CommandControls`. `lookup` each.

```gdscript
var camera := CommandCamera.new()
func _ready() -> void:
	add_child(camera)
	camera.follow($Hero, "behind", 6.0)    # or "eyes", "top", "side"; metres away; again later to change over smoothly
	camera.set_walls(world, hero)          # if the walls are a CommandPhysics: it, and the hero's body in it. Godot's bodies need nothing
	camera.shots([{"from": Vector3(0, 9, 9), "to": Vector3(5, 3, 9), "look": $Hero, "seconds": 3.0}])   # an opening; then it follows
```

`turn(degrees)`: a mouse or stick turns it (behind, eyes). `get_yaw()`: to walk the way it looks, `Input.get_vector(...).rotated(-deg_to_rad(camera.get_yaw()))`.
`shake(0.2 to 1)`. `also = [nodes]`: keeps them in the picture too (behind, top, side). `distance`, `height` (of the place it looks at above the one
it follows), `wide` (degrees). `face(yaw, pitch)`. `skip()`, `in_shots()`, signal `shots_done`. A shot may have `wide` and `ease` (seconds to
glide to it instead of cutting).

## Cameras in 2D: CommandCamera2D

`CommandCamera2D`: `add_child(camera)`, `camera.follow($Player)`, `camera.stay_in($Tiles)` (a TileMapLayer or a Rect2), `camera.shake(0.5)`.
`near = 2.0`: twice as big. `also = [$Enemy]`: keeps them in the picture too.

## Land: CommandLand

`CommandLand` makes hills, islands, roads and rivers, and says where trees go. Make it once in `_ready`. Places on it are Vector2(x, z), its middle (0, 0).

```gdscript
var land := CommandLand.new()
func _ready() -> void:
	land.start(Vector2(200, 200), 1.0)        # metres; a point every metre
	land.hills(4.0, 40.0)                     # up to 4 m, about 40 m across
	land.raise(Vector2.ZERO, 120.0, 8.0)
	land.erode()                              # rain carves it
	land.island(30.0, 5.0)                    # edges sink below 0: put water there
	land.road([Vector2(-50, 0), Vector2(0, 20), Vector2(50, 0)], 4.0)
	land.flatten(Vector2(0, 20), 8.0)         # to build on
	land.paint_where(1, Vector2(35, 90))      # steep is rock; kinds: 0 grass, 1 rock, 2 sand, 3 earth, 4 snow
	$Land.set_land(land)                      # a CommandGround: grass, rock, sand, waves on the sea
	world.add_ground(land.heights(), land.get_wide(), land.get_cell(), Vector3.ZERO)
	for place in land.scatter(80, 3.0, 0, 25.0, Vector2(1, 100)):  # 80 places 3 m apart on grass, not steep, 1 m up or more
		plant(place)
```
Also `ridges(height, size)`, `terrace(step)`, `smooth`, `river(places, width, depth)`, `paint(at, radius, kind)`, `colour(kind, colour)`, `height(at)`.

## Battles: CommandBattle, CommandOpponent

`CommandBattle`: thousands of units that move, find ways, fight, build and earn, the same on every machine. 30 steps a second; 8 units to a tank's
half; flat land is 64 high, and what is below 0 is water. It draws nothing: `examples/skirmish` in the engine's source is a whole game.

```gdscript
var battle := CommandBattle.new()
battle.start({                                       # only name is needed; the rest here are the usual
	"size": Vector2(1024, 1024),                     # in steps of 256; "heights": one every 8 along x, then z; "sight": true hides what is not seen
	"units": [{"name": "tank", "health": 400, "speed": 75, "wide": 32, "sight": 400, "weapons": ["gun"], "metal": 50, "seconds": 5},
		{"name": "works", "wide": 64, "builds": ["tank"]}],                          # no speed: a building
	"weapons": [{"name": "gun", "kind": "cannon", "damage": 45, "range": 260, "reload": 1.3, "speed": 420, "blast": 12}]})  # missile, laser, beam, lightning
battle.add_team(0, 0, 500)                           # team, side, metal, energy
tank = battle.add_unit("tank", 0, Vector2(200, 200), 90)
battle.fight([tank], Vector2(800, 800))              # also move, patrol, attack(units, target), guard, repair, build, make(factory, "tank"), stop
battle.step()
```
`get_view(side).units`: 12 numbers a unit, to draw from (id, kind from 1, team, x, y, z, degrees, aim, health, built, up x, up z; -1: all sides).
`take_events()` every step: created, finished, destroyed, fired, beam, explosion, hurt. `get_unit(id)`, `get_units()`, `get_team(team)`, `get_hash()`.
For replay or lockstep checks, `step_hashes(n)` advances the battle and returns its 64-bit state hash after each of the n ticks, in order. Use `step(n)` for ordinary play.
A computer player: `foe = CommandOpponent.new()`, `foe.start(battle, team, "normal", what start was given)` (or easy, hard), then `foe.think()` each step.

## Physics in 3D: CommandPhysics, CommandSoft

`CommandPhysics` is the engine's own: fast, and the same on every machine. Make one, step it once a physics frame, and `show` each body by a node.

```gdscript
var world := CommandPhysics.new()
func _ready() -> void:
	ground = world.add_box(Vector3(40, 1, 40), Transform3D(Basis(), Vector3(0, -0.5, 0)), 0.0)  # mass 0 never moves
	ball = world.add_sphere(0.5, Vector3(0, 5, 0), 1.0)                                          # returns the body's number
	world.show(ball, $Ball)                                                                      # the node goes where the body goes, smoothly
func _physics_process(delta: float) -> void:
	world.step(delta)
```

Bodies: `add_box(size, transform, mass)`, `add_sphere(radius, position, mass)`, `add_capsule(radius, height, transform, mass)`,
`add_ground(heights, wide, cell, position)` (a PackedFloat32Array of rows along x; centred on position; people stop at its edge unless a last argument is false), and
`add_walker(radius, height, position, mass)`, a person: each physics frame call `walk(walker, velocity, jump)` (metres a second
over the ground; jump 5.0 the frame it jumps, else 0.0), and ask `on_floor(walker)`. It rides on a platform that moves: move that with `set_transform` each
physics frame. `ray` does not hit what it begins in.

Water: bodies float in a CommandGround's sea by themselves. `world.fill(at)` makes a lake, `world.pour(at, 5.0 * delta)` each frame a river; they flow over the land,
held back by what stands there; `water_at(at)`, `in_water(body)`; each frame `world.sail(boat, gas, steer)` drives a body as a boat.

`add_mesh(mesh, transform)`, a model just as it is drawn, which never moves, and `add_hull(points, transform, mass)`, a lump wrapped round points.

Joints (return a number; `remove_joint(joint)`): `add_ball_joint(a, b, at)`, `add_hinge(a, b, at, axis)` with `set_motor(joint, speed, twist)`,
`add_weld(a, b, at)`, `add_rope(a, b, at_a, at_b, length)`, `add_rod(...)`. Tied bodies pass through each other.

Also: `remove(body)`, `set_surface(body, friction, bounce)`, `push(body, push, at)` (kg m/s, at a place in the world),
`set_motion(body, velocity, spin)`, `set_transform`, `get_velocity`, `get_spin`, `has`, `ray(from, to)` ({} or body, position,
normal), `get_began()` (bodies that began touching in the last step, two numbers a pair), `set_layers(body, layer, mask, ghost)` (a
ghost is told of in `get_began` but stops nothing), `set_gravity`, `get_awake()`, `get_buffer(first, count)` (for `MultiMesh.buffer`).
Cloth, rope and jelly: a `CommandSoft` in the scene, then `make_cloth(world, Vector2(3, 2), "left")`, a flag (wind: `world.set_wind`, or a
CommandWeather), `make_cape(world, people, hero)`, `make_rope(world, from, to, body_a, body_b)` or `make_jelly(world, mesh, 20.0)`.
For 2D use the engine's own 2D nodes.

## CommandStyle

`CommandStyle.new("toon")`, added: an art style over the whole game (toon comic painting sketch pixel noir film retro).

## CommandGround

`CommandGround`: `set_land(a CommandLand)` draws it with grass in the wind, materials by kind and a sea with waves. `set_grass(height)`,
`part_grass([hero])` each frame, `wave_at(Vector2)` to float boats on.
Other heights: `set_heights(heights, wide, high, metres)`, its corner at the node.

## CommandWorldBuilder

Press F in the editor for a 12 second CommandFlight orbit around the current focus. Click first to pick a subject. F or Esc stops the flight. Edits, map reloads and skirmishes wait until the camera returns. In a skirmish F still recruits a tank.

Terrain (T) raises, lowers, levels or smooths. Biomes (B) paint meadow, sand, rock or snow. Tab cycles the brush. D draws a graded road. Drag, then release to apply. Brackets resize, minus and plus adjust strength. O returns to objects. Middle drag pans. Use stroke("road", PackedVector2Array([Vector2(-30,0),Vector2(30,0)]), 3) for a six metre road.

P plays the current land. G then S changes whether the saved map starts in Play or Editor. A selects all tanks, left click selects one, right click orders an attack or advance, F recruits for 30 supplies. Hold the three gold depots for income. Destroy the enemy HQ. P or Esc returns to the editor. Use make with skirmish=true to launch straight into battle. report().battle includes home, enemy, depots, owners, tanks and winner (-1 running, 0 blue, 1 red, 2 draw).

Use new_game kind=world, then make what=world name=main with words and seed. Advance detail from terrain to settlement to full, keeping the same seed and words. triangle_limit checks all placed model triangles. Use play and wait for report().ready. Space cycles cameras, 1 through 4 show colour, instances, normals and depth. Click to select, Tab to change brush, Shift-click to place, right click to move. R rotates, Delete removes, Z undoes, S saves, Esc reloads and H hides controls. The Map child exposes CommandMap. Use open_world(name) for another version.

## CommandMap

`CommandMap`: a whole world, made from a sentence by the `make` tool (`"what": "world"`), with its villages, woods, sea and sky: `map.open("res://worlds/NAME")`, `height(Vector2)`, `places("house")` (where each stands),
`get_about()`, and `add_to(physics)` so a CommandPhysics' bodies stand on it. Change it with
`things()`, `add(thing, transform)`, `move(thing, which, transform)`, `remove(thing, which)`, then `save()`. Call `watch("res://worlds/NAME")` before `make` to see terrain and local models arrive. Wait for the last model before saving. Use `open` for a finished game. The default world generator runs locally in Rust. A positive `models` budget adds locally designed landmarks (pagoda, lighthouse, hall, observatory, watchtower, torii, market, well, shrine, pavilion, windmill, cottage, greenhouse, fountain, clocktower, machiya). Install llama.cpp and run `ces local get world` once for Qwen3. The world keeps the resulting GLBs. To reuse finished art, put a baked single-primitive Studio, ComfyUI or HunyuanPaintMLX GLB with embedded textures, float XYZ and UV, and 32-bit indices in `.world-models/` under the kit slot, for example `.world-models/village/windmill.glb`, then regenerate. The project copy takes priority over regional and shared kit art. To export the complete static scene, call `build` with `world` set to its name and `kind` set to `glb`, `gltf` or `tiles` (3D Tiles 1.1 in local metres). Use `all` with `world` for those plus game packages. Keep the source world to edit or run it. `show_as("instance")`, `"normal"`, `"depth"`. On its `get_ground()`: `set_glow(texture, strength)` for lava, `set_picture_rock(0 to 1)` for rougher cliffs.

## CommandPlantMaterial

`CommandPlantMaterial`: wind in any plant: `CommandPlantMaterial.from(material)`, `set_plant(height)`, `set_wind(way, strength)`; on a MultiMesh, thousands.

## CommandSky

`CommandSky`: sun, sky, clouds and air, good at any hour: `add_child(CommandSky.new())`, `hour` (18 sunset, 23 moonlight), `clouds`, `mist`. No other light needed.

## CommandWeather

`CommandWeather`: `turn("rain", 4.0)` (drizzle, rain, storm, snow, blizzard, windy), `end()`. Its wind moves smoke and every CommandPlantMaterial;
your own shader reads it with `global uniform vec4 command_wind;` (metres a second), and declares nothing.

## CommandCrowd, CommandMotion, CommandModelMaterial, CommandIcons

`CommandCrowd`: thousands of copies of a model with moving parts. Use `add_kind(model)` to register a model, then `add(kind, transform)` to place it. You can free the original model after registration. `CommandMotion.bake(model, "walk")` records
an animation for it. `CommandModelMaterial`: team colour, damage, being built. `CommandIcons`: marks for what is far off: one at a copy's place
takes over from it by itself.

## CommandFog

`CommandFog`: what a side has not seen is dark: `set_grid(wide, high, metres, corner)`, `set_viewers([0])`, `set_sight(0, bytes)` (UNSEEN, SEEN, VISIBLE).

## CommandBlasts, CommandShots, CommandTrails, CommandShields, CommandFlames, CommandScars, CommandHaze, CommandLights, CommandOrbs, CommandWorld

`CommandBlasts`: `play("explosion", at)`; also small_, big_ and huge_explosion, plasma_burst, muzzle, impact, dust, splash, crackle, pickup, teleport; `burn(at, size)`, `smoke(at, size)`;
`load_text("effect mine\n flash size 3\n ...")` makes new ones. `CommandShots`: `bolt`, `plasma`, `missile`, `beam`, `lightning`.
`CommandTrails`, `CommandShields`, `CommandFlames`, `CommandScars`, `CommandHaze`, `CommandLights`, `CommandOrbs`: `add(...)`, then `move`, `remove`.
Sizes are metres: a game with other units calls `CommandWorld.set_metre(units)` (units to a metre) first. `enabled = false` hides a kind.
Colours of effects are over 1 to glow: turn on glow in the Environment.

## CommandCharacters

`CommandCharacters` (a Node3D): people and other bodies that stand, walk, run, jump and put their feet on the ground.
```gdscript
add_child(people)
people.make_person(1.75)                          # bones and moves; or fit_person(any mesh of a person); or use_skeleton(a Skeleton3D)
people.set_mesh(CommandPerson.new().mesh())       # dressed; .varied(7): otherwise; or shirt, trousers, skin, hair of your own
people.set_physics(world)
hero = people.add(walker)                         # goes where a walker of CommandPhysics goes; people.step(delta, camera.position) each frame
```
Also `face(character, direction)`, `look(character, place)`, `reach(character, hand, place)`, `get_state`, `get_trace` (why it did that), `take_events()`
(`[[character, "step"], ...]`), `get_bone(character, "hand.R")` (to hold things). One CommandCharacters for each look; all in the same world. Also `set_states(text)`,
`add_move(name, poses)` and `play(character, name)` (a wave, a blow, sitting down: from a few poses in text). Thousands are drawn posed less often far off.

## CommandPaths

`CommandPaths`: finds ways, and walks crowds of hundreds round walls, over hills and past each other.
```gdscript
paths.setup(Vector3(-20, 0, -20), Vector2(40, 40))            # corner, metres along x and z
person = paths.add_size(0.35, 1.8)                            # radius, height
paths.add_physics(world)                                      # all that never moves is ground or wall; or add_box, set_heights
agent = paths.add_agent(person, place, 3.5)                   # metres a second; set_walker(agent, walker) to use physics
paths.go([agent], there)                                      # then each frame paths.step(delta, world), before world.step(delta)
```
Then `get_position(agent)`, `get_state(agent)` (ARRIVED, LOST), `get_arrived()`. Only a way: `find(size, from, to)`.

## CommandMinds

`CommandMinds`: game AI as text plans: what each sees and hears, what it does, and `get_why(id)`.
```
mind guard              # tries each from the top until one works
	all
		if sees == player
		do chase to=$seen_at
	do stroll
```
`minds.read(text)` gives "" or what is wrong; `minds.add("guard", "guard", place)`, `set_senses(id, sees, degrees, hears, ["player"])`; each frame
`place(id, eyes, way)` and `think(delta, world)`; `get_started()` are those that now do another thing: `get_action(id)`, `get_args(id)`; `finish(id)` when done.

## CommandOnline

Play together. `online.run(begin, step, hash_now, 60)`, then `host` and `start`, or `join`; `give(order)` for all that a player does, and `step(orders)` changes
the game. Own orders show at once, and what others did meanwhile is mended unseen: a step may be played again. So in `step`:
- Nothing of this machine's own: no mouse, no camera, no time of day, no poses of people. `randf()` is fine: it gives the same to all.
- A sound: `if online.once("shot"): $Shot.play()`. A node that goes: `online.remove(node)` in place of `queue_free()`.
- No Timer, tween or RigidBody3D decides anything: count steps, and use CommandPhysics.
What cannot be played again waits for the others by itself, and a warning says why. Test: `{"in":2,"eval":"online.join('Bob', '127.0.0.1')"}`.
