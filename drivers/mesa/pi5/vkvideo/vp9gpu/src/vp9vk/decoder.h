// vp9gpu decoder: libvpx parses on the CPU, Vulkan compute reconstructs.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace vp9gpu {

struct DeviceInfo {
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice phys = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;  // created with the features from RequiredFeatures()
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t family = 0;
};

// One shown frame: planes in the frame slot (host-visible memory).
struct OutputFrame {
  int width, height, bd, ss_x, ss_y;
  const void *plane[3];
  int stride[3];  // in samples
};

struct Stats {
  int frames_decoded = 0;  // coded frames reconstructed on the GPU
  int frames_shown = 0;
  double parse_ms = 0;     // libvpx parse + record building
  double record_ms = 0;    // command recording + uploads
  double gpu_ms[4] = {};   // inter, transform, intra, loop filter (timestamps)
  double wait_ms = 0;      // host wait for the GPU
  double wall_ms = 0;
};

class Decoder {
 public:
  Decoder();
  ~Decoder();
  // shader_dir holds the SPIR-V files from scripts/build-shaders.sh.
  bool Init(const DeviceInfo &dev, const std::string &shader_dir, bool timing, std::string &error);
  // Decodes one container frame (may hold a superframe). on_frame is called
  // for each shown frame while its slot is valid.
  bool Decode(const uint8_t *data, size_t size,
              const std::function<void(const OutputFrame &)> &on_frame, std::string &error);
  const Stats &stats() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vp9gpu
