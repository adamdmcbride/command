// nis_params: the NIS constants and coefficient textures for upchain, from the official
// nis/NIS_Config.h (NVIDIA Image Scaling SDK v1.0.3, MIT licence, nis/LICENSE.txt).
//   nis_params IN_W IN_H OUT_W OUT_H SHARPNESS DIR
// writes DIR/nis_coef_scaler.rgba16f and DIR/nis_coef_usm.rgba16f (2 x 64 texels, the fp16
// tables, as the VK sample's NVScaler.cpp uploads them) and prints the push= value list
// (the NISConfig words in const_buffer order, each as u<bits>) for an upchain spec.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include "shaders/nis/NIS_Config.h"

int main(int argc, char **argv) {
	if (argc != 7) { std::fprintf(stderr, "usage: nis_params IN_W IN_H OUT_W OUT_H SHARPNESS DIR\n"); return 1; }
	const uint32_t iw = std::stoul(argv[1]), ih = std::stoul(argv[2]), ow = std::stoul(argv[3]), oh = std::stoul(argv[4]);
	const float sharpness = std::stof(argv[5]);
	const std::string dir = argv[6];
	NISConfig c{};
	// as NVScaler::update in samples/VK/src/NVScaler.cpp
	if (!NVScalerUpdateConfig(c, sharpness, 0, 0, iw, ih, iw, ih, 0, 0, ow, oh, ow, oh, NISHDRMode::None)) {
		std::fprintf(stderr, "NVScalerUpdateConfig refused these sizes\n"); return 2;
	}
	static_assert(offsetof(NISConfig, reserved1) == 27 * 4, "NISConfig is the 28 words of const_buffer");
	uint32_t words[28]; std::memcpy(words, &c, sizeof words);
	std::printf("push=");
	for (int i = 0; i < 28; i++) std::printf("%su%u", i ? "," : "", words[i]);
	std::printf("\n");
	// kFilterSize (8) / 4 = 2 texels per phase, kPhaseCount (64) rows, RGBA16F
	std::ofstream(dir + "/nis_coef_scaler.rgba16f", std::ios::binary).write((const char *)coef_scale_fp16, sizeof coef_scale_fp16);
	std::ofstream(dir + "/nis_coef_usm.rgba16f", std::ios::binary).write((const char *)coef_usm_fp16, sizeof coef_usm_fp16);
	std::fprintf(stderr, "nis_params %ux%u -> %ux%u sharpness %.2f scale %.4f,%.4f coef bytes %zu\n", iw, ih, ow, oh, sharpness, c.kScaleX, c.kScaleY, sizeof coef_scale_fp16);
	return 0;
}
