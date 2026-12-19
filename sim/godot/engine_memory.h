// Memory of the whole process, for any game: how much it holds, what is free giving
// back to the system, and the decoding of parsed files with equal texts kept once.
// Knows nothing of the simulation.
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

namespace godot {

class EngineMemory : public RefCounted {
	GDCLASS(EngineMemory, RefCounted)

protected:
	static void _bind_methods();

public:
	// What the system counts against this process, in bytes (macOS: physical
	// footprint, Linux: proportional set size or resident set, else 0), and
	// "available" for anybody. -1 where it cannot be told.
	static Dictionary process();
	// What the allocator keeps of memory that was freed goes back to the system.
	// Answers the bytes it says it gave back (0 where it does not say).
	static int64_t release_free();
	// bytes_to_var for what JSON can hold, with texts that occur more than once
	// kept once. `frozen`: the containers are read-only. {"ok", "value"}; not ok for
	// anything else (types, flags, damage): the engine's decoder is then asked.
	static Dictionary unpack(const PackedByteArray& bytes, bool frozen);
	// The file's bytes reach the disk (fsync), with those of the folder it is in.
	static bool sync_file(const String& path);
	// Whether a process of this machine, any of it, is still there.
	static bool process_alive(int64_t pid);
};

}  // namespace godot
