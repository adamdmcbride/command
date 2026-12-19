// What Metal and the system say of this Apple device (godot/apple_device.h, APPLE-FIX),
// read for real: plausible against the chip its name says. Prints the facts.
//   apple_device_tests [--expect-family N] [--expect-cores N]
#include "apple_device.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

static int checks = 0, failures = 0;
#define CHECK(what) do { ++checks; if (!(what)) { ++failures; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #what); } } while (0)

int main(int argc, char** argv) {
	int expectFamily = 0, expectCores = 0;
	for (int i = 1; i + 1 < argc; ++i) {
		if (std::strcmp(argv[i], "--expect-family") == 0) expectFamily = std::atoi(argv[i + 1]);
		if (std::strcmp(argv[i], "--expect-cores") == 0) expectCores = std::atoi(argv[i + 1]);
	}
	const apple::Device d = apple::Read();
	std::printf("APPLE_DEVICE name=\"%s\" family=Apple%d metal3=%d metal4=%d working_set_mb=%lld max_buffer_mb=%lld gpu_cores=%d metalfx=spatial:%d,temporal:%d,interpolator:%d,denoised:%d max_fps=%d thermal=%d low_power=%d app_limit_mb=%lld app_available_mb=%lld\n",
		d.name.c_str(), d.family, d.metal3, d.metal4, (long long)d.workingSetMb, (long long)d.maxBufferMb, d.gpuCores,
		d.fxSpatial, d.fxTemporal, d.fxInterpolator, d.fxDenoised, d.maxFps, d.process.thermal, d.process.lowPower,
		(long long)d.process.appLimitMb, (long long)d.process.appAvailableMb);
#if defined(__APPLE__) && TARGET_OS_SIMULATOR
	// the iOS Simulator: a virtual GPU (Apple2, no working set, no MetalFX) and no
	// memory limit for the app; heat and Low Power Mode are the Mac's
	CHECK(d.present && d.family >= 1 && d.maxBufferMb > 0);
	CHECK(d.process.thermal >= 0 && d.process.thermal <= 3 && (d.process.lowPower == 0 || d.process.lowPower == 1));
	CHECK(d.maxFps >= 60);
	CHECK(d.process.appLimitMb == -1 || d.process.appLimitMb > 0);
#elif defined(__APPLE__)
	CHECK(d.present);
	CHECK(d.name.rfind("Apple", 0) == 0);
	// every Apple silicon Mac and every device iOS 18 runs on is Apple5 or later
	CHECK(d.family >= 5);
	CHECK(d.workingSetMb > 0 && d.maxBufferMb > 0 && d.maxBufferMb <= d.workingSetMb * 2);
	CHECK(d.process.thermal >= 0 && d.process.thermal <= 3);
	CHECK(d.process.lowPower == 0 || d.process.lowPower == 1);
	// MetalFX temporal is there wherever the spatial one is on Apple7 and later
	CHECK(d.family < 7 || d.fxSpatial);
	CHECK(!d.fxTemporal || d.fxSpatial);
	CHECK(!d.metal4 || d.family >= 7);
	CHECK(d.maxFps >= 0 && d.maxFps <= 1000);
#if TARGET_OS_OSX
	CHECK(d.gpuCores > 0 && d.gpuCores <= 256);
	CHECK(d.process.appLimitMb == -1);
#else
	CHECK(d.process.appLimitMb > 0 && d.process.appAvailableMb > 0 && d.process.appAvailableMb <= d.process.appLimitMb);
#endif
	if (expectFamily > 0) CHECK(d.family == expectFamily);
	if (expectCores > 0) CHECK(d.gpuCores == expectCores);
	const apple::Process p = apple::ReadProcess();
	CHECK(p.thermal == d.process.thermal || p.thermal >= 0);
#else
	CHECK(!d.present && d.family == 0 && d.process.thermal == -1);
#endif
	std::printf("APPLE_DEVICE_%s checks=%d failures=%d\n", failures == 0 ? "PASS" : "FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
