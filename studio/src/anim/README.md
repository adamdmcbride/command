# Characters

`CommandCharacters` (a Node3D) draws and moves characters of one kind: a person made by code, your own bones, or a loaded model's.
Example: `examples/stroll`. For another kind, make another one.

```gdscript
var world := CommandPhysics.new()
var people := CommandCharacters.new()

func _ready() -> void:
	add_child(people)
	people.make_person(1.75)                                   # bones, clips and states
	people.set_mesh(preload("res://models/person.gd").new().mesh())   # any mesh that stands as the bones rest
	people.set_physics(world)
	walker = world.add_walker(0.3, 1.75, Vector3(0, 2, 0), 70.0)
	hero = people.add(walker)                                  # goes where the walker goes

func _physics_process(delta: float) -> void:
	world.walk(walker, Vector3(0, 0, -1.4), 0.0)
	world.step(delta)
	people.step(delta, $Camera3D.global_position)              # nearer the eye, posed more often
```

That is all for idle, walk, run, jump, fall and land, with feet on the ground. Those with two legs and two arms start, turn, walk and stop
as recorded people do (motion matching); far off, sideways, back and at a full run, as code makes them.

## What a game calls

- `add(walker)`; or `add(-1, position)` and each frame `drive(character, position, velocity, floor)`, for a game with no CommandPhysics
  (its feet then stay level). `set_rooted(character, true)`: its clips move it; say how fast with `set_value(character, "ahead", 1.4)`.
- `face(character, direction)` / `stop_facing`: it walks sideways and backwards. `look(character, place)` / `stop_looking`.
  `reach(character, hand, place)` / `stop_reaching`: hand 0 is the first arm.
- `get_state`, `get_trace` (what it did and why: `1.02s idle -> move: speed 1.40 > 0.2`), `take_events()` (`[[character, "step"], ...]`),
  `get_place(character)`, `get_bone(character, "hand.R")` (to hold things), `get_root_motion`.
- `set_detail(near, threads)`: within `near` metres (25) posed every step, with feet, head and hands; to twice that every 2nd step, to four
  times every 4th, then every 8th. Those farther off than `near` are drawn all at once by a `CommandCrowd`, while they do no more than
  play a clip. `set_detail(1e9)`: all, always, one by one.

## Moves, as poses

```gdscript
people.add_move("chop", """
	0     hand.R 0.3 1.0 0.1
	0.25  hand.R 0.3 1.9 -0.1, chest -10 20 0      # up and back
	0.4   hand.R 0.1 0.9 0.6, chest 25 -20 0, hips 0 -0.08 0, say hit
	0.9   hand.R 0.3 1.0 0.1, chest 0 0 0, hips 0 0 0
""")
people.play(hero, "chop")            # then take_events() has [hero, "hit"]
```
Each line: when (seconds), then parts with commas between. `hand.L hand.R foot.L foot.R`: where, in metres right, up and ahead of where it
stands. `hips`: metres they move, and three degrees more if wanted. Any other bone: degrees ahead, to the right, leaning right.
`say NAME`: an event. A line `loop`: it goes round, its last line the time it comes back to its first. A line `stay`: its end
stays, as of one who sits or is dead, until `play(hero, "")`. What is not named stays as it
was; feet stay where they are. While it walks, only what is above its hips makes the move.

## States, as text

`set_states(text)`. The first state is the start. The usual ones: `states.txt`.

```
state idle
	clip idle
state move
	by side ahead          # blends by one value or two
	pick                   # close to the eye, steps from the recordings that came with the body; or `pick CLIP CLIP`, your own
	clip idle at 0 0
	clip run  at 0 4.2
state hit
	clip jump once         # plays once, then `done`
go idle move when speed > 0.2 fade 0.15
go move idle when speed < 0.1
go any hit when hurt and not floor fade 0.1    # the first that holds is taken
over wave by waving from upper_arm.R           # a clip on part of the body, as much as `waving` says; `add` after it adds
```

Values it knows: `speed ahead side up floor time done`. Any other is the game's: `set_value(character, "hurt", 1)`.

## Other bodies

Bones: `add_bone(name, parent, position, thickness)`, each with its place in the resting model, then `make_skeleton(front)`, then
`make_moves(walk, run)`. It finds legs by names: `foot.L` below a shin below a thigh; two or four or more. `hand`, `head` likewise.
Skin weights are made from the bones' places and thickness.

A person from an AI or a scan, with no bones: `fit_person` finds where its bones are (Pinocchio: `pinocchio/`). It must stand upright,
arms and legs apart from each other, its front to -z (or say which: the third it takes). It takes up to half a minute, so once:

```gdscript
var model := preload("res://hero.glb").instantiate()
var flesh := model.find_children("*", "MeshInstance3D")[0] as MeshInstance3D
ResourceSaver.save(people.fit_person(flesh.mesh), "res://hero.res")      # and then, in the game: people.fit_person(preload("res://hero.res"))
```

A model with its own bones, and its clips if it has any:

```gdscript
var model := preload("res://hero.glb").instantiate()
add_child(model)
people.use_skeleton(model.find_child("Skeleton3D"), Vector3.BACK)   # glTF models face +z
people.add_animation("walk", model.find_child("AnimationPlayer").get_animation("walk"), "hips")  # "hips": its way is root motion
people.add_animation("wave", other_player.get_animation("wave"), "", other_skeleton)   # made for another model: bones go by their names
people.make_moves()                   # or let code move it
people.wear(people.add(walker), model)
```
Bones are matched by what their names mean (hips or pelvis, thigh or UpLeg, left or .L), whatever the body's size, way round or resting
pose; both skeletons need hips. Limits: a bone's scale is as it rests and even in all directions.

## From Rust

`crowd::Crowd` holds characters of a `crowd::Kind`; `update(dt, eye, Some(&world))` moves them all, with the same bits on any number of
threads. `body` makes bones and motion, `ik::reach` and `ik::look` are the solvers. `cargo test --test anim`; times: `cargo run --release
--example crowd`.
