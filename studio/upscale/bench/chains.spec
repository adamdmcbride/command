# R-0670 upscale chains, 1280x720 -> 1920x1080 (studio/upscale/bench/chains.spec)
reps 9
rest 150
warm_ms 0
image hdr720 1280 720 rgba16f file:in720.rgba
image hdr1080 1920 1080 rgba16f file:in1080.rgba
image glow 640 360 rgba16f noise
image depth720 1280 720 r32f depth
image mot720 1280 720 rg16f motion
image post720 1280 720 rgba8 none
image out1080 1920 1080 rgba8 none
image mid1080 1920 1080 rgba8 none
image scene1080 1920 1080 rgba16f none
image hist_a 1920 1080 rgba16f noise
image hist_b 1920 1080 rgba16f none
image hist8_a 1920 1080 rgba8 noise
image hist8_b 1920 1080 rgba8 none
image mdc720 1280 720 rgba16f none
image mda720 1280 720 rgba16f none
image ycocg720 1280 720 r32ui none
image luma_a 1280 720 r32ui none
image luma_b 1280 720 r32ui none

chain native_post_c
comp post.comp.spv 1920 1080 sample=hdr1080:lin,glow:lin store=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.3

chain sep_bilinear_c
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
comp bilinear.comp.spv 1920 1080 sample=post720:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain fused_bilinear_c
comp post.comp.spv 1920 1080 sample=hdr720:lin,glow:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain sep_sgsr1_c
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
comp sgsr1.comp.spv 1920 1080 sample=post720:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain fused_sgsr1_c
comp sgsr1_fused.comp.spv 1920 1080 sample=hdr720:lin,glow:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain native_post_f
frag post.frag.spv 1920 1080 sample=hdr1080:lin,glow:lin attach=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.3

chain sep_bilinear_f
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag bilinear.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain fused_bilinear_f
frag post.frag.spv 1920 1080 sample=hdr720:lin,glow:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain sep_sgsr1_f
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr1.frag.spv 1920 1080 sample=post720:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain fused_sgsr1_f
frag sgsr1_fused.frag.spv 1920 1080 sample=hdr720:lin,glow:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.3

chain sep_fsr1_c
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
comp easu.spv 1920 1080 sample=post720:near store=mid1080 push=0.00078125,0.001388888888888889,1920.0,1080.0,0.5
comp rcas.spv 1920 1080 sample=mid1080:near store=out1080 push=0.0005208333333333333,0.000925925925925926,1920.0,1080.0,0.2

chain sgsr2_2cs
comp sgsr2_2cs_convert.spv 1280 720 sample=hdr720:near,depth720:near,mot720:near store=mdc720,ycocg720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_2cs_upscale.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near store=hist_b,scene1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp post.comp.spv 1920 1080 sample=scene1080:near,glow:lin store=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.3

chain sgsr2_2cs_fused
comp sgsr2_2cs_convert.spv 1280 720 sample=hdr720:near,depth720:near,mot720:near store=mdc720,ycocg720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_2cs_upscale_fused.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near,glow:lin store=hist_b,out1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3

chain sgsr2_3cs
comp sgsr2_3cs_convert.spv 1280 720 sample=hdr720:near,hdr720:near,depth720:near,mot720:near store=ycocg720,mda720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_3cs_activate.spv 1280 720 sample=luma_a:near,mda720:near,ycocg720:near store=mdc720,luma_b push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_3cs_upscale.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near store=hist_b,scene1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp post.comp.spv 1920 1080 sample=scene1080:near,glow:lin store=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.3

chain sgsr2_3cs_fused
comp sgsr2_3cs_convert.spv 1280 720 sample=hdr720:near,hdr720:near,depth720:near,mot720:near store=ycocg720,mda720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_3cs_activate.spv 1280 720 sample=luma_a:near,mda720:near,ycocg720:near store=mdc720,luma_b push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3
comp sgsr2_3cs_upscale_fused.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near,glow:lin store=hist_b,out1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.3

chain sgsr2_2fs
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale.spv 1920 1080 sample=hist_a:lin,mdc720:lin,post720:near attach=hist_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1

chain sgsr2_2fs8
frag post.frag.spv 1280 720 sample=hdr720:lin,glow:lin attach=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.3
frag sgsr2_2fs_convert.spv 1280 720 sample=depth720:near,mot720:near attach=mdc720 push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
frag sgsr2_2fs_upscale.spv 1920 1080 sample=hist8_a:lin,mdc720:lin,post720:near attach=hist8_b push=1280.0,720.0,1920.0,1080.0,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.5,11.390625,0.8,0.3,0.0,u1
