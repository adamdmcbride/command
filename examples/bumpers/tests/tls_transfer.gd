extends RefCounted

static func check() -> bool:
	var host := CommandOnline.Wire.new()
	if not host.listen("127.0.0.1", 0, 1).is_empty():
		return false
	var guest := CommandOnline.Wire.new()
	guest.call_up("127.0.0.1", host._server.get_local_port())
	var ok := round_trip(host, guest)
	guest.stop()
	host.stop()
	return ok

static func round_trip(host: CommandOnline.Wire, guest: CommandOnline.Wire) -> bool:
	# Fill the sender before the guest reads. Compare every payload across record boundaries.
	const MESSAGES := 40
	var bytes := PackedByteArray()
	bytes.resize(262147)
	for i in bytes.size():
		bytes[i] = i % 251
	var received := 0
	var deadline := Time.get_ticks_msec() + 5000
	while Time.get_ticks_msec() < deadline:
		var now := Time.get_ticks_msec()
		for event in host.poll(now):
			if event[1] == "closed":
				return false
			if event[1] == "open":
				for index in MESSAGES:
					host.say(event[0], [index, bytes])
				# A blocked write must fit the 8 KiB record supported on Windows.
				if host._lines[event[0]].writing > 8192:
					return false
		for event in guest.poll(now):
			if event[1] == "closed":
				return false
			if event[1] == "message":
				if event[2] != [received, bytes]:
					return false
				received += 1
				if received == MESSAGES:
					return true
		OS.delay_msec(1)
	return false
