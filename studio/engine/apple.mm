// What Godot's iOS leaves for an app to have.
#include <TargetConditionals.h>
#import <Foundation/Foundation.h>

// its plugins: none
void godot_apple_embedded_plugins_initialize() {}
void godot_apple_embedded_plugins_deinitialize() {}

#if TARGET_OS_SIMULATOR
// names that its Metal has not
extern "C" NSString *const MTLIOErrorDomain = @"MTLIOErrorDomain";
extern "C" NSString *const MTLTensorDomain = @"MTLTensorDomain";
#endif
