# Paths and crowds

`CommandPaths` finds ways over a ground and walks crowds along them. One object holds one ground.

```gdscript
var paths := CommandPaths.new()
func _ready() -> void:
	paths.setup(Vector3(-20, 0, -20), Vector2(40, 40))           # corner, metres along x and z; then cell (0.25) and floors (2)
	person = paths.add_size(0.35, 1.8)                           # radius, height; then steepest slope (45 degrees), highest step (0.4)
	paths.add_box(Vector3(40, 1, 40), Transform3D(Basis(), Vector3(0, -0.5, 0)))   # ground
	paths.add_box(Vector3(0.5, 3, 10), Transform3D(Basis(), Vector3(5, 1.5, 0)))   # a wall
	for i in 50:
		agents.append(paths.add_agent(person, Vector3(i % 10, 0, i / 10), 3.5))    # size, place, metres a second
	paths.go(agents, Vector3(15, 0, 0))                          # eight or more sent in one call share one field
func _physics_process(delta: float) -> void:
	paths.step(delta)
	$Crowd.multimesh.buffer = paths.get_buffer(0, 50, 0.9)       # thousands in one draw; or get_position(agent), get_velocity(agent)
	for agent in paths.get_arrived(): ...                        # in this step; get_state: ARRIVED, or LOST if there is no way
```

The ground, any of: `add_box(size, transform)`; `add_physics(world)`, everything in a `CommandPhysics` that never moves;
`set_heights(heights)`, one for each cell; and for flat grid games `set_heights` of zeros and `set_wall(from, to, wall)`.
Changes while the game runs: `remove_box`, `add_box`, `set_wall`, `set_cost(from, to, 1 to 255)` (mud). Only what changed is made
again, and all who walk find new ways. `add_link(from, to, both, kind)` is a way off the ground: kind 0 is a jump, any other a climb;
`get_link(agent)` is the one it is on.

With physics: `paths.set_walker(agent, walker)` with a walker of `CommandPhysics`, and each frame `paths.step(delta, world)`, then
`world.step(delta)`. Only a way, no agents: `find(size, from, to)` gives its corners, nothing if there is none (`near` = true: as near
as one gets). `is_clear(size, from, to)`: can one walk straight there.

A doorway must be twice the radius wide, and one cell more to be sure. Long searches are spread over frames: `set_budget(places)` is how
many places are looked at in a step (20,000). It counts places, not time, so every machine gets the same result.

How it works: a grid of columns, each with its floors, rather than a mesh of polygons, since then a change costs only its own cells and
searches, fields and walls all use the one thing. Ways are found with A* on a coarse map, pulled
straight, and are up to 5% longer than the shortest (1% in the mean): blocks of 16 by 16 cells, the gates between them, and how far it is from
gate to gate, made when first needed. A change throws away only the blocks it touches. Fields are Dijkstra's, on the cells. Each agent turns aside
for those it would meet within 1.5 s; those who touch are moved apart; no one is moved into a wall. A way too narrow for two lets one side
through at a time. Sources: THIRD_PARTY.md.
