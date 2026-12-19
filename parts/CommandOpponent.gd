class_name CommandOpponent
extends RefCounted
## A computer player for any CommandBattle. It learns from the battle's words what earns, builds, scouts and fights; sees only what its side
## sees; gives only orders a person could. Same battle, seed and calls: same orders, so in a lockstep game each machine runs its own.
## Old friends' ideas in new code: BARb's map of danger and answers to what it saw, OpenRA's squads, Petra's odds before an attack.

## pause: frames between thoughts. builders, works (factories): at most. wave: fighters that go at once. odds: how strong it must be beside
## what it attacks. reserve: fighters kept back. wise: aims together, mends, flees and makes what beats theirs. sly: gathers on the way, raids.
const LEVELS := {
	"easy": {"pause": 120, "builders": 1, "works": 1, "wave": 4, "odds": 0.3, "reserve": 5, "wise": false, "sly": false},
	"normal": {"pause": 45, "builders": 3, "works": 2, "wave": 8, "odds": 0.9, "reserve": 3, "wise": true, "sly": false},
	"hard": {"pause": 12, "builders": 5, "works": 5, "wave": 12, "odds": 1.2, "reserve": 8, "wise": true, "sly": true},
}
const LATTICE := 64                        # places to build are so far apart
const NOWHERE := Vector2i(-1, -1)

class Kind:
	var name := ""
	var speed := 0.0
	var health := 100.0
	var metal := 0.0
	var energy := 0.0
	var seconds := 10.0
	var cost := 1.0                        # all it takes, in metal's worth
	var wide := 32
	var armour := 0
	var hits: PackedFloat64Array = []      # damage a second, to each armour
	var reach := 0
	var worth := 0.0                       # in a fight
	var earns := 0.0                       # metal a second
	var powers := 0.0                      # energy a second
	var steep := 0.0                       # how uneven the ground under it may be
	var spot := false                      # only on one of the battle's spots
	var builds: PackedInt32Array = []
	var arms := false                      # builds what fights

class One:                                 # a unit
	var id := 0
	var kind: Kind
	var at := Vector2i.ZERO
	var square := 0
	var health := 1.0
	var built := 1.0
	var turn := 0                          # when it was last seen
	var frame := 0
	var squad := "home"                    # or attack, reserve, scout, hurt
	var told := ""                         # its last order
	var task: Kind                         # what a builder builds, or a factory makes
	var goal := Vector2i.ZERO
	var until := 0                         # when it gives that up
	var busy := false                      # has one of theirs in reach
	var prey: One
	var dodging := 0                       # until when it goes round what is in its way
	var sore := 1.0                        # how that was when it took aim
	var aimed := 0                         # how many have aimed at it

var battle: CommandBattle
var team := 0
var side := 0
var level := {}
var orders := 0                            # given, and how many of them were refused
var refused := 0
var kinds: Array[Kind] = []
var spots: Array[Vector2i] = []
var fog := false
var size := Vector2i.ZERO
var cell := 256                            # the map in squares, for danger and for what it has looked at
var across := 4
var mine := {}                             # units by number
var foes := {}                             # what it knows of theirs
var buildings: Array[One] = []             # its own, sorted
var builders: Array[One] = []
var fighters: Array[One] = []
var next: Array = []                       # these three for the turn that is being looked at
var held := {}                             # squares with its buildings
var crowd := {}                            # theirs, by square
var danger: PackedFloat64Array = []        # their strength in each square
var looked: PackedInt32Array = []          # when one of its own was last in each square
var bad := {}                              # what came to nothing: until when to leave it
var post := []                             # orders to be given
var sides := {}                            # of each team
var home := NOWHERE
var rally := Vector2i.ZERO
var rows: PackedFloat32Array = []
var row := 0
var job := 0
var turn := 0
var frame := -1
var rest := 0
var launched := 0
var dice := 1


## Once its team is in the battle. `words`: what the battle's start was given.
func start(a_battle: CommandBattle, a_team: int, a_level: String, words: Dictionary) -> void:
	battle = a_battle
	team = a_team
	side = battle.get_team(team).side
	level = LEVELS[a_level]
	dice = int(words.get("seed", 1)) * 7919 + team * 104729 + 1
	fog = words.get("sight", false)
	size = Vector2i(words.get("size", Vector2(1024, 1024)))
	cell = maxi(256, maxi(size.x, size.y) / 12)
	across = size.x / cell + 1
	danger.resize(across * (size.y / cell + 1))
	looked.resize(danger.size())
	for at in words.get("spots", []):
		spots.push_back(Vector2i(at))
	var guns := {}
	for w in words.get("weapons", []):
		guns[w.name] = w
	var names: Array = words.get("units", []).map(func(u): return u.name)
	for u in words.get("units", []):
		kinds.push_back(_learn(u, names, guns, words.get("armours", ["default"]).size()))
	for k in kinds:
		for other in k.builds:
			k.arms = k.arms or (kinds[other].worth > 0 and kinds[other].speed > 0 and kinds[other].builds.is_empty())


func _learn(u: Dictionary, names: Array, guns: Dictionary, armours: int) -> Kind:
	var k := Kind.new()
	k.name = u.name
	k.speed = u.get("speed", 0.0)
	k.health = u.get("health", 100.0)
	k.metal = u.get("metal", 0.0)
	k.energy = u.get("energy", 0.0)
	k.seconds = maxf(0.1, u.get("seconds", 10.0))
	k.cost = 1 + k.metal + k.energy * 0.1 + k.seconds * 5
	k.wide = u.get("wide", 32)
	k.armour = u.get("armorType", 0)
	k.steep = u.get("maxHeightDif", 0.0)
	k.spot = u.get("spot", false)
	k.earns = u.get("metalMake", 0.0)
	k.powers = maxf(0, u.get("energyMake", 0.0) + u.get("windGenerator", 0.0) - u.get("energyUse", 0.0))
	for other in u.get("builds", []):
		if other in names:
			k.builds.push_back(names.find(other))
	k.hits.resize(armours)
	var all := 0.0
	for mount in u.get("weapons", []):
		var gun: Dictionary = guns.get(mount.get("def", "") if mount is Dictionary else mount, {})
		var shots: float = float(gun.get("salvoSize", 1)) * float(gun.get("projectiles", 1)) / maxf(0.03, gun.get("reload", 1.0))
		for a in armours:
			k.hits[a] += (gun.damages[a] if gun.has("damages") else gun.get("damage", 10.0)) * shots
			all += k.hits[a] / armours
		k.reach = maxi(k.reach, gun.get("range", 10))
	k.worth = sqrt(all * k.health) * (1 + k.reach / 800.0)
	return k


## Each step of the battle, or a few times a second. It does one small job for each frame that has gone by.
func think() -> void:
	var now := battle.get_frame()
	for i in mini(now - frame, 30):
		frame = now
		if not post.is_empty():
			_deliver()
		if job == 0 and now < rest:
			return
		match job:
			0:
				rest = now + int(level.pause)
				turn += 1
				rows = battle.get_view(side).units
				row = 0
				next = [[], [], []]
				held = {}
			1:
				for n in 100:
					if row < rows.size():
						_look()
				if row < rows.size():
					continue
			2: _sum()
			3:
				for n in 25:
					if row < fighters.size():
						_aim(fighters[row])
					row += 1
				if row < fighters.size():
					continue
			4: _build()
			5: _make()
			6: _command()
			7: _wander()
		job = (job + 1) % 8


func _look() -> void:
	var id := int(rows[row])
	var kind := int(rows[row + 1]) - 1     # -1: a dot on the radar
	var whose := int(rows[row + 2])
	var at := Vector2i(int(rows[row + 3]), int(rows[row + 5])).clamp(Vector2i.ZERO, size - Vector2i.ONE)
	if not sides.has(whose):
		sides[whose] = battle.get_team(whose).side
	var all := mine if whose == team else foes
	var one: One = all.get(id)
	if kind >= 0 and (one == null or one.kind != kinds[kind]) and (whose == team or sides[whose] != side):
		one = One.new()                    # (a number may be used again)
		one.id = id
		one.kind = kinds[kind]
		all[id] = one
		for other: One in buildings if whose == team and one.kind.speed > 0 else []:
			if other.task == one.kind and _close(other.at, at, 200):
				other.task = null          # a factory has begun what it was asked for: it may be asked for more
				break
	if one != null and (whose == team or sides[whose] != side):
		one.at = at
		one.square = _square(at)
		one.turn = turn
		one.frame = frame
		if kind >= 0:
			one.health = rows[row + 8]
			one.built = rows[row + 9]
		if whose == team:
			looked[one.square] = frame
			if one.kind.speed == 0:
				next[0].push_back(one)
				held[one.square] = true
			elif one.built >= 1 and (not one.kind.builds.is_empty() or one.kind.worth > 0):
				next[1 if not one.kind.builds.is_empty() else 2].push_back(one)
	row += 12


func _sum() -> void:
	buildings.assign(next[0])
	builders.assign(next[1])
	fighters.assign(next[2])
	for id in mine.keys():
		if mine[id].turn != turn:
			mine.erase(id)
	danger.fill(0)
	crowd = {}
	for id in foes.keys():
		var one: One = foes[id]
		if one.turn == turn:
			crowd.get_or_add(one.square, []).push_back(one)
		elif not fog or looked[one.square] > one.frame or (one.kind.speed > 0 and frame - one.frame > 900):
			foes.erase(id)                 # it is not there now
			continue
		danger[one.square] += one.kind.worth * one.health
	row = 0
	if home == NOWHERE or not buildings.is_empty() and not held.has(_square(home)):
		home = _middle(buildings if not buildings.is_empty() else mine.values())
	rally = home + (_their_home() - home) / 5


# ---- small things ----

func _square(at: Vector2i) -> int:
	return at.y / cell * across + at.x / cell


func _close(a: Vector2i, b: Vector2i, far: int) -> bool:
	return a.distance_squared_to(b) < far * far


func _far(a: Vector2i, b: Vector2i) -> float:
	return sqrt(a.distance_squared_to(b))


func _roll(many: int) -> int:
	dice = (dice * 1103515245 + 12345) & 0x7fffffff
	return (dice >> 8) % many


func _middle(all: Array) -> Vector2i:
	var sum := Vector2i.ZERO
	for one: One in all:
		sum += one.at
	return sum / maxi(1, all.size())


## Across the map, until it has seen something of theirs that stands.
func _their_home() -> Vector2i:
	var known := foes.values().filter(func(one: One): return one.kind.speed == 0)
	return size - home if known.is_empty() else _middle(known)


## Their strength in a square and those round it.
func _danger(at: int) -> float:
	var sum := 0.0
	for x in range(-1, 2):
		if at % across + x >= 0 and at % across + x < across:
			for i in [at + x - across, at + x, at + x + across]:
				sum += danger[i] if i >= 0 and i < danger.size() else 0.0
	return sum


func _strength(all: Array[One]) -> float:
	var sum := 0.0
	for one in all:
		sum += one.kind.worth * one.health
	return sum


func _took(yes: bool) -> bool:
	orders += 1
	refused += 0 if yes else 1
	return yes


## An order to go somewhere, for those that have not got it and have nothing better to do: 25 of them a step, as finding ways takes time.
func _send(units: Array, what: String, to: Vector2i) -> void:
	var told := "%s %d %d" % [what, to.x / 128, to.y / 128]
	var those := units.filter(func(one: One): return one.told != told and not (one.busy and what == "fight"))
	var middle := _middle(those)
	for i in range(0, those.size(), 25):
		var some := those.slice(i, i + 25)
		for one: One in some:
			one.told = told
		var off := _middle(some) - middle  # they keep their places by each other, closer together if they are far apart
		off = off * mini(64, int(64 * 40 * sqrt(those.size()) / maxf(1, _far(off, Vector2i.ZERO)))) / 64
		post.push_back([some, what, (to + off).clamp(Vector2i.ZERO, size - Vector2i.ONE)])


func _deliver() -> void:
	var order: Array = post.pop_front()
	var ids: PackedInt32Array = []
	for one: One in order[0]:
		if not battle.get_unit(one.id, side).is_empty():
			ids.push_back(one.id)
	if not ids.is_empty():
		_took(battle.call(order[1], ids, Vector2(order[2])))


## An order about another unit, once. True if it had it already.
func _tell(one: One, what: String, other: One) -> bool:
	var told := "%s %d" % [what, other.id]
	if one.told == told:
		return true
	if not battle.get_unit(other.id, side).is_empty() and not battle.get_unit(one.id, side).is_empty():
		one.told = told
		one.until = frame + 900
		_took(battle.call(what, [one.id] as PackedInt32Array, other.id))
	return false


# ---- earning and building ----

func _standing(kind: Kind, at: Vector2i) -> One:
	for one in buildings:
		if one.kind == kind and _close(one.at, at, 40):
			return one
	return null


func _build() -> void:
	for one in builders:
		if one.task == null:
			continue
		var begun := _standing(one.task, one.goal)
		var unsafe: bool = level.wise and danger[_square(one.goal)] > 0 and not held.has(_square(one.goal))
		if begun == null and (unsafe or frame > one.until):
			bad[one.goal] = frame + 1200
			one.task = null
			_send([one], "move", home)
		elif begun != null and begun.built >= 1:
			one.task = null
	for one in builders:                   # one a turn: each is some work
		if one.task == null and _employ(one):
			return


func _set_to(one: One, kind: Kind, at: Vector2i) -> void:
	one.task = kind
	one.goal = at
	one.told = ""
	one.until = frame + 600 + int(_far(one.at, at) / one.kind.speed * 60)


## Finds a builder something to do. True if that took thought.
func _employ(one: One) -> bool:
	for other in buildings:                # what somebody left unfinished
		if other.built < 1 and kinds.find(other.kind) in one.kind.builds and not builders.any(func(b: One): return b.task == other.kind and _close(b.goal, other.at, 40)):
			_tell(one, "repair", other)
			_set_to(one, other.kind, other.at)
			return false
	for other: One in fighters + buildings if level.wise else []:
		if other.health < 0.75 and other.built >= 1 and _close(other.at, one.at, 400) and danger[other.square] == 0 and bad.get(other.id, 0) <= frame:
			if _tell(one, "repair", other) and frame > one.until:
				bad[other.id] = frame + 1800
			return false
	var kind := _wanted(one)
	var at := _place(kind, one) if kind != null else NOWHERE
	if at != NOWHERE:
		if _took(battle.build([one.id], kind.name, Vector2(at))):
			_set_to(one, kind, at)
		else:
			bad[at] = frame + 1800
		return true
	for other in buildings:                # nothing: help a factory
		if other.kind.arms:
			_tell(one, "guard", other)
			break
	return kind != null


## What to build next: a factory once a little comes in, then whichever its purse says it lacks, earners or factories to spend it.
func _wanted(one: One) -> Kind:
	var had := {}                          # how many of each, with those that are meant
	for other in buildings:
		had[other.kind] = had.get(other.kind, 0) + 1
	for other in builders:
		if other.task != null and _standing(other.task, other.goal) == null:
			had[other.task] = had.get(other.task, 0) + 1
	var earner: Kind
	var power: Kind
	var works: Kind
	var tower: Kind
	for b in one.kind.builds:
		var k := kinds[b]
		if k.speed > 0:
			continue
		if k.arms:                         # (of each kind of factory one, before a second)
			if works == null or k.cost * (1 + had.get(k, 0) * 3) < works.cost * (1 + had.get(works, 0) * 3):
				works = k
		elif k.earns > 0:
			if (earner == null or k.earns / k.cost > earner.earns / earner.cost) and (not k.spot or _spot(one) != NOWHERE):
				earner = k
		elif k.powers > 0:
			if power == null or k.powers / k.cost > power.powers / power.cost:
				power = k
		elif k.worth > 0 and (tower == null or k.worth / k.cost > tower.worth / tower.cost):
			tower = k
	var metal_need := 0.0                  # what its factories could use in a second
	var energy_need := 0.0
	var works_had := 0
	var earners_had := 0
	var towers := 0.0
	for k: Kind in had:
		towers += k.worth * had[k]
		earners_had += had[k] if k.earns > 0 and k.builds.is_empty() else 0
		if k.arms:
			works_had += had[k]
			var top := kinds[k.builds[0]]
			for b in k.builds:
				top = kinds[b] if kinds[b].worth > top.worth else top
			metal_need += had[k] * top.metal / top.seconds
			energy_need += had[k] * top.energy / top.seconds
	var purse := battle.get_team(team)
	var metal: float = purse.metal_income + purse.metal / 90
	if works != null and works_had == 0 and (earner == null or earners_had >= 2):
		return works
	if power != null and purse.energy < 300 and purse.energy_income < energy_need:
		return power
	if earner != null and metal < metal_need * 1.1:
		return earner
	if works != null and works_had < level.works and metal > metal_need:
		return works
	if tower != null and towers < _strength(fighters) * 0.25:
		return tower
	return earner if level.wise else null


## The nearest free spot.
func _spot(one: One) -> Vector2i:
	var taken := (buildings + foes.values().filter(func(foe: One): return foe.kind.speed == 0)).map(func(b: One): return b.at)
	taken += builders.filter(func(b: One): return b != one and b.task != null).map(func(b: One): return b.goal)
	var best := NOWHERE
	var least := 1e18
	for at in spots:
		var far := _far(at, one.at) + _far(at, home)
		if far < least and bad.get(at, 0) <= frame and not (level.wise and danger[_square(at)] > 0 and not held.has(_square(at))) \
				and not taken.any(func(there: Vector2i): return _close(there, at, 60)):
			least = far
			best = at
	return best


## Where to build: a spot, or a free place near home; a tower by anything it has, a little toward them.
func _place(kind: Kind, one: One) -> Vector2i:
	if kind.spot:
		return _spot(one)
	var near := home
	if kind.worth > 0 and kind.builds.is_empty() and not buildings.is_empty():
		near = buildings[_roll(buildings.size())].at
		near += (_their_home() - near) / 12
	var taken := {}
	for other in buildings:
		_take(taken, other.at, (other.kind.wide + kind.wide) / 2 + 40)
	for other in builders:
		if other.task != null:
			_take(taken, other.goal, (other.task.wide + kind.wide) / 2 + 40)
	for at in spots:
		_take(taken, at, kind.wide / 2 + 40)
	var tries := 0
	for ring in range(1, 14):
		var turned := _roll(8 * ring)
		for i in 8 * ring:                 # round the ring's four sides
			var step := (i + turned) % (8 * ring)
			var by := step % (2 * ring) - ring
			var place: Vector2i = near / LATTICE + [Vector2i(by, -ring), Vector2i(ring, by), Vector2i(-by, ring), Vector2i(-ring, -by)][step / (2 * ring)]
			var at := place * LATTICE
			if taken.has(place) or at != at.clamp(Vector2i(96, 96), size - Vector2i(96, 96)) or bad.get(at, 0) > frame:
				continue
			tries += 1
			if tries > 40:
				return NOWHERE
			if _flat(at, kind):
				return at
	return NOWHERE


func _take(taken: Dictionary, at: Vector2i, far: int) -> void:
	for z in range((at.y - far) / LATTICE, (at.y + far) / LATTICE + 1):
		for x in range((at.x - far) / LATTICE, (at.x + far) / LATTICE + 1):
			if absi(x * LATTICE - at.x) < far and absi(z * LATTICE - at.y) < far:
				taken[Vector2i(x, z)] = true


func _flat(at: Vector2i, kind: Kind) -> bool:
	var tall := battle.get_height(Vector2(at))
	for z in range(4 - kind.wide / 2, kind.wide / 2, 8):
		for x in range(4 - kind.wide / 2, kind.wide / 2, 8):
			if tall < 0 or absf(battle.get_height(Vector2(at + Vector2i(x, z))) - tall) > kind.steep * 0.9:
				return false
	return true


# ---- what its factories make ----

func _make() -> void:
	var seen := {}                         # their kinds, by strength
	for one: One in foes.values():
		seen[one.kind] = seen.get(one.kind, 0.0) + one.kind.worth
	var have := {}
	for one in fighters:
		have[one.kind] = have.get(one.kind, 0) + 1
	var coming := builders.size()
	for one in buildings:
		coming += 1 if one.task != null and not one.task.builds.is_empty() else 0
	for one in buildings:
		if one.kind.builds.is_empty() or one.built < 1 or (one.task != null and frame < one.until):
			continue
		var best: Kind
		var top := 0.0
		for b in one.kind.builds:
			var k := kinds[b]
			var score := 0.0
			if k.speed > 0 and not k.builds.is_empty():
				score = 1e9 / k.cost if coming < level.builders and (coming < 2 or fighters.size() > 2 * coming) else 0.0
			elif k.speed > 0 and k.worth > 0:
				score = (_liking(k, seen) * (70 + _roll(60))) ** 2 if level.wise else 1.0 + _roll(100)
				score /= 1 + have.get(k, 0) / float(maxi(1, fighters.size()))
			if score > top:
				top = score
				best = k
		if best != null and _took(battle.make(one.id, best.name)):
			one.task = best
			one.until = frame + 900 + int(best.seconds * 60)  # (if not by then, something went wrong)
			coming += 0 if best.builds.is_empty() else 1


## How good a kind is for what it costs, against what it has seen of them.
func _liking(k: Kind, seen: Dictionary) -> float:
	var gives := 0.0
	var takes := 0.0
	var all := 0.0
	for foe: Kind in seen:
		all += seen[foe]
		gives += seen[foe] * k.hits[foe.armour]
		takes += seen[foe] * foe.hits[k.armour]
	if all == 0:
		return k.worth / k.cost
	return sqrt(gives / all * k.health / (1 + takes / all)) * (1 + k.reach / 800.0) / k.cost


# ---- the army ----

## Those with one of theirs in reach go on fighting where they are; the wise choose what to shoot at together, the soonest dead first.
func _aim(one: One) -> void:
	one.busy = frame < one.dodging
	if one.busy or _danger(one.square) == 0:
		return
	var kept := one.prey != null and one.prey.turn == turn and _close(one.prey.at, one.at, one.kind.reach)
	one.busy = kept
	if kept and level.wise:
		if one.prey.health < one.sore:
			one.sore = one.prey.health
			one.until = frame + 450
		elif frame > one.until:            # something is in the way: from another side
			_send([one], "move", one.prey.at + Vector2i(_roll(240) - 120, _roll(240) - 120))
			one.dodging = frame + 150
			one.prey = null
		return
	var best: One
	var least := 1e18
	for z in [-across, 0, across]:
		for x in [-1, 0, 1]:
			for foe: One in crowd.get(one.square + z + x, []):
				if _close(foe.at, one.at, one.kind.reach):
					var score := foe.health * foe.kind.health / (1 + foe.kind.worth) * (1 if foe.aimed < 4 else 100)
					if score < least:
						least = score
						best = foe
					if not level.wise:
						break
	one.busy = best != null
	if one.busy and level.wise and one.squad != "hurt":
		best.aimed += 1
		one.prey = best
		one.told = ""
		one.sore = best.health
		_tell(one, "attack", best)


func _command() -> void:
	var waiting: Array[One] = []
	var out: Array[One] = []
	var hurt: Array[One] = []
	for one in fighters:
		if one.squad == "hurt" and (one.health > 0.8 or builders.is_empty()):
			one.squad = "home"
		elif one.squad != "scout" and level.wise and one.health < 0.3 and not builders.is_empty():
			one.squad = "hurt"
		match one.squad:
			"home": waiting.push_back(one)
			"attack": out.push_back(one)
			"hurt": hurt.push_back(one)
	_send(hurt, "move", home)
	var strength := _strength(waiting)
	var threat := _threat(waiting)
	_send(waiting, "fight", rally if threat == null else threat.at)
	if threat != null and level.wise and _danger(threat.square) > strength:
		_send(out, "fight", threat.at)     # home, all of you
		return
	var target := _target(_middle(waiting if out.is_empty() else out))
	var waited := frame - launched
	var need: float = _danger(_square(target)) * level.odds * maxf(0, 1 - waited / 9000.0)  # (nobody waits for ever)
	if threat == null and not waiting.is_empty() and waiting.size() >= (level.wave if fog else 3) - waited / 600 and strength + _strength(out) >= need:
		launched = frame
		for one in waiting:
			one.squad = "attack"
		out.append_array(waiting)
	if out.is_empty():
		return
	var middle := _middle(out)
	var about := _danger(_square(middle))
	if level.wise and frame - launched > 300 and about > _strength(out) * 1.6 + strength * 0.5:
		for one in out:                    # too many of them: back, to come again with more
			one.squad = "home"
		_send(out, "move", rally)
	elif foes.is_empty():                  # where are they?
		for i in 6:                        # in six parties
			_explore(out.filter(func(one: One): return one.id % 6 == i), "fight")
	elif level.sly and about == 0 and out.filter(func(one: One): return _close(one.at, middle, 600)).size() * 3 < out.size() * 2:
		_send(out, "fight", middle)        # together first
	else:
		_send(out, "fight", target)


## Who of theirs is near what it has built, or near those that wait: the nearest to these.
func _threat(waiting: Array[One]) -> One:
	var middle := _middle(waiting) if not waiting.is_empty() else home
	var met := not waiting.is_empty() and _danger(_square(middle)) > 0
	var best: One
	for one: One in foes.values():
		if one.kind.worth > 0 and (held.has(one.square) or _close(one.at, home, 500) or (met and _close(one.at, middle, 450))):
			if best == null or one.at.distance_squared_to(middle) < best.at.distance_squared_to(middle):
				best = one
	return best


## What to attack: near, worth having and weakly held.
func _target(from: Vector2i) -> Vector2i:
	var best := _their_home()
	var least := 1e18
	for one: One in foes.values():
		var far := _far(one.at, from) + danger[one.square] * 0.2 + (2000 if one.kind.speed > 0 else 0)
		if one.kind.earns > 0 or not one.kind.builds.is_empty():
			far -= 300
		if far < least:
			least = far
			best = one.at
	return best


# ---- scouts and the reserve ----

func _wander() -> void:
	var fast := 0.0
	for one in fighters:
		fast = maxf(fast, one.kind.speed)
	var scouts := fighters.filter(func(one: One): return one.squad == "scout")
	var reserve := fighters.filter(func(one: One): return one.squad == "reserve")
	var most := mini(level.reserve, fighters.size() / 4)
	while reserve.size() > most:
		reserve.pop_back().squad = "home"
	for one in fighters:
		if one.squad == "home" and one.kind.speed == fast:
			if fog and level.wise and scouts.is_empty():
				one.squad = "scout"
				scouts.push_back(one)
			elif reserve.size() < most:
				one.squad = "reserve"
				reserve.push_back(one)
	for one: One in scouts:
		_explore([one], "move")
	var prey: One                          # an earner that little guards, for the sly's
	var least := 1e18
	for one: One in foes.values() if level.sly and not reserve.is_empty() else []:
		if one.kind.speed == 0 and one.kind.worth == 0 and one.kind.earns + one.kind.powers > 0:
			var hard := _danger(one.square) * 4 + _far(one.at, reserve[0].at)
			if hard < least:
				least = hard
				prey = one
	if prey == null or _danger(prey.square) * 1.5 > reserve.reduce(func(sum: float, one: One): return sum + one.kind.worth * one.health, 0.0):
		_send(reserve, "move", rally)
	else:
		_send(reserve, "fight", prey.at)


## To the square it has not looked at for longest, when the first of them has got to the last.
func _explore(party: Array, how: String) -> void:
	if party.is_empty():
		return
	var one: One = party[0]
	if frame < one.until and not _close(one.at, one.goal, 150):
		return
	var best := home
	var top := -1e18
	for i in looked.size():
		var at := (Vector2i(i % across, i / across) * cell + Vector2i(cell, cell) / 2).clamp(Vector2i.ZERO, size - Vector2i(64, 64))
		var score := frame - looked[i] - _far(at, one.at) * 0.3 + _roll(200)
		if score > top and bad.get(at, 0) <= frame and battle.get_height(Vector2(at)) >= 0:
			top = score
			best = at
	bad[best] = frame + 600                # the others look elsewhere
	one.goal = best
	one.until = frame + 900
	_send(party, how, best)
