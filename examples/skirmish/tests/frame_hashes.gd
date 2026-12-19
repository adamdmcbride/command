extends RefCounted

# Both battles start with the same moving unit. The trace must include each
# completed tick even if the caller asks for several steps between draws.
static func check(defs: Dictionary) -> bool:
	var batch := CommandBattle.new()
	var single := CommandBattle.new()
	for battle in [batch, single]:
		if not battle.start(defs) or not battle.add_team(0, 0):
			return false
		var id: int = battle.add_unit("tank", 0, Vector2(128, 128))
		if id < 0 or not battle.move(PackedInt32Array([id]), Vector2(512, 512)):
			return false
	var start := batch.get_frame()
	if not batch.step_hashes(0).is_empty() or batch.get_frame() != start:
		return false
	var trace := batch.step_hashes(19)
	if trace.size() != 19 or batch.get_frame() != start + trace.size():
		return false
	if trace[0] == trace[-1]:
		return false
	for checksum in trace:
		single.step()
		if single.get_hash() != checksum:
			return false
	return batch.get_hash() == single.get_hash() and batch.get_frame() == single.get_frame()
