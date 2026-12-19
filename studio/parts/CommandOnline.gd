class_name CommandOnline
extends Node
## A game played together over a network. Nothing of the game's state is sent: one
## player hosts and says what orders each step has, and every machine works out
## the same steps. Any game will do that always comes out the same from the same
## orders. Everything between machines is encrypted; what comes from another
## machine is checked, limited and never believed.
##
## A step is made on the host's clock with the orders that have come; nobody is
## waited for, but a machine that cannot keep up makes it slower for all, to half.
## All have the same record of the game, so one who was lost gets what he missed,
## and when the host is gone the next player goes on as the host.

signal changed                             # the players, the status or the games that were found
signal said(player: int, text: String)
signal differs(player: int, step: int)     # his game is no longer the same as the host's
signal ended(why: String)

const PORT := 8452
const FOUND_PORT := 8453                   # (UDP: "here is a game")
const SPARE_PORTS := 6                     # above it, for more copies on one computer
const FOUND_EVERY := 1000
const FOUND_GONE := 5000
const MOST_FOUND := 64
const MOST_FROM_ONE := 4
const PROTOCOL := 2
const MOST_PLAYERS := 24
const MOST_KNOWN := 128                    # with those who have left the game that runs
const MOST_NAME := 24
const MOST_TEXT := 240
const MOST_WORDS := 1024
const MOST_ORDER := 16384
const MOST_WAITING := 262144               # bytes of one player's orders that are not in a step yet
const PIECE := 262144                      # of the record, at once
const TEXTS := 6                           # from one player in TEXTS_MSEC
const TEXTS_MSEC := 6000
const RETURNS := 12                        # of one player in RETURNS_MSEC
const RETURNS_MSEC := 600000
const PING_MSEC := 1000
const MOST_AHEAD := 90                     # steps played before they are known
const AGAIN_USEC := 10000.0                # for playing them again, at most, in one frame

# when the host is gone
const HOST_MSEC := 12000                   # for the host that was
const PLAYER_MSEC := 18000                 # for a player who may take over
const AGAIN_MSEC := 400
const GATHER_MSEC := 14000
const TAIL_MSEC := 6000
const MOST_TAIL := 130                     # steps that one of the others may have more

# how fast it goes when a machine cannot keep up
const SLOWEST := 0.5
const FALL := 0.5                          # of full speed, a second
const CLIMB := 0.05
const HOLD_SECONDS := 10.0                 # so far behind, and all stand still
const HOLD_LIMIT := 300.0                  # seconds one player may slow the others; then he no longer counts
const STUCK_MSEC := 30000

enum { IDLE, JOINING, LOBBY, PLAYING, LOST, GATHERING }
enum { JOIN, ORDER, HASH, SAY, WORDS, PONG, TAIL, BYE, NO, IN, PLAYERS, START, STEPS, STEP, DIFFERS, PAUSED, STATUS, PING, TAIL_ASK, WHERE, VALUES }
## What a message holds after its number; anything else is no message.
const FROM_GUEST := {
	JOIN: [TYPE_STRING, TYPE_STRING, TYPE_PACKED_BYTE_ARRAY, TYPE_INT, TYPE_INT, TYPE_DICTIONARY],  # which game, name, secret, match, steps he has, his words
	ORDER: [TYPE_MAX, TYPE_INT], WHERE: [TYPE_INT], HASH: [TYPE_INT, TYPE_INT], SAY: [TYPE_STRING], WORDS: [TYPE_DICTIONARY], PONG: [TYPE_INT, TYPE_INT],
	TAIL: [TYPE_INT, TYPE_ARRAY], BYE: []}
const FROM_HOST := {
	NO: [TYPE_STRING], IN: [TYPE_INT], PLAYERS: [TYPE_INT, TYPE_ARRAY], START: [TYPE_INT, TYPE_DICTIONARY], STEPS: [TYPE_INT, TYPE_ARRAY],
	STEP: [TYPE_INT, TYPE_PACKED_BYTE_ARRAY], DIFFERS: [TYPE_INT, TYPE_INT], PAUSED: [TYPE_BOOL], STATUS: [TYPE_STRING], PING: [TYPE_INT],
	TAIL_ASK: [TYPE_INT], WHERE: [TYPE_INT, TYPE_INT], VALUES: [TYPE_INT, TYPE_DICTIONARY, TYPE_DICTIONARY], BYE: [], SAY: [TYPE_INT, TYPE_STRING]}

## Number -> {"name", "here", "ping", and what he said with change()}. The host is one of them.
var players := {}
var me := -1
var hosting := false
var games := []                            # found by look(): {"name", "address", "port", "players", "playing"}
var status := ""                           # what to show: whom it waits for, what is being done
var paused := false
var replay := CommandReplay.new()          # the game so far
var only_here := true                      # nothing but this computer, until a player asks to play with others
var seat_path := "user://online.seat"      # what a player comes back with after a crash

var _state := IDLE
var _wire: Wire
var _rate := 30
var _clock := 0.0
var _name := ""
var _words := {}
var _match := 0
var _secret := PackedByteArray()
var _roster := {}                          # number -> {"mark" (his secret's hash), "address", "up"}
var _in := {}                              # number: in the game, by its record
var _there := {}                           # host: the same, with what the next step will say of it
var _host_number := 0
var _address := ""                         # whom this copy joined
var _port := PORT
var _line := -1                            # guest: the connection to the host
var _guests := {}                          # host: connection -> Guest
var _next_number := 1
var _orders := {}                          # host: number -> [[order's size, order], ...]
var _returns := {}
var _texts := {}
var _ping_at := 0
var _said_status := ""
var _share := 1.0                          # of full speed
var _mine := []                            # guest: [[step, order], ...] of his that are in no step yet
var _ahead := []                           # how many steps it was lately until the host had something
var _window := 0                           # most steps played before they are known
var _asked_at := 0
var _told := 0                             # the last step whose hash the host was told
var _hold := ""

var _targets: Array = []                   # [number, address, how long to try, how many refusals]
var _target := -1
var _until := 0
var _again := 0
var _refused := 0
var _were := 0                             # how many played when the host was lost
var _expected := []
var _tail_of := -1
var _last_seat := ""

var _speaks: PacketPeerUDP
var _hears: PacketPeerUDP
var _speak_at := 0
var _heard := {}


## A player's connection, as the host knows it.
class Guest:
	var number := 0
	var line := 0
	var step := 0                          # where his game is
	var have := -1                         # (gathering) steps he has of this match, -1: none
	var up := true                         # has caught up since he came
	var could := 1.0                       # the share of full speed he is held to
	var wait := 10.0                       # seconds until more is tried
	var fell := -1000.0
	var climbed := true
	var held := 0.0
	var barred := false
	var lag := 0                           # steps he is behind
	var lag_before := 0                    # a second ago
	var answered := false                  # the last ping
	var moved_at := 0
	var told_differs := false


# ---- what a game calls ----

## What the game does: begin(setup) makes its world, step(orders) does the orders
## ([[player, order], ...]) and one step, hash_now() is its state as a number.
func run(begin: Callable, step: Callable, hash_now := Callable(), steps_a_second := 30) -> void:
	replay.run(begin, step, hash_now)
	_rate = steps_a_second


## "" or why not.
func host(player_name: String, port := PORT) -> String:
	leave()
	_wire = Wire.new()
	var failed := _wire.listen(_bind_address(), port, MOST_PLAYERS + 8)
	if failed != "":
		_wire = null
		return failed
	_port = port
	_secret = Crypto.new().generate_random_bytes(16)
	_be_host(player_name, LOBBY)
	_announce()
	return ""


## With no address: back to the last game, whoever hosts it now. "" or why not; whether he is let in shows in `changed` or `ended`.
func join(player_name: String, address := "", port := PORT) -> String:
	leave()
	_name = _clean(player_name, MOST_NAME)
	if address.count(":") == 1:           # with its port
		port = address.get_slice(":", 1).to_int()
		address = address.get_slice(":", 0)
	_port = port
	_secret = Crypto.new().generate_random_bytes(16)
	var seat := _read_seat()
	if not seat.is_empty() and (address == "" or address in seat[2]):
		_secret = seat[0]
		_port = seat[1] if address == "" else port
	if address != "":
		only_here = only_here and _here(address)   # (he who goes to another's game may have to host it)
		_targets = [[-1, address.strip_edges(), HOST_MSEC, 2]]
	else:
		for place in seat[2] if not seat.is_empty() else []:
			_targets.append([-1, place, HOST_MSEC, 8])
	if _targets.is_empty():
		return "There is no game to come back to."
	_state = JOINING
	_next_target(Time.get_ticks_msec())
	return ""


func leave() -> void:
	if _wire != null:
		if hosting:
			_all([BYE])
		elif _line >= 0:
			_wire.say(_line, [BYE])
		_wire.stop()
	_wire = null
	if _speaks != null:
		_speaks.close()
		_speaks = null
	_state = IDLE
	hosting = false
	me = -1
	players = {}
	paused = false
	_share = 1.0
	_hold = ""
	_roster = {}
	_in = {}
	_guests = {}
	_orders = {}
	_returns = {}
	_texts = {}
	_targets = []
	_target = -1
	_tail_of = -1
	_line = -1
	_match = 0
	_next_number = 1
	_set_status("")


## The host, or one who plays alone: all begin(setup). setup.players are the numbers of those who play.
func start(setup := {}) -> void:
	if _state == IDLE:
		_be_host("", LOBBY)
	if not hosting or not _state in [LOBBY, PLAYING]:
		return
	for number in players.keys():
		if not players[number].here:       # (another game: who left the last one is not in it)
			players.erase(number)
			_roster.erase(number)
	_orders = {}
	paused = false
	_match = randi() << 20 | randi() >> 12
	setup = setup.duplicate()
	setup["players"] = players.keys()
	if not setup.has("seed"):
		setup["seed"] = randi()
	_state = PLAYING
	_clock = 0.0
	for guest in _guests.values():
		guest.up = true
		guest.step = 0
		guest.told_differs = false
		guest.moved_at = Time.get_ticks_msec()
		_wire.say(guest.line, [START, _match, setup])
	_there = {}
	for number in players:
		_there[number] = true
	_begin(setup)
	_send_players()


func is_playing() -> bool:
	return _state in [PLAYING, LOST, GATHERING]


## An order of this player's, for the next step: anything of numbers, text, vectors, arrays and dictionaries.
func give(order: Variant) -> void:
	if _state != PLAYING:
		return
	if CommandReplay._pack(order).size() > MOST_ORDER:
		push_error("An order is at most %d bytes." % MOST_ORDER)
	elif hosting:
		_take_order(me, order, 0)
	else:
		# for the step he is at, and so it is done there at once; or for the first that the host can still do it in
		var step := replay.get_step() + maxi(_lead() - _window, 0)
		if not _mine.is_empty():
			step = maxi(step, _mine.back()[0])
		_mine.append([step, order])
		_wire.say(_line, [ORDER, order, step if _window > 1 else 0])


## In a step: whether a sound or a sight is to be now. Not if it was already, when the step was played before: if online.once("shot"): $Shot.play()
func once(what: String, at := Vector3.INF) -> bool:
	return CommandAgain.once(what, at)


## In a step, in place of queue_free(): the node goes, and comes back if it turns out that it should not have.
func remove(node: Node) -> void:
	if replay._past != null:
		replay._past.remove(node)
	else:
		node.queue_free()


## What the others are to know of this player: {"ready": true, "colour": 2}.
func change(words: Dictionary) -> void:
	var all := _words.merged(words, true)
	if CommandReplay._pack(all).size() > MOST_WORDS:
		push_error("What is told of a player is at most %d bytes." % MOST_WORDS)
		return
	_words = all
	if hosting:
		_take_words(me, _words)
	elif _line >= 0 and me >= 0:
		_wire.say(_line, [WORDS, _words])


func say(text: String) -> void:
	text = _clean(text, MOST_TEXT)
	if text == "" or me < 0:
		return
	if hosting:
		_all([SAY, me, text])
		said.emit(me, text)
	elif _line >= 0:
		_wire.say(_line, [SAY, text])


## The host's.
func pause(on := true) -> void:
	if hosting and _state == PLAYING and on != paused:
		paused = on
		_all([PAUSED, on])
		changed.emit()


## The host's: sends one away.
func kick(player: int, why := "") -> void:
	var guest := _guest_of(player)
	if guest == null:
		return
	_turn_away(guest.line, why if why != "" else "The host has sent you away.")
	_forget(guest.line)
	_roster.erase(player)                  # (his secret is worth nothing any more)
	players.erase(player)
	_send_players()


## Looks for games in the local network, or stops.
func look(on := true) -> String:
	if not on or _hears != null:
		if not on and _hears != null:
			_hears.close()
			_hears = null
			_heard = {}
			games = []
		return ""
	# (another copy on this computer has the port: that one's spare ports are told too)
	for spare in SPARE_PORTS + 1:
		var socket := PacketPeerUDP.new()
		if socket.bind(FOUND_PORT + spare, "127.0.0.1" if _only_here() or spare > 0 else "0.0.0.0", 65536) == OK:
			_hears = socket
			return ""
	return "Games in this network cannot be looked for. Joining by address still works."


# ---- every frame ----

func _init() -> void:
	process_mode = PROCESS_MODE_ALWAYS


func _exit_tree() -> void:
	leave()
	look(false)


func _process(delta: float) -> void:
	var now := Time.get_ticks_msec()
	_find(now)
	if replay._past != null:
		replay._past.undraw()
	if _wire != null:
		var wire := _wire
		for event in wire.poll(now):
			if _wire != wire:
				break                      # (what is left is of a connection there is no more)
			if hosting:
				_host_event(event[0], event[1], event[2], now)
			else:
				_guest_event(event[0], event[1], event[2], now)
	if _state in [JOINING, LOST]:
		_search(now)
	elif _state == GATHERING:
		_gather(now)
	if hosting and _wire != null and now >= _ping_at:
		_look_at_guests(now)
		_ping_at = now + PING_MSEC
	if _state == PLAYING:
		_go(minf(delta, 0.25))
		if replay._past != null:
			replay._past.draw()


func _go(delta: float) -> void:
	var began := Time.get_ticks_usec()
	if hosting:
		if _behind(began) or paused:
			return
		_pace(delta)
		_clock = minf(_clock + delta * _rate * _share, 4.0) if _hold == "" else 0.0
		while _clock >= 1.0 and _state == PLAYING and not paused:
			_clock -= 1.0
			_close_step()
			if Time.get_ticks_usec() - began > 50000:
				_clock = minf(_clock, 1.0)  # (slower than time: then that is how fast it goes)
		return
	var trouble := replay._mend(_guess)
	if trouble != "":
		return _guess_no_more(trouble)
	var waiting := replay.get_size() - replay.get_step()
	if waiting > _rate:
		_behind(began)
		return
	if began - _asked_at > 250000:
		_asked_at = began
		_wire.say(_line, [WHERE, replay.get_size()])
	# He plays ahead of what is known, so far that his orders get to the host in time. Where that cannot be, two steps are kept in
	# hand, so that one that is late on its way is not seen.
	_window = mini(replay._most_again(AGAIN_USEC), MOST_AHEAD)
	var ahead := mini(_lead(), _window) if _window > 1 else -2
	_clock = minf(_clock + delta * _rate * (1.0 + clampf((waiting + ahead) * 0.1, -0.2, 1.0)), 4.0)
	while _clock >= 1.0:
		_clock -= 1.0
		if not replay.next():
			if _window < 2 or paused or replay.get_step() - replay.get_size() >= _window:
				_clock = 0.0
				break
			trouble = replay._guess(_guess)
			if trouble != "":
				return _guess_no_more(trouble)
	_tell_hash()


func _guess_no_more(why: String) -> void:
	_window = 0
	push_warning("Others' orders are waited for: %s." % why)
	replay._rebuild()


## How many steps ahead of the host's record orders are given.
func _lead() -> int:
	var sorted := _ahead.duplicate()
	sorted.sort()
	# (those that take longer than most come a step late, and are put right)
	return 0 if sorted.is_empty() else sorted[sorted.size() * 3 / 4] + 2


func _guess(step: int) -> PackedByteArray:
	var orders := []
	for one in _mine:
		if maxi(one[0], replay.get_size()) == step:
			orders.append([me, one[1]])
	return CommandReplay._pack(orders) if not orders.is_empty() else PackedByteArray()


## Makes what steps it can of those there are, as fast as it can. False: none are left.
func _behind(began: int) -> bool:
	CommandAgain.set_quiet(true)
	while replay.next():
		_tell_hash()
		if Time.get_ticks_usec() - began > 14000:
			break
	CommandAgain.set_quiet(false)
	return replay.get_step() < replay.get_size()


func _tell_hash() -> void:
	while _told + CommandReplay.EVERY <= mini(replay.get_step(), replay.get_size()):
		_told += CommandReplay.EVERY
		if _line >= 0 and replay._hashes.has(_told):
			_wire.say(_line, [HASH, _told, replay._hashes[_told]])


func _set_status(text: String) -> void:
	if status != text:
		status = text
		changed.emit()
	if hosting and _said_status != text:
		_said_status = text
		_all([STATUS, text])


func _end(why: String) -> void:
	leave()
	ended.emit(why)


# ---- the game's record ----

func _begin(setup: Dictionary) -> void:
	_in = {}
	for number in setup.get("players", []):
		_in[number] = true
	_mine = []
	_told = -CommandReplay.EVERY
	if _wire != null:
		replay._keep_past()
	else:
		replay._past = null
	replay.start(setup)
	_tell_hash()
	_keep_seat()


## One step more of the record, on every machine. False: this is no step.
func _record(bytes: PackedByteArray) -> bool:
	if not bytes.is_empty():
		if not CommandReplay._good_orders(bytes):
			return false
		for order in CommandReplay._unpack(bytes)[0]:
			if order[1] is String and order[1] == "joined":
				_in[order[0]] = true
			elif order[1] is String and order[1] == "left":
				_in.erase(order[0])
			elif order[0] == me:
				_mine.pop_front()
	replay._keep(bytes)
	return true


func _pieces(from: int) -> Array:
	var steps := []
	var size := 0
	for step in range(from, replay.get_size()):
		var bytes: PackedByteArray = replay._orders.get(step, PackedByteArray())
		steps.append(bytes)
		size += bytes.size() + 8
		if size > PIECE:
			return [steps, step + 1]
	return [steps, replay.get_size()]


# ---- the host ----

func _be_host(player_name: String, state: int) -> void:
	hosting = true
	me = 0
	_host_number = 0
	_name = _clean(player_name, MOST_NAME)
	_state = state
	_roster = {0: {"mark": _hash(_secret), "address": "", "up": true}}
	players = {0: _row(_name, _words)}
	changed.emit()


func _row(player_name: String, words: Dictionary) -> Dictionary:
	var row := words.duplicate(true)
	row.merge({"name": player_name, "here": true, "ping": 0}, true)
	return row


func _host_event(line: int, what: String, message: Array, now: int) -> void:
	if what == "closed":
		_forget(line)
		return
	if what != "message":
		return
	if not _fits(message, FROM_GUEST):
		if _guests.has(line):
			kick(_guests[line].number, "Something came that is no message of this game.")
		else:
			_wire.hang_up(line)
		return
	if not _guests.has(line):
		if message[0] == JOIN:
			_let_in(line, message, now)
		else:
			_wire.hang_up(line)
		return
	var guest: Guest = _guests[line]
	match message[0]:
		JOIN:
			kick(guest.number)
		ORDER:
			if _state == PLAYING and not _take_order(guest.number, message[1], message[2]):
				kick(guest.number, "Too much was sent at once.")
		HASH:
			var own: Variant = replay._hashes.get(message[1])
			if own is int and own != message[2] and not guest.told_differs:
				guest.told_differs = true
				_all([DIFFERS, guest.number, message[1]])
				if replay._past != null and replay._past.has(message[1]):
					_wire.say(line, [VALUES, message[1], replay._past.values(message[1] - CommandReplay.EVERY), replay._past.values(message[1])])
				differs.emit(guest.number, message[1])
		WHERE:
			_wire.say(line, [WHERE, message[1], replay.get_size()])
			_heard_step(guest, message[1], now)
		SAY:
			var text := _clean(message[1], MOST_TEXT)
			if text != "" and _within(_texts, guest.number, now, TEXTS, TEXTS_MSEC):
				_all([SAY, guest.number, text])
				said.emit(guest.number, text)
		WORDS:
			_take_words(guest.number, message[1])
		PONG:
			_heard_step(guest, message[2], now)
			if players.has(guest.number):
				players[guest.number].ping = clampi(now - message[1], 0, 60000)
		TAIL:
			if _tail_of == guest.number and _state == GATHERING:
				_take_tail(guest, message[1], message[2])
		BYE:
			_wire.hang_up(line)
			_forget(line)


func _let_in(line: int, message: Array, now: int) -> void:
	if message[1] != _which_game():
		_turn_away(line, "The host plays another game or version: %s. Yours is %s." % [_which_game(), _clean(message[1], 100)])
		return
	var secret: PackedByteArray = message[3]
	var mark := _hash(secret)
	var number := -1
	for known in _roster:
		# (a guest could guess at a place; sixteen bytes are not guessed)
		if known != me and secret.size() == 16 and _roster[known].mark == mark:
			number = known
	if number >= 0 and not _within(_returns, number, now, RETURNS, RETURNS_MSEC):
		_turn_away(line, "You have come back too often: wait a few minutes.")
		return
	if number < 0 and (_state == GATHERING or _guests.size() + 1 >= MOST_PLAYERS or players.size() >= MOST_KNOWN or secret.size() != 16):
		_turn_away(line, "The game is full." if _state != GATHERING else "The game is changing hosts: try again in a moment.")
		return
	var old := _guest_of(number)
	if old != null:
		_wire.hang_up(old.line)            # (that one is dead, and nobody has noticed yet)
		_forget(old.line)
	var known_name: String = players[number].name if players.has(number) else _free_name(_clean(message[2], MOST_NAME))
	if number < 0:
		number = _next_number
		_next_number += 1
	_roster[number] = {"mark": mark, "address": _seen_address(_wire.address_of(line)), "up": _state == LOBBY}
	var words: Dictionary = message[6] if CommandReplay._pack(message[6]).size() <= MOST_WORDS else {}
	players[number] = _row(known_name, words)
	var guest := Guest.new()
	guest.number = number
	guest.line = line
	guest.moved_at = now
	guest.up = _state == LOBBY
	guest.have = message[5] if message[4] == _match and message[5] >= 0 else -1
	_guests[line] = guest
	_wire.trust(line)
	_wire.say(line, [IN, number])
	if _state == PLAYING:
		_catch_up(guest)
	_send_players()


## The record from where he has it; from the beginning if he has what there is not.
func _catch_up(guest: Guest) -> void:
	if guest.have < 0 or guest.have > replay.get_size():
		guest.have = 0
		_wire.say(guest.line, [START, _match, replay.get_setup()])
	guest.step = guest.have
	guest.moved_at = Time.get_ticks_msec()
	while guest.have < replay.get_size():
		var piece := _pieces(guest.have)
		_wire.say(guest.line, [STEPS, guest.have, piece[0]])
		guest.have = piece[1]
	_wire.say(guest.line, [PAUSED, paused])
	_wire.say(guest.line, [STATUS, status])
	if not _there.has(guest.number):
		_there[guest.number] = true
		_queue(guest.number, "joined", 0)


func _forget(line: int) -> void:
	var guest: Guest = _guests.get(line)
	if guest == null:
		return
	_guests.erase(line)
	if is_playing():
		if _state == PLAYING and _there.erase(guest.number):
			_queue(guest.number, "left", 0)
		if players.has(guest.number):
			players[guest.number].here = false
	else:
		players.erase(guest.number)
		_roster.erase(guest.number)
	_send_players()


func _turn_away(line: int, why: String) -> void:
	_wire.say(line, [NO, why])
	_wire.hang_up(line)


func _guest_of(number: int) -> Guest:
	for guest in _guests.values():
		if guest.number == number:
			return guest
	return null


func _take_order(number: int, order: Variant, step: int) -> bool:
	var size := CommandReplay._pack(order).size()
	# (those two are said of a player, not by him)
	if size == 0 or size > MOST_ORDER or (order is String and order in ["joined", "left"]):
		return size <= MOST_ORDER
	return _queue(number, order, size, mini(step, replay.get_size() + 2 * _rate))


func _queue(number: int, order: Variant, size: int, step := 0) -> bool:
	if not _orders.has(number):
		_orders[number] = []
	var waiting := size
	for one in _orders[number]:
		waiting += one[0]
	if waiting > MOST_WAITING:
		return false
	_orders[number].append([size, order, step])
	return true


func _close_step() -> void:
	var orders := []
	for number in _orders.keys():
		# what is more than one large order from one player goes with the next steps
		var bytes := 0
		while not _orders[number].is_empty() and _orders[number][0][2] <= replay.get_size() and (bytes == 0 or bytes + _orders[number][0][0] <= MOST_ORDER):
			var one: Array = _orders[number].pop_front()
			bytes += one[0]
			orders.append([number, one[1]])
		if _orders[number].is_empty():
			_orders.erase(number)
	var bytes := CommandReplay._pack(orders) if not orders.is_empty() else PackedByteArray()
	_all([STEP, replay.get_size(), bytes])
	_record(bytes)
	replay.next()


func _take_words(number: int, words: Dictionary) -> void:
	if players.has(number) and CommandReplay._pack(words).size() <= MOST_WORDS:
		var row := _row(players[number].name, words)
		row.ping = players[number].ping
		players[number] = row
		_send_players()


func _send_players() -> void:
	if not hosting:
		return
	var rows := []
	for number in players:
		var row: Dictionary = players[number]
		var known: Dictionary = _roster.get(number, {"mark": PackedByteArray(), "address": "", "up": false})
		rows.append([number, row, known.mark, known.address, known.up])
	_all([PLAYERS, me, rows])
	if _state == PLAYING:
		_keep_seat()
	changed.emit()


func _all(message: Array) -> void:
	if _wire == null or _guests.is_empty():
		return
	var bytes := CommandReplay._pack(message)
	for guest in _guests.values():
		_wire.send(guest.line, bytes)


func _heard_step(guest: Guest, step: int, now: int) -> void:
	if step > guest.step:
		guest.moved_at = now
	guest.step = step
	guest.lag = replay.get_size() - step
	guest.answered = true


## Once a second: pings, and who cannot keep up.
func _look_at_guests(now: int) -> void:
	var seconds := now / 1000.0
	_hold = ""
	for guest in _guests.values():
		if not guest.answered:
			guest.lag = replay.get_size() - guest.step
		guest.answered = false
		var more: int = guest.lag - guest.lag_before
		guest.lag_before = guest.lag
		if _state == PLAYING and not guest.up and guest.lag < _rate:
			guest.up = true
			if _roster.has(guest.number):
				_roster[guest.number].up = true
		if _state != PLAYING or not guest.up or guest.barred:
			continue
		if guest.lag > _rate * HOLD_SECONDS:
			_hold = "Waiting for %s" % players[guest.number].name
			if now - guest.moved_at > STUCK_MSEC:
				_wire.hang_up(guest.line)
				_forget(guest.line)
				break
		# (far behind and falling further: what he did in the last second, and a little less)
		if guest.lag > _rate + int(players[guest.number].ping) * _rate / 1000 and more >= 0:
			guest.could = clampf((_share - float(more) / _rate) * 0.95, SLOWEST, guest.could)
			# (every time that more was too much it is tried half as often)
			if guest.climbed and guest.fell > 0.0:
				guest.wait = minf(guest.wait * 2.0, 240.0)
			guest.climbed = false
			guest.fell = seconds
		elif guest.lag < _rate and guest.could < 1.0 and seconds - guest.fell > guest.wait:
			guest.climbed = true
			guest.could = minf(guest.could + CLIMB, 1.0)
	_all([PING, now])
	_send_players()


func _pace(delta: float) -> void:
	var target := 1.0
	var slowest: Guest = null
	for guest in _guests.values():
		if guest.up and not guest.barred and guest.could < target:
			target = guest.could
			slowest = guest
	for guest in _guests.values():
		if guest == slowest or (_hold != "" and guest.lag > _rate * HOLD_SECONDS):
			guest.held += delta
			guest.barred = guest.barred or guest.held >= HOLD_LIMIT
		else:
			guest.held = maxf(guest.held - delta * 0.25, 0.0)
	_share = move_toward(_share, target, delta * (FALL if target < _share else CLIMB))
	_set_status(_hold if _hold != "" else "Slower, for %s" % players[slowest.number].name if slowest != null and _share < 0.97 else "")


# ---- a guest ----

func _guest_event(line: int, what: String, message: Array, now: int) -> void:
	match what:
		"open":
			_line = line
			_wire.say(line, [JOIN, _which_game(), _name, _secret, _match, replay.get_size() if _state == LOST else -1, _words])
		"closed":
			_line = -1
			if _state in [JOINING, LOST]:
				_again = now + AGAIN_MSEC
				# (a machine that answers, but not on that port: who is to take over may not have begun yet, the host that was will not)
				_refused += int(message[0] == "nobody")
				if _refused >= _targets[_target][3]:
					_next_target(now)
			elif _state == PLAYING:
				_lose_host(false, now)
			else:
				_end("The connection to the host was lost.")
		"message":
			if line != _line or not _fits(message, FROM_HOST) or not _from_host(message, now):
				if _state in [LOST, JOINING]:
					_next_target(now)
				elif _wire != null:
					_end("The host sent something that is no message of this game.")


func _from_host(message: Array, now: int) -> bool:
	match message[0]:
		NO:
			# (the host's word is the end; a player's who may have taken over is not)
			if _state == LOST and _targets[_target][0] != _host_number:
				_next_target(now)
			else:
				_end(_clean(message[1], MOST_TEXT))
		IN:
			if not _state in [JOINING, LOST] or (_state == LOST and message[1] != me):
				return false
			me = message[1]
			_address = _targets[_target][1]
			_wire.trust(_line)
			_state = PLAYING if _state == LOST else LOBBY
			_set_status("")
			changed.emit()
		PLAYERS:
			return _read_players(message[1], message[2])
		START:
			if not _state in [LOBBY, PLAYING]:
				return false
			_match = message[1]
			_state = PLAYING
			_clock = 0.0
			_begin(message[2])
			changed.emit()
		STEPS:
			if _state != PLAYING or message[1] != replay.get_size():
				return false
			for bytes in message[2]:
				if not bytes is PackedByteArray or not _record(bytes):
					return false
		STEP:
			return _state == PLAYING and message[1] == replay.get_size() and _record(message[2])
		DIFFERS:
			differs.emit(message[1], message[2])
		PAUSED:
			paused = message[1]
			changed.emit()
		STATUS:
			_set_status(_clean(message[1], MOST_TEXT))
		PING:
			_wire.say(_line, [PONG, message[1], mini(replay.get_step(), replay.get_size())])
		WHERE:
			_ahead.append(message[2] - message[1])
			if _ahead.size() > 16:
				_ahead.pop_front()
		VALUES:
			_say_what_differs(message[1], message[2], message[3])
		TAIL_ASK:
			if message[1] >= 0 and message[1] < replay.get_size():
				_wire.say(_line, [TAIL, message[1], _pieces(message[1])[0]])
		SAY:
			said.emit(message[1], _clean(message[2], MOST_TEXT))
		BYE:
			if _state == PLAYING:
				_lose_host(true, now)
			else:
				_end("The host has left.")
	return true


## The first thing that is not as the host has it, and was when they were last the same.
func _say_what_differs(step: int, before: Dictionary, then: Dictionary) -> void:
	if replay._past == null:
		return
	var mine_before := replay._past.values(step - CommandReplay.EVERY)
	var mine := replay._past.values(step)
	var words := "After step %d this game is no longer the host's" % step
	for path in then:
		if mine.get(path) != then[path] and mine_before.get(path) == before.get(path):
			words += ": %s is %s here and %s there" % [_clean(str(path), 100), mine.get(path, "nothing"), _clean(str(then[path]), 100)]
			break
	push_error(words + ". A step may do nothing that differs between machines.")
	_set_status(words)
	if _window > 1:
		_window = 0
		replay._rebuild()


func _read_players(host_number: int, rows: Array) -> bool:
	var read := {}
	var roster := {}
	if rows.size() > MOST_KNOWN:
		return false
	for one in rows:
		if not one is Array or not _alike(one, [TYPE_INT, TYPE_DICTIONARY, TYPE_PACKED_BYTE_ARRAY, TYPE_STRING, TYPE_BOOL]):
			return false
		var row: Dictionary = one[1]
		if not row.get("name") is String or not row.get("here") is bool or not row.get("ping") is int or (one[3] != "" and not one[3].is_valid_ip_address()):
			return false
		row.name = _clean(row.name, MOST_NAME)
		read[one[0]] = row
		roster[one[0]] = {"mark": one[2], "address": one[3], "up": one[4]}
	players = read
	_roster = roster
	_host_number = host_number
	_keep_seat()
	changed.emit()
	return true


# ---- the host is gone ----
# Everybody knows who plays and where. They try the host that was, then the
# players by their numbers: that order is the agreement. The first of them that
# is there takes over, with at least half of those who played, so that one whose
# own network is down does not go on alone (of two, either is half: both do).

func _lose_host(it_said_so: bool, now: int) -> void:
	_state = LOST
	replay._unguess()
	_mine = []
	_targets = []
	_line = -1
	var order := _in.keys().filter(func(number: int) -> bool: return players.has(number) and players[number].here)
	order.sort()
	_were = order.size()
	_expected = order.filter(func(number: int) -> bool: return number != me and number != _host_number)
	if not it_said_so:
		_targets.append([_host_number, _address, HOST_MSEC, 2])
	for number in order:
		# (one who is still catching up is no host)
		if number != _host_number and _roster.has(number) and (_roster[number].up or number == me):
			_targets.append([number, _roster[number].address if _roster[number].address != "" else _address, PLAYER_MSEC, 1000])
	_target = -1
	_next_target(now)


func _next_target(now: int) -> void:
	_target += 1
	_refused = 0
	if _target >= _targets.size():
		_end("Nobody answers there." if _state == JOINING else "The host is gone, and nobody who could go on as the host can be reached.")
		return
	if _state == LOST and _targets[_target][0] == me:
		_take_over(now)
		return
	_until = now + int(_targets[_target][2])
	_dial(now)
	if _state == LOST:
		_set_status("The host is gone. Trying to reach %s" % players[_targets[_target][0]].name)


func _dial(now: int) -> void:
	_again = now + 60000                   # (when this one has failed: sooner)
	_line = -1
	if _wire != null:
		_wire.stop()
	_wire = Wire.new()
	_wire.call_up(_targets[_target][1], _port)


func _search(now: int) -> void:
	if now > _until:
		_next_target(now)
	elif now >= _again:
		_dial(now)


func _take_over(now: int) -> void:
	_wire.stop()
	_wire = Wire.new()
	var failed := _wire.listen(_bind_address(), _port, MOST_PLAYERS + 8)
	if failed != "":
		_end("The host is gone, and this copy cannot go on as the host: " + failed)
		return
	hosting = true
	_state = GATHERING
	_guests = {}
	_orders = {}
	_tail_of = -1
	_until = now + GATHER_MSEC
	for number in players:
		players[number].here = number == me
		_next_number = maxi(_next_number, number + 1)
	for known in _roster.values():
		# (who was on the machine of the host that was is now known by its address)
		if known.address == "" and not _here(_address):
			known.address = _address
	_host_number = me
	_set_status("The host is gone. Waiting for the others")


func _gather(now: int) -> void:
	if _behind(Time.get_ticks_usec()):
		return
	if _tail_of >= 0:
		if now < _again and _guest_of(_tail_of) != null:
			return
		if _guest_of(_tail_of) != null:
			_guest_of(_tail_of).have = -1  # (what he alone has cannot be had: he begins again)
		_tail_of = -1
	var missing := _expected.filter(func(number: int) -> bool: return _guest_of(number) == null)
	if not missing.is_empty() and now < _until:
		return
	if (_expected.size() - missing.size() + 1) * 2 < _were:
		_end("The host is gone, and too few of the players can be reached to go on.")
		return
	# one of them may have steps that were never heard of here
	for guest in _guests.values():
		var more: int = guest.have - replay.get_size()
		if more > 0 and more <= MOST_TAIL:
			_tail_of = guest.number
			_again = now + TAIL_MSEC
			_wire.say(guest.line, [TAIL_ASK, replay.get_size()])
			return
	_state = PLAYING
	_clock = 0.0
	_there = _in.duplicate()
	for number in _in:
		if number != me and _guest_of(number) == null:
			_there.erase(number)
			_queue(number, "left", 0)
	for guest in _guests.values():
		_catch_up(guest)
	_set_status("")
	_announce()
	_send_players()


func _take_tail(guest: Guest, from: int, steps: Array) -> void:
	_tail_of = -1
	var good := from == replay.get_size() and not steps.is_empty() and steps.size() <= MOST_TAIL
	for bytes in steps:
		good = good and bytes is PackedByteArray and (bytes.is_empty() or CommandReplay._good_orders(bytes))
	if not good:
		kick(guest.number)
		return
	for bytes in steps:
		_record(bytes)


# ---- coming back after a crash ----

func _keep_seat() -> void:
	if _match == 0 or seat_path == "" or _wire == null:
		return
	var places := [_address] if not hosting and _address != "" else []
	for known in _roster.values():
		if known.address != "" and not known.address in places:
			places.append(known.address)
	if places.is_empty():
		places = ["127.0.0.1"]
	var text := JSON.stringify([Marshalls.raw_to_base64(_secret), _port, places])
	if text == _last_seat:
		return
	_last_seat = text
	var file := FileAccess.open(seat_path, FileAccess.WRITE)
	if file != null:
		FileAccess.set_unix_permissions(seat_path, 0x180)   # (nobody else is to read it)
		file.store_string(text)


func _read_seat() -> Array:
	if seat_path == "" or not FileAccess.file_exists(seat_path):
		return []
	var read: Variant = JSON.parse_string(FileAccess.get_file_as_string(seat_path))
	if not read is Array or not _alike(read, [TYPE_STRING, TYPE_FLOAT, TYPE_ARRAY]):
		return []
	return [Marshalls.base64_to_raw(read[0]), int(read[1]), read[2].filter(func(place) -> bool: return place is String)]


# ---- games in the local network ----
# A host says once a second that it is there, in a packet that no router passes on.
# What is heard is anybody's word: joining goes the way it always does.

func _announce() -> void:
	if _speaks != null:
		return
	_speaks = PacketPeerUDP.new()
	_speaks.set_broadcast_enabled(true)
	if _speaks.bind(0, _bind_address() if _only_here() else "0.0.0.0") != OK:
		_speaks = null


func _find(now: int) -> void:
	if _speaks != null and now >= _speak_at:
		_speak_at = now + FOUND_EVERY
		var packet := CommandReplay._pack([_which_game(), _name, _port, players.size(), is_playing()])
		if not _only_here():
			_speaks.set_dest_address("255.255.255.255", FOUND_PORT)
			_speaks.put_packet(packet)
		for spare in SPARE_PORTS + 1:
			_speaks.set_dest_address("127.0.0.1", FOUND_PORT + spare)
			_speaks.put_packet(packet)
	if _hears == null:
		return
	for _i in mini(_hears.get_available_packet_count(), 64):
		var bytes := _hears.get_packet()
		var from := _hears.get_packet_ip().trim_prefix("::ffff:")
		var read := CommandReplay._unpack(bytes) if bytes.size() <= 512 else []
		if read.size() != 1 or not read[0] is Array or not _alike(read[0], [TYPE_STRING, TYPE_STRING, TYPE_INT, TYPE_INT, TYPE_BOOL]) or read[0][0] != _which_game() or read[0][2] < 1 or read[0][2] > 65535:
			continue
		var place := "%s|%d" % [from, read[0][2]]
		var same := _heard.values().filter(func(other: Dictionary) -> bool: return other.address == from).size()
		if _heard.has(place) or (_heard.size() < MOST_FOUND and same < MOST_FROM_ONE):
			_heard[place] = {"name": _clean(read[0][1], MOST_NAME), "address": from, "port": read[0][2], "players": read[0][3], "playing": read[0][4], "at": now}
	for place in _heard.keys():
		if now - int(_heard[place].at) > FOUND_GONE:
			_heard.erase(place)
	var list := _heard.values().map(func(game: Dictionary) -> Dictionary: return {"name": game.name, "address": game.address, "port": game.port, "players": game.players, "playing": game.playing})
	if list != games:
		games = list
		changed.emit()


# ---- little things ----

func _bind_address() -> String:
	return "127.0.0.1" if _only_here() else "*"


## (a game that ces runs is shut in: it meets nobody else)
func _only_here() -> bool:
	return only_here or OS.has_environment("COMMAND_PORT")


static func _here(address: String) -> bool:
	return address in ["", "127.0.0.1", "::1", "0:0:0:0:0:0:0:1", "localhost"]


static func _seen_address(address: String) -> String:
	return "" if _here(address) else address


## Who plays the same game in the same version can play together.
static func _which_game() -> String:
	return "%s %s, engine %s.%d" % [ProjectSettings.get_setting("application/config/name", ""), ProjectSettings.get_setting("application/config/version", ""), Engine.get_version_info().string, PROTOCOL]


static func _hash(bytes: PackedByteArray) -> PackedByteArray:
	return CommandReplay._digest(bytes) if not bytes.is_empty() else PackedByteArray()


static func _alike(values: Array, types: Array) -> bool:
	if values.size() != types.size():
		return false
	for i in types.size():
		if types[i] != TYPE_MAX and typeof(values[i]) != types[i]:
			return false
	return true


static func _fits(message: Array, shapes: Dictionary) -> bool:
	return not message.is_empty() and message[0] is int and shapes.has(message[0]) and _alike(message.slice(1), shapes[message[0]])


## Whether one did not do something more than `most` times in `msec`.
static func _within(times: Dictionary, who: int, now: int, most: int, msec: int) -> bool:
	var recent: Array = times.get(who, []).filter(func(at: int) -> bool: return now - at < msec)
	recent.append(now)
	times[who] = recent.slice(-most - 1)
	return recent.size() <= most


func _free_name(wanted: String) -> String:
	var taken := players.values().map(func(row: Dictionary) -> String: return row.name)
	var free := wanted if wanted != "" else "Player"
	var number := 2
	while free in taken:
		free = "%s %d" % [wanted.left(MOST_NAME - 3) if wanted != "" else "Player", number]
		number += 1
	return free


## One line, without what cannot be seen or turns the direction of text.
static func _clean(text: String, most: int) -> String:
	var out := ""
	for i in mini(text.length(), most * 2):
		var code := text.unicode_at(i)
		if code >= 32 and not (code >= 127 and code < 0xa0) and not (code >= 0x200b and code <= 0x200f) and not (code >= 0x2028 and code <= 0x202e) and not (code >= 0x2066 and code <= 0x2069) and code != 0xfeff and code != 0xfffd:
			out += text[i]
	return out.strip_edges().left(most)


# ---- connections ----

## Whole messages, in order, between a host and its guests: over TCP with TLS. A
## message is its length (four bytes) and that many bytes. One that is too long
## closes the connection before anything is kept for it; a guest may only send so
## much a second (more waits in its own socket); one that says nothing, or does
## not read what it is sent, is closed; one address may hold only so many.
class Wire:
	const MOST := 1048576                  # a message of the host's
	const MOST_OF_GUEST := 65536
	const MOST_OF_STRANGER := 2048         # until it is let in
	const BYTES_A_SECOND := 65536.0
	const BYTES_BURST := 1048576.0
	const MESSAGES_A_SECOND := 300.0
	const MESSAGES_BURST := 3000.0
	const MOST_UNSENT := 16777216
	const RECORD := 8192                   # One TLS record per write, including on Windows. A blocked write retries the same bytes.
	const IDLE_MSEC := 45000
	const STRANGER_MSEC := 8000
	const CONNECT_MSEC := 10000
	const LINGER_MSEC := 2000
	const MOST_OF_ADDRESS := 8
	const HANDSHAKES_A_SECOND := 10.0      # (the dear part of one that has not said who it is)
	const HANDSHAKES_BURST := 24.0

	class Line:
		var id := 0
		var tcp: StreamPeerTCP
		var tls: StreamPeerTLS
		var address := ""
		var open := false
		var trusted := false
		var since := 0
		var heard := 0
		var inbox := PackedByteArray()
		var outbox := PackedByteArray()
		var out_at := 0
		var writing := 0                   # a piece that has to be offered again as it was
		var bytes_left := BYTES_BURST
		var messages_left := MESSAGES_BURST
		var filled_at := 0

	static var _key: CryptoKey
	static var _certificate: X509Certificate

	var _server: TCPServer
	var _most := 0
	var _lines := {}
	var _closing := []                     # [line, until]: whose last bytes are still to go
	var _next := 1
	var _events := []                      # [line's id, "open", "message" or "closed", message or [why]]
	var _resolving := -1
	var _port := 0
	var _handshakes := HANDSHAKES_BURST
	var _handshakes_at := 0

	func listen(address: String, port: int, most: int) -> String:
		_server = TCPServer.new()
		_most = most
		var problem := _server.listen(port, address)
		if problem != OK:
			_server = null
			return "Port %d cannot be opened (%s): is another game using it?" % [port, error_string(problem)]
		if _key == null:
			# (made anew each time the game runs: it keeps out who listens, and the secrets of the players do the rest)
			_key = Crypto.new().generate_rsa(2048)
			_certificate = Crypto.new().generate_self_signed_certificate(_key, "CN=game", "20200101000000", "20400101000000")
		return ""

	func call_up(address: String, port: int) -> void:
		_port = port
		if address.is_valid_ip_address():
			_connect(address)
			return
		_resolving = IP.resolve_hostname_queue_item(address)
		if _resolving == IP.RESOLVER_INVALID_ID:
			_events.append([1, "closed", ["lost"]])

	func _connect(ip: String) -> void:
		var line := _new_line(StreamPeerTCP.new(), ip, Time.get_ticks_msec())
		if line.tcp.connect_to_host(ip, _port) != OK:
			_drop(line, "lost")

	func _new_line(tcp: StreamPeerTCP, address: String, now: int) -> Line:
		var line := Line.new()
		line.id = _next
		line.tcp = tcp
		line.address = address
		line.since = now
		_next += 1
		_lines[line.id] = line
		return line

	func poll(now: int) -> Array:
		if _resolving != -1 and IP.get_resolve_item_status(_resolving) != IP.RESOLVER_STATUS_WAITING:
			var ip := IP.get_resolve_item_address(_resolving) if IP.get_resolve_item_status(_resolving) == IP.RESOLVER_STATUS_DONE else ""
			IP.erase_resolve_item(_resolving)
			_resolving = -1
			if ip != "":
				_connect(ip)
			else:
				_events.append([1, "closed", ["lost"]])
		if _server != null:
			_accept(now)
		for line in _lines.values():
			_poll_line(line, now)
		for entry in _closing.duplicate():
			entry[0].tcp.poll()
			entry[0].tls.poll()
			if now > entry[1] or not _write(entry[0]) or entry[0].out_at >= entry[0].outbox.size():
				_closing.erase(entry)
				entry[0].tls.disconnect_from_stream()
				entry[0].tcp.disconnect_from_host()
		var events := _events
		_events = []
		return events

	func _accept(now: int) -> void:
		_handshakes = minf(_handshakes + (now - _handshakes_at) / 1000.0 * HANDSHAKES_A_SECOND, HANDSHAKES_BURST)
		_handshakes_at = now
		for _i in 16:
			if not _server.is_connection_available():
				return
			var tcp := _server.take_connection()
			var address := tcp.get_connected_host().trim_prefix("::ffff:")
			var same := _lines.values().filter(func(line: Line) -> bool: return line.address == address).size()
			if _lines.size() >= _most or same >= MOST_OF_ADDRESS or _handshakes < 1.0:
				tcp.disconnect_from_host()
				continue
			_handshakes -= 1.0
			var line := _new_line(tcp, address, now)
			line.tls = StreamPeerTLS.new()
			if line.tls.accept_stream(tcp, TLSOptions.server(_key, _certificate)) != OK:
				_drop(line, "lost")

	func _poll_line(line: Line, now: int) -> void:
		line.tcp.poll()
		var tcp := line.tcp.get_status()
		if tcp == StreamPeerTCP.STATUS_CONNECTING:
			if now - line.since > CONNECT_MSEC:
				_drop(line, "lost")
			return
		if tcp != StreamPeerTCP.STATUS_CONNECTED:
			_drop(line, "lost" if line.tls != null else "nobody")
			return
		if line.tls == null:
			line.tls = StreamPeerTLS.new()
			if line.tls.connect_to_stream(line.tcp, "game", TLSOptions.client_unsafe()) != OK:
				_drop(line, "nobody")
				return
		line.tls.poll()
		var status := line.tls.get_status()
		if status == StreamPeerTLS.STATUS_HANDSHAKING:
			if now - line.since > STRANGER_MSEC:
				_drop(line, "lost")
			return
		if status != StreamPeerTLS.STATUS_CONNECTED:
			_drop(line, "lost")
			return
		if not line.open:
			line.open = true
			line.heard = now
			line.filled_at = now
			line.tcp.set_no_delay(true)
			_events.append([line.id, "open", []])
		if not _read(line, now):
			return
		if not _write(line) or now - line.heard > IDLE_MSEC or (_server != null and not line.trusted and now - line.since > STRANGER_MSEC):
			_drop(line, "lost")

	## False when it is gone.
	func _read(line: Line, now: int) -> bool:
		var limited := _server != null
		var seconds := maxf(now - line.filled_at, 0) / 1000.0
		line.filled_at = now
		line.bytes_left = minf(line.bytes_left + seconds * BYTES_A_SECOND, BYTES_BURST)
		line.messages_left = minf(line.messages_left + seconds * MESSAGES_A_SECOND, MESSAGES_BURST)
		var most := 65536 if not limited else mini(65536, int(line.bytes_left)) if line.messages_left >= 1.0 else 0
		while most > 0:
			var there := mini(line.tls.get_available_bytes(), most)
			if there <= 0:
				break
			var got: Array = line.tls.get_partial_data(there)
			if got[0] != OK:
				_drop(line, "lost")
				return false
			line.inbox.append_array(got[1])
			line.bytes_left -= got[1].size()
			most -= got[1].size()
			line.heard = now
			line.tls.poll()                # (it hands out a record at a time)
			if got[1].is_empty() or line.tls.get_status() != StreamPeerTLS.STATUS_CONNECTED:
				break
		var largest := MOST if not limited else MOST_OF_GUEST if line.trusted else MOST_OF_STRANGER
		var at := 0
		while line.inbox.size() - at >= 4:
			var length := line.inbox.decode_u32(at)
			if length < 1 or length > largest:
				_drop(line, "lost")
				return false
			if line.inbox.size() - at - 4 < length or (limited and line.messages_left < 1.0):
				break
			line.messages_left -= 1.0
			var value := CommandReplay._unpack(line.inbox.slice(at + 4, at + 4 + length))
			# (what is none is handed on as an empty one: no shape fits it)
			_events.append([line.id, "message", value[0] if value.size() == 1 and value[0] is Array else []])
			at += 4 + length
			if limited and not line.trusted:
				break                      # one at a time until it is let in
		if at > 0:
			line.inbox = line.inbox.slice(at)
		return true

	func _write(line: Line) -> bool:
		if line.tls == null or line.tls.get_status() != StreamPeerTLS.STATUS_CONNECTED:
			return line.tls != null and line.tls.get_status() == StreamPeerTLS.STATUS_HANDSHAKING
		while line.out_at < line.outbox.size():
			# (a record that did not go out whole is offered again as it was, or bytes are lost)
			var piece := line.writing if line.writing > 0 else mini(line.outbox.size() - line.out_at, RECORD)
			var put: Array = line.tls.put_partial_data(line.outbox.slice(line.out_at, line.out_at + piece))
			if put[0] != OK:
				return false
			line.writing = piece if put[1] == 0 else 0
			if put[1] == 0:
				break
			line.out_at += put[1]
		if line.out_at > 0 and (line.out_at == line.outbox.size() or line.out_at > 1048576):
			line.outbox = line.outbox.slice(line.out_at)
			line.out_at = 0
		return true

	func _drop(line: Line, why: String) -> void:
		_lines.erase(line.id)
		if line.tls != null:
			line.tls.disconnect_from_stream()
		line.tcp.disconnect_from_host()
		_events.append([line.id, "closed", [why]])

	func say(id: int, message: Array) -> void:
		send(id, CommandReplay._pack(message))

	func send(id: int, bytes: PackedByteArray) -> void:
		if not _lines.has(id) or bytes.is_empty() or bytes.size() > MOST:
			return
		var line: Line = _lines[id]
		if line.outbox.size() - line.out_at + bytes.size() > MOST_UNSENT:
			_drop(line, "lost")
			return
		var length := PackedByteArray()
		length.resize(4)
		length.encode_u32(0, bytes.size())
		line.outbox.append_array(length)
		line.outbox.append_array(bytes)
		if line.open:
			_write(line)                   # (poll() says if it is gone)

	func trust(id: int) -> void:
		if _lines.has(id):
			_lines[id].trusted = true

	func address_of(id: int) -> String:
		return _lines[id].address if _lines.has(id) else ""

	## No "closed" comes of this one.
	func hang_up(id: int) -> void:
		if _lines.has(id):
			var line: Line = _lines[id]
			_lines.erase(id)
			if line.open:
				_closing.append([line, Time.get_ticks_msec() + LINGER_MSEC])
			else:
				line.tcp.disconnect_from_host()

	func stop() -> void:
		for id in _lines.keys():
			hang_up(id)
		for entry in _closing:
			_write(entry[0])
			entry[0].tls.disconnect_from_stream()
			entry[0].tcp.disconnect_from_host()
		_closing = []
		if _server != null:
			_server.stop()
			_server = null
		if _resolving != -1:
			IP.erase_resolve_item(_resolving)
			_resolving = -1
