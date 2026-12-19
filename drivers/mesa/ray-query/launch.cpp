// SPDX-License-Identifier: MIT
// Linux, per-process Vulkan selection. No changes to installed drivers.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unistd.h>

int main(int argc, char **argv)
{
   if (argc < 2) {
      std::fputs("usage: command-rt-cpu executable [args...]\n", stderr);
      return 2;
   }
   std::error_code error;
   const auto self = std::filesystem::canonical("/proc/self/exe", error);
   if (error) return 2;
   const auto icd = self.parent_path() / "lvp.json";
   if (!std::filesystem::is_regular_file(icd, error) || icd.string().find(':') != std::string::npos) {
      std::fputs("Expected a private lvp.json next to command-rt-cpu\n", stderr);
      return 2;
   }
   if (setenv("VK_DRIVER_FILES", icd.c_str(), 1) || setenv("VK_ICD_FILENAMES", icd.c_str(), 1)) {
      std::perror("Vulkan driver selection");
      return 2;
   }
   execvp(argv[1], argv + 1);
   const int status = errno == ENOENT ? 127 : 126;
   std::perror(argv[1]);
   return status;
}
