# World and unit graphics

Parts a game can use one at a time. None knows any game, needs another, or comes with art. The C++ is in `native/`, with
the shaders inside it; `../../build.sh` puts it all in the program.

| Class | What it does | Start with |
|---|---|---|
| `CommandModelMaterial` | one material for any model: team colour by mask, glow, wear and damage, being built | `dress(model, MASK_TEXTURE, mask)`, then `set_look(model, team, damage, built)` |
| `CommandCrowd` | thousands of copies of jointed or skinned models; outlines and ground rings | `add_kind(model)`, `add(kind, place)`, `pose_part(...)`, `set_marked(...)` |
| `CommandMotion` | an animation, or a pose function, as compact data a crowd plays back | `CommandMotion.bake(model, "walk")`, `crowd.add_motion(kind, motion)`, `crowd.play(id, motion)` |
| `CommandPlantMaterial` | wind for any tree or grass mesh | `from(material)`, `set_wind(way, strength)`, or `set_air_everywhere(wind)` |
| `CommandGround` | land, with five blended kinds of ground, grass, and water with waves | `set_land(land)`; or `set_heights(...)`, `set_layer(...)`, `set_mask(...)`, `bake_shadow(...)`, `set_water(level)`, `set_picture(image)` |
| `CommandIcons` | what things turn into from far off | `add_shape(SQUARE, DOT)` or `add_picture(image)`, `add(icon, place, colour, size)` |
| `CommandFog` | unseen, seen before and visible; blips and last-seen ghosts | `set_grid(...)`, `set_sight(side, cells)`, `set_viewers([side])`, `cover_all(smoke)` |

Far out, a crowd gives way to icons by itself: a copy with an icon of `CommandIcons` at its place goes as that icon comes, at the icon's sizes.
Once some of a crowd have icons, a copy of a kind that was given none gets a plain mark in its team's colour, if the game ever
moved it or gave it a team. A crowd with no icons is always drawn: at 4 pixels across or less in its simplest shape, with no shadow.
`crowd.set_changeover(big, small)`, in pixels, is for a game that would rather say itself when copies go; `(0, 0)` is never. `crowd.get_spots(ids)` gives the places to hand to `icons.set_places`. `fog.add_ghost(crowd.get_mesh(kind), ...)`
draws a copy as last seen.

A crowd simplifies each model by itself for farther off; `add_kind(model, middle, far)` takes a game's own simpler models instead
(either may be left out). Their parts follow the model's by name.

`ground.set_land(land)` takes all of a `CommandLand`. Grass grows on kind 0 round the camera: the graphics card works out each blade from the
heights and the mask, so a land of any size costs the same and nothing is kept for it. Machines without Forward+ get it less far off (40 m,
not 90), three of the six waves, and water on a coarser grid; nothing is set by hand.

`ground.set_picture(image)` lays one painting over the whole land; the kinds of ground show through up close as grain. For a large one, make
a folder of tiles once with `CommandGround.cut_picture(image, folder)` and use `set_picture_folder(folder)`: only tiles near enough to
matter are loaded, 64 at most (90 MB; `set_picture_pages` changes it).

In fog, `DETECTED` cells (radar, say) are shown between visible and seen before; `fog.set_detected_look(colour)` sets how dark, by alpha.

`crowd.set_poses(ids, places)` sets every part of many copies of a kind at once, for a game that animates its units itself.

`CommandWorld.set_metre(units)` says how many of the game's units make a metre. Call it once. Places, heights and model sizes stay in the
game's units; patterns, texture sizes, gusts and water follow the metre, and all the effects' sizes.

`crowd.set_team_floor(0.15)` makes team colours show with no light at all; it is 0, off, unless set. `CommandModelMaterial` has it too.

`CommandPlantMaterial.set_air_everywhere(wind)` gives every plant one wind, in metres a second: the call for a weather part to make.
With no wind, plants use a shader without it.

`fog.cover_all(node)` hides smoke, fire and beams wherever the side does not see; `fog.cover(material)` does one material. Call it once
for each, when made.

The list of seven features had one more row, "the deck copies": the same features again in another folder. These replace both, so
there is no module for it.

### A game's own look

A crowd draws a model in the game's own shader, all of it, where that shader has the line `//POSING` inside `#ifdef CROWD`, after the
uniforms `state_map`, `live_map`, `motion_map` (`sampler2D : filter_nearest`), `clock` (`float`) and `parts` (`int`); the functions
that pose a point go there. Its `vertex()` then has:

    #ifdef CROWD
    int from = texel_of(INSTANCE_CUSTOM);              // this copy's numbers
    vec4 team_damage = number(state_map, from);        // set_team, set_damage
    vec4 own = number(state_map, from + 5);            // set_numbers: three of the game's, and how far it has faded out
    mat3 turn;
    VERTEX = posed(VERTEX, CUSTOM0, CUSTOM1, from, turn);
    NORMAL = straight(turn * NORMAL);
    #endif

`PARTIAL` is defined for copies that fade; `INSTANCE_CUSTOM.y` says how far. `crowd.set_shared(name, value)` sets one of the shader's
uniforms for every copy.

## Examples and tests

`examples/` has a scene for each. `tests/sums.gd` needs no window. `tests/pictures.gd` draws every feature with and without, from the
same camera, and fails where the two are too alike (`sabotage` leaves the features off, to show that it can). `tests/missing.gd` checks that no unit, however
small or thin or near the edge, is left out. `tests/far.gd`, which the gate runs, checks that
far out less is drawn. Use `tests/all.sh` for Studio One/Vulkan including the benchmark or `tests/all.sh quick` to omit only timing.
`tests/renderers.sh [example ...]` checks pictures on that single route. WORLD_ONE_CHECKS_OK excludes the historical Metal, OpenGL and Forward+ matrix.

## Limits

- In a recording, or posed one at a time, a part can turn, move and change size evenly, but not stretch one way; with `set_poses` it can.
- A skinned model must rest in the pose its skin was bound in, as glTF files nearly always do.
- A recorded motion that reaches more than 1.6 times its model's size may vanish at the picture's edge; posed parts do not.
- A crowd is sorted out for the main camera; another view of it, such as a small one in a corner, shows what that camera sees.
- Fog lies over everything solid. A see-through thing is tinted with what is behind it until it is covered. Covering remakes an ordinary
  material from its colour, picture, glow, shading, blending and billboarding; its other settings are lost. A game's own shader must not
  leave `fragment()` early. One that is covered by one fog stays so.
- A painting is at most 16,384 pixels each way. Its nearer tiles sharpen when they arrive, without a fade.
- Ground has no holes or overhangs. Water is at one level. What floats is told of all six waves on every machine, drawn or not.
- OpenGL (Compatibility): sunlight looks brighter, as that renderer adds lights up differently, and the kinds' textures show their repeats.
- The kinds' textures are kept alike: if they differ in size or sort, all are made as large as the largest (2,048 at most).
- Mobile on Metal: the fog's depths can be a frame old when the window is not drawing by itself.
