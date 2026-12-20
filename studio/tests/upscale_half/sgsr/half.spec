# R-0670 half-precision SGSR 1 and SGSR 2 fragment chains on the Pi 5 (upchain from
# claude/upscale-temporal studio/upscale/bench; chains as its chains.spec, plus _half variants).
reps 9
rest 0
warm_ms 300
image hdr720 1280 720 rgba16f file:in720.rgba
image glow 640 360 rgba16f noise
image depth720 1280 720 r32f depth
image mot720 1280 720 rg16f motion
image post720 1280 720 rgba8 none
image out1080 1920 1080 rgba8 none
image hist_a 1920 1080 rgba16f noise
image hist_b 1920 1080 rgba16f none
image hist8_a 1920 1080 rgba8 noise
image hist8_b 1920 1080 rgba8 none
image mdc720 1280 720 rgba16f none

chain sep_sgsr1_f
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr1.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
dump out1080 pic-sgsr1.rgba

chain sep_sgsr1_f_half
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr1_half.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
dump out1080 pic-sgsr1_half.rgba

chain sep_sgsr1_f_gather
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr1_gather.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
dump out1080 pic-sgsr1_gather.rgba

chain sep_sgsr1_f_fetch
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr1_fetch.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
dump out1080 pic-sgsr1_fetch.rgba

chain sgsr2_2fs
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale.spv 1920 1080 sample=hist_a:lin,mdc720:lin,post720:near attach=hist_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
dump hist_b pic-sgsr2.rgbah

chain sgsr2_2fs_half
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale_half.spv 1920 1080 sample=hist_a:lin,mdc720:lin,post720:near attach=hist_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
dump hist_b pic-sgsr2_half.rgbah

chain sgsr2_2fs8
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale.spv 1920 1080 sample=hist8_a:lin,mdc720:lin,post720:near attach=hist8_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
dump hist8_b pic-sgsr2_8.rgba

chain sgsr2_2fs8_half
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale_half.spv 1920 1080 sample=hist8_a:lin,mdc720:lin,post720:near attach=hist8_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
dump hist8_b pic-sgsr2_8_half.rgba
