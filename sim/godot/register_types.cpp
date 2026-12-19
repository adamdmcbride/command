// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "barsim_battle_fx.h"
#include "barsim_fx_rows.h"
#include "particle_ids.h"
#include "barsim_native.h"
#include "barsim_net.h"
#ifdef BARSIM_RECOIL_WATCH
#include "barsim_recoil_watch.h"
#endif
#include "effect_budget.h"
#include "hud_look.h"
#include "mesh_levels.h"
#include "motion_batch.h"
#include "machine_state_source.h"
#include "apple_device_source.h"
#include "engine_memory.h"

#include "system_game_mode_source.h"
#include "thread_lift.h"

using namespace godot;

namespace {

void initialize_barsim_module(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
	ClassDB::register_class<BarSimNative>();
	ClassDB::register_class<EngineMemory>();
	ClassDB::register_class<CommandHudLook>();
	ClassDB::register_class<ThreadLift>();
	ClassDB::register_class<BarFxRows>();
	ClassDB::register_class<BarParticleIds>();
	ClassDB::register_class<EffectBudget>();
	ClassDB::register_class<MeshLevels>();
	ClassDB::register_class<MotionBatch>();
	ClassDB::register_class<BarBattleFx>();
	ClassDB::register_class<BarLockstepSequencer>();
	ClassDB::register_class<BarLockstepDatagrams>();
	ClassDB::register_class<BarLockstepGame>();
	ClassDB::register_class<MachineStateSource>();
	ClassDB::register_class<AppleDeviceSource>();
	ClassDB::register_class<SystemGameMode>();
#ifdef BARSIM_RECOIL_WATCH
	ClassDB::register_class<BarRecoilWatch>();
#endif
}

void uninitialize_barsim_module(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
}

}  // namespace

extern "C" {

GDExtensionBool GDE_EXPORT barsim_library_init(
	GDExtensionInterfaceGetProcAddress get_proc_address,
	GDExtensionClassLibraryPtr library,
	GDExtensionInitialization* initialization
) {
	GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
	init_object.register_initializer(initialize_barsim_module);
	init_object.register_terminator(uninitialize_barsim_module);
	init_object.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_object.init();
}

}
