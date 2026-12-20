#pragma once

namespace adaptive {
// Picture scores from foundation/render_tests/upscale_views_v1.gd (5e9eb3201d).
// A MetalFX trial needs a moving-picture score before it can qualify.
// Impl order: off, then spatial, temporal, and the display scaler last (R-0670 merge).
// R-0670: the SGSR lines (Qualcomm Snapdragon GSR 1 and 2, studio/upscale/) were scored by the same test at
// 1920 x 1080 from 1280 x 720 on the M5 Max (canvas_sgsr1, canvas_bilinear, sgsr2, sgsr2_3pass); that run
// gave off 78.4, fsr1 70.8 and fsr2 67.3, so the off/fsr1/fsr2 lines (an earlier, smaller run) want scoring
// again with them. A fused one draws the upscale inside the last post pass, so 1080p is written once; its
// picture matched the separate pass (studio/upscale/bench, within 0.5), so it carries that score.
// The viewport supports SGSR 1 independently of the temporal and fused passes.
// fsr1_half is the same FSR 1 in 16-bit floats (Godot's MODE_FSR_UPSCALE_NORMAL); fsr1
// is the 32-bit one. Each is timed: a device that has 16-bit floats can still be slower
// with them (Pi 5 V3DV, studio/tests/upscale_half/RESULTS.md). Its pixels differ from
// FP32 by at most 19/255 at single edge pixels (PSNR 58-66 dB), so it keeps fsr1's score.
// display: the display hardware scales the world plane (display_scaler.h). It has no picture line:
// its look is the machine's own scaler, so its samples carry the score measured on that machine.
inline constexpr char upscale_jobs[] = R"(job upscale title="Upscaling" budget=4 default=off unseen=loading
impl off for=upscale ours
impl fsr1 for=upscale ours needs=compute,storage_images,sampled_images_48
impl fsr1_half for=upscale ours needs=compute,storage_images,sampled_images_48,float16
impl sgsr1 for=upscale ours needs=studio_sgsr
impl sgsr1_fused for=upscale ours needs=studio_sgsr,fused_post
impl bilinear_fused for=upscale ours needs=fused_post
impl fsr2 for=upscale ours temporal needs=compute,storage_images,sampled_images_48
impl metalfx_temporal for=upscale temporal needs=compute,storage_images,sampled_images_48,mesa_handoff api=metalfx
impl sgsr2 for=upscale ours temporal needs=studio_sgsr2
impl sgsr2_3pass for=upscale ours temporal needs=studio_sgsr2
impl sgsr2_fused for=upscale ours temporal needs=studio_sgsr2,fused_post
impl display for=upscale ours needs=display_planes
today upscale off
picture upscale off score=75.1 moving
picture upscale fsr1 score=65.3
picture upscale fsr1_half score=65.3
picture upscale sgsr1 score=72.6
picture upscale sgsr1_fused score=72.6
picture upscale bilinear_fused score=71.8
picture upscale fsr2 score=65.8 moving
picture upscale sgsr2 score=65.5 moving
picture upscale sgsr2_3pass score=66.3 moving
picture upscale sgsr2_fused score=65.5 moving
)";

// Apply only when the full core is already drawing at the calibrated scale.
// Only the fork with the native viewport mode starts scaled output with SGSR 1.
// Benchmark providers alone do not change the default filter.
inline constexpr char native_sgsr_today[] = "today upscale sgsr1";
inline constexpr char scaled_jobs[] = R"(job upscale title="Upscaling" budget=4 default=fsr1 unseen=loading
impl off for=upscale ours needs=full_size
impl fsr1 for=upscale ours
impl fsr1_half for=upscale ours needs=float16
impl sgsr1 for=upscale ours needs=studio_sgsr
impl sgsr1_fused for=upscale ours needs=studio_sgsr,fused_post
impl bilinear_fused for=upscale ours needs=fused_post
impl sgsr2 for=upscale ours temporal needs=studio_sgsr2
impl sgsr2_3pass for=upscale ours temporal needs=studio_sgsr2
impl sgsr2_fused for=upscale ours temporal needs=studio_sgsr2,fused_post
impl display for=upscale ours needs=display_planes
today upscale fsr1
)";
} // namespace adaptive
