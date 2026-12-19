# Other people's code

| Name | Version | Where from | Licence | Used for |
|---|---|---|---|---|
| godot-cpp | 973a98f | https://github.com/godotengine/godot-cpp | MIT | linked into the library, to speak to Godot; not kept here |
| meshoptimizer | c7d40a1873 | https://github.com/zeux/meshoptimizer | MIT | the simpler far-off crowd shapes; its simplifier and (v1.3) vertex packer, unchanged, in `native/meshoptimizer/` |
| read, not copied | | Bevy's meshlets (https://github.com/bevyengine/bevy), NVIDIA's vk_lod_clusters (https://github.com/nvpro-samples/vk_lod_clusters), Mara and McGuire's sphere bounds (JCGT 2013) | MIT/Apache-2.0, Apache-2.0, paper | how `CommandDetail` hides covered parts and loads parts from a file |
| Terrain3D | 1.1.0 (629bbd6552), by Cory Petkovsek, Roope Palmroos and contributors | https://github.com/TokisanGames/Terrain3D | MIT, in full below | pieces of its shaders, rewritten: `PROVENANCE.md` says which |

Nothing here is GPL, and no art was taken.

## Learned from, written again

| Name | Licence | What |
|---|---|---|
| [boujie_water_shader](https://github.com/Chrisknyfe/boujie_water_shader) 25f3c2da45 | MIT | water's colour dying away with depth by Beer's law |
| [Godot-Foam-Water](https://github.com/antzGames/Godot-Foam-Water) 22e003688c | MIT | ragged foam where the water meets the land |

## Terrain3D's licence

```
MIT License

Copyright (c) 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Looked at, not used

Read:
- Terrain3D as a whole, against `CommandGround`: it has 32 kinds of ground, painting tools, holes and land in streamed regions, which a
  game with an editor-made open world would want. Ours takes heights at run time, needs 5 kinds and one mask, and moves smoothly between
  sizes; Terrain3D would be a second extension of some size for what it adds. Worth taking if the
  studio grows a land-painting tool.
- [FogOfWar](https://github.com/AsehesL/FogOfWar) 4219c8c527 (MIT, Unity): the same one sheet over the picture as ours; it leaves see-through things uncovered.
- [SimpleGrassTextured](https://github.com/IcterusGames/SimpleGrassTextured) 7f67f61ffa (MIT): one wind for all grass, as ours now; its bending is simpler.

Seen by description or file list only:
- [MightyTerrainMesh](https://github.com/jinsek/MightyTerrainMesh) (MIT, Unity): the best found for one great picture loaded in tiles, but bound up with Unity's
  terrain. For Godot none was found.
- [arcaneenergy/godot-multimesh-scatter](https://github.com/arcaneenergy/godot-multimesh-scatter) (MIT) and others found by searching for crowds and MultiMesh
  animation: they place things or draw fur; none poses jointed units.
- [GodotOceanWaves](https://github.com/2Retr0/GodotOceanWaves) (MIT): rolling sea by FFT; far more than still water needs.
- [godot-water-shader](https://github.com/emilje/godot-water-shader) (MIT): needs extra passes for its foam.
- [godot-fog-of-war](https://github.com/jeroendenhaan/godot-fog-of-war) (GPL-3.0): nothing ours lacked that would be worth a part under GPL.
- [Godot-Octahedral-Impostors](https://github.com/wojtekpil/Godot-Octahedral-Impostors): pictures in place of far models; they cannot show turned turrets, and icons take over soon after.
- [Godot_Vertex_Animation_Textures_Plugin](https://github.com/antzGames/Godot_Vertex_Animation_Textures_Plugin): motion stored for each point; ours stores it for each part, which is smaller and can be posed by hand.
- [Godot-MTerrain-plugin](https://github.com/mohsenph69/Godot-MTerrain-plugin), [godot_heightmap_plugin](https://github.com/Zylann/godot_heightmap_plugin): as Terrain3D, and less used.
