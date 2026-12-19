class_name CommandReplay
extends RefCounted
## Keeps what every step of a game was given. A game that does the same with the
## same orders can then be played again, saved, gone on with, and looked at from
## any step: its beginning and its orders are all there is to keep.

signal differs(step: int)                  # played again, the game is not as it was at this step

const EVERY := 30                          # steps from one hash to the next
const MARK := "command replay 2"
const MARK_1 := "command replay 1"         # (the same, without a seed)
const MOST_BYTES := 1 << 28
const DEEPEST := 10
const TRIES := 8                           # steps of so many are played twice, to see that they can be
const TRY_EVERY := 120
const MOST_USEC := 5000.0                 # to keep a step, once in a while
const BLANK := {TYPE_VECTOR2: Vector2(), TYPE_VECTOR2I: Vector2i(), TYPE_VECTOR3: Vector3(), TYPE_VECTOR3I: Vector3i(), TYPE_COLOR: Color()}
const PARTS := {TYPE_VECTOR2: 2, TYPE_VECTOR2I: 2, TYPE_VECTOR3: 3, TYPE_VECTOR3I: 3, TYPE_COLOR: 4}

var _begin := Callable()
var _do := Callable()
var _hash := Callable()
var _setup := {}
var _orders := {}                          # step -> its orders as bytes, if it has any
var _hashes := {}                          # step -> the game's hash after so many
var _size := 0
var _at := 0
var _differs := false

# for CommandOnline, which plays steps before their orders are known, and again when those were others
var _past: CommandAgain                    # the game as it was some steps ago, if that is kept
var _guessed := {}                         # step -> the bytes it was played with before they were known
var _wrong := -1                           # the first of those that came otherwise
var _tries := 0
var _step_usec := -1.0                     # what a step takes
var _keep_usec := -1.0                     # and keeping one


func run(begin: Callable, step: Callable, hash_now := Callable()) -> void:
	_begin = begin
	_do = step
	_hash = hash_now


func start(setup := {}) -> void:
	# (there and back: every machine, and every later time, is given the very same)
	var same := _unpack(_pack(setup))
	_setup = same[0] if same.size() == 1 else {}
	if not _setup.has("seed"):
		_setup["seed"] = randi()
	_size = 0
	_orders = {}
	_hashes = {}
	_again()


## The next step of a game that is being played. After looking back it goes on from there.
func add(orders: Array) -> void:
	if _at < _size:
		_size = _at
		for step in _orders.keys():
			if step >= _at:
				_orders.erase(step)
		for step in _hashes.keys():
			if step > _at:
				_hashes.erase(step)
	_keep(_pack(orders) if not orders.is_empty() else PackedByteArray())
	next()


func next() -> bool:
	if _at >= _size:
		return false
	_play(_orders.get(_at, PackedByteArray()), false)
	return true


func seek(step: int) -> void:
	if step < _at:
		_again()
	while _at < step and next():
		pass


func get_step() -> int:
	return _at


func get_size() -> int:
	return _size


func get_setup() -> Dictionary:
	return _setup.duplicate(true)


## All of it again from the start: the first step that came out otherwise, or -1.
func check() -> int:
	var first := [-1]
	var note := func(step: int) -> void: first[0] = step
	differs.connect(note)
	seek(0)
	seek(_size)
	differs.disconnect(note)
	return first[0]


## "" or why not.
func save(path: String) -> String:
	if _hash.is_valid() and _at == _size:
		_hashes[_at] = _hash.call()
	var body := _pack([MARK, _setup, _size, _orders, _hashes])
	if body.is_empty():
		return "The game's setup cannot be kept."
	var file := FileAccess.open_compressed(path + ".part", FileAccess.WRITE, FileAccess.COMPRESSION_ZSTD)
	if file == null:
		return "%s cannot be written." % path
	file.store_buffer(_digest(body))
	file.store_buffer(body)
	var status := file.get_error()
	file.close()
	# (moved into place whole: what was there before is not lost if this fails)
	return "" if status == OK and DirAccess.rename_absolute(path + ".part", path) == OK else "%s cannot be written." % path


## Begins a saved game: at its first step. seek(get_size()) is where it was saved. "" or why not.
func open(path: String) -> String:
	var bytes := PackedByteArray()
	var file := FileAccess.open_compressed(path, FileAccess.READ, FileAccess.COMPRESSION_ZSTD)
	if file != null and file.get_length() < MOST_BYTES:
		bytes = file.get_buffer(file.get_length())
	var body := bytes.slice(32)
	var read := _unpack(body) if bytes.size() > 32 and _digest(body) == bytes.slice(0, 32) else []
	var all: Array = read[0] if read.size() == 1 and read[0] is Array else []
	if all.size() != 5 or not all[0] is String or not all[0] in [MARK, MARK_1] or not all[1] is Dictionary or not all[2] is int or not all[3] is Dictionary or not all[4] is Dictionary:
		return "%s is no replay, or a damaged one." % path
	for step in all[3]:
		if not step is int or step < 0 or step >= all[2] or not _good_orders(all[3][step]):
			return "%s is no replay, or a damaged one." % path
	for step in all[4]:
		if not step is int or not all[4][step] is int:
			return "%s is no replay, or a damaged one." % path
	_setup = all[1]
	_size = all[2]
	_orders = all[3]
	_hashes = all[4]
	_again()
	return ""


func _again() -> void:
	_at = 0
	_differs = false
	_guessed = {}
	_wrong = -1
	if _past != null:
		_past.forget(1 << 60, 0)
	_seed()
	_begin.call(get_setup())
	if _past != null:
		_past.keep(0)
	_look()


func _keep(bytes: PackedByteArray) -> void:
	if not bytes.is_empty():
		_orders[_size] = bytes
	if _size < _at and _wrong < 0 and bytes != _guessed.get(_size, bytes):
		_wrong = _size
	_guessed.erase(_size)
	_size += 1


# (chance is the same on every machine, and when a step is played again)
func _seed() -> void:
	if _setup.has("seed"):
		seed(hash([_setup.seed, _at]))


func _play(bytes: PackedByteArray, keep: bool) -> void:
	_seed()
	var began := Time.get_ticks_usec()
	_at += 1
	if _past != null:
		_past.begin_step(_at)
	_do.call([] if bytes.is_empty() else _unpack(bytes)[0])
	if _past != null:
		var drawing: int = _past.end_step()
		var played := Time.get_ticks_usec()
		_step_usec = lerpf(_step_usec if _step_usec >= 0.0 else float(played - began - drawing), played - began - drawing, 0.1)
		if keep or _at % EVERY == 0:
			_past.keep(_at)
			var kept := Time.get_ticks_usec() - played
			_keep_usec = kept if _keep_usec < 0.0 else lerpf(_keep_usec, kept, 0.1)
			if not keep:
				_past.forget(mini(_size, _at), EVERY)
				if _keep_usec > MOST_USEC:
					_past = null           # (too large a game)
	_look()


func _look() -> void:
	if not (_at % EVERY == 0 or _hashes.has(_at)) or (not _hash.is_valid() and _past == null):
		return
	var now: int = _hash.call() if _hash.is_valid() else _past.get_hash()
	if not _hashes.has(_at):
		_hashes[_at] = now
	elif _hashes[_at] != now and not _differs:
		_differs = true
		differs.emit(_at)


# ---- steps played before their orders are known ----

## Keeps the game as it goes, to go back.
func _keep_past() -> void:
	_past = CommandAgain.new()
	_past.watch([_begin.get_object(), _do.get_object()])


## How many steps could be played again in so many usec.
func _most_again(usec: float) -> int:
	return 0 if _past == null or _step_usec < 0.0 or _keep_usec < 0.0 else int(usec / (_step_usec + _keep_usec + 1.0))


## One step more, with what orders(step) says. "" or why that cannot be.
func _guess(orders: Callable) -> String:
	if not _past.has(_at):
		_past.keep(_at)
	var step := _at
	var trial := _tries % TRY_EVERY < TRIES
	if trial:
		_past.look()
	_guessed[step] = orders.call(step)
	_play(_guessed[step], true)
	if trial:
		# a trial: back, and the same step again, has to come to the same
		_past.keep(-1)
		_back(step)
		_play(_guessed[step], true)
		_past.settle()
		var other := _past.differs(-1, _at)
		if other != "":
			return "%s is not the same when a step is played again" % other
	_tries += 1
	return _past.get_trouble()


func _back(step: int) -> void:
	_past.go_back(step)
	for later in range(step + 1, _at + 1):
		_hashes.erase(later)
	_at = step


## Plays again what was guessed wrong. "" or why that cannot be.
func _mend(orders: Callable) -> String:
	if _past == null:
		return ""
	if _past.get_trouble() != "":
		return _past.get_trouble()
	if _wrong >= 0:
		var till := _at
		_back(_wrong)
		_wrong = -1
		while _at < till:
			if _at >= _size:
				_guessed[_at] = orders.call(_at)
			_play(_orders.get(_at, PackedByteArray()) if _at < _size else _guessed[_at], true)
		_past.settle()
	_past.forget(mini(_size, _at), EVERY)
	return ""


## Takes back what is only guessed.
func _unguess() -> void:
	var true_to := _size if _wrong < 0 else _wrong
	if _past != null and _at > true_to:
		_back(true_to)
	_guessed = {}
	_wrong = -1


## All of it again, and no guessing any more.
func _rebuild() -> void:
	_past = null
	_hashes = {}
	_again()


static func _digest(bytes: PackedByteArray) -> PackedByteArray:
	var context := HashingContext.new()
	context.start(HashingContext.HASH_SHA256)
	context.update(bytes)
	return context.finish()


# ---- values as bytes: plain ones only, and nothing believed when they are read ----

## Whether these are a step's orders: [[player, order], ...].
static func _good_orders(bytes: Variant) -> bool:
	if not bytes is PackedByteArray:
		return false
	var read := _unpack(bytes)
	return read.size() == 1 and read[0] is Array and read[0].all(func(one) -> bool: return one is Array and one.size() == 2 and one[0] is int)


## Empty for what cannot be packed: objects.
static func _pack(value: Variant) -> PackedByteArray:
	var to := StreamPeerBuffer.new()
	return to.data_array if _put(to, value, DEEPEST) else PackedByteArray()


## [the value], or [] when the bytes are not one.
static func _unpack(bytes: PackedByteArray) -> Array:
	var reading := Reading.new()
	reading.bytes = bytes
	var value: Variant = reading.value(DEEPEST)
	return [value] if reading.ok and reading.at == bytes.size() else []


static func _put(to: StreamPeerBuffer, value: Variant, deep: int) -> bool:
	var type := typeof(value)
	if type == TYPE_STRING_NAME:
		type = TYPE_STRING
	to.put_u8(type)
	match type:
		TYPE_NIL:
			pass
		TYPE_BOOL:
			to.put_u8(int(value))
		TYPE_INT:
			to.put_64(value)
		TYPE_FLOAT:
			to.put_double(value)
		TYPE_VECTOR2, TYPE_VECTOR3, TYPE_COLOR:
			for i in PARTS[type]:
				to.put_float(value[i])
		TYPE_VECTOR2I, TYPE_VECTOR3I:
			for i in PARTS[type]:
				to.put_32(value[i])
		TYPE_STRING, TYPE_PACKED_BYTE_ARRAY, TYPE_PACKED_INT32_ARRAY, TYPE_PACKED_FLOAT32_ARRAY:
			var bytes: PackedByteArray = String(value).to_utf8_buffer() if type == TYPE_STRING else value if type == TYPE_PACKED_BYTE_ARRAY else value.to_byte_array()
			to.put_u32(bytes.size())
			to.put_data(bytes)
		TYPE_ARRAY, TYPE_DICTIONARY:
			if deep == 0:
				push_error("too deep")
				return false
			to.put_u32(value.size())
			for one in value:
				if not _put(to, one, deep - 1) or (type == TYPE_DICTIONARY and not _put(to, value[one], deep - 1)):
					return false
		_:
			push_error("A %s cannot be kept or sent: only numbers, text, vectors, colours, arrays and dictionaries." % type_string(type))
			return false
	return true


class Reading:
	var bytes: PackedByteArray
	var at := 0
	var ok := true

	func take(size: int) -> int:
		if not ok or size > bytes.size() - at:
			ok = false
			return -1
		at += size
		return at - size

	func real(size: int) -> float:
		var from := take(size)
		var number := 0.0 if from < 0 else bytes.decode_float(from) if size == 4 else bytes.decode_double(from)
		# (what is no number would spread through a whole simulation)
		ok = ok and is_finite(number)
		return number

	func whole(size: int) -> int:
		var from := take(size)
		return 0 if from < 0 else bytes[from] if size == 1 else bytes.decode_u32(from) if size == 4 else bytes.decode_s64(from)

	func value(deep: int) -> Variant:
		var type := whole(1)
		match type:
			TYPE_BOOL:
				return whole(1) == 1
			TYPE_INT:
				return whole(8)
			TYPE_FLOAT:
				return real(8)
			TYPE_VECTOR2, TYPE_VECTOR3, TYPE_COLOR, TYPE_VECTOR2I, TYPE_VECTOR3I:
				var made: Variant = BLANK[type]
				for i in PARTS[type]:
					if type in [TYPE_VECTOR2I, TYPE_VECTOR3I]:
						var from := take(4)
						made[i] = bytes.decode_s32(from) if ok else 0
					else:
						made[i] = real(4)
				return made
			TYPE_STRING, TYPE_PACKED_BYTE_ARRAY, TYPE_PACKED_INT32_ARRAY, TYPE_PACKED_FLOAT32_ARRAY:
				var size := whole(4)
				var from := take(size)
				if not ok:
					return null
				var raw := bytes.slice(from, from + size)
				if type == TYPE_STRING:
					var text := raw.get_string_from_utf8()
					ok = text.to_utf8_buffer() == raw
					return text
				if type == TYPE_PACKED_BYTE_ARRAY:
					return raw
				ok = size % 4 == 0
				if not ok or type == TYPE_PACKED_INT32_ARRAY:
					return raw.to_int32_array() if ok else null
				var numbers := raw.to_float32_array()
				for number in numbers:
					ok = ok and is_finite(number)
				return numbers
			TYPE_ARRAY, TYPE_DICTIONARY:
				var many := whole(4)
				# (each takes a byte at the least: a count that cannot be is none)
				if deep == 0 or many > bytes.size() - at:
					ok = false
				var list: Variant = [] if type == TYPE_ARRAY else {}
				while ok and many > 0:
					many -= 1
					var one: Variant = value(deep - 1)
					if type == TYPE_ARRAY:
						list.append(one)
					elif ok:
						list[one] = value(deep - 1)
				return list
			_:
				ok = ok and type == TYPE_NIL
				return null
