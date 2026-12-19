// SPDX-License-Identifier: MIT
#include <png.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Image {
   png_image png{};
   std::vector<unsigned char> rgb;
   bool load(const char *path) {
      png.version = PNG_IMAGE_VERSION;
      if (!png_image_begin_read_from_file(&png, path))
         return false;
      if (!png.width || !png.height || png.width > 8192 || png.height > 8192)
         return false;
      png.format = PNG_FORMAT_RGB;
      rgb.resize(PNG_IMAGE_SIZE(png));
      return png_image_finish_read(&png, nullptr, rgb.data(), 0, nullptr) != 0;
   }
   ~Image() { png_image_free(&png); }
};

int main(int argc, char **argv) {
   Image a, b;
   if (argc != 3 || !a.load(argv[1]) || !b.load(argv[2]) || a.png.width != b.png.width ||
       a.png.height != b.png.height)
      return 2;
   size_t changed = 0;
   int maxDiff = 0;
   unsigned long long sum = 0;
   for (size_t i = 0; i < a.rgb.size(); i += 3) {
      bool different = false;
      for (unsigned c = 0; c < 3; c++) {
         const int delta = std::abs(int(a.rgb[i + c]) - int(b.rgb[i + c]));
         maxDiff = std::max(maxDiff, delta);
         sum += delta;
         different |= delta != 0;
      }
      changed += different;
   }
   std::printf("size=%ux%u pixels=%zu changed=%zu max_channel_delta=%d mean_abs_delta=%.9f\n", a.png.width,
               a.png.height, a.rgb.size() / 3, changed, maxDiff, double(sum) / a.rgb.size());
   return changed ? 1 : 0;
}
