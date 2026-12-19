#pragma once

namespace adaptive {
// Picture scores from foundation/render_tests/upscale_views_v1.gd (5e9eb3201d).
// A MetalFX trial needs a moving-picture score before it can qualify.
inline constexpr char upscale_jobs[] = R"(job upscale title="Upscaling" budget=4 default=off unseen=loading
impl off for=upscale ours
impl fsr1 for=upscale ours needs=forward_plus
impl fsr2 for=upscale ours temporal needs=forward_plus
impl metalfx_temporal for=upscale temporal needs=forward_plus,mesa_handoff api=metalfx
today upscale off
picture upscale off score=75.1 moving
picture upscale fsr1 score=65.3
picture upscale fsr2 score=65.8 moving
)";

// Apply only when the full core is already drawing at the calibrated scale.
inline constexpr char scaled_jobs[] = R"(job upscale title="Upscaling" budget=4 default=fsr1 unseen=loading
impl off for=upscale ours needs=full_size
impl fsr1 for=upscale ours
today upscale fsr1
)";
} // namespace adaptive
