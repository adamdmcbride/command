## CommandCraft, CommandScenery: making a world, and art, from a sentence

You are the artist. No other AI, key or money is needed: looking is what makes it good. Aim for a picture that could be on a game's box.

1. **Plan**, ten lines in NOTES.md: the place and the hour; three colours (land, buildings, one accent); the one great thing the eye goes to (on a hill, at a
   lane's end); 25 kinds of thing or more; what people do there; where the camera stands at first, and what is near, middling and far in it.
2. **Land and layout** in one script: below. Then `play` and look.
3. **Its own things**: three or so that no other world has, that the sentence asks for (a lighthouse, a dragon's skull, a tea house): each `models/NAME.gd`
   extends CommandCraft. Look at each with `model` (four sides), name its three worst faults against the plan, mend, look again. If you can have
   helpers, give each one a thing. Put them where they are seen.
4. **Look** at the whole from eye height in three places, and from above in two. Ask of each picture: what is dull, bare, floating, sunk, too alike, too
   big? Which thing would a stranger laugh at? Mend the five worst and look again; twice at least. `faults()` says some of it in words.

```gdscript
extends Node3D
var s := CommandScenery.new(7)                    # another number, another world
func _ready() -> void:
	var sky := CommandSky.new()
	sky.hour = 16.5                               # low warm sun: from the side of what is looked at
	add_child(sky)
	var land := s.land                            # 1. the land (CommandLand)
	land.start(Vector2(240, 240))
	land.hills(3, 50, 3)
	land.raise(Vector2(60, -120), 70, 45)         #    something tall
	s.mountains = 260                             #    and mountains all round, far off
	land.ridges(5, 35, 2)
	s.river([Vector2(40, -120), Vector2(14, 0), Vector2(6, 120)])
	var main := s.lane([Vector2(-120, 12), Vector2(-30, 8), Vector2(30, 16), Vector2(120, 6)], 4)      # 2. ways
	s.put("windmill", Vector2(48, -18), 200)      # 3. the great things, then rows of buildings, then props in groups
	s.put("well", Vector2(-22, 18))
	s.keep(Vector2(-22, 18), 9)                   #    a square, kept clear
	s.street(main, ["house", "cottage", "house", "cabin"], 12, 4, 14)      # 14 at most
	s.row("lamp", main, 15, 2.6)
	s.put(preload("res://models/shrine.gd").new().mesh(), Vector2(-40, -30), 90)
	s.strew(["tree", "birch"], 150, 4)            # 4. what grows, the biggest first
	s.strew("spruce", 150, 3.5, {from = Vector2.ZERO, beyond = 60})
	s.strew(["bush", "rock", "stump"], 150, 2)
	s.strew("reeds", 80, 1, {river = 2.5})
	s.strew("flowers", 300, 1.2)
	s.build()                                     # 5. last; before: nothing is drawn
	add_child(s)
	print(s.faults())
```

Ready things (`CommandCraft.THINGS`): house cottage cabin barn tower church windmill hut adobe tent; ship boat bridge dock well fountain stall cart barrel crate
sack hay woodpile bench table sign lamp fence stone_wall gate campfire statue flowerpot flag; tree spruce birch palm cactus bush flowers reeds mushrooms rock
cliff stump; in the air: cloud (12 m), skyland (8 m, flat on top: to jump on), coin; tank, and its turret to turn (`thing("tank", 1, {cloth = color})`: at (0, 1.35, 0.3) on it); person sheep cow chicken. Each number is another one. `CommandFinish.snow(1)` snows on all; `CommandFinish.evening(1)` lights the windows.
Fronts look to -z; `yaw` turns them. A bridge (9 m) and a fence lie along x, a dock (9 m) from its shore to -z; a house is 6 x 8 m, a person 1.8 high; any thing's
size is its mesh's `get_aabb()`. Bridges and boats: `put("bridge", at, yaw, 1, 1, height)`. Houses close together, in rings and rows, look like a village; far apart, like
toys on a lawn. The ground's colours: `s.ground.set_layer(kind, color, color)` after build. Colours of things: `s.colours = {roof = , wall = , wood = , stone = ,
trim = , leaf = , straw = , cloth = }`. An island: `land.island(30, 6)`, sea at 0.

A thing of your own is the same stuff (`s.put` takes its mesh):

```gdscript
extends CommandCraft
func _make() -> void:
	begin()
	stone_walls(Vector3(4, 2.5, 4))                   # blocks with corner stones; timber_walls(size, y), log_walls(size, y)
	roof(4, 4, 2.5, 3, "thatch")                      # wide, long, y, rise; "shingles", "planks"
	door(Vector3(0, 0, -2))                           # on the front; window(at, yaw), chimney(at, height), lantern(at)
	stuff("wood", Color(0.5, 0.3, 0.15))              # plain wood planks blocks cobbles brick shingles thatch bark cloth metal rock
	beam(Vector3(-2, 0, -3), Vector3(-2, 2.6, -3), 0.2)      # stick (round), block(size, at, yaw), drum, lump, ribbon, hull, sail
	repeat(2, Vector3(4, 0, 0))                       # and all of CommandModel
	leaves(Vector3(0, 0.4, -3), Vector3(0.8, 0.3, 0.3), 60, Color(0.3, 0.45, 0.1))
```

What makes it look made by hand: chunky parts, thicker than they really are; big, middling and small on each thing; every edge has a trim, every wall a
foot; overhang and shadow; nothing alone and nothing in a grid; saturated colours in few hues, dark next to light; a warm light or a red flag where the eye should
go. `crooked`, `worn`, `moss` (0 to 1) and `look` (its colours) are variables to set before `begin()`.
