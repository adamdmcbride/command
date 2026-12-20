// Exercise the native Studio classes as a game extension against a qualified host.
#include <godot_cpp/godot.hpp>
#include <godot_cpp/core/class_db.hpp>
using namespace godot;
#include "check.h"
#ifndef COMMAND_TEST_BUILTIN_FLIGHT
void register_command_flight();
#endif
static void start(ModuleInitializationLevel level) {
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
#ifndef COMMAND_TEST_BUILTIN_FLIGHT
        register_command_flight();
#endif
        GDREGISTER_CLASS(FlightChecks);
    }
}
static void stop(ModuleInitializationLevel) {}
extern "C" GDExtensionBool GDE_EXPORT flight_init(GDExtensionInterfaceGetProcAddress get,
                                                  GDExtensionClassLibraryPtr library, GDExtensionInitialization *out) {
    GDExtensionBinding::InitObject init(get, library, out);
    init.register_initializer(start);
    init.register_terminator(stop);
    init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
