# Where this came from

Written for the studio on 9 December 2026 from a written brief, Godot's documentation and the published ideas below. No existing
version of these features, and no source, shader, data table or art of Beyond All Reason, Recoil, Spring or Planetary Annihilation,
was opened or searched. The worktree was a sparse checkout without them. The only code read from this repository was `studio/`, but for the waves below.

From Terrain3D 1.1.0 (MIT; Cory Petkovsek, Roope Palmroos and contributors), read on the same day and written again for this ground:

- `src/shaders/main.glsl`, `accumulate_material()`: the textures in two arrays; each patch of ground turns and shifts them its own way, the
  bumps and the reading's slopes with them; kinds blend by the textures' height, `exp2(sharpness * log2(weight + height))`. (`ground.gdshader`)
- `extras/particle_example/particles.gdshader`, `start()`: grass placed by the graphics card on a grid round the eye, moved off it by chance,
  standing on the heights, left out by slope and by kind, taller in clumps, broader and then shorter far off. (`grass.gdshader`; its blades
  are patches of one mesh, not particles, and there are fewer far off.)

The waves are Command's own ocean's (`command_ocean_v1.gd`): the six bands and the sums, with lengths in metres.

Open-source code used or learned from is listed in `THIRD_PARTY.md`. Published ideas used, none of them as code:

- Land in patches that slide between sizes: F. Strugar, "Continuous Distance-Dependent Level of Detail for Rendering Heightmaps", 2009.
- Smooth reading of a coarse grid in four samples: C. Sigg and M. Hadwiger, "Fast Third-Order Texture Filtering", GPU Gems 2, 2005.
- Shapes as distances to their edge: C. Green, "Improved Alpha-Tested Magnification", SIGGRAPH 2007; the polygon formulas are the usual ones.
- Plants that bend in wind: T. Sousa, "Vegetation Procedural Animation and Shading in Crysis", GPU Gems 3, 2007 (the idea only: bend by
  height, small motion by position).
- One great picture in tiles with a table of which is where: S. Barrett, "Sparse Virtual Textures", GDC 2008; chosen here by distance.
- Grain for fading by dropping pixels: J. Jimenez, "Next Generation Post Processing in Call of Duty", SIGGRAPH 2014 (interleaved gradient noise,
  one line of published arithmetic).
- Patches on a grid of six-sided cells, three to a place: M. Mikkelsen, "Practical Real-Time Hex-Tiling", JCGT 2022 (the method; no code of it).
- Grown back faces as an outline, textures laid on from three sides, cellular and value noise, quaternion blending: long common knowledge.

All models, textures, icons and sounds in the examples are made by code. There are no art files.
