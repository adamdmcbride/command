# Other people's code

- godot-cpp, commit 973a98f, https://github.com/godotengine/godot-cpp, MIT. Linked, not copied here. Already on the machine; nothing was downloaded.

No other third-party code.

## Looked at on the web for weather, wind and speed (nothing was copied or downloaded)

Learned from, and written anew:
- S. Lagarde, "Water drop 2b: dynamic rain and its effects" (2013, a public article): that wet ground reflects about 0.3 of its colour, that still
  water is nearly smooth, and the shape of the ring a drop makes. In `shaders/ground.gdshader`.
- "Rain puddles with ripples and reflections", shadecore_dev, godotshaders.com (CC0), with Zavie's Shadertoy ripple it credits: finding level ground
  from the depth picture, and puddles from two sizes of noise. Not its reflections: ours come from Godot's own lights and sky.
- Godot's documentation (CC BY 3.0): LIGHT_VERTEX, which lets one square over the screen be lit as the ground under it.

Looked at and not used:
- GodotWeatherSystem, mlavik1 (MIT): rain by particle nodes, changing weather; no snow, wet ground or lightning.
- TCA Weather System and Weather FX Free (Godot asset library, MIT and CC BY 4.0), seen in the listing only: particle scenes; the second needs its art.
- Effekseer (MIT): a whole effects program with its own editor and files; larger than what it would replace. Bevy Hanabi (MIT or Apache-2.0) and AMD
  FidelityFX Parallel Sort: sort on the graphics card by compute, which the Compatibility renderer does not have.
- GDQuest's stylised grass (MIT, godotshaders.com), seen in the listing only: each plant has a wind of its own; ours share one.
- 3DWorld's lightning, seen in a search only: random walks; our midpoint displacement was there already.

For scale, streaks, trails and beams (seen in search listings only; nothing used): Trail3D (MIT gist) and Godot-Trail-System, ribbons built node by node,
where ours are one draw; VolumetricTracer (Unity) and the "realistic ammunition" tracer (godotshaders.com), a mesh for each shot; dissolve shaders (MIT),
which break a surface up by noise against age, as our trails already did and now do more.
