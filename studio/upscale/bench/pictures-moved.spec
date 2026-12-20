# R-0670 pictures, moved view (studio/upscale/bench/pictures-moved.spec): outputs for upscale_fused_inputs_v1.gd score
reps 1
image hdr720 1280 720 rgba16f raw:moved_720.rgbah
image hdr1080 1920 1080 rgba16f raw:moved_1080.rgbah
image glow 640 360 rgba16f none
image depth720 1280 720 r32f depth
image mot720 1280 720 rg16f motion
image post720 1280 720 rgba8 none
image out1080 1920 1080 rgba8 none
image mid1080 1920 1080 rgba8 none
image scene1080 1920 1080 rgba16f none
image hist_a 1920 1080 rgba16f noise
image hist_b 1920 1080 rgba16f none
image mdc720 1280 720 rgba16f none
image ycocg720 1280 720 r32ui none

chain ref
comp post.comp.spv 1920 1080 sample=hdr1080:lin,glow:lin store=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.0
dump out1080 pic-moved-ref.rgba

chain sep_bilinear
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
comp bilinear.comp.spv 1920 1080 sample=post720:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-sep_bilinear.rgba

chain fused_bilinear
comp post.comp.spv 1920 1080 sample=hdr720:lin,glow:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-fused_bilinear.rgba

chain fused_bilinear_f
frag post.frag.spv 1920 1080 sample=hdr720:lin,glow:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-fused_bilinear_f.rgba

chain sep_sgsr1
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
comp sgsr1.comp.spv 1920 1080 sample=post720:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-sep_sgsr1.rgba

chain fused_sgsr1
comp sgsr1_fused.comp.spv 1920 1080 sample=hdr720:lin,glow:lin store=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-fused_sgsr1.rgba

chain fused_sgsr1_f
frag sgsr1_fused.frag.spv 1920 1080 sample=hdr720:lin,glow:lin attach=out1080 push=1920.0,1080.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
dump out1080 pic-moved-fused_sgsr1_f.rgba

chain sep_fsr1
comp post.comp.spv 1280 720 sample=hdr720:lin,glow:lin store=post720 push=1280.0,720.0,0.00078125,0.001388888888888889,0.5,1.0,0.0
comp easu.spv 1920 1080 sample=post720:near store=mid1080 push=0.00078125,0.001388888888888889,1920.0,1080.0,0.5
comp rcas.spv 1920 1080 sample=mid1080:near store=out1080 push=0.0005208333333333333,0.000925925925925926,1920.0,1080.0,0.2
dump out1080 pic-moved-sep_fsr1.rgba

chain sgsr2
comp sgsr2_2cs_convert.spv 1280 720 sample=hdr720:near,depth720:near,mot720:near store=mdc720,ycocg720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.0
comp sgsr2_2cs_upscale.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near store=hist_b,scene1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.0
comp post.comp.spv 1920 1080 sample=scene1080:near,glow:lin store=out1080 push=1920.0,1080.0,0.0005208333333333333,0.000925925925925926,0.5,1.0,0.0
dump out1080 pic-moved-sgsr2.rgba

chain sgsr2_fused
comp sgsr2_2cs_convert.spv 1280 720 sample=hdr720:near,depth720:near,mot720:near store=mdc720,ycocg720 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.0
comp sgsr2_2cs_upscale_fused.spv 1920 1080 sample=hist_a:lin,mdc720:lin,ycocg720:near,glow:lin store=hist_b,out1080 push=u1280,u720,u1920,u1080,0.00078125,0.001388888888888889,0.0005208333333333333,0.000925925925925926,0.25,-0.17,1.0,0.8,0.1,0.3,u1,u0,1.0,0.0
dump out1080 pic-moved-sgsr2_fused.rgba
