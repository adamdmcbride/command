// Stand-in for the build regression only. Keep it off the normal tool path.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;
int main(int argc, char **argv) {
  if (argc < 4)
    return 22;
  auto name = fs::path(argv[0]).filename().string();
  const fs::path build = argv[2];
  const bool install = std::string(argv[3]) == "install";
  const char *sha = std::getenv("MESA_GIT_SHA1_OVERRIDE");
  const char *events = std::getenv("EVENTS");
  if (!sha || !events || !*events)
    return 23;
  std::ofstream record(events, std::ios::app);
  record << name << " " << sha;
  for (int i = 1; i < argc; ++i)
    record << " " << argv[i];
  record << "\n";
  record.close();
  if (!record)
    return 23;
  if (name == "meson") {
    if (std::string(argv[1]) != "setup")
      return 24;
    fs::create_directory(build);
    return 0;
  }
  if (name != "ninja" || std::string(argv[1]) != "-C" ||
      !fs::is_directory(build))
    return 25;
  const char *dest = std::getenv("DESTDIR");
  if (install != bool(dest) || (dest && !*dest))
    return 26;
  const char *payload = std::getenv(install ? "INSTALLED" : "BUILT");
  if (!payload || !*payload)
    return 27;
  fs::path parent;
  if (install) {
    auto prefix = fs::path(dest) / "opt/command-os/mesa-command";
    fs::create_directories(prefix / "share/wayland-protocols");
    parent = prefix / "lib";
  } else
    parent = build / "src/broadcom/vulkan";
  fs::create_directories(parent);
  fs::copy_file(payload, parent / "libvulkan_broadcom.so");
}
