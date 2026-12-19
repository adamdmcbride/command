# Traced sound: what was taken and what was passed over (RT-SOUND, 2026-12-09)

No code here is copied; the module is written new for Godot and Metal/Vulkan ray queries. On the processor its rays are
[Embree](https://github.com/RenderKit/embree)'s (Apache-2.0), in the copy Godot already carries for occlusion culling
(`modules/raycast`); a build without that module uses Godot's own `TriangleMesh`.

| Project | Licence | Commit looked at | Verdict |
|---|---|---|---|
| [Steam Audio](https://github.com/ValveSoftware/steam-audio) | Apache-2.0 | b93101c9dc1c80c7489b15755aea3e2b69873077 | Learned from and rewritten |
| [godot-steam-audio](https://github.com/stechyo/godot-steam-audio) | MIT | 8f65c29b21c1d8cdbf2d6dbfc53c92ef95dd2a93 | Passed over |

## Taken from Steam Audio (Copyright Valve Corporation, Apache-2.0)

- The table of wall materials (absorption and transmission in three bands; `sound_tracer.cpp`, `get_preset`) and
  the air's absorption per metre. Scattering values are ours.
- The method: rays from the listener shared by every sound; shadow rays to each sound at every hit; a decay time from
  the line through the energy decay; occlusion by points in a sphere; echo by a feedback delay network of 16 lines.

## Passed over

- Steam Audio 4.8.1 as the fallback for machines without rays. Timed on one M5 thread with 32 sounds and 256 rays in the
  gate's town (68,160 triangles): Steam Audio 0.6 ms, but without the ways round corners, which it only has baked; ours
  56 ms with Godot's `TriangleMesh`, 3.2 ms with Embree, 0.9 ms of it all but the ways round corners. Embree was 17
  times as fast for no new library (Steam Audio's is 25 MB for the Mac), so Embree it is.
- Steam Audio itself. It can be given a ray tracer of one's own, but asks it for one bounce of one batch at a time, so
  a GPU tracer pays a round trip per bounce; its simulation runs on the processor and its library is large. Ours is one
  GPU submission a trace for all sounds.
- Its HRTF, convolution reverb and baked probe pathing: more than a game heard from above needs. A later step.
- godot-steam-audio: tied to Embree on the processor.

## Formulas

Maekawa's barrier as fitted by Kurze and Anderson (10 log10(3 + 20 N)); Jot and Chaigne's absorbent delay lines;
Eyring's reverberation time (in the gate).
