# Minds

`CommandMinds` is game AI: plans written as text, eyes and ears, and an answer to "why did it do that?".

```
mind guard                      # tries each from the top until one works
	all                         # does each in turn until one fails
		if sees == player
		do shout what="Halt!"
		do chase to=$seen_at    # $name is a fact
	all
		if hears
		do look to=$heard_at
	use stroll                  # another mind's plan
mind stroll
	all
		do walk to=(1,0,2)
		wait 2
```

| Line | Means |
| --- | --- |
| `first` | tries what is in it from the top, each step anew, so that what is higher takes over when it can |
| `all` | does what is in it in turn; every `if` already passed must go on being so |
| `if FACT`, `if not FACT`, `if FACT < VALUE` | also `> <= >= == !=` |
| `do ACTION name=value` | the game does it and says when it is done; if it fails it rests 1 s |
| `set FACT = VALUE`, `wait SECONDS` | |
| `every SECONDS` | what is in it, but not again until then |
| `chance PERCENT` | works that often |
| `use MIND` | that mind's plan |

```gdscript
var minds := CommandMinds.new()
func _ready() -> void:
	var wrong := minds.read(FileAccess.get_file_as_string("res://guard.mind"))   # "" or "line 3: ..."; read again to change plans
	guard = minds.add("guard", "guard", Vector3.ZERO)            # plan, kind, place
	player = minds.add_thing("player", Vector3(0, 0, 9))         # seen, but has no plan
	minds.set_senses(guard, 15.0, 120.0, 20.0, ["player"])       # sees metres, degrees; hears metres; kinds it looks for
func _physics_process(delta: float) -> void:
	minds.place(guard, $Guard.position + Vector3.UP * 1.6, -$Guard.basis.z)      # eyes, and where they look
	minds.think(delta, world)                                    # a CommandPhysics or CommandPaths: what eyes cannot see through
	for id in minds.get_started():                               # those that now do something else
		match minds.get_action(id):
			"walk", "chase": paths.go([agent_of[id]], minds.get_args(id).to)
			"": paths.stop(agent_of[id])
	# when it is done: minds.finish(id), or minds.finish(id, false) if it cannot be
```

Facts: `set_fact(id, "hp", 20)`, `get_fact`: numbers, texts, places, true, false. The senses set `sees` (the nearest kind), `seen_at`,
`seen_id`, `seen_ago`, `hears`, `heard_at`, `heard_ago`. `noise(place, how_far, kind, by)` is what ears hear. In physics, `set_body(id, body)`.

`get_why(id)`: what it does now, and what each line of its plan said. `get_trace(id)`: the last 64 things it began, when, and why.
