# BAR native simulation (`sim/`)

The Godot-native replacement for the Recoil engine's simulation. The owner
chose this direction on 2026-11-11: the finished game runs on this code, not on
a Recoil process. Recoil stays in the repo as a reference implementation to
test against (the "oracle") and as the source of BAR's resolved unit data.

The movement rules here are ported from Recoil's source (GPL v2 or later), so
this code is GPL v2 or later as well. Each file says so in its header.

## Comparing simulation recordings

Build the Rust tool once with Cargo 1.89 or newer. Run it from the checkout root. The command examples below use the default Cargo target directory.

```sh
cargo test --release --locked --manifest-path sim/oracle/compare/Cargo.toml
cargo build --release --locked --manifest-path sim/oracle/compare/Cargo.toml
compare=sim/oracle/compare/target/release/compare
"$compare" --help
```

Check weapon data after exporting the Lua weapon definitions, combat definitions and unit files.
Set `data` to the export directory when comparing a different snapshot.

```sh
data=sim/data.nosync
"$compare" stockpile "$data/lua/lua_weapondefs.json" sim/game_ext/src/command_stockpile_limit.inc
"$compare" shields "$data" sim/game_ext/src/command_shield_power.inc
```

Both commands compare by default. Exit 1 means the generated table differs. Exit 2 means
the input or command was invalid. Append `--write` to regenerate the named table, then
inspect the source diff and repeat the check. The retained comparison simulator uses the same table names under `sim/command/src`.

Use `air`, `los` or `pieces` with a native trace followed by the reference trace. The reference frame equals the native frame plus `--shift`. Aircraft default to one. Visibility chooses the fewest differing rows and grids across offsets zero to two, preferring one on ties. Pieces choose the offset with the smallest worst unit position error. Use `paths` with two path files and optional requests, or `smooth_mesh` with a dump directory.

Aircraft, pieces and terrain return 1 on differences. Paths and visibility report differences and return 0 for completed comparisons. Invalid input returns 2. Missing aligned aircraft or visibility samples, incomplete route counts and absent terrain pairs no longer count as matches. Only the initial terrain frame can lack a native dump. The separate whole-trace comparison remains in `compare_traces.py`.

## Layout

| Path | What it is |
| --- | --- |
| `core/` | The simulation. C++20, no Godot and no Recoil headers. Builds as `barsim_core`. `core/src/command_gadgets.cpp` is not simulation: the stand-ins for seven BAR Lua gadgets, which a host installs on its `Sim` (the runner does; the Godot binding installs the five construction ones). |
| `tests/` | Headless tests for the core (`barsim_tests`, `barsim_cob_tests`) and for Lua (`barsim_lua_tests`). |
| `lua/` | The Lua host: runs BAR's own synced Lua (its gadget handler and gadgets) on a `Sim`. Builds as `barsim_lua`; the core does not depend on it. See "Lua". |
| `third_party/lua/` | Recoil's Lua 5.1 fork, vendored as source (`barsim_luavm`). Its own `README.md` states origin, licences and numerics. |
| `tools/barsim_run.cpp` | Runs a scenario file and writes a per-frame trace. |
| `godot/` | Thin GDExtension binding. Exposes the core to GDScript as `BarSimNative`. |
| `oracle/` | Scripts that drive real Recoil: export BAR's definitions, record a reference trace, compare traces; `rng_dump.py` reads the engine's log of its synced random draws. |
| `scenarios/` | Scenario files (`barsim.scenario.v1`) used by the runner, the Godot test and the oracle. |
| `data.nosync/` | Exported BAR data: unit and feature definitions, terrain, the map's features (generated, not in Git). |
| `core/src/data_file.cpp` | `barsim::ReadDataFile`, the one reader of `data.nosync` for the core, the Lua host, the AI link, the tools and the scripts (`BarSimNative.read_data_file`, `godot/foundation/sim_data_file_v1.gd`). The package stores `vfs/`, `scripts/` and each variant's `scripts/` packed (`0x89 'C' 'Z' 0x01`, the unpacked size, a zlib stream; `tools/macos-game/stage_content.py`); it unpacks those and reads any other file as it is, so the LAN content key and every trace are the same packed or loose (SIZE-5 E). |
| `build*.nosync/` | Build trees (generated). |

Godot side, all under `godot/sim_native/` plus `godot/barsim.gdextension`:

- `barsim_loader.gd` loads the extension on first use, so the rest of the
  game is unaffected when the library has not been built.
- `native_sim_adapter_v1.gd` is the backend the game client talks to. It has
  the same signals, methods and result shapes as the Recoil backend
  (`godot/bridge/command_engine_process_ui_adapter_v1.gd`), so the play controller
  drives either one. Requests the native sim cannot serve yet are refused with
  `not_in_native_sim_yet`, never faked.
- `native_match_options_v1.gd` builds a native session on Angel Crossing from
  the exported data and the client's own asset catalogs, set up as the runner
  sets up a recording's match start (features created 5 elmos up, the map's
  gravity and metal step, the five gadget stand-ins).
- The game menu has a third mode, "Native simulation preview"
  (`godot/bridge/client/command_game_v1.gd`); the controller picks the backend
  from `session_options_override["backend"]`. Recoil remains the default.

## Build and test

```bash
sim/run-tests.sh
```

That builds everything and runs, in order: the core tests, the unit script
tests and the Lua tests (the VM's numerics against Recoil's, the VFS, call-in
order, BAR's gadgets on real data); the standalone
runner twice on one scenario (traces must be identical); the same scenario
through the Godot binding (final state hash must equal the runner's); the
adapter contract test; the client controller and menu tests; the client's
nano turret behaviour against a fake backend; piece poses and a whole match
start through the adapter against the runner (state hashes); and the real
client and the real menu running on the native backend with BAR's terrain,
definitions and models. Needs CMake, Ninja and a C++20 compiler; the Godot
steps also need Godot 4.6 and a godot-cpp checkout (`GODOT_CPP_DIR`, default
`tmp/godot-cpp`). The last four steps print `..._SKIPPED` without the exported
data (see "Checking against Recoil").

By hand:

```bash
cmake -S sim -B sim/build.nosync -G Ninja && cmake --build sim/build.nosync
sim/build.nosync/barsim_tests
sim/build.nosync/barsim_run sim/scenarios/flat_smoke.json trace.jsonl
```

## Projectile interpolation

Engine's bridge and Deck clients use `MotionBatch.shifted_instances` through
`frame_shift_v1.gd`. For each moving row the C++ binding subtracts velocity
times the remaining fraction of the simulation step from the three translation
values. The published buffer stays unchanged. The script implementation supports
comparison runs without the extension and clients with older bindings.

Run the C++ checks from the repository root with a C++20 compiler.

```sh
c++ -std=c++20 -O3 -ffp-contract=off sim/tests/test_frame_shift.cpp -o tmp/test_frame_shift
tmp/test_frame_shift
```

After rebuilding the extension run the existing headless
`res://foundation/tests/motion_v1_test.gd` suite. For a before/after comparison
use the previous script from Engine `50a6ca535` and the current helper in the same
player. Compare complete float buffers as bytes, including trailing partial rows,
and check the original again after changing the result.

On M5 Max, Studio `bf7a302aa` matched all 180 headless cases per configuration
with the new binding, the old binding and no binding. The cases used strides
12, 16 and 20, ten sizes from 0 to 4096 and six fractions from 0 to 1.
For timing, use complete rows and one velocity per row with every fifth velocity
stationary. Alternate call order over nine pairs after one warmup pair.

| Floats per row | Rows | Original µs per call | C++ via script µs per call |
| --- | ---: | ---: | ---: |
| 16 | 1 | 0.389 | 0.388 |
| 20 | 1 | 0.379 | 0.392 |
| 16 | 800 | 74.90 | 2.67 |
| 20 | 800 | 72.52 | 2.86 |
| 16 | 2000 | 183.40 | 5.50 |
| 20 | 2000 | 180.54 | 6.34 |

The one-row case is sensitive to dispatch overhead. These timings exclude
rendering and do not establish frame-rate changes. The separately pinned Game
client does not call this helper.

## Determinism

The same inputs must give the same state on every machine: lockstep
multiplayer, replays and later cross-play all depend on it.

- One fixed step of 1/30 s. No wall-clock time, no threads, no unordered
  containers in simulation state.
- Float math only through `barsim/fmath.h`. `Sin` and `Cos` are a port of the
  fdlibm single-precision routines; no libm transcendental is called.
- Recoil's own arithmetic is kept where it is part of the result, even where it
  looks improvable: vectors are normalised with its approximate inverse square
  root (`ISqrt`, off by up to 5e-6), `Mix(a, b, 1)` is computed, not replaced
  by `b`, and a vector is divided by multiplying with the reciprocal. Do not
  "clean these up": each one changed recorded results.
- Compiled with `-ffp-contract=off -fno-fast-math` (`/fp:strict` on MSVC).
  These flags are `PUBLIC` on `barsim_core`; do not override them.
- `Sim::StateHash()` digests all synced state. Compare it across runs,
  machines and backends.

Verified so far, on one machine (Apple Silicon): repeat runs give identical
hashes on every frame, and the heading lookup table is bit-identical to
Recoil's (its checksum `0x3d51b476` is asserted in the tests). The x86-64 build
(Rosetta on the same Mac) writes byte-identical traces, hashes included; see
"Closing the differences". Not yet verified: a Windows or Linux compiler.

## Checking against Recoil

`oracle/` runs the pinned headless Recoil with BAR as a reference. Nothing in
it is part of the game. The source that engine was built from, and the one to
read when porting, is `.codex/recoil-clean/2026.06.08-rehydrated` (not in Git).

```bash
# BAR's unit and feature definitions and the map (terrain and its 1,180
# features), as the engine resolved them -> sim/data.nosync/
python3 sim/oracle/run_oracle.py export

# Record a scenario in real Recoil, run it natively, compare frame by frame
python3 sim/oracle/run_oracle.py trace sim/scenarios/move_basic.json
sim/build.nosync/barsim_run tmp/sim-oracle/traces/move_basic/native_scenario.json \
    tmp/sim-oracle/traces/move_basic/native_trace.jsonl
python3 sim/oracle/compare_traces.py tmp/sim-oracle/traces/move_basic/native_trace.jsonl \
    tmp/sim-oracle/traces/move_basic/oracle_trace.jsonl
```

The native run starts from what the engine had at scenario frame 0: the same
positions and headings, the same unit ids and frame number, the other units
in the match, and every map feature with its id and blocking state. That
matters because Recoil staggers several rules by `(frame + unit id)` and slow
updates by creation order. The trace also records each frame on which a
feature appears, disappears or stops blocking. Scenario units are put
on hold-fire and hold-position, since the native sim has no weapons and BAR
units chase enemies on their own. Recordings made since 2026-11-13 also
replay the start of the match before scenario frame 0 (`"matchStart"` in the
native scenario: the map's features created 5 elmos up and falling, each unit
created after the engine frame it was given on), which is what leaves the
pathfinder its backlog of the first 330 to 400 frames; see item 7 of the
construction findings.

Results on 2026-11-12 (Recoil 2026.06.08, BAR test-30013, Angel Crossing 1.4,
real unit definitions). Position error is the largest 3D distance between the
two runs on any frame.

| Scenario | What happens in it | Units | Worst position error | Worst heading difference |
| --- | --- | --- | --- | --- |
| `move_basic`, 700 frames | plain move, stop mid-move, queued two-leg move, 180 degree turn-around | 4 | 0.0002 elmos | 0 |
| `move_slope`, 620 frames | 49 elmos of height each way | 2 | 0.0067 elmos | 1 unit (0.005 degrees) |
| `collide_headon`, 600 frames | two tanks driving at each other, a bot and a tank crossing; they swerve up to 29 elmos | 4 | 0.0002 elmos | 0 |
| `collide_crowd`, 700 frames | six units sent to one spot; ten pairs touch, they end 16 to 58 elmos from it | 6 | 0.0005 elmos | 0 |
| `collide_idle`, 600 frames | a tank driven through four idle allies, a bot sent to an occupied spot; five idle units get pushed | 7 | 0.000001 elmos | 0 |
| `collide_enemy`, 700 frames | a tank sent through a standing enemy, two enemy bots head-on; nothing is pushed | 4 | 0.0001 elmos | 0 |
| `feature_trees`, 700 frames | a medium tank and a heavy bot each driven through a fir tree (they crush it); a light tank and a light bot each sent through one (they go around it) | 4 | 0.000007 elmos | 0 |
| `path_forest_group`, 900 frames | six light units standing together sent 1,150 elmos through fifty trees; two routes are searched, two are copies of those, two are searched only up to a route already found | 6 | 0.0061 elmos | 1 unit |
| `path_forest_spread`, 900 frames | the same six further apart, each with a route of its own (38 to 53 waypoints), crowding each other on the way | 6 | 0.023 elmos | 2 units |
| `path_long_detour`, 1,700 frames | a bot and a tank on detours of 2,500 and 3,000 elmos (44 and 55 waypoints), each re-ordered elsewhere part of the way; one route is replaced once more while being followed | 2 | 0.0005 elmos | 1 unit |

In every scenario every unit comes to rest on the same frame in both runs. All
of these runs have the map's 1,180 features loaded in the native sim. Both
crushed trees stop blocking on the same frame in both runs (114 and 131) and
are removed on the same frame (358 and 376); the removal frame depends on a
random number, see the gaps below.

Routes are compared as well: the trace records a unit's waypoints every time
they change (`"up"`, what `Spring.GetUnitEstimatedPath` returns), and
`compare_traces.py` pairs the changes of the two runs. All 144 route changes
in the ten scenarios happen on the same frame in both runs, with the same
number of waypoints; 19 of them are searched routes (up to 73 waypoints),
which agree to 0.000006 elmos. The one visible difference is the start point
of a straight-line route in `move_slope`, 0.0033 elmos off because that is
where the unit itself is (see the first remaining difference below). The
order of events is the engine's: the request and its temporary waypoints on
the frame of the order, the straight-line check at the end of that frame, a
searched route one frame later, a shared copy one frame after that.

What the comparisons found and fixed in the port, in the order found:

1. Definition keys must match case-insensitively.
2. A unit's first move starts by steering toward a zero vector for one frame
   (a Recoil quirk, now reproduced).
3. Units above top speed on a slope need Recoil's drag rule.
4. Recoil normalises vectors with an approximate inverse square root. Using an
   exact one left errors of up to 0.9 elmos and a wrong final heading after a
   stop; it also means flat ground has a slope of 4.35e-6 in Recoil, not 0.
5. The waypoint direction stops updating when the unit is within a relative
   1e-4 of the waypoint's coordinates, not an absolute 1e-4.
6. Recoil's avoidance check runs every third frame per unit, staggered by
   `(frame + unit id)`, so a replay needs the engine's ids and frame number.
7. Crushing a tree is BAR's rule, not the engine's: the tree feller gadget
   stops the tree blocking at once and removes it about 245 frames later.
   A feature's crush resistance is not exposed to Lua; it is read from BAR's
   raw files and otherwise equals the feature's mass, as in the engine.

Known remaining differences:

- The runs are not bit-identical. Positions differ by up to 0.0005 elmos on
  flat ground. Units that tilt with the terrain (armflash) are the worst case,
  0.0067 elmos on the hill; upright units stay under 0.0003. Cause not found
  yet; it has to be found before cross-play.
- With many searched waypoints and units pushing each other the same drift
  reaches 0.023 elmos (`path_forest_spread`). Routes themselves are identical.
- Checked on one machine only (Apple Silicon).

Not yet compared against Recoil: sliding along a building or along a feature
a unit cannot crush, features other than fir trees, water and
ships, crowds larger than seven units. (Two hovercraft leaving their platform
over land are: `fac_hover`, exact.) (Walking between buildings and a
route replaced because the ground under it changed are compared in the
construction section.)

## What slice 1 covers

Ground units on real terrain: MOVE, STOP and shift-queued MOVE orders;
acceleration, braking, turn rate with turn inertia, reversing; terrain speed
from slope, water depth and terrain type; pathfinding around impassable
terrain and structures; arrival, failure and re-pathing; slow-update timing;
steering around moving units; collisions between units: allies push each
other, enemies and buildings are slid around, a unit whose goal or waypoint is
occupied gives it up; map features: each blocks the units that cannot crush it
(they path around and slide off it) and is crushed by the ones that can.

The code follows Recoil function by function (`CGroundMoveType`,
`GMTDefaultPathController`, `CMoveMath`, `MoveDef`, `CMobileCAI::ExecuteMove`,
`CReadMap` slope and normal maps, `CQuadField`, `CFeature`, and the QTPFS
pathfinder: `QTNode`, `NodeLayer`, `PathSearch`, `PathManager`, `PathCache`
and its three systems), with the same names, so the two can be read side by
side. The pathfinder is in `core/src/qtpfs_nodes.cpp` (the quad trees),
`qtpfs_search.cpp` (one search) and `qtpfs_manager.cpp` (who gets which route
and when). Movement is in
`core/src/ground_move.cpp`, units meeting units and features in
`core/src/collisions.cpp`, features themselves in `core/src/features.cpp`.

## Known gaps in slice 1

- Features move vertically only: one created above the ground, or left in
  the air or buried by levelling, falls or is lifted to it (construction
  section, item 7). In Recoil a wreck keeps the dead unit's speed and a
  falling tree can be pushed. Resurrection, fire and weapon damage to
  features are not ported; nothing creates wrecks yet because nothing dies.
- A crushed tree is removed after a delay that BAR draws from the engine's
  random numbers. The sim draws it from the same stream (see "Synced random
  numbers"): in a recording made with the stream followed the frame is
  Recoil's (`feature_trees`, 358 and 376). Recordings made before 2026-11-22
  carry no stream position, and there the frame is one to three off. Recoil
  also gives the falling tree a new id; the native sim keeps the old one.
- In the client a crushed tree tips over and sinks, timed from the row's
  `dying` and `remove_frame`; the fall always takes the gadget's 55 frames
  (BAR slows it for a light crusher, which the row does not carry). The six
  geothermal vents have no model in BAR either; the client marks each with a
  dark rim and a steam plume of its own, not BAR's effect.
- Units are never crushed. BAR leaves units uncrushable unless a gadget says
  otherwise, and gadgets are not ported.
- The separating-axis collision test is not ported (BAR's mod rules leave it
  off). Collisions with buildings are ported but not yet compared with Recoil.
  A structure's footprint is placed by truncating its position, as this
  engine version does; that was corrected from rounding by reading the
  source, not by a comparison.
- Idle mobile units do not affect pathfinding. In Recoil they make squares
  cost more.
- The pathfinder is a port of Recoil's QTPFS, with these differences. No
  threads: searches run one after another in the order Recoil indexes them,
  at the point Recoil launches its background task, and their results are
  applied where Recoil joins it; Recoil's result is the same as long as its
  own searches do not race with the next frame. Recoil keeps paths in an entt
  registry whose storage order decides search order, share-chain heads and
  path ids; that order is reproduced (`qtpfs::Registry`), and path ids are
  not compared with the engine's. Unsynced and Lua-requested paths are served
  by `qtpfs::ExecuteImmediate`, not by the manager. Exit-only zones (factory
  yards) are in the quad trees and are marked when a structure with such
  yardmap squares is placed; the mover's side of them is in the factory
  section.
- Terrain passability is tested under the unit's center square only, in a few
  places where Recoil tests the whole footprint.
- Hovercraft use their own speed rules; two of them moving out of a platform
  over land match Recoil exactly (`fac_hover`, re-run 2026-11-23), hovercraft
  on water and in battle have not been compared. BAR enables hover strafing
  (`allowHoverUnitStrafing`), which is not ported.
- Three unit fields the engine does not expose to Lua are read from BAR's raw
  unit files instead (`turnInPlaceAngleLimit`, `upDirSmoothing`,
  `pushResistant`), before BAR's own post-processing. The first matched in the
  comparisons above; the other two are unset for every ground unit.
- Map atmosphere and water density use the engine defaults.
- Every one of the 581 unit definitions is given its own model's name and
  the client's piece-model manifest has all of them; whether each converted
  model and its textures are sound is the asset audit's business
  (`scripts/run-asset-audit.sh`).
- (When this slice was written nothing else of the game existed. Economy,
  construction, factories, combat, sight, Lua and aircraft have their own
  sections below.)

## Unit scripts (COB)

532 of BAR's 581 unit definitions animate and signal through compiled COB
scripts (`scripts/Units/X.cob`); the rest use Lua scripts, which the Lua host
runs when BAR's `unit_script` gadget is on (see "Lua unit scripts" in the Lua
section; without the host those units get the null script or a stand-in).
For two of the 532 (`corlab`, `coralab`) BAR runs a Lua script all the same;
see "Lua-scripted factories" in the factory section. In Recoil a builder only builds once its script has set INBUILDSTANCE,
a factory only once its script has opened the yard and set it, and a factory
builds at the piece its script names. The script engine is a port of Recoil's
`CobFile`, `CobThread`, `CobEngine`, `CobInstance`, `CobScriptNames`,
`UnitScript`, `UnitScriptEngine`, `NullUnitScript` and the piece hierarchy
(`LocalModel`, `LocalModelPiece`, `Transform`, `CQuaternion`):

| File | What it is |
| --- | --- |
| `core/include/barsim/cob.h`, `core/src/cob.cpp` | Bytecode loader, every opcode, threads, the scheduler (running, waiting and sleeping threads in Recoil's order), signals, callins by name. |
| `core/include/barsim/unit_script.h`, `core/src/unit_script.cpp` | Animation (turn, move, spin, scale, wait-for), GET/SET unit values, the null script, the script library, the per-frame tick. Talks to the sim only through `UnitScriptHost`. |
| `core/include/barsim/model_pieces.h`, `core/src/model_pieces.cpp` | A model's pieces and each unit's piece transforms. |
| `core/src/sim_scripts.cpp` | The Sim's side: creating a unit's script, the host, hashing. |
| `tests/test_cob.cpp` | `barsim_cob_tests`: hand-assembled bytecode, then every BAR script (skipped without the data). |
| `oracle/export_scripts.py` | Copies the `.cob` files and writes every model's piece tree from the BAR package into `data.nosync/`, and records in `scripts_index.json` which Lua script BAR runs for a unit definition, if any. No engine run. |
| `compare pieces` | Compares piece matrices of a native and a Recoil trace. |

A `Sim` only has scripts after `SetScriptLibrary()`; without it nothing changes,
the state hash included. With it, a unit gets its script at creation and
`Create` runs (`CUnit::PostInit`), scripts tick once per frame after the units
and the path manager (`CGame::SimFrame`), the ground mover calls
`StartMoving` / `StopMoving` when a unit starts or stops (`UpdateOwnerSpeed`),
script state is part of `StateHash()`, and a destroyed unit's threads go with
it. Driving builders and factories:

```cpp
CUnitScript* s = sim.UnitScript(unitId);      // null without a script library
s->StartBuilding(heading, pitch);             // builder; radians, relative to the unit
s->StopBuilding();
s->Activate(); s->Deactivate();               // factory: CFactory calls these itself
s->StartBuilding();                           // factory: a unit was started
s->SetActivated(on);                          // CUnit::Activate / Deactivate (callin runs once)
s->InBuildStance(); s->YardOpen();            // what the script has set
s->State().buggerOffRequests;                 // times it SET BUGGER_OFF
int piece = s->QueryBuildInfo();              // also QueryNanoPiece()
Vec3 world; sim.GetUnitPieceWorldPos(unitId, piece, world);
static_cast<CobInstance*>(s)->Call("MMStatus", 1);   // any function, as a BAR gadget would (if s->IsCob())
```

A query for a function the script lacks returns 1, not -1: Recoil hands back
the untouched argument array, whose first entry is the argument count.

```bash
python3 sim/oracle/export_scripts.py          # scripts and piece trees -> sim/data.nosync
python3 sim/oracle/run_oracle.py trace sim/scenarios/script_walk.json   # "pieces": true records piece matrices
sim/build.nosync/barsim_run tmp/sim-oracle/traces/script_walk/native_scenario.json \
    tmp/sim-oracle/traces/script_walk/native_trace.jsonl
"$compare" pieces tmp/sim-oracle/traces/script_walk/native_trace.jsonl \
    tmp/sim-oracle/traces/script_walk/oracle_trace.jsonl
```

`barsim_run` loads scripts when the scenario has `"scripts": <data dir>` or
with `--scripts=DIR`; `"scriptAge"` on a unit starts its script as many
frames old as the engine's was, and the order `{"cmd": "cob", "fn": ..., "args": [...]}`
calls a script function.

Results on 2026-11-12 (same engine, game and map as above), every piece's
model-space matrix on every frame, 599 frames each:

| Scenario | Units | Result |
| --- | --- | --- |
| `script_walk` | 5 bots (armck, armpw, corck, corak, armham) and 3 vehicles (armflash, armcv, armstump): idle, walk, stop, turn around, restart | all 8 identical to the 9 digits the traces print (rotation entries within 5e-10, positions within 5e-8 elmos) |
| `script_mix` | 10 structures (armlab, corlab, armvp, armsolar, armrad, armllt, armnanotc, armmakr, armestor, armadvsol) and 12 more bots, tanks, a spider and amphibious vehicles | 20 identical in the same sense; 2 differ, both because a BAR Lua gadget calls into the script (below) |

The two differences: `armmakr` opens its covers on frame 448 in Recoil because
BAR's energy conversion gadget calls its `MMStatus(1)`; with that one call
added to the native run on the same frame it is identical again. `armadvsol`
is turned toward the sun by BAR's sun-facing gadget (`lua_solarpoint` in
`Create`, answered with a `solarreturn` call); read from the source, not
reproduced. Both gadgets are Lua and not ported.

Limits (NE-4, not Recoil's): a thread that runs `kCobTickOpBudget` (10,000,000)
opcodes in one tick without sleeping or ending, or nests calls `kCobMaxCallDepth`
(1,000) deep, dies with a script error before the next opcode. Recoil has no
limit (the match hangs, or memory runs out). Translated blocks that would cross
the budget go back to the interpreter, so both ways stop at the same opcode.
`barsim_cob_tests` runs endless loops and recursion by hand, and a seeded fuzz of
BAR's scripts with random words changed (`BARSIM_COB_FUZZ=n`, default 200),
translated against interpreted; it also prints the most opcodes the unchanged
scripts run in one call or tick.

Known gaps:

- Random numbers: the COB random opcode draws from the sim's synced stream,
  which is Recoil's ("Synced random numbers"); in the recordings made with
  the stream followed every script draw lands where the engine's did. The
  two recordings above predate that and drew 3 and 1 numbers from elsewhere
  on the stream without it showing in the compared pieces.
- `call-script lua_X()` reaches the host's `LuaCall`, which knows no functions:
  the status is 0, as for a function BAR never registered. Gadgets that call
  into scripts (`Spring.CallCOBScript`: energy converters, sun-facing solars,
  stun, reactive armour, wind generators and others) are not ported.
- Nothing calls `ExtractionRateChanged`, `WindChanged`, `SetSFXOccupy`,
  `HitByWeapon`, `Killed`, the weapon callins or the transport callins yet;
  they are ported and tested on hand-assembled scripts only. (The sim's own
  on/off switch reaches `SetActivated` since the construction work.)
- SET of values the sim owns (MAX_SPEED, HEADING, UPRIGHT, fire and move
  states, sensor radii, ...) is remembered and counted, not applied. SET
  ACTIVATION changes the script's state and runs the callin but does not switch
  the sim's unit. YARD_OPEN and BUGGER_OFF are recorded for the sim to act on.
- GET of values the sim does not have (weapons, cloak, transport, last
  attacker, flanking, POW) answers a placeholder and is counted in
  `ScriptStats::unimplementedGets`. ATAN, HYPOT, their XZ forms, KTAN and
  PIECE_PITCH are deterministic but not streflop's bit for bit (counted in
  `approximateMath`).
- Effects (emit-sfx, explode, show flare, sounds) are events for the host and
  change nothing; Recoil draws synced random numbers for a flying piece.
- Scale animations and the weapon, transport, landing-pad and kill callins have
  no comparison against Recoil. Piece visibility is hashed but not compared.
- Recoil's own animation checksum and creg save/load are not ported.

## Economy (first half of slice 2)

Teams hold metal and energy, units make, use and store them, extractors draw
on the map's metal, wind and tidal generators on the weather. Construction
(next section) calls the functions below.

What is ported, with Recoil's names (`core/src/team.cpp`, `economy.cpp`,
`extractor.cpp`, `defs_economy.cpp`; state in `barsim/team.h`):

- `CTeam`: current resources, storage, pull, income and expense per
  30-frame team interval and the previous interval's values, share levels,
  the overflow held back until the next team update, sharing of a surplus with
  allied teams (`nativeExcessSharing`) and the loss of what is still above
  storage. `CTeamHandler::GameFrame` runs it on frames divisible by 30, after
  the unit update, the path manager and the wind.
- `CUnit`: `UseMetal/UseEnergy/UseResources` (all or nothing; the request
  counts as pull whether or not it succeeds), `AddMetal/AddEnergy/
  AddResources`, `IssueResourceOrder`, `SetStorage`, `Activate/Deactivate`,
  `FinishedBuilding`, `TurnIntoNanoframe`, and the resource part of
  `SlowUpdate`: script-set unconditional and conditional make/use,
  `metalMake`/`energyMake` always, upkeep only while activated (a negative
  upkeep, as on BAR's solar collectors, is income), `makesMetal` and extraction
  only when the upkeep was paid, wind while activated, tidal always. Every
  unit gets a slow update, structures included; a unit being built gets none
  of the income.
- `CExtractorBuilding` and `CMetalMap`: an extractor claims every metal square
  whose centre is in range, down to its depth; a square already claimed that
  deep yields nothing more, and neighbours claim again when an extractor is
  switched off, removed or added. The engine's metal map is a byte per square
  times the map's `maxMetal`: `Sim::SetMaxMetal` gives that step (1.15 on
  Angel Crossing, whose exported amounts 204.7, 249.55 and 293.25 are 178,
  217 and 255 steps), and `Sim::SetMetalAmount` then rounds down to it,
  255 steps at most, as `CMetalMap::SetMetalAmount` does. Without it the
  amount is kept as given.
- `EnvResourceHandler`: tidal strength is a map constant. Wind keeps Recoil's
  rules (a new target every 451 frames, eased in, strength clamped to the
  map's range, a generator earns the strength up to its own cap) and draws
  from the synced stream. With the match's start vector from the engine
  (`Sim::SetWindVector`) and the stream followed, the wind is Recoil's on
  every frame (`eco_wind`, no value replayed). Every 450 frames, and when a
  generator is new, the generators' scripts are told the wind
  (`CUnit::UpdateWind`); BAR's wind generator scripts draw from the stream
  there. A sim without `SetWind` has no wind and draws nothing.
- `CMD_ONOFF` (85), and Recoil's kill sequence: `Sim::KillUnit` marks a unit
  dead, the next frame's unit update deletes it, and only then do its storage
  and its extraction area go.
- Unit definitions gain the economy fields and, for the construction work,
  build speed and distance, build options, yardmap, the can-assist/repair/
  reclaim/resurrect/capture flags and speeds, terrain limits and the builder
  flags; `GameRules` gains the mod rules the engine resolved (`Game.*`:
  construction decay, reclaim/repair/resurrect/capture factors, paralysis,
  excess sharing). The script and model names are exported but read by the
  unit script code, not here.

For the construction work: a build step is `UseResources(unit, pack)` (or
`HaveResources` first, as `CUnit::AddBuildPower` does); reclaim and resurrect
go through `IssueResourceOrder`; reclaimed metal is `AddMetal(unit, amount,
false)`; a unit that completes is `FinishedBuilding(unit, false)`, which
switches it on if its definition says so and adds its storage; construction
decay is in `Sim::SlowUpdateUnit`. They are
private `Sim` members taking a `Unit&`; `IssueUnitResourceOrder`,
`TurnIntoNanoframe`, `FinishUnit`, `SetUnitResourcing`, `AddUnitResource` and
`UseUnitResource` are the public forms by unit id.

### Economy scenarios against Recoil

`run_oracle.py export` also writes the metal map (`metal.f32`, the amount per
metal square after BAR's own gadgets placed the spots) and the map's extractor
radius, tidal strength and wind range. A scenario with `"teams"` is an economy
scenario: structures are ordinary `"units"`, orders may be `onoff` and
`destroy` (the engine's `/remove` cheat), and every frame of both traces
carries team rows (`"t"`, what `Spring.GetTeamResources` returns), unit rows
(`"ue"`) and the wind strength (`"w"`). In the oracle the `"teams"` entry only
sets BAR's start options; the native run starts from the team state the
engine had at scenario frame 0, which is put on the frame after a team update
so that the running totals the engine does not expose are zero.

Results on 2026-11-12 (same engine, game and map as above). Every value of
every row is compared as a 32-bit float; "differ" counts frames on which any
of a team's 18 values is not bit-identical.

| Scenario | What happens in it | Frames compared | Frames that differ |
| --- | --- | --- | --- |
| `eco_basic` | two solar collectors, an advanced solar, an extractor on a metal spot, a jammer with upkeep, a radar, a tidal generator, a bot walking | 599 | 0 |
| `eco_storage` | a fusion reactor fills an energy storage; metal overflows from the start; the full storage building is removed at frame 600 and 6,000 energy is lost | 899 | 0 |
| `eco_starve` | 435 energy/s of upkeep against 50 of income: energy hits zero, pull is eight times expense, a deep extractor produces only when its upkeep went through | 599 | 0 |
| `eco_mex_share` | three extractors on one spot; the first is removed, the deep one switched off and on; each time the others claim again | 649 | 0 |
| `eco_onoff` | a solar collector, a jammer and an extractor switched off and on, once within three frames | 499 | 0 |
| `eco_share` | two allied teams: one overflowing, one drained; the surplus moves at every team update | 599 | 0 (both teams) |
| `eco_wind` | two wind generators and a tidal generator, with the engine's recorded wind strength fed to the native run frame by frame (`"wind": "replay"`) | 999 | 0 |
| `eco_enemy` | two teams that are enemies: one with a fusion reactor and a metal extractor, one with two jammers and a solar collector that is switched off and on; recorded by a spectator | 599 | 0 (both teams, and the match's other two) |

A player's widget can read the resources of its own and allied teams only
(`Spring.GetTeamResources`). A scenario with `"spectate": true` is recorded by
a spectator, who reads every team's; the match then has three teams (the
engine gives the spectator's own team 0 a unit limit of 0), the scenario uses
teams 1 and 2, and the widget orders units through god mode.

The per-unit rows (activation, what each unit made and used, extraction rate,
storage) agree on every frame as well, compared from native frame 45 on: the
make/use display values span two slow updates, which the native run has not
seen before that.

What the comparisons found and fixed:

1. A native run that starts mid-match has to resume the slow-update round
   where Recoil's is on that frame (`Sim::Step`, first call); before, the
   round started over, which movement never noticed.
2. Sharing done at the team update just before scenario frame 0 is counted in
   the running interval, which the engine only shows 30 frames later; the
   oracle tool copies it back into the native start state.
3. The engine's slow updates go round in its own unit order, not by id; the
   oracle now records that order for economy scenarios.
4. A bot sent between two buildings took 16 waypoints natively against
   Recoil's 4, and `eco_basic` sends its bot the other way. This was put down
   to yardmaps (BAR's buildings have open squares units may walk through,
   and the native sim blocked whole footprints then). Yardmaps are ported
   now, but the cause was another: early in a match Recoil's pathfinder does
   not know the buildings yet (construction section, item 7).

BAR gadgets that touch team resources, and what the recordings do about
them: `game_team_resources` sets start resources and storage from mod options
(used to steer the start; its floor of 1,000 storage applies);
`map_metal_spot_placer` writes the metal map (exported after it ran);
`game_energy_conversion` runs the energy converters (no converter in any
scenario); `unit_windmill_control` adds wind income only where a unit or a mod option
carries an energy multiplier (none here); `unit_stun_storage` takes a stunned unit's storage
away (nothing is stunned); `game_tax_resource_sharing` replaces the engine's
sharing when a tax mod option is set (off, `nativeExcessSharing` is true);
`game_custom_map_tidal` and `map_waterlevel` change tidal strength by mod
option (off; the exported value is read after they ran). None of them is
ported. The others found (`game_quick_start`, `unit_mex_upgrade_reclaimer`,
`unit_geo_upgrade_reclaimer`, `unit_refund_on_lab_reclaimed`,
`unit_attached_con_turret_mex`, `unit_carrier_spawner`, `unit_cloak`,
`unit_shield_behaviour`, `unit_scenario_loadout`, `unit_zombies`,
`cmd_idle_players`, `ai_simpleai`, `cmd_give`, `cmd_dev_helpers`,
`game_prevent_excessive_share`, `game_no_share_to_enemy`,
`unit_builder_priority`, `unit_cheat_no_waste`) act on construction, combat,
sharing by hand or cheats, none of which a scenario does.

### The economy in the Godot client

With the native backend the client's resource bar is live. Every snapshot
carries the local team's record in the Recoil bridge's shape (`resources`:
`team_id`, and for metal and energy the amount, `_storage`, `_income` and
`_expense`; income and expense are the last finished 30-frame team interval,
so per second). `native_match_options_v1.gd` loads the exported metal map,
extractor radius, tidal strength and wind range, and gives each team BAR's
start values as its `game_team_resources` gadget does with default mod
options: 1,000 metal and energy in a storage of 1,000 each, the commander's
own storage included. Every team of the match gets them: the local team,
teams with a starting unit, teams named in `ally_teams` or `teams`, and
through the adapter's `team_defaults` any team whose first unit is spawned
later. The map's terrain types (speed factors per kind of ground) are loaded
as well. The adapter takes ON/OFF (85) through `live_generic_command` for
units that can be switched, and the client has a button for it ("Active:
ON/OFF", from the unit row's `activated`; the Recoil bridge's rows do not
carry that, so there the button is "On / Off": left click on, right click
off). Build menus, construction and
production in the client are described in "Slice 2 in the Godot client".

## Construction (second half of slice 2)

Builders, mobile or not (nano turrets), take build, REPAIR, RECLAIM (one
target or an area), GUARD, PATROL and FIGHT orders; a build order
puts a unit under construction (a "build frame") on the map, build power
turns the team's resources into its progress and health, and it is finished,
abandoned (it decays) or reclaimed. Buildings block the ground by their
yardmap, and the ground under a building is levelled first. Factories (next
section) use what is here.

What is ported, with Recoil's names:

| File | What it is |
| --- | --- |
| `core/src/builder_cai.cpp` | The order logic. `CCommandAI`: `AllowedCommand`, `GiveAllowedCommand` (shift-queueing, cancelling a repeated order, refusing overlapping ones, the route of a PATROL), `ExecuteStateCommand` (ON/OFF, REPEAT, MOVE_STATE, FIRE_STATE), `GiveWaitCommand`, `ExecuteInsert`, `ExecuteRemove`, `FinishCommand` with the repeat rule, orders dropped when the unit or feature they name dies; `CCommandQueue`'s tags. `CMobileCAI`: `ExecuteMove`, `ExecutePatrol`, `ExecuteFight`, `ExecuteStop`, `SetGoal`, `BuggerOff`, `NonMoving`, the slow guard, and the idle check that makes a unit standing on a build site walk off. `CBuilderCAI`: `GiveCommandReal`, `SlowUpdate`, `ExecuteBuildCmd`, `ExecuteRepair`, `ExecuteReclaim`, `ExecuteGuard`, `ExecutePatrol`, `ExecuteFight`, `FindReclaimTarget`, `FindReclaimTargetAndReclaim`, `FindRepairTargetAndRepair`, `OutOfImmobileRange`, `MoveInBuildRange`, `IsInBuildRange`, `IsBuildPosBlocked`, `ReclaimFeature`; `CBuilderCaches`. |
| `core/src/builder.cpp` | `CBuilder`: `Update`, `UpdateBuild`, `UpdateReclaim`, `StartBuild`, `StopBuild`, `SetRepairTarget`, `SetReclaimTarget`, `ScriptStartBuilding`, `DependentDied`. `CUnit::AddBuildPower` (build, repair, reclaim), `AllowedReclaim`, construction decay, `CStaticMoveType::SlowUpdate`. `CFeature::AddBuildPower` (reclaim). |
| `core/src/build_placement.cpp` | `CGameHelper`: `Pos2BuildPos`, `GetBuildHeight`, `TestUnitBuildSquare`, `TestBuildSquare`, `CheckTerrainConstraints`, `TestBlockSquareForBuildOnly`, `GetYardMapIndex`, `BuggerOffRectangle`, `GetClosestFriendlyUnit`. |
| `core/src/yardmap.cpp` | `UnitDef::CreateYardMap`, `CSolidObject::GetGroundBlockingMaskAtPos`, `CGroundBlockingObjectMap` (`AddGroundBlockingObject`, `RemoveGroundBlockingObject`, `GroundBlocked`, `OpenBlockingYard`, `CloseBlockingYard`), `YardmapStatusEffectsMap`. |
| `core/src/terraform.cpp` | `CBuilder::UpdateTerraform` (levelling for a building), `AssistTerraform`, `CalculateBuildTerraformCost`, `CReadMap::AddHeight`, `CBasicMapDamage::RecalcArea`; `Map::UpdateHeightMapSynced` in `map.cpp`. |
| `core/src/unit_ids.cpp` | `SimObjectIDPool` and Recoil's `PCG32` generator: which id a new unit gets. |
| `core/include/barsim/build.h` | The state all of that keeps (`BuilderState`, `CommandAIState`, `BuildInfo`, yardmap states). |

How it runs, in Recoil's order: an order goes through `Sim::GiveOrder` to
the unit's order logic at once; the order logic runs again on the unit's slow
update (every 15 frames), when its mover arrives and when an order ends;
`CBuilder::Update` runs for every builder every frame after the slow updates
(levelling first, then helping to level, then building, then reclaiming: the
first that applies). Reclaimed features are removed after the unit update and
the path manager, as in `CGame::SimFrame`.

Things worth knowing, all of them the engine's and all checked against it:

- A build only starts on a slow update of the builder on which its script has
  set INBUILDSTANCE; `StartBuilding(heading, pitch)` is called on each try.
  A sim without a script library has no scripts, and its builders count as in
  stance at once (the tests rely on it). A unit whose script file is missing
  gets Recoil's null script and never builds.
- The first frame after the build frame exists goes to levelling, also on
  flat ground. Levelling drives the corners under the footprint towards the
  height of the ground under the building's centre (not the build height the
  placement test used), and blends three squares around it.
- A changed corner height is what units stand on from that frame. Everything
  derived from heights (square heights, normals, slopes, the pathfinder's quad
  trees) only catches up when `RecalcArea` runs: on the builder's slow update
  while it is levelling, and when it stops while levelling. `RecalcArea` does
  nothing unless a height changed since the last frame divisible by 30. So a
  levelling that takes one frame (nearly flat ground) is never followed by a
  recalculation, and after a longer one the slope map keeps what was left
  before the last slow update. This is Recoil's behaviour, kept.
- A build step is all or nothing: `cost * step` must be in the team's store,
  otherwise nothing is taken and the request is added to the team's pull.
- Unit ids: Recoil shuffles 32,000 ids with its synced generator when the unit
  handler starts and hands them out in that order; an id given back is used
  again only when all others were. `Sim::SetUnitIdPool(seed, drawsBefore)`
  reproduces it: the match seed (the oracle's start scripts fix it to 1) and
  the number of random numbers the game's definition files drew before (396
  for BAR test-30013, found by matching recorded ids; it changes with the
  game version). Without it a new unit gets the lowest free id, as before.
- `Sim::TakeUnitEvents()` lists units created, finished and destroyed.
  "Destroyed" is the frame a unit dies; it is deleted two frames later.

### Orders: who takes what

Which order logic a unit has is Recoil's choice (`CUnitLoader::NewCommandAI`):
a factory a `CFactoryCAI`; any other builder a `CBuilderCAI`, whether it can
move or not; other units with a move class a `CMobileCAI`; plain structures
a `CCommandAI`. `Sim::GiveOrder` returns false for an order the unit may not
have (`CCommandAI::AllowedCommand`) and for the ids this sim does not carry
out at all: MANUALFIRE, GUARD for a unit that is not a builder, RESURRECT,
CAPTURE, RESTORE, load and unload. (ATTACK is carried out since the weapon
work: see "Weapons".)

| Order | Who | What it does |
| --- | --- | --- |
| `Command::Move`, `Stop`, `Wait` | as before; WAIT now every unit | WAIT in front stops the unit and holds the queue (a builder keeps its build frame alive without spending); given again it is taken off, and the unit goes on at its next slow update |
| `Command::Repeat(on)` (115) | units whose definition has `canRepeat` | a finished order goes to the back of the queue; orders the unit gave itself, STOP and PATROL points do not |
| `Command::MoveState(n)` (50), `FireState(n)` (45) | units that move or build; units with weapons, and factories | states, never queued. The move state is read by builders (below); a unit a factory or builder makes starts with its maker's (`CUnit::PostInit`), a structure that neither moves nor builds is on hold position |
| `Command::InsertAt(index, order)`, `InsertAtTag(tag, order, after)` (1) | every unit | `CCommandAI::ExecuteInsert`: at a queue index (negative counts from the end) or before/after the queued order with that tag; in front it sets the order under way aside. For a factory the list is the orders for its units, with `OPT_CONTROL` the production queue |
| `Command::Remove(tag)`, `Remove(id, true)` (2) | every unit | `ExecuteRemove`: the order with that tag, or every order with that id; the one in front ends as a finished order does, without coming round again under repeat |
| `Command::Patrol` (15) | units with `canPatrol` | the first patrol order makes a route of where the unit stands and the point given, further ones (shift) add points; each point in turn becomes an internal FIGHT order and goes to the back |
| `Command::Fight` (16) | units with `canFight` | without weapons a walk along the line from where the order began to its position. A builder looks for work on the way: from the nearest point of the line, within 300 elmos times its move state plus its build distance (a nano turret: its build distance), first something to repair or help build, then something to reclaim if the team has room for what it gives; what it finds goes in front as an internal order with a return point behind it. `OPT_META`: enemy units are reclaimed too, with `OPT_CONTROL` only they |
| `Command::AreaReclaim(x, y, z, radius)` (90, four parameters) | builders | stays in the queue; each time it runs it puts an internal RECLAIM for the feature nearest the builder in front of itself, until the circle (radius plus the feature's own) holds nothing. `OPT_META`: units as well, standing ones first, busy allied builders never; `OPT_META` and `OPT_CONTROL`: enemy units only; `OPT_CONTROL`: also features that are not auto-reclaimable, metal first; `OPT_ALT`: the order stays when the circle is empty |
| `Command::AreaRepair(x, y, z, radius)` (40, four parameters) | builders | the same for units that want repair or help; `OPT_META`: finished units only |

A nano turret (`armnanotc`, `cornanotc`) is a builder that cannot move: no
MOVE, a target is worked on within its build distance plus the target's
radius and waited for outside it, an order it gave itself for something out
of reach is dropped (`OutOfImmobileRange`). In BAR its automatic behaviour is
not the engine's and not a gadget's: the UI widget
`luaui/Widgets/unit_immobile_builder.lua` ("ImmobileBuilder") gives every
builder that cannot move `MOVE_STATE 1` and a FIGHT order 50 elmos from its
position with meta when it is created and whenever it goes idle, and takes
that FIGHT off again (CMD_REMOVE by tag) when the player queues something
else. Everything the turret then does is `CBuilderCAI::ExecuteFight` above.
A host that wants BAR's behaviour gives the same two orders (the recordings
below do); the sim does not do it by itself. The Godot client does it for the
local player's turrets with either backend
(`godot/bridge/client/command_immobile_builder_v1.gd`, see "Slice 2 in the Godot
client").

Lua callins a BAR gadget can veto or change a step through:
`Sim::SetConstructionCallins` takes `allowUnitBuildStep`,
`allowFeatureBuildStep` and `allowUnitCreation` (asked before a builder or a
factory starts a unit; a refusal drops the order unless the callin says to
keep it). The others (`AllowCommand`, `TerraformComplete`,
`CommandFallback`) answer "allowed".

### Lua-scripted builders (stand-in)

This stand-in is for a Sim without the Lua host. With the host and BAR's
`unit_script` gadget the unit runs its real Lua script and the stand-in stops
for it (`Sim::ReplaceUnitScript`; "Lua unit scripts" in the Lua section): the
five recordings below are exact that way too, and all 36 pieces of the
commander match Recoil on every frame.

49 unit definitions have Lua scripts, which the core alone cannot run; among
the builders that matters for Armada's commander (`armcom`,
`scripts/Units/ARMCOM_lus.lua`). Cortex's commander (`corcom`) has a COB
script and needs nothing special. For a builder with a Lua script the sim
uses a stand-in, marked NOT RECOIL in `builder.cpp` ("Lua commander"): a
model of every thread of that script that turns the right upper arm about x,
the one piece the script's `StartBuilding` waits for before it sets
INBUILDSTANCE, run under the rules of BAR's Lua script framework
(`luarules/gadgets/unit_script.lua`: `Sleep(ms)` is `floor(ms * 0.03030303)`
frames, sleepers wake before the units are updated, the last to fall asleep
first; a `Turn` is an engine animation stepped once per script tick; Lua
numbers are 32-bit floats):

- `script.Create`: `UnitSpeed` (every 3 frames: `animSpeed`, the frames per
  walk keyframe, from the unit's speed; 8 standing, 4.5 at top speed) and
  `StopWalking` (the arm to 24.69 degrees at 39.6 degrees per second).
- `script.StartMoving`: `walk`, 13 keyframes, each turning the arm to its
  angle (12.6 to 29.9 degrees) and sleeping `33 * animSpeed - 1` ms. Its
  `Signal(SIG_WALK)` is never armed, so a walk thread that is asleep when the
  unit starts again carries on beside the new one.
- `script.StopMoving`: `StopWalking` again.
- `script.StartBuilding`: the arm to (-55 degrees - pitch) at 390 degrees per
  second, `WaitForTurn`, INBUILDSTANCE. The wait ends when *a* turn of that
  arm finishes: when the unit comes to rest after `StartBuilding` was called,
  the slow `StopWalking` turn has replaced the build turn and the stance
  comes when that one is done, with the arm in the wrong place. That was the
  15 frames of `build_armcom2`.
- `script.StopBuilding`: INBUILDSTANCE off, and `Restore` 90 frames later
  (the arm to 0 at 95 degrees per second). A `StartBuilding` thread still
  waiting is not ended by it and sets the stance when the arm's turn is done.

Measured against Recoil (2026-11-13), eleven build starts in five recordings,
all on the same frame, every row of every run equal (wind generators with
the recorded wind fed in):

| Scenario | What happens in it | Build starts, native and Recoil |
| --- | --- | --- |
| `build_armcom` | the commander stands and builds a solar collector in reach | frame 30 |
| `build_armcom2` | it walks 90 elmos, builds, walks 50 elmos on and builds a wind generator | frames 105 and 450 (the second was 435 with the earlier stand-in) |
| `armcom_short` | three builds a few dozen elmos apart: solar collector, wind generator, light laser tower | frames 60, 405, 585 |
| `armcom_long` | a solar collector 440 elmos away, then a wind generator 450 elmos from it | frames 255, 720 |
| `armcom_turn` | sent 12 elmos straight back (a half turn on the spot) with a solar collector in reach queued behind; later 10 elmos to its left with a wind generator queued | frames 30, 735 |

Without the `StopWalking` turn in `StopMoving` three of the five differ
(`build_armcom2` and `armcom_long` by 15 frames on their second build).
Not modelled, because the sim has nothing that triggers them: the weapon
threads (`AimWeapon` turns the same arm; a commander that aims while it
builds would differ) and the dance. No other piece of the script is followed,
so the client shows the commander in its rest pose. The other Lua-scripted
builder definitions get this model too; whether their scripts match it is
not checked. A Lua-scripted builder a factory makes would have its first
script tick one frame late (no BAR factory makes one).

### Construction scenarios against Recoil

Orders in a scenario: `{"cmd": "build", "def": name, "x", "z", "facing",
"shift"}`, `{"cmd": "repair" | "reclaim" | "guard", "target": index}` (or
`"created": k`, the k-th unit created during the run), `{"cmd": "reclaim",
"feature": {"x", "z"}}` (the feature nearest that spot), `{"cmd": "reclaim" |
"repair", "area": {"x", "z", "r"}}`, `{"cmd": "fight" | "patrol", "x", "z"}`,
`{"cmd": "movestate" | "firestate", "state": n}`, `{"cmd": "insert", "pos":
index, "order": {...}}`, `{"cmd": "remove", "queueIndex": k}` (by the tag of
the k-th queued order) or `{"cmd": "remove", "id": n}`; any order may carry
the option bits `"shift"`, `"meta"`, `"ctrl"`, `"alt"`, `"right"`. With
`"queues": true` every frame has a `"cq"` row per unit: move state, repeat,
the ids of all queued orders and the parameters of the one in front. The
widget puts every scenario unit on hold fire and hold position before frame 0
(`"holdStates"` in the native scenario). With any of them the
trace carries, besides the team and unit rows: `"uc"` (units created: id,
definition, team, position, facing), `"ud"` (units destroyed), `"nb"` (a row
per created unit: id, health, build progress, being built, position), `"bs"`
(per builder: the unit it builds, its current order, its queue length),
`"fr"` (features being reclaimed: what is left, metal, energy) and `"hm"`
(corner heights of the scenario's `"heightWatch"` rectangles).
`compare_traces.py` reports each. The native scenario gets `"unitIdPool"`,
the unit scripts with each unit's script age, `"barGadgets"` (below), and
since 2026-11-13 `"matchStart"` and each unit's `"createdFrame"` (item 7).

```bash
python3 sim/oracle/run_oracle.py trace sim/scenarios/build_basic.json
sim/build.nosync/barsim_run tmp/sim-oracle/traces/build_basic/native_scenario.json \
    tmp/sim-oracle/traces/build_basic/native_trace.jsonl
python3 sim/oracle/compare_traces.py tmp/sim-oracle/traces/build_basic/native_trace.jsonl \
    tmp/sim-oracle/traces/build_basic/oracle_trace.jsonl
```

A widget cannot read the simulation's heightmap: `Spring.GetGroundHeight`
gives it the engine's unsynced copy, refreshed only when `RecalcArea` runs.
Heights are therefore checked three ways: the position of the building
itself (the ground under its centre, every frame), units standing next to
the footprint (`build_slope`), and every new state of the unsynced copy
looked up among the native heights of the frames before it.

Results on 2026-11-12 (same engine, game and map as above). "Exact" means no
row differs: every value compared as the 32-bit float it is (build progress
is written times 2^20, because the engine's Lua prints nine decimals at most;
for the same reason a team value below 1 counts as equal within 5e-10).

| Scenario | What happens in it | Frames | Result |
| --- | --- | --- | --- |
| `build_basic` | a construction bot (`armck`, COB script) builds a solar collector in reach, then walks 290 elmos and builds a queued metal extractor on the metal spot at (381,198); 3,000 metal and energy | 2,300 | exact. Build frames appear on frames 45 and 1,170 with ids 9983 and 28820; 3,383 build-frame rows, 2,299 builder rows and 2,299 team rows without a difference; the builder within 0.000001 elmos, its routes identical |
| `build_stall` | the same with 40 metal and 60 energy: from about frame 600 the team holds under 1 metal, 673 of the 2,323 frames with a build frame make no progress, pull is 4.77 metal a second against 1.91 spent | 2,600 | exact (build frames on 45 and 1,845; 3,308, 2,599 and 2,599 rows) |
| `build_assist` | `armck` starts a solar collector; a construction vehicle (`armcv`, 90 build power, drives up first) and a Cortex bot (`corck`, 85) REPAIR the frame from frames 90 and 150 | 700 | exact (654, 2,097 and 699 rows); units within 0.0002 elmos |
| `build_slope` | a solar collector on a slope, 20 elmos of height across its footprint: 31 frames of levelling before the first build step; four bots stand next to the footprint, where the ground is smoothed | 1,150 | exact; the height of the building and of each of the four bots is equal on every frame (to the 9 digits printed); both new states of the engine's unsynced copy are exactly native heights; all watched heights equal on the last frame |
| `build_slope_walk` | the same build from frame 300; a bot is sent across the site on frame 335, while it is levelled, and back on frame 1,600 | 1,950 | exact; the bot within 0.000005 elmos and at the same height throughout; all 10 route changes identical (15, 14 and 14 waypoints; the first route is replaced on frame 378 in both runs, when the changed ground reaches the pathfinder) |
| `build_blocked` | a bot stands on the first site, a fir tree on the second, queued one | 2,900 | exact; the bot gives itself bugger-off moves on frames 16 and 53 and ends on the same spot; first build frame on frame 75; the tree is reclaimed first (205 reclaim rows equal, gone on frame 1,435), second build frame on 1,440 |
| `build_decay` | a solar collector is started and the builder sent away on frame 220 | 950 | exact; 648 build-frame rows through the decay; the frame dies on frame 691; its metal comes back |
| `yard_walk` | two solar collectors side by side (spawned, so the ground under them is flattened); a bot straight through the three-square gap between their yardmaps, a bot diagonally across it, a tank around | 850 | all 12 route changes identical (13, 25 and 13 waypoints); units within 0.00007 elmos; same arrival frames. Recorded a second time with all three sent at once and pushing each other in the gap: equally exact |
| `reclaim_trees` | `armck` reclaims a small fir tree and a queued tall one, 250 energy each | 900 | exact; 410 reclaim rows equal; the trees are gone on frames 235 and 460 |
| `build_corcom` | the Cortex commander (COB script) builds a solar collector | 450 | exact; build frame on frame 30 |
| `build_armcom`, `build_armcom2`, `armcom_short`, `armcom_long`, `armcom_turn` | the Armada commander (Lua script, stand-in) | 450 to 1,900 | exact; see "Lua-scripted builders" above |
| `guard_builder` | a construction vehicle (`armcv`) and a Cortex construction bot (`corck`) GUARD an Armada construction bot, which builds a solar collector, walks 250 elmos, builds a wind generator and walks 300 elmos off | 1,500 | exact: both guards help with both builds (from frames 78 and 167, 558 and 632), and follow their charge; 2,368 build-frame rows, 4,497 builder rows, 4,497 queue rows, team resources and all 20 route changes equal; units within 0.002 elmos. With the guard radius for a mobile charge at 1.0 instead of 0.8 of its radius the vehicle ends 0.5 elmos off and two routes differ. The speed cap of `StartSlowGuard` changes nothing here or anywhere: Recoil sets it only on a slow update that finds the guard in range and stops it, and lifts it when the guard is out of range again |
| `facing_vp` | four construction bots (one builds, three GUARD it) put up a vehicle plant facing east; a bot is sent from north of it to south of it across the line of its exit-only squares, a tank round it; the plant makes an `armflash` and an `armstump`, which leave to the east | 2,500 | exact: plant frame on frame 45 with facing 1, units created on 1,150 and 1,567, leaving on 1,542 and 2,147 with the same orders; all 23 route changes identical, units within 0.000 elmos (838 rows of the first vehicle at rest 0.00003 elmos off, as in `fac_vehicle`) |
| `facing_lab` | the same crew builds a bot lab facing north and an aircraft plant (18 by 12 squares) facing west; the lab makes an `armpw` and an `armck` with a rally point to the north; a tank goes round the aircraft plant, a bot past the lab | 2,600 | exact: 8,196 build-frame rows, 15,594 queue rows, 4,433 factory rows, both units leaving on the same frames with the same orders, all 38 route changes identical, units within 0.000 elmos. The first recording found the north heading (item 9 below) |
| `geo_vent` | at the vent at (1840,3946): a geothermal plant ordered with a footprint that misses the vent by one square, one well away from it, and one whose footprint holds the vent off its centre | 500 | exact: the first two orders are refused in both (never queued), the third is built (build frame on frame 121); 998 queue rows, 378 build-frame rows equal. With the rule switched off natively two more plants are started |
| `mex_yard` | a metal extractor's yardmap has four corner squares that block only while its yard is closed (`c`). A bot is sent past the north-west corner of an extractor being built and back, and again after it is finished, when BAR's `unit_mex_upgrade_reclaimer` has opened the yard | 1,300 | all 16 route changes identical (12 waypoints for the way back past the build frame, 10 past the finished extractor), the bot within 0.000 elmos. With the yard left closed natively the two later routes differ (11 waypoints). 221 queue rows differ in one number, the height of the bot's move order: the widget takes it from the engine's unsynced copy of the levelled ground |

| `nano_fight` | a nano turret set up as BAR's widget sets one up (move state 1, FIGHT 50 elmos off with meta) next to a bot lab and a construction bot. It reclaims the five trees in its reach; when the lab starts an `armpw` it drops its tree within 75 frames and helps, then the solar collector the bot started, then the second `armpw`, then goes back to the trees | 1,700 | exact: 3 units created on the same frames with the same ids, 3,955 build-frame rows, 1,100 reclaim rows, 3,398 queue rows (every queued order id and the front order's target, position and radius), team resources on all frames; trees gone on frames 145, 287, 896, 1,044, 1,195 in both |
| `nano_orders` | a nano turret ordered by hand: RECLAIM a tree in reach, RECLAIM one out of reach (it waits), REPAIR a build frame with WAIT set and lifted on the way, then GUARD the lab, which produces an `armpw` | 1,500 | exact (1,954 build-frame rows, 2,998 queue rows, resources) |
| `area_reclaim` | the Cortex commander with an area RECLAIM over twelve trees (radius 120) and a construction bot with one over four (radius 70) | 2,000 | exact: all 16 trees gone on the same frames, 2,020 reclaim rows, 3,998 queue rows, 14 route changes identical |
| `area_reclaim_units` | area RECLAIM with meta and ctrl over an enemy dragon's tooth, two of the team's own and two trees (only the enemy one goes, the order ends); at frame 600 with meta alone (its own two, nearest first, then the trees) | 2,000 | exact: units gone on frames 459, 695, 801, trees on 1,151 and 1,391; the metal comes in on the same frames |
| `area_repair` | two build frames left behind by a construction bot (a radar tower and a wind generator); a Cortex bot with an area REPAIR finishes the nearer, walks to the other and finishes it; the order ends | 1,700 | exact (2,678 build-frame rows, 3,398 queue rows, resources with the recorded wind fed in) |
| `queue_repeat` | a bot with REPEAT on walking three MOVE orders round and round, WAIT set and lifted, a MOVE inserted in front (CMD_INSERT), an order removed by tag (CMD_REMOVE), repeat switched off; a construction bot with REPEAT on, an area RECLAIM and two MOVE orders | 1,700 | queues equal on all 3,398 rows, tree gone on frame 704 in both, builder exact; the bot within 0.007 elmos and 5 heading units over nine laps (the known drift; 7 of its 44 routes start that much apart) |
| `queue_patrol` | a bot on PATROL over three points; a tank with two FIGHT orders; a construction bot on move state 1 patrolling a 350-elmo line, which reclaims three trees near it and helps another bot build a solar collector, returning to the line each time | 2,200 | queues equal on all 8,796 rows, build frame, 615 reclaim rows, resources and all 46 routes equal; bots within 0.000 elmos. The tank comes to rest one frame later and 0.14 elmos further on. Followed frame by frame (2026-11-13): the two runs are bit-equal until frame 327, where the tank (an `armflash`, which tilts with the ground) gains 2 units in the last place less speed natively than in Recoil while it accelerates down a slight slope, and again on frame 334, the frame it reaches level ground; its speed along its own front direction is re-derived every frame from its velocity and that direction, so one unit in the last place of the tilted direction is enough. From there: 0.00006 elmos by frame 343, 0.0013 by frame 469, where the heading comes out one step apart (25250 against 25251); on the last approach the two runs then take their one-frame speed-ups on different frames (506, 512, 515 natively; 511, 514 in Recoil) and stop a frame apart. It is the drift of tilting units listed under "Known remaining differences", not a rule; which operation of the tilt differs is still not found (it needs the engine's direction vectors per frame, which Lua can read) |

In every scenario the created units have the engine's ids, appear on the same
frame at the same position, and the team's 18 resource values are equal on
every frame.

What the comparisons found and fixed, in the order found:

1. The first run of the first scenario agreed to the frame. The printed
   precision of the oracle did not: its Lua prints nine decimals, which is
   coarser than a float for a build progress of 0.004.
2. Recoil reports a unit destroyed when it dies, two frames before it is
   deleted; the native event was on the deletion.
3. The stand-in for the Lua commander started its build one builder slow
   update (15 frames) early when it took the arm to start from 0 degrees. The
   script's standing pose holds it at 24.69 degrees, which makes the turn six
   ticks instead of four, just past the slow update. See above.
4. BAR's `unit_reclaim_fix` gadget makes every reclaim step on a feature take
   (0.05 * reclaimSpeed / 30 + 4.5) / reclaimTime more: a tree goes in 2.7
   times fewer frames than by the engine's rule. The runner stands in for it.
5. BAR's `cmd_build_bugger_off` gadget pushes units off build sites by its own
   rules every 15 frames. With the build order given on frame 10 it moved the
   bot standing on the site once more than the engine alone does (2 elmos of
   difference in where the bot ended; the build still started on the same
   frame). `build_blocked` gives its order on frame 16, when the engine's own
   bugger-off has cleared the site before the gadget looks, and is exact.
6. The oracle spawns its units with the engine's /give cheat, which sets the
   ground under a structure to its build height at once
   (`CUnitLoader::FlattenGround`, now `Sim::FlattenGround`; the runner applies
   it with `"flattenGround": true`). Without it the bots of `yard_walk` were
   up to 3.4 elmos off after crossing the edge of that ground; with it they
   are exact. The economy recordings were made before this and their native
   runs do not flatten (it shows as 0.03 to 0.09 elmos of building height).
7. For the first 330 to 400 frames of a match Recoil's pathfinder learns
   late of anything built. The mechanism, read from the source and now
   ported and recorded:
   - The pathfinder is finalised on the bare terrain (`CGame::LoadFinalize`),
     then the game's Lua loads. The map's feature placer gadget
     (`LuaGaia/Gadgets/FP_featureplacer.lua` in the map archive) creates every
     feature at ground height + 5; each registers on the blocking map and
     queues its 16x16-square blocks, and `PathManager::PostFinalizeRefresh`
     works the whole queue off before frame 0. So at frame 0 the quad trees
     hold every feature.
   - Every new feature is in the feature handler's update queue. From frame 0
     `CFeature::UpdatePosition` lets it fall (gravity 100 on Angel Crossing:
     0.111 elmos per frame squared, a little drag), and calls `Block()` on
     every update. A position that changed by more than float3's tolerance
     makes `Block()` take the feature off the blocking map and put it back
     (`CSolidObject::Block`, `BlockMapPosChanged`): two `TerrainChange` calls
     per feature and frame, each queueing the feature's blocks for every move
     class again (`PathManager::MapChanged`; a block already waiting is not
     queued twice). 5 elmos take ten frames: 1,174 of the 1,180 features move
     on frames 0 to 9 in Recoil and natively, to the same heights. The six
     geothermal vents do not: BAR's `map_geofix` gadget puts them on the
     ground on frame 0 before the features are updated (the runner does the
     same; they do not block anyway).
   - `PathManager::Update` works off `ceil(queue / 128)` blocks per frame and
     move class, 16 at most, before that frame's feature update. While the
     features fall the blocks worked off are queued again behind the rest, so
     the queue only starts to shrink on frame 10 (43,922 blocks over BAR's
     move classes on Angel Crossing) and the last class's queue is empty on
     frame 399 (`Sim::QueuedPathUpdates`; classes with smaller footprints
     queue fewer blocks and are done earlier: the small bots' routes change
     on engine frames 335 and 336 in the two recordings below). A block that a new building touches goes to
     the end of that queue, unless one of the map's features had queued the
     same block already: then the building is seen when that block's turn
     comes.
   - Nothing else is needed: a searched route is made on the quad trees as
     they are, a straight-line route is tested against the blocking map, a
     unit that runs into a building asks again every slow update.

   `Sim::CreateFeatureAbove`, `Sim::UpdateFeatures` (`features.cpp`) and the
   queue the pathfinder already had are the port; `Sim::AdvanceIdleFrames`
   and the runner's `"matchStart"` replay the frames before a recording's
   first. Two recordings order inside the backlog:

   | Scenario | What happens in it | Frames | Result |
   | --- | --- | --- | --- |
   | `backlog_walk` | `yard_walk`'s two spawned solar collectors (given on engine frame 46); a bot sent through the gap on scenario frame 10 (engine frame 117), one across it on frame 30, the tank on frame 60, the bots back on frames 420 and 520 | 800 | all 24 route changes identical in content and frame, units within 0.000 elmos, same rest frames. The second bot gets a 4-waypoint route through a collector, runs into it, asks again on frames 169, 184, 199 and 214 and gets the 27-waypoint route round it on frame 229 (engine frame 336); after the backlog its way back is 23 waypoints at once. Without the match start the native run gives 13 and 25 waypoints on frames 11 and 31 and the bot ends up to 198 elmos from Recoil's |
   | `backlog_build` | `build_slope_walk` early: the build order on frame 30 (build frame on frame 60), a bot across the site on frame 65, back on frame 200, across again on frame 420 and back on frame 1,500 | 1,800 | exact: build frame, builder, team rows and all 14 route changes; the bot within 0.000 elmos. Inside the backlog its routes are 4 and 2 waypoints (through the site), after it 14 |

   All 56 earlier recordings were run again with the match start replayed in
   front of them (they give their orders from frame 255 on): every comparison
   is unchanged, line for line. `yard_walk`, `build_slope_walk` and
   `fac_repeat` therefore no longer need their orders late; they are kept as
   recorded. This was also why `eco_basic`'s bot took 16 waypoints natively
   against 4.

8. The seven order scenarios (static builders, area orders, queue orders)
   agreed on their first native run in everything that is order logic. What
   they turned up besides: a factory hands a unit its orders through
   `UnitFromFactory`, a frame after `UnitFinished` when an assisting builder
   put in the last step (the runner had used the latter; `Sim::
   TakeFactoryEvents` is the former); a structure that neither moves nor
   builds is on hold position, not manoeuvre (`CCommandAI`'s constructor);
   an area order given twice at one spot cancels itself, like any repeated
   order; a nano turret on FIGHT with meta leaves a tree for a build frame
   because its fifth look for "something nearer" also counts units; and
   `CGroundMoveType` counts FIGHT with MOVE for how near is near enough
   (`UNIT_HAS_MOVE_CMD`, read off the source: no test or recording here
   tells the two apart).

9. A structure built facing north has heading 32767 in Recoil, not 32768
   (`GetHeadingFromFacing`). That is one step of the engine's 4096-entry
   direction table away from due north: a north-facing lab's pad, 16 elmos
   from its centre, was 0.025 elmos off natively and the units on it one
   heading step. Found by `facing_lab`.
10. Reclaiming a unit gives back its metal and never its energy: the mod
    rule `reclaim.unitEfficiency` only sets the metal part of a resource
    pack whose energy part is 0. The port multiplied both. The earlier
    recording reclaimed dragon's teeth, which cost no energy; `fac_reclaimed`
    (a lab, 950 energy) showed it.
11. BAR's `cmd_build_bugger_off` gadget reached a tank 134 elmos from a build
    site's centre (first recording of `facing_lab`); its circle grows while
    the builder waits. The scenario now keeps bystanders 350 elmos away. A
    rally point within a few elmos of the waypoint a factory gives its unit
    first cancels that waypoint, as any order repeated at one spot does, and
    the unit then stands on the pad until the factory's bugger-off moves it
    (same recording, same in both runs).

BAR Lua that touches orders: the widget `unit_immobile_builder` (above; UI,
not loaded in the recordings, which give its two orders themselves) and the
`AllowCommand` gadgets `unit_prevent_strange_orders` (no CMD_INSERT inside a
CMD_INSERT; no build order inserted for a unit that cannot build it),
`cmd_remove_stop` / `cmd_remove_wait` (definitions with those custom
parameters), `unit_prevent_self_guard`, `game_disable_assist_ally`,
`unit_prevent_cloaked_unit_reclaim`, `unit_transportable_nanos` (load and
unload of nano turrets). None is ported; none refuses an order a recording
gives.

BAR gadgets that touch construction (all are loaded in every recording; none
is ported; five have stand-ins, counting the factory ones, in
`core/include/barsim/command_gadgets.h`: `unit_reclaim_fix`,
`unit_mex_upgrade_reclaimer`, `unit_factory_unblocking`,
`unit_refund_on_lab_reclaimed`, `unit_prevent_lab_hax2`. One class,
`BarGadgets`, used by the runner for a scenario's `"barGadgets"` and by the
Godot binding for `set_bar_gadgets`, so a client match and a replayed
recording run the same code):

- Changing what the engine does, in these scenarios: `unit_reclaim_fix`
  (stand-in, item 4); `cmd_build_bugger_off` (avoided, item 5);
  `unit_mex_upgrade_reclaimer` (opens the yard of every finished metal
  extractor, so its four corner squares can be walked on; stand-in);
  `unit_prevent_nanoframe_blocking_hax` (a frame under 5 % is neutral and lets
  projectiles through: nothing the sim has yet); `map_explosion_deformation_fix`
  (units do not keep explosions from deforming the ground under them: no
  explosions yet).
- Changing what the engine does, not met here: `unit_footprint_clearance`
  (destroys every feature within 1.25 footprints of a new building, for free:
  the tree in `build_blocked` is inside the footprint and is reclaimed by the
  engine first); `cmd_mex_denier` (a metal extractor may only be ordered and
  created on a metal spot without an allied extractor: the engine itself has
  no rule about where an extractor goes); `api_build_blocking` (no wind
  generators on maps without wind, and the like); `unit_builder_priority`
  (only for builders set to low priority, which none is by default: it sets
  their build speed to 0 when the team is short); `unit_workertime_boost`,
  `game_tech_blocking`, `unit_geo_upgrade_reclaimer`,
  `unit_refund_on_lab_reclaimed`, `unit_factory_unblocking`,
  `unit_nonblocking_mines`, `unit_prevent_lab_hax2`, `unit_objectify`,
  `game_disable_assist_ally`, `unit_attached_con_turret_mex`.
- Looking only: `fx_reclaim_shards`, `gfx_reclaim_fx`,
  `unit_healthbars_widget_forwarding`, `gfx_nano_particles_gl4`.

Placement rules BAR enforces in Lua, not ported: where a metal extractor may
stand (`cmd_mex_denier`), what a map allows at all (`api_build_blocking`),
tech levels (`game_tech_blocking`), mines (`unit_nonblocking_mines`). The
engine's own geothermal rule (a `g` yardmap needs a vent within the
footprint) is ported and recorded (`geo_vent`).

## Factories (rest of slice 2)

A factory takes build orders into a production queue, opens, builds one unit
at a time on its pad with its own build power, hands the finished unit its
orders and sends it out through the yard. Ported from Recoil with its names:

| File | What it is |
| --- | --- |
| `core/src/factory.cpp` | `CFactory`: `PreInit`, `Update` (the bugger-off every 8th frame, opening the yard and the script's `Activate`, `StartBuild` once the script has set INBUILDSTANCE, closing and `Deactivate` after 210 idle frames), `StartBuild`, `UpdateBuild`, `FinishBuild`, `StopBuild`, `QueueBuild`, `KillUnit`, `DependentDied`, `CalcBuildPos`, `SendToEmptySpot`, `AssignBuildeeOrders`. `CGameHelper::BuggerOff` (circular), `CGroundBlockingObjectMap::CheckYard` / `CanOpenYard` / `CanCloseYard` / `GroundBlocked` with an ignored object, a mobile unit's place on the blocking map (`CSolidObject::Block` / `UnBlock`, `AMoveType::UpdateGroundBlockMap`), `CSolidObject::UpdatePhysicalState`, and what a script's SET YARD_OPEN and SET BUGGER_OFF do. |
| `core/src/factory_cai.cpp` | `CFactoryCAI`: `GiveCommandReal` (build orders with counts and options, rally orders), `SlowUpdate`, `ExecuteStop`, `DecreaseQueueCount`, `FactoryFinishBuild`, `BuildeeChangeCheck`; `CCommandAI::GiveWaitCommand`, the REPEAT state and the repeat rule of `FinishCommand`. |
| `core/include/barsim/sim.h` | `FactoryState` (per unit), the public calls below. |

How it runs, in Recoil's order. A build order is one queue entry per unit
(the negative unit definition id, no position): OPT_SHIFT gives five, OPT_CONTROL
twenty, both a hundred; OPT_RIGHT takes that many off again (from the back; with
OPT_ALT from the front); OPT_ALT alone puts the entries at the front and cancels
the unit being built. A removed entry stays in the queue as a STOP until it
reaches the front, where it cancels the build under way: the unit dies and
the metal spent on it comes back, the energy does not. The front entry is
accepted (`QueueBuild`) when it is given or on the factory's slow update;
from then on `CFactory::Update`, which runs for every factory every frame in
the unit update, opens the yard, calls the script's `Activate`, and creates
the unit at the script's build piece on the first frame the script has set
INBUILDSTANCE and nothing stands on the pad's square. The unit is put on the
piece again every frame (it follows a turning pad, heading included) and gets
the factory's build power through `AddBuildPower`, all or nothing per frame
like any build step. The frame it is finished it gets its orders and the
entry leaves the queue (with REPEAT on it goes to the back instead); the next
entry is accepted on the factory's next slow update and starts once the pad
is free again. Anything a factory is ordered that is not one of its build
options is kept for its units (`newUnitCommands`): a MOVE is the rally point,
with OPT_SHIFT more points, STOP clears them. A unit leaves with a move
clear of the factory followed by those orders; without any, with a move to
just outside the exit followed by one to the first free spot on a half
circle in front (`SendToEmptySpot`).

Things worth knowing, all Recoil's and all found or confirmed against it:

- A unit held on a pad above the ground counts as in the air, and a ground
  unit in the air neither accelerates nor turns
  (`GMTDefaultPathController`). The bot lab's pad is 4.2 elmos up, so a unit
  stands still for one frame after it is finished. The usual first-frame
  turn toward a zero vector (movement item 2) happens during that frame
  without effect.
- A mobile unit is on the blocking map where its last slow update (or its
  creation) left it, with the footprint of its move class, not of its
  definition (`CGroundMoveType`: "Override the unit size"). A factory starts
  the next unit on the frame the previous one's mark has left the pad's
  square: on that unit's slow update, not when the unit itself is clear.
- A unit that is not in an exit-only zone may not step into one
  (`MoveDef::TestMovePositionForObjects`); one inside walks out. Since
  routes never lead into a yard, the rule only ever stops a unit that is
  pushed towards one (`exit_only`). When a unit
  that wants a new route finds its waypoint inside such a zone and itself
  outside, it asks for the route at once (`CGroundMoveType::SlowUpdate`).
  BAR's factory yardmaps are blocked squares and exit-only squares only, so
  opening and closing the yard changes nothing on the blocking map there;
  yard squares proper are tested natively.
- A unit that is off the blocking map does not collide with anything and is
  not steered around (`CMoveMath::IsNonBlocking`).
- Unit limits (`Sim::SetTeamMaxUnits`, `UnitDef::maxThisUnit`). A team at
  its limit (units count from creation as a build frame to deletion): a
  builder that has reached its site keeps the order in front and tries again
  every slow update; a factory keeps the queue entry (`QueueBuild` answers
  "keep") and tries again on its own. Over a definition's own limit a
  builder's order is cancelled when it would start the build (`limitReached`,
  at once when the site is in reach) and a factory's entry is dropped. In
  Recoil every team gets min(the `MaxUnits` mod option, 32,000 / teams) and
  Gaia what is left of 32,000 (`Spring.GetTeamMaxUnits`: 6 and 31,994 in
  `unit_limit`); BAR's lobby default is 2,000. BAR's `api_build_blocking`
  gadget refuses a build order for a definition limited to none before the
  engine sees it (not ported; found when the first `unit_limit` recording
  limited solar collectors to 0).
- What a factory may build. In BAR test-30013 no factory has a build option
  that cannot move: the 34 ground, vehicle, hovercraft, amphibious and ship
  plants list units with a ground move class only (bots, vehicles,
  hovercraft, ships), the 13 aircraft plants aircraft only ("Aircraft": they
  are built and fly off like in Recoil); anything else is built, a unit that cannot move included (it stays
  on the pad, as in Recoil; tested natively, no BAR factory can queue one).
- On level ground the spot straight ahead is the first one `SendToEmptySpot`
  tests, and finding it free looks to the code like finding nothing: the
  unit is then sent to a random spot on the half circle (Recoil's code,
  kept).

Random numbers: Recoil draws two numbers from its synced generator for every
rally MOVE it copies to a unit (up to 6.28 elmos of jitter in x and z) and
more for the random spot above. Since 2026-11-22 the sim draws them from the
same stream at the same position ("Synced random numbers"), so a recording
made since then needs nothing replayed. For the recordings made before, which
carry no stream position, a host sets
`Sim::ConstructionCallins::buildeeOrderPos` and supplies the positions; the
runner does that from the recording (`"buildeeOrders"`).

What a Godot adapter needs:

```cpp
sim.GiveOrder(factoryId, Command::Produce(unitDefId, options));  // OPT_SHIFT x5, OPT_CONTROL x20, OPT_RIGHT off, OPT_ALT front
sim.GiveOrder(factoryId, Command::Move(x, y, z, OPT_SHIFT));     // rally point (without OPT_SHIFT: replaces)
sim.GiveOrder(factoryId, Command::Stop());                       // clears the rally orders (not the queue)
sim.GiveOrder(factoryId, Command::Repeat(true));                 // CMD_REPEAT 115
sim.GiveOrder(factoryId, Command::Wait());                       // toggles: holds the build without losing it
sim.GiveOrder(factoryId, Command::Patrol(x, y, z));              // also FIGHT, REPAIR, RECLAIM: orders for its units
for (const Sim::FactoryEvent& ev : sim.TakeFactoryEvents()) {}   // eventHandler.UnitFromFactory: unit, factory, frame
std::vector<std::pair<int, int>> queue;                          // (unit definition id, count) runs in order
sim.GetRealBuildQueue(factoryId, queue);
std::map<int, int> counts; sim.GetFactoryCounts(factoryId, counts);   // per definition
sim.GetUnitRepeat(factoryId);
int buildee = sim.GetUnitIsBuilding(factoryId);                  // -1 = none; progress: GetUnit(buildee)->buildProgress
const std::deque<Command>* rally = sim.GetFactoryRallyOrders(factoryId);
const Unit* f = sim.GetUnit(factoryId);                          // f->factory, f->yardOpen, f->def->buildOptions
sim.SetFactoryUnblocking(true);                                  // BAR's unit_factory_unblocking gadget, see below
```

There is no "clear the queue" order in the engine; BAR's Stop Production
button is a gadget that sends OPT_RIGHT build orders for everything queued
but the first entry, then WAIT twice.

### Factory scenarios against Recoil

Orders in a scenario: `{"cmd": "produce", "def": name, "shift", "ctrl",
"alt", "right"}`, `{"cmd": "repeat", "on": true}`, `{"cmd": "wait"}`, and
`"move"` / `"stop"` to a factory for its rally orders. An order may name its
recipient as `"unitCreated": k` (the k-th unit created during the run). With
`"factories": true` or a produce order, every created unit with a move class
is traced like a scenario unit under the index 1000 + k (position, speed,
heading and route every frame), and frames carry `"fs"` (per factory: the
unit it builds, repeat, number of rally orders, the queue), `"po"` (per
created mobile unit: queue length, current order) and `"fo"` (the orders a
unit holds when it leaves its factory). `compare_traces.py` reports each.
The yard and build-stance state are not readable from Lua in this engine
version and are compared only through their effects. `"debugMove": true`
adds what `Spring.GetUnitMoveTypeData` exposes of each created unit's mover,
for chasing a difference.

Results on 2026-11-12 (same engine, game and map as above; the lab stands at
(600,500) facing south). "Exact" means: every unit created on the same frame
with the same id, no build-frame, factory, order or team-resource row
different, the same orders given on the same frame, every route change
identical and on the same frame, every unit at rest on the same frame.
Position error is the largest 2D distance on any frame for any produced unit.

| Scenario | What happens in it | Frames | Result |
| --- | --- | --- | --- |
| `fac_basic` | a finished bot lab (`armlab`) is ordered one `armpw`; default move-out | 1,100 | exact. Created on frame 22 (12 frames after the order: the script's opening), id 9983; 1,077 build-frame rows, 1,099 factory rows and 1,099 team rows without a difference; leaves on frame 352 with the same two MOVE orders (positions equal to the last digit printed); position error 0.000000, at rest on frame 444 in both |
| `fac_queue` | `armpw`, `armck`, `armrock` queued, rally point at (820,700), ample resources | 2,100 | exact. Created on frames 22, 361, 1,067 (ids 9983, 28820, 13225), leaving on 352, 1,050, 1,469; 4,847 build-frame rows equal; 9 route changes identical; position error 0.000001. The three jittered rally positions are taken from the recording |
| `fac_stall` | `armpw` and `armck` with 40 metal and 400 energy: 1,004 of the 2,023 frames with a build frame make no progress | 3,600 | exact but for printing: created on frames 22 and 481, leaving on 466 and 2,060; 6,695 build-frame rows equal; 9 of 3,599 team rows differ by one unit in the last place of an energy value of 0.0084 (nine printed decimals); position error 0.000001 |
| `fac_repeat` | repeat on, `armflea` and `armpw`, rally point; the queue goes round three and a half times | 2,150 | 8 units created on the same frames with the same ids (272 ... 1,995), 7 leaving on the same frames with the same orders; factory, order and team rows equal; all 21 route changes identical; position error 0.0011 elmos (the known drift of units pushing each other at the rally point), same rest frames |
| `fac_blocked` | an allied bot (`armham`) stands just outside the exit; two `armpw` | 1,300 | exact. The bot is told to move on frame 16 and walks 88 elmos off; units created on frames 22 and 362; 10 route changes identical; position error 0.000001 for all three |
| `fac_blocked_wall` | three dragon's teeth across the way out, 88 elmos in front of the lab; two `armpw` | 1,300 | exact (7 route changes, position error 0.000001) |
| `fac_enemy` | an enemy bot holding fire stands on the spot outside the exit every unit is sent to first; two `armpw` | 1,500 | exact. The enemy is not told to move and does not; both units go round it (6 route changes identical, position error 0.000001) |
| `fac_chain` | `armck` builds an `armlab` from scratch; the lab, ordered while still a build frame, produces an `armck`; that one, ordered while still on the pad, builds a solar collector | 4,600 | exact over the whole chain: lab frame on frame 60, `armck` on 1,948, solar frame on 2,747, all with the engine's ids; 9,042 build-frame rows, 4,599 builder rows, 4,599 team rows without a difference; the new builder leaves on frame 2,637 with the factory's move put in front of its build order; position error 0.000001 |
| `fac_vehicle` | a vehicle plant (`armvp`) produces an `armflash` and an `armstump`; default move-out (the second finds the first one's spot taken and gets the next) | 1,700 | created on frames 10 and 421, leaving on 402 and 1,001 with the same orders; rows equal except the tank's position, off by up to 0.00006 elmos where it stops; 6 route changes identical |
| `fac_corvp` | a Cortex vehicle plant (`corvp`) produces a `corgator` and a `corraid` | 1,900 | the same: created on 292 and 781, leaving on 752 and 1,443; position error 0.00006 elmos |
| `fac_stop` | an `armck` and five `armpw` queued; the `armck` is taken off while being built, an `armpw` off the back, an `armrock` put in front with alt during a build, WAIT set and lifted, the rest taken off | 1,700 | 4 units created (frames 22, 150, 496, 500) and 2 cancelled (149, 499) on the same frames with the same ids; team rows equal, refunds included; factory rows equal (queue contents on every frame); position error 0.000001. 2 build-frame rows and 4 order rows differ, all on the last frame of the two cancelled units: BAR's `unit_death_animations` gadget (below) |
| `exit_only` | two idle bots stand just south of a bot lab's yard (the southern half of its footprint is exit-only squares); two heavy bots and a tank sent past along its front push them towards it. At a vehicle plant next door a bot is ordered to a point inside the yard and a tank to the far side, straight across | 1,000 | exact: all seven moving units within 0.000 elmos on every frame and at rest on the same frames, 17 route changes identical. The idle bots are pushed along the yard's edge and never onto it; the ordered bot stops at the nearest spot outside, the tank goes round. Without the step rule the native run differs from frame 393 (a pushed bot ends 9 elmos inside the yard) |
| `fac_hover` | a hovercraft platform (`armhp`) produces a light hovercraft (`armsh`) and a construction hovercraft (`armch`); default move-out over land | 2,300 | exact: created on frames 320 and 676, leaving on 659 and 1,570 with the same orders; 3,602 build-frame rows, factory, order and team rows equal; all 6 route changes identical; position error 0.000 for both hovercraft |
| `unit_limit` | the team may have six units (the engine's `MaxUnits` mod option) and, by the start script's `[RESTRICT]` list, two `armpw` and one dragon's tooth. A construction bot's order for a second dragon's tooth, a radar tower and a wind generator; a bot lab's for three `armpw`; a dragon's tooth removed at frame 1,000 | 2,400 | exact: the dragon's tooth order is cancelled as it is given; the radar frame (frame 331) and the first `armpw` (312) bring the team to six; the wind generator's order waits to the end, the lab's second entry from frame 643 until the slot is free (created on 1,005); the third entry is dropped on frame 1,351. 5,549 build-frame rows, 3,400 queue rows, 2,399 factory rows and the team's resources without a difference |
| `fac_corlab` | a Cortex bot lab (`corlab`) produces a `corak` and a `corck`. BAR runs a Lua script for this lab; natively its `.cob` twin with a stand-in (below) | 1,700 | exact with the stand-in: created on frames 107 and 376, leaving on 356 and 1,085; 2,915 build-frame rows, 1,699 factory rows and 1,699 team rows without a difference; position error 0.000000. Without it: 58 and 316 natively |
| `fac_coralab` | a Cortex advanced bot lab (`coralab`, also Lua-scripted) produces a `corfast` and a `corack` | 1,700 | exact with the stand-in: created on frames 62 and 481, leaving on 462 and 1,105; 2,855 build-frame rows without a difference; position error 0.000000. Without it: 105 natively for the first |
| `fac_corlab_gaps` | the Cortex bot lab with six orders for a `corak`: at once (from closed), 84 frames after the first is finished (still open), inside the 151 frames its script waits after Deactivate, while its cranes are being pulled back, while its doors are closing, and when it is closed again | 3,600 | exact: created on frames 107, 440, 960, 1,618, 2,343 and 3,295 (97, 0, 0, 37, 71 and 95 frames after the order), every row equal, units within 0.000 elmos |
| `fac_corlab_edge` | the same up to the third unit; the fourth ordered on frame 1,569, the last frame before the script's `close()` | 1,750 | exact: created on frame 1,569, at once |
| `fac_corlab_pieces` | `fac_corlab_gaps` up to its fifth order with the lab's piece matrices recorded | 2,450 | exact; the recording shows the doors and cranes frame by frame, which is where the model of the cranes comes from (below) |
| `fac_coralab_gaps` | the advanced bot lab with five orders for a `corfast`: from closed, while open, inside the wait, while it closes, closed again | 3,500 | exact: created on frames 62, 540, 1,210, 2,042 and 3,052 (52, 0, 0, 52 and 52 frames after the order) |
| `fac_rally_orders` | a bot lab is given a PATROL point and a FIGHT point and makes an `armpw`; the PATROL order is taken off the list (CMD_REMOVE by id) and a MOVE put in front (CMD_INSERT at 0) before an `armck`; then STOP, a RECLAIM of a fir tree and a REPAIR of the lab itself, and a second `armck` | 2,600 | exact: the units leave on frames 352, 1,099 and 1,899 holding MOVE, PATROL, PATROL, FIGHT; MOVE, MOVE, FIGHT; MOVE, REPAIR (the first `armck`, on FIGHT, had reclaimed the tree by frame 1,488, and the RECLAIM order left the lab's list with it in both runs); 2,599 factory rows, 6,155 order rows, 410 reclaim rows and all 47 route changes equal, units within 0.000 elmos |
| `fac_reclaimed` | a bot lab ordered three `armck`; four construction bots reclaim the lab from frame 60 | 1,000 | the lab and the unit on its pad are gone on frame 550 in both, with the same ids; team resources equal on all 999 frames: 500 metal for the lab (no energy), and 84.3 metal for the unit, which is BAR's `unit_refund_on_lab_reclaimed` gadget (stand-in). Queue, builder and factory rows equal; 1 + 2 rows of the cancelled `armck` differ on its last frame (`unit_death_animations`, as in `fac_stop`) |
| `fac_destroyed` | a bot lab ordered three `armck` and removed on frame 300 with the first on its pad; a bot is then sent across where it stood | 700 | both gone on frame 299 with the same ids, nothing refunded (team rows equal), the bot's 3 route changes identical and its position within 0.000 elmos: the yard is free. Factory rows equal with the stand-in for `unit_prevent_lab_hax2` (the dead lab's queue is emptied on its last slow update: that gadget's `AllowUnitCreation` refuses a dead builder); the same 1 + 2 rows of the cancelled `armck` |

The default move-out needed no recorded position in any of these: where the
spot straight ahead is free the ground there is not level with the factory,
so Recoil drew no random number. The rally scenarios used 12 recorded
positions (one per unit). Without them (`fac_queue`) creation and leaving
frames, ids, progress and resources are still equal, the rally goals differ
by the jitter, and the three units come to rest up to 25 elmos from where
Recoil's do, having crowded the rally point differently.

What the comparisons found and fixed, in the order found:

1. Creation frame, id, every progress and health step, the team's resources
   and the orders given were equal on the first run of the first scenario.
   The unit then moved a frame early and turned by the zero-vector quirk:
   the pad is 4.2 elmos above the ground (first item above).
2. The second unit of a queue started 15 frames late: the first unit's mark
   on the blocking map was a 4x4 footprint (the definition's) instead of the
   move class's 3x3, and still covered the pad's square at its first slow
   update.
3. Units leaving were pushed by the next build frame on the pad. BAR's
   `unit_factory_unblocking` gadget takes a unit a factory starts off the
   blocking map until it is finished, which also ends collisions with it
   (stand-in: `Sim::SetFactoryUnblocking`, `"barGadgets"`).
4. A cancelled build is reported on the frame of the order in Recoil; the
   runner now writes what an order does at once into the line of the frame
   before, where the oracle sees it.
5. `fac_repeat`, first recording: the first unit's route was replaced once
   in Recoil at engine frame 360 without the unit moving differently. That is
   the pathfinder's backlog from the match start (construction item 7)
   reaching the lab; the scenario now gives its orders from frame 255 on.
6. The Cortex bot lab opens 49 frames later in Recoil than its `.cob`
   script does natively: BAR runs `scripts/Units/corlab.lua` for it, not the
   `.cob` its definition names. A stand-in now models the Lua script's
   opening time ("Lua-scripted factories", below).
7. The advanced bot lab is the other way round: its Lua script opens in 52
   frames, its `.cob` in 95, so a stand-in that could only hold the stance
   back was 43 frames late. The stance of these two labs is now the
   stand-in's own, not the `.cob` script's.

8. The Cortex bot lab re-opened during its closing animation one frame late
   (`fac_corlab_gaps`: 1,617 against 1,618). The piece recording showed why:
   while the lab builds, its script swings the cranes (`MoveCrane1`), and
   `StopBuilding` parks them at 20, not at the 21 `open()` left them at; the
   model had them at 21. See "Lua-scripted factories".
9. A dead factory's queue (`fac_destroyed`) and a reclaimed lab's refund
   (`fac_reclaimed`) are BAR gadgets, `unit_prevent_lab_hax2` and
   `unit_refund_on_lab_reclaimed`; both have stand-ins in the runner. The
   energy a reclaimed lab gave back natively was a porting error
   (construction item 10).

BAR gadgets that touch factories or the units they make. All are loaded in
every recording (engine log); none is ported:

- Changing what the engine does, in these scenarios: `unit_factory_unblocking`
  (stand-in, item 3); `unit_refund_on_lab_reclaimed` and
  `unit_prevent_lab_hax2` (stand-ins, item 9); `unit_death_animations` (a dying armpw, armck, armrock
  and twelve other bots is taken off the blocking map, given a STOP and
  handed to a script mover: in `fac_stop` the two cancelled build frames keep
  their height on their last frame and hold one order; 2 + 4 rows, accounted
  for, no stand-in); `unit_script` (decides which units run Lua scripts,
  item 6).
- Changing what the engine does, not active here: `unit_factory_guard`
  (a state per factory, off by default: sends finished builders to guard
  it); `unit_factory_quota` (a queue mode state per factory, off by
  default); `cmd_factory_stop_production` (only on its own
  command, see above); `unit_builder_priority` (only builders and factories
  set to low priority: their build speed is cut when the team is short);
  `unit_prevent_nanoframe_blocking_hax` (a build frame under 5 %
  is neutral and lets projectiles through); `unit_workertime_boost` (definitions with a
  `workertimeboost` custom parameter); `unit_reverse_move` and
  `unit_wanted_speed` (maximum speed: only units with a reverse speed, or on
  their own command); `cmd_mex_denier` and `unit_nonblocking_mines`
  (`AllowUnitCreation` for extractors and mines). `unit_attributes` can set
  a unit's build speed and was not read through.
- Looking only: `dbg_unit_callins`, `gfx_nano_particles_gl4`,
  `sfx_notifications`, `api_widget_events`.

### Lua-scripted factories (stand-in)

BAR's `unit_script` gadget (`luarules/gadgets/unit_script.lua`,
`gadget:Initialize`) collects every `.lua` file below `scripts/` and gives a
unit definition the first that exists of: its script name, that name's
basename, and both with `.cob` replaced by `.lua`. So a definition that names
`corlab.cob` runs `scripts/Units/corlab.lua`. `export_scripts.py` applies the
same rule to the package and writes the result into `scripts_index.json`
(`"luaScript"` per unit definition, `"luaShadowsCob": true` when the
definition names a `.cob` file); the runner and the Godot binding load it
into the script library (`ScriptLibrary::LuaShadow`). In BAR test-30013, 51
definitions run a Lua script; 49 name it themselves, and two name a `.cob`
file the sim would otherwise run as it is: the Cortex bot lab `corlab` and
the advanced bot lab `coralab`. (`scripts/Units/corpun.lua` exists but no
definition's script name leads to it; `corpun` runs `armguard.cob` in Recoil
too. `corgeo` and `corageo` name their Lua file and are not factories.)

(This stand-in, too, is for a Sim without the Lua host; with `unit_script`
running, the two labs run `corlab.lua` / `coralab.lua` themselves, the six
recordings below are exact and the lab's pieces match Recoil on every frame,
which the stand-in's never did: it left the `.cob` animation in place.)

For those two the sim keeps the `.cob` script for the animation and the build
piece and takes the build stance from a model of the Lua script's threads,
marked NOT RECOIL in `factory.cpp` (`kLuaFactoryOpening`,
`Sim::LuaFactoryActivate`, `UpdateLuaFactoryStance`, `LuaFactoryTick`), under
the same framework rules as the commander's (construction section):

- `script.Activate` ends a `Deactivate` that is waiting and starts `open()`,
  which ends an `open()` or `close()` under way.
- `script.Deactivate` sleeps 5,000 ms (151 frames), then `close()`:
  INBUILDSTANCE off at once.
- `coralab.lua`: `open()` and `close()` only sleep, 27 + 25 frames. Opening
  takes 52 frames in every state.
- `corlab.lua`: `open()` moves the doors to -17 at 10 per second and waits,
  the cranes to 21 at 42 per second and waits, then sleeps 30 frames;
  `close()` moves the cranes to 2 at 20 per second and waits, then the doors
  to 0 at 17 per second. While a unit is built `StartBuilding` swings the
  cranes between 40 and 2 at 10 per second, and `StopBuilding` parks them at
  20 at 20 per second. A move is an engine animation: one step per script
  tick from where the piece is, at least one tick, and the waiting thread
  runs on in the tick that finishes it. So opening takes 97 frames the first
  time (52 door ticks, 16 crane ticks: the pieces' own offsets are part of
  the float sums), 95 once the lab has closed before (the cranes then rest at
  2), and anything in between when a `close()` is cut short.

| Factory | Frames from the order to the first unit: `.cob` alone / with the stand-in / Recoil | Result |
| --- | --- | --- |
| `corlab` | 48 / 97 / 97 | `fac_corlab`, `fac_corlab_gaps`, `fac_corlab_edge`, `fac_corlab_pieces`: no row differs |
| `coralab` | 95 / 52 / 52 | `fac_coralab`, `fac_coralab_gaps`: no row differs |

`barsim_cob_tests` checks both numbers on the real scripts, the wait after
Deactivate, re-opening 49 frames into a `close()` (81 frames) and from closed
again (95), and that the stand-in's state is in the state hash. (With the
cranes not parked by `StopBuilding` that test and `fac_corlab_gaps` fail.)

## Unit tags: build lists, targets and transports (WP-PA-15, 2026-11-28)

A unit can be found by its tags instead of its name, so a pack's new unit shows up
in every factory, target list and transport that matches it, with no list to
edit (the idea and grammar from the Planetary Annihilation fan documents' "Fetch
Syntax"; the code is Command's own, `core/src/unit_tags.cpp`).

- **Tags of a unit:** its name, its `faction`, the `tags` its definition lists,
  its kind (`factory`, `builder`, `building`, `air`, `transport`), its combat
  categories (`modCategories`) once the combat definitions are loaded, and
  `builtby:<builder>` for every builder whose `buildOptions` name it. Lower case.
  Names and tags share one namespace: a declared tag `bot` matches the unit named
  `bot` too, so packs should use tags no unit is named after.
- **Expressions:** tags joined by `|` (or), `&` (and), `-` (and not), read left
  to right with no precedence; parentheses group. A tag no unit has is a load
  error (with the combat definitions loaded), not a silent empty list.
- **defs.json:** `buildTags` (a builder also builds what it matches, after its
  named `buildOptions`, in definition order; a unit that lists
  `builtby:<builder>` is added the same way) and `transportTags` (a transport
  carries only what it matches, on top of its size and mass rules).
- **combat_defs.json, per weapon:** `onlyTargetTags`, `badTargetTags`, and
  `targetPriorityTags` (an ordered list: the first entry preferred, the others
  bad targets; Recoil's targeting has those two levels). Each expression gets one
  more category bit at load, set on the units it matches, so the targeting code
  is unchanged (32 bits in all; BAR's data uses 22).
- **BAR's data declares none of these,** so the Recoil profile is as it was:
  `barsim_tags_tests sim/data.nosync sim/data.nosync/variants/*` checks, over every
  unit, that each build list is the named one in the same order, that the tag
  reader given the list as `a | b | ...` (and `builtby:<name>`) picks the same
  units, that every weapon's masks are as loaded and its category list read as
  an expression picks the units its mask picks, and that no bit was added
  (`TAGS_EQUIVALENCE PASS` lines; `sim/run-tests.sh` runs it).

## Synced random numbers (start of slice 3)

Recoil has one stream of synced random numbers, `gsRNG`, and combat draws from
it all the time. The sim owns the same stream: the same generator (PCG32),
seeded the same way, turned into bounded integers, floats and vectors the same
way (`core/include/barsim/synced_rng.h`: `NextInt` with PCG's rejection loop,
`NextFloat` in steps of 2^-24, `NextVector` with three draws per try), and
drawn from in the same order. A *position* is the number of generator steps
since the stream was seeded. Recoil seeds `gsRNG` with the match seed, draws
from it while the game's definitions and the id pools load (the 396 + two
shuffles behind `Sim::SetUnitIdPool`), and seeds it again with the same seed
when the match starts; positions count from that second seeding.

```cpp
sim.SetSyncedRandomSeed(seed, skip);       // gsRNG.SetSeed, then `skip` steps on
sim.SyncedRandomPosition();                // steps since then; in StateHash()
sim.SyncedRandom().LuaRandom(lo, hi);      // for a host standing in for a gadget's math.random
sim.SetWindVector(x, z);                   // the wind the match starts with (drawn before the seeding)
sim.SetUnitParalyzeDamage(unit, value);    // Spring.SetUnitHealth{paralyze}: a stunned unit draws nothing
sim.AdvanceIdleUnitDraws();                // with AdvanceIdleFrames: what standing units draw in a frame
```

Without `SetSyncedRandomSeed` the stream starts from Recoil's own default
seed (18655). The sim's earlier generators (one for tree timing, wind,
factories and bugger-off, one for COB scripts) are gone.

What draws, all ported with Recoil's names and all found in recordings:

| Who | When | Draws |
| --- | --- | --- |
| `CMobileCAI`'s constructor (every unit whose order logic is a `CMobileCAI`, `CBuilderCAI` or `CAirCAI`) | unit creation, before its script's `Create` | 1 float (`moveDir`: which way round it circles a target) |
| `CUnit::UpdatePosErrorParams` | unit creation, after `Create`; then every fifteenth slow update of the unit | 1 vector (the error an enemy's radar sees it with) |
| `CWeapon::SlowUpdate` | every slow update of a unit that is finished, alive and not stunned, per weapon; not shields (`CPlasmaRepulser`) | 1 vector (`errorVectorAdd`) and 1 float (`predictSpeedMod`) |
| `CUnit::DoSeismicPing` | every slow update of a moving unit with a seismic signature (13 of BAR's 581 definitions) | 2 floats |
| `NanoPieceCache::GetNanoPiece` | every frame a builder or factory applies build power (build, repair, reclaim, levelling), once its script has named a nano piece | 1 integer below the number of nano pieces seen so far |
| `CCobThread`, the RAND opcode | when a script asks | 1 bounded integer |
| `EnvResourceHandler::Update` | frames 0, 451, 902, ... | 2 floats (the next wind target) |
| `CFactory::AssignBuildeeOrders`, `SendToEmptySpot` | a finished unit's rally MOVE; the random spot | 2 floats per MOVE; 1 float per try |
| `CMobileCAI::BuggerOff` after four failed tries | - | `NextVector2D` (3 floats per try) |
| BAR `gfx_tree_feller` (synced Lua, the sim's own tree rule) | a tree is felled | `math.random(3700, 4700)`: 1 float |
| BAR `pve_supply_drops` (stand-in) | every frame divisible by 30 after frame 2 | `math.random(0, SpawnChance)`: 1 float |
| BAR `gfx_reclaim_fx` (stand-in) | a feature worth metal or energy is destroyed above ground (reclaimed, or a tree felled); a unit dies without an attacker | 3 floats per shard: at least 15 shards per resource of a feature (45 for a tree), 1 + ceil(metal cost / 250) per unit, 30 at most |

Synced Lua's `math.random` is `gsRNG` too (`CSyncedLuaHandle::SyncedRandom`):
no argument is one `NextFloat`, `(u)` a bounded integer plus 1, `(lower,
upper)` one `NextFloat` scaled, not a bounded integer. Unsynced Lua and the
engine's effects have their own generator and do not touch the stream.

### Reading the engine's stream

The engine can write every draw to a file: the unsynced command `/DumpRNG
<first> <last>` (needs cheats; `System/Sync/DumpState.cpp`) logs `N=<bound>,
R=<result>` for each call under `frame:` lines. The oracle widget asks for it
on the frame it spawns the scenario's units, and `run_oracle.py` keeps the file
as `oracle_rng.txt`. `sim/oracle/rng_dump.py` finds where on the seed's stream
the dump begins (by its first twelve draws), replays every draw on its own
PCG32 (a bounded draw may take more than one step) and so knows the stream's
position at the start of every engine frame; `run_oracle.py` writes them to
`oracle_rng.json` and into the native scenario:

- `"syncedRng": {"seed", "start", "frames"}`: the runner seeds the stream,
  puts it where the engine's was at the start of each frame before the
  scenario while it replays the match start (the units' own draws of those
  frames are made: `Sim::AdvanceIdleUnitDraws`), and at `"start"` on scenario
  frame 0. From there nothing sets it.
- `"wind": {"min", "max", "start"}`: the map's wind range and the wind vector
  the widget read when it loaded, in every recording (the engine's wind runs
  in every match); `"otherUnits"` get `"paralyze": 1.075` (BAR's
  `game_initial_spawn` stuns a commander as it spawns; the stun has worn off
  at its slow update on frame 75, until which its three weapons draw
  nothing); `"barGadgets"` gets `pve_supply_drops` and `gfx_reclaim_fx`;
  `"combatDefs"` and the unit scripts are always loaded; `"buildeeOrders"`
  and `"windTrace"` are no longer written.
- Every line of the native trace carries `"rng"`, the position at the start
  of the frame; `compare_traces.py` compares it with `oracle_rng.json` and
  reports the first frame on which the two differ, the generator steps of
  both runs, and how often the replay of the frames before the scenario
  found the stream somewhere else than the engine's (start-up draws of BAR's
  Lua, and of scripts, which those frames do not run).
- `"syncedRng": {"follow": true, ...}` with every frame listed puts the
  stream right at the start of each frame and prints the frames that began
  elsewhere: the way to find out who draws. That is how the two gadgets, the
  wind generators' script callin and the nano pieces were found.

Results on 2026-11-22 (Recoil 2026.06.08, BAR test-30013, Angel Crossing 1.4).
The ten scenarios were recorded again with the dump; they are under
`tmp/sim-oracle/traces-rng/`, the earlier recordings under
`tmp/sim-oracle/traces/` are untouched. "Stream" is the number of scenario
frames on which the native position differs from the engine's.

| Scenario | Frames | Generator steps | Stream | What no longer has to be replayed, and the rest of the comparison |
| --- | --- | --- | --- | --- |
| `eco_wind` | 1,000 | 1,409 | 0 | the wind: no value replayed, strength equal on all 999 frames (it was fed in frame by frame before); team and unit resource rows equal. The frames before the scenario found the stream elsewhere 3 times (the wind generators' scripts, which those frames do not tick) |
| `fac_queue` | 2,100 | 5,547 | 0 | the three jittered rally positions: equal to the last digit printed, units within 0.000001 elmos and at rest on the same frames; every other row as before |
| `fac_repeat` | 2,150 | 7,880 | 0 | seven rally positions; 7 units leave on the same frames with the same orders, all 21 route changes identical, position error 0.0011 elmos as before (units pushing each other) |
| `fac_rally_orders` | 2,600 | 7,166 | 0 | rally jitter under PATROL, FIGHT, RECLAIM and REPAIR orders; 6,155 order rows and all 47 route changes equal, units within 0.000001 elmos |
| `fac_stop` | 1,700 | 4,248 | 0 | two cancelled units (shards for a unit that dies without an attacker); the same 2 build-frame rows differ as before (`unit_death_animations`) |
| `feature_trees` | 700 | 2,327 | 0 | the two crushed trees are removed on frames 358 and 376 in both runs, now from the drawn number itself |
| `reclaim_trees` | 900 | 1,678 | 0 | two trees reclaimed to nothing (45 draws each as they go); 410 reclaim rows equal |
| `area_reclaim_units` | 2,000 | 6,390 | 0 | three units reclaimed (dragon's teeth: scenery, no shards) and two trees; units gone on the same frames, resources equal. 2 times elsewhere before the scenario |
| `build_basic` | 2,300 | 4,910 | 0 | the builder's nano piece on every build frame; exact as before |
| `script_walk` | 600 | 2,254 | 0 | COB `RAND` in walk scripts, a crushed tree; all 8 units' pieces identical as before |

Recordings made before the dump have no stream position: their native runs
draw from the default seed, which shows only where a drawn number decides
something. Of the 74 earlier comparisons that is the removal frame of a
crushed tree in four (`feature_trees`, `facing_vp`, `script_walk`,
`script_mix`: one to three frames off, where the old generator was off by
zero to three); the other 70 native traces are identical line for line to
those of the code before this work.

What the comparisons found, in the order found:

1. The stream is far quieter than expected: 7 steps in the first 46 frames of
   a match, about 2.5 a frame later. Nearly all of it is the engine's.
2. A commander's weapons start drawing on frame 75: BAR stuns it at spawn
   (paralysis of 1.075 times its health), and the stun wears off in six slow
   updates (`CUnit::SlowUpdate`, now ported with `SetStunned`).
3. One float on every thirtieth frame is BAR's supply drops gadget, which
   rolls for a loot box whether or not loot boxes are on.
4. A factory draws one integer per frame it builds, from the second frame on:
   the nano piece its particle leaves from. The bound is the number of nano
   pieces the script has named so far (1 on the second frame, then 2 for the
   bot lab).
5. Wind generators' scripts draw when the engine tells them the wind
   (`RAND` in `SetSpeed` / `SetDirection`: two numbers below 500 on frame 450
   in `eco_wind`).
6. A felled tree costs 46 draws: one from the tree feller, 45 from
   `gfx_reclaim_fx`, which hears the original tree destroyed (the feller
   replaces a crushed tree by a copy).
7. With the stream right, the rally jitter, the wind and the trees' removal
   frames came out exact at once; none of those rules needed a change.

## Combat definitions (start of slice 3)

`run_oracle.py export` also writes `sim/data.nosync/combat_defs.json`
(`barsim.combatdefs.v1`, 3.7 MB): the 15 armor classes by index, all 785
weapon definitions, and for each of the 581 unit definitions and 1,045
feature definitions what combat reads. `DefTable::LoadCombatDefsJson`
(`core/src/weapon_defs.cpp`, types in `barsim/weapon_defs.h`) loads it after
the unit definitions and joins the two by name (`DefTable::CombatOf`); a
`DefTable` without it is as before (the small test definitions have none).

- Weapon definitions (`WeaponDef`): every scalar field the engine's
  `WeaponDefs` table exposes is exported as it stands (speeds in elmos per
  frame, turn rates in radians per frame, reload, burst rate and beam time in
  seconds); the loader keeps the type, the damage per armor class with
  impulse factor and boost, crater values and paralysis time, both areas of
  effect, edge effectiveness, range, height mod, target border, cylinder
  targeting, proximity priority, tolerance, accuracy, spray angle, moving
  accuracy, target move error, lead limit and bonus, predict boost, reload,
  burst, burst rate, projectiles per shot, costs, stockpile fields,
  projectile speed, start velocity, acceleration, turn rate, flight time,
  trajectory height, wobble, dance, gravity, bounces, beam time, burst and
  TTL, the avoid and collide flags, `impactOnly`, `noSelfDamage`,
  `paralyzer`, `targetable`, `interceptor`, `waterWeapon`, `manualFire`,
  `canAttackGround`, `turret`, `tracks`, shield fields, and the weapon's own
  only-target categories.
- Tags the engine does not show Lua are read from BAR's unit files by weapon
  name (`raw_*` in the file): `firetolerance`, `avoidground`,
  `allownonblockingaim`, `fixedlauncher`, `submissile`, `firesubmersed`,
  `ownerexpaccweight`, `avoidcloaked`; absent means the engine's default.
  These are the files' values before BAR's own post-processing
  (`weapondefs_post.lua`), which was not read through.
- Per unit definition (`CombatUnitDef`): its weapon mounts (definition, main
  direction, maximum angle difference, slaved-to, bad and only target
  categories), armor class, armored multiple, categories and no-chase
  categories, `canAttack`, `canFight`, `canManualFire`, kamikaze fields,
  `strafeToAttack`, `hideDamage`, `holdSteady` and `decloakOnFire` (raw
  files), high trajectory type, maximum weapon range, self-destruct
  countdown and explosion, death explosion, corpse, auto-heal fields,
  `capturable`, `repairable`, mass, seismic signature, flanking bonus, the
  collision volume (type, scales, offsets; the cylinder's axis from the raw
  file), `usePieceCollisionVolumes`, and the model's bounds and midpoint.
- Categories: the engine's bit numbers are not exposed, so the 22 names are
  numbered alphabetically; only whether two masks share a bit is used.
- Not exposed by the engine and not in the export: a unit definition's
  default fire and move state (the existing fields in `defs.json` are empty
  for the same reason) and a feature model's bounds.

What BAR has, from the export (unit definitions that mount at least one
weapon of the type; 286 of the 581 are armed):

| Weapon type | Unit definitions | Mounts | Weapon definitions |
| --- | --- | --- | --- |
| Cannon | 111 | 146 | 386 |
| BeamLaser | 82 | 135 | 127 |
| MissileLauncher | 64 | 73 | 72 |
| StarburstLauncher | 37 | 37 | 37 |
| DGun | 32 | 32 | 32 |
| TorpedoLauncher | 30 | 31 | 31 |
| LaserCannon | 18 | 18 | 21 |
| Shield | 16 | 16 | 30 |
| Melee | 14 | 14 | 14 |
| LightningCannon | 13 | 13 | 14 |
| Flame | 13 | 13 | 13 |
| AircraftBomb | 7 | 7 | 7 |

No BAR weapon is an `EmgCannon` or a `Rifle`. 37 unit definitions use
per-piece collision volumes. 38 weapon definitions paralyse, 34 are
stockpiled, 8 intercept. The mod rules have map damage on (craters).

A unit gets its weapons at creation (`CWeaponLoader::LoadWeapons`,
`core/src/weapon.cpp`, `barsim/weapon.h`): one per mount, or without combat
definitions as many as `defs.json` counts. A weapon so far is the part of
`CWeapon` that touches the stream: its error vector, eased towards a drawn
vector over each slow-update interval (`UpdateWeaponErrorVector`), and its
lead error (`predictSpeedMod`). That was all of it when this section was
written; the rest of `CWeapon` is in "Weapons" below.

### Slice 3: what is not done

The work on the stream and the definitions stopped there; the next (see
"Combat: damage, death, wrecks, craters" below) did item 1 except the test
of a projectile against a hit volume. Still open, in the order planned:

1. Done: hit volumes, `CUnit::DoDamage`, `ApplyImpulse` and skidding,
   `CGameHelper::Explosion`, craters, `KillUnit` through the script's
   `Killed`, death explosions, self-destruct, wrecks, features taking
   damage, auto-heal, flying pieces; and since "Combat: projectile hits"
   below `CCollisionHandler` (a ray against a hit volume, per-piece
   volumes) with the projectile handler's unit and feature collisions.
2. `CWeapon` proper: targeting, aiming through the script callins, line of
   fire, target leading, reload, bursts, ATTACK / FIGHT / manual fire, the
   fire and move states' part in it. The LOS hook is not placed.
3. Weapon projectiles: none. The handler (ids drawn from the stream, update
   order, ground collisions, `CGround::LineGroundCol`, unit and feature
   collisions with the collision flags) is there and used by the pieces of
   dying units.
4. Combat scenarios and their trace rows: none recorded.

For that work: `/DumpState <first> <last> <step>` (same file, same cheat
requirement as `/DumpRNG`) writes every unit's weapon state, every
projectile and every feature per frame; it has not been used yet. All 12
weapon types above are open; the first set planned was Cannon, LaserCannon,
BeamLaser and MissileLauncher (223 of the 286 armed definitions mount at
least one of those four, 166 nothing else). The rest by unit definition:

- StarburstLauncher (37): armamd armantiship armbanth armcarry armcomlvl3-10
  armdecomlvl3/6/10 armemp armjuno armmerl armmh armscab armseadragon armsilo
  armthor corantiship corcarry cordesolator corfmd corhrk corjuno corkorg
  cormabm cormh coronager corshiva corsilo cortron corvroc
- DGun (32): 31 commander and decoy commander definitions (`armcom`,
  `corcom`, their `lvl2-10`, `con` and `decom` forms, `armcomnew`) and
  corjugg
- TorpedoLauncher (30): armatl armcrus armdl armlance armlun armroy
  armseadragon armseap armserp armsub armsubk armtdrone armtl armtorps
  armtrident coramph coratl corcrus cordesolator cordl corroy corseap
  corsentinel corshark corsok corssub corsub cortdrone cortitan cortl
- Shield (16): armfgate armgate corfgate corgate, corcomlvl2-10,
  cordecomlvl3/6/10
- Melee (14): armfmine3 armmine1-3 armspy armvader corfmine3 cormine1-4
  corroach corsktl corspy
- LightningCannon (13): armclaw armlatnk armlship armthor armzeus,
  armcomlvl5-10, armdecomlvl6/10
- Flame (13): corcrwh cordemon corfship cormaw corpyro, corcomlvl5-10,
  cordecomlvl6/10
- AircraftBomb (7): armpnix armsb armstil armthund corhurc corsb corshad

BAR gadgets that draw from the stream or will touch combat, as far as this
work met them (all loaded in every recording, engine log):

| Gadget | What it does here | What was done |
| --- | --- | --- |
| `pve_supply_drops` | one `math.random` every 30 frames | stand-in (`BarGadgets`, `GameFrame`) |
| `gfx_reclaim_fx` | shards on feature destroyed / unit dead without attacker; also on a feature damaged by more than 4 (3 draws per shard, up to 25) | stand-in for the first two (`ConstructionCallins::featureDestroyed`, `unitDestroyed`); the feature-damaged part waits for damage |
| `gfx_tree_feller` | the sim's own tree rule; burning trees (hit by a weapon) draw 4 numbers every few frames | the felled-tree draw is in; fire is not |
| `game_initial_spawn` | stuns each commander at spawn; draws for random start positions only with that mod option | the runner sets the paralysis |
| `fx_reclaim_shards` | 3 draws per reclaim step on a wreck (features made from units) | not done: no recording reclaims a wreck yet; it will show as a stream difference when one does |
| `unit_xmas` | loaded only on its dates; places candy canes and baubles from the stream | not active on the recording date; recordings made in its season will differ |
| `unit_death_animations`, damage modifiers, `unit_paralyze_damage_limit`, `cmd_dgun*`, `unit_target_on_the_move`, `unit_juno_damage` and the rest of the combat gadgets | act on damage, death or orders the sim does not have | not looked at |

Tests (`barsim_tests`, `TestSyncedRandom` and `TestCombatDefs`, 290 checks):
the generator against numbers the engine itself logged (stream positions 7
to 10, 126 and 1249 of a recording), rejection, floats, vectors, the Lua
forms; creation draws; slow-update draws per weapon; the fifteenth-slow-update
position error; stun and its end on frame 75; idle frames against stepped
frames; wind start and timing; both gadget stand-ins; the loader's fields,
categories, mounts and volumes; shields and unknown mounts; the seismic ping.
22 mutations were run against them on a copy of the tree (dropping the
rejection loop, the middle draw of `NextVector2D`, the `+ 1` of
`math.random(a, b)`, each creation draw, the stun test, shield draws, the
ping, the per-frame error vector, the paralysis rate, a wrong key for
`firetolerance`, the empty target list, the cylinder axis, the supply-drop
frame rule, the wind start vector, the stream in the state hash, idle weapon
draws, the shard count, the felled-tree draw and its report, the
fourteenth-slow-update error): 21 fail the tests. The one that does not,
shards for a unit killed by an attacker, cannot be tested until something
can kill a unit.

What a Godot client needs from this (nothing in `godot/` or `sim/godot/` was
changed): to start a match as Recoil would, the binding has to pass
`SetSyncedRandomSeed(seed)` before any unit exists, `SetWind` plus
`SetWindVector`, load `combat_defs.json` into the definitions
(`LoadCombatDefsJsonText`), enable `pve_supply_drops` and `gfx_reclaim_fx` in
its `BarGadgets` and call `BarGadgets::GameFrame(sim, frame)` before each
`Step()`, and stun the commanders as BAR does. Without any of that a client
match is deterministic and plays as before, on the default seed. For combat
itself the client will need, once the sim has it: projectile rows (id,
definition, position, velocity), health and paralysis per unit row (health is
there), death and wreck events (`TakeUnitEvents` has deaths), attack orders
in `GiveOrder`, and weapon ranges (`CombatUnitDef::maxWeaponRange`,
`WeaponDef::range` are loaded now).

## Combat: damage, death, wrecks, craters (slice 3, part A)

Units and features take damage, die and leave wrecks; explosions hurt what is
in reach, push it and dig craters; a dying unit's script throws its pieces.
Nothing fired when this was written: weapons proper came later (see
"Weapons").
Everything here was driven and checked without weapons, through the one
order that explodes things (self-destruct) and BAR's own cheat commands.

Ported from Recoil with its names:

| File | What it is |
| --- | --- |
| `core/include/barsim/combat.h` | The types: `CollisionVolume`, `Mat44` (the `CMatrix44f` operations hit volumes go through), `DamageArray`, `ExplosionParams`, `WaitingDamage`, `MapDamageExplo`, `UnitCombatState` / `FeatureCombatState` (on `Unit::cs` / `Feature::cs`), `Projectile`, `CombatEvent`. |
| `core/src/collision_volume.cpp` | `CollisionVolume`: `InitShape`, `InitDefault`, `FixTypeAndScale`, `SetBoundingRadius`, `GetPointSurfaceDistance` for boxes, spheres, cylinders and ellipsoids (the Newton iteration), operation for operation. |
| `core/src/damage.cpp` | `CUnit::DoDamage`, `ApplyDamage` (real damage and paralysis with its cap), `GetFlankingDamageBonus`, `ApplyImpulse`, `AddExperience`, `SetLastAttacker`, the part of `CUnit::Update` damage reads (recent damage wearing off a tenth a frame, rest time, flanking mobility), auto-heal and idle auto-heal from `CUnit::SlowUpdate`. |
| `core/src/explosion.cpp` | `CGameHelper::Explosion`, `DoExplosionDamage` (unit and feature), `DamageObjectsInExplosionRadius`, `CalcImpulseScale`, the damage that reaches a unit frames later (`waitingDamages`, `CGameHelper::Update`), `CQuadField::GetUnitsAndFeaturesColVol`. |
| `core/src/map_damage.cpp` | `CBasicMapDamage`: `Explosion` (how far each corner sinks, structures that hold their ground and move with it), `Update` (a tenth of it per frame, then `RecalcArea`: normals, slopes, the pathfinder's quad trees), the crater table, map and terrain-type hardness. |
| `core/src/unit_death.cpp` | `CUnit::KillUnit` / `ForcedKillUnit` (death or self-destruct explosion, then the script's `Killed`), `KilledScriptFinished`, the self-destruct countdown, `CUnit::CreateWreck`, `CUnitScript::Explode` (a flying piece: its speed, spin and id drawn from the synced stream). |
| `core/src/feature_damage.cpp` | `CFeature::DoDamage`, `CreateWreck`, `CFeatureHandler::CreateWreckage` (the wreck chain, who may be resurrected), a wreck's start from its parent's position, heading, team and speed, `CFeature::UpdatePosition` / `UpdateVelocity` in all three axes, a feature's direction vectors and hit volume. |
| `core/src/skid.cpp` | `CGroundMoveType::CanApplyImpulse` (one draw per throw), `UpdateSkid`, `CheckCollisionSkid` (collision damage), `CalcSkidRot`, `OnSlope`, `CSolidObject::GetDragAccelerationVec`. |
| `core/src/projectile.cpp` | `CProjectileHandler`: ids (`FreeListMap` with one synced draw per projectile), update and deletion order, ground collisions; `CPieceProjectile`: flight, the draw for a bounce, the bounce. |
| `core/src/ground_trace.cpp` | `CGround::LineGroundCol` with `LineGroundSquareCol`, `ClampInMapHeight`, `ClampLineInMap`. |
| `core/src/fmath_libm.cpp`, `core/src/libm/` | `LibmPow`, `LibmAtan2`, `LibmAtan`: streflop's routines (the files vendored under `third_party/lua/streflop_libm`), compiled a second time in a namespace of the core's so the core still links without the Lua VM. Craters need `pow`, ellipsoids `atan2`. |

Where it runs in a frame, in Recoil's order (`CGame::SimFrame`): waiting
explosion damage and the craters' next step come right after
`eventHandler.GameFrame`, before the units; a unit dies inside the unit
update (its slow update for self-destruct, or wherever damage reaches it);
projectiles are updated after the path manager and before the features; a
dead unit is deleted at the start of the next unit update after its script's
`Killed` has finished, and its wreck appears then.

Things worth knowing, all the engine's and all checked against it:

- Damage falls off linearly from the hit volume's surface, not the unit's
  centre: `(radius + 0.001 - distance) / (radius + 0.001 - distance *
  edgeEffectiveness)`, and not at all within one elmo. The distance is taken
  in the unit's own space, whose axes are Recoil's direction vectors (a few
  millionths short of unit length).
- A shock front travels: damage arrives `int(distance / explosionSpeed) - 3`
  frames later when the distance is over four frames of travel.
- Flanking matters even for explosions. BAR gives every unit mode 1 with
  bonus 1 to 2: a unit's guard swings to where it was last hit from, by a
  "mobility" that grows 0.01 a frame from 10 at creation. A unit hit first
  from one side takes 0.2 % more (its guard does not quite get there), and
  one hit again at once from the other side would take double. The mobility
  counts from the unit's creation, so a replay has to count the frames
  before the scenario (`AdvanceIdleUnitDraws` does).
- Experience is health: a unit that hurts an enemy gains
  `0.1 * 0.3 * (target power / own power) * damage / target health`, and its
  maximum health is `health * (1 + 2.5 * xp / (xp + 1))` (BAR's mod rules),
  its current health scaled with it. A unit's own self-destruct explosion
  counts.
- The wreck goes by the recent damage: a script's `Killed` gets
  `recentDamage / maxHealth * 100` and answers a wreck level (BAR: 1 up to
  25, 2 up to 50, else 3); level n is n - 1 steps down the wreck chain from
  the corpse. Self-destruct adds twice the health to the recent damage, so
  it leaves nothing. A unit with a death animation stays, dead, until its
  script is done (39 frames for a `corak`).
- A sim without a script library has no `Killed` to ask and uses BAR's usual
  answer above (marked NOT RECOIL in `unit_death.cpp`); with a library a unit
  whose script is Lua (49 definitions, `armcom` among them) gets Recoil's
  null script: no pieces, no wreck.
- Feature ids come from a pool of their own, shuffled like the unit ids and
  right after them (`CGame::LoadSimulation`: `unitHandler.Init`, then
  `featureHandler.Init`). `Sim::SetUnitIdPool` now draws both; the map's
  1,180 features take the first 1,180 ids of it in creation order, and a
  wreck gets the engine's id (24671 for the first on Angel Crossing).
- A projectile's id is drawn too: one bounded draw from the stream per
  synced projectile, out of the ids still free (16,384, handed back when a
  projectile goes). A flying piece costs 3 floats for its speed (4 when the
  unit is 15 elmos up), 3 or more for its spin vector, 1 for its spin speed
  and 1 for its id; 1 more each time it meets the ground (a third of the
  time it bounces).
- Craters: `-3 * strength^0.6 * craterTable[distance / radius] / (map
  hardness * terrain hardness, smoothed over 3x3 type squares)` in ten equal
  steps; strength is `min(10 * crater radius, damage) * craterMult`. On
  Angel Crossing (hardness 100, grass 4) a light laser tower's
  self-destruct digs 1.65 elmos, a commander's 12.9.

```cpp
sim.SetMapHardness(100.0f, {6, 1, ...});            // mapinfo maphardness, terrainTypes[i].hardness
sim.SetCombatRules(rules);                           // modrules: debris damage, experience scales (defaults are BAR's)
sim.GiveOrder(unit, selfd);                          // Command with id CMD_SELFD (65): starts or stops the countdown
sim.SelfDCountdown(unit);                            // slow updates left, 0 = not counting
sim.AddUnitDamage(unit, damage, paralyzeTime, attacker, weaponDefId, impulse);   // Spring.AddUnitDamage
sim.AddFeatureDamage(feature, damage);               // Spring.AddFeatureDamage
sim.SpawnExplosion(pos, weaponDefIndex, owner);      // Spring.SpawnExplosion with a weapon definition
sim.Explosion(params);                               // CGameHelper::Explosion, every parameter
sim.KillUnitBy(unit, attacker, selfDestruct, reclaimed);   // CUnit::KillUnit
sim.SetCombatCallins(callins);                       // UnitPreDamaged, UnitDamaged, FeaturePreDamaged, FeatureDamaged, Explosion, AllowFeatureCreation
sim.SetUnitCollisionVolumeData(unit, scales, offsets, type, test, axis);   // also SetUnitMidPos, SetUnitBlockHeightChanges, GetUnitArmored
sim.SetFeatureResources(feature, metal, energy); sim.FellTree(feature, damage);
for (const CombatEvent& ev : sim.TakeCombatEvents()) {}   // explosions, damage, wrecks, projectiles, craters, pieces
for (const Projectile& p : sim.Projectiles()) {}          // id, type, owner, pos, speed
```

### BAR's combat gadgets

All are loaded in every recording (engine log). `BarGadgets` gained combat
stand-ins (`InstallCombat`, `CombatGameFrame`; the runner enables them for a
scenario with `"combat": true`):

| Gadget | What it does | What was done |
| --- | --- | --- |
| `unit_collision_damage_behavior` | `UnitPreDamaged`: a weapon whose impulse factor is under 0.15 and whose boost is small pushes nothing (BAR's usual factor is 0.123, so explosions throw nobody); otherwise the impulse is capped at 5.5 times the unit's mass; fall damage is multiplied and a fatal fall becomes a `DestroyUnit` a frame later; launched units are slowed | stand-in for all but the last (speed cap on launched units). Found by the first recording: natively three units skidded, in Recoil none moved |
| `map_explosion_deformation_fix` | no unit holds the ground under it (`SetUnitBlocking` with `blockHeightChanges = false`) | stand-in. Found as 0.49 elmos of crater under a solar collector |
| `unit_dynamic_collision_volume` | ten definitions (`armsolar`, `armlab`, `armvp`, ...) have an "open" and a "closed" hit volume, switched by the script's ARMORED state every 15th frame; 49 definitions get per-piece volumes; aircraft and some features are rescaled | stand-in for the ten (table generated by `oracle/export_collision_volumes.py` into `core/src/command_collision_volumes.inc`). Found as 100 damage on a solar collector, whose open volume is 73 wide, not the 50 of its definition. Per-piece volumes: stand-in since (`command_piece_collision_volumes.inc`, see "Combat: projectile hits"). Aircraft: not done. Features: the gadget does nothing for them in a match (its feature pass runs before the map's features exist, and its `FeatureCreated` reads an undefined variable) |
| `unit_death_animations` | fifteen definitions: the dying unit stops blocking, gets STOP and is held still by `MoveCtrl` | stand-in |
| `gfx_tree_feller` | `FeaturePreDamaged`: no feature ever takes impulse; a tree that takes its health in damage falls instead of dying; a tree felled by a weapon burns: it draws from the stream every few frames, sets off small explosions that hurt what stands near and can light other trees, and is removed about 100 frames later than a crushed one | stand-in for the first two; **fire not done**, so a recording in which an explosion fells a tree leaves the stream from that frame (`selfd_basic`) |
| `gfx_reclaim_fx` | `FeatureDamaged`: shards for a feature that survives more than 4 damage (3 draws each, once in 15 frames); nothing for a unit that has an attacker | stand-in; the attacker case is now tested (explosion victims draw nothing) |
| `unit_tombstones` | a commander's death puts a gravestone feature (`corstone`) 40 elmos north of it, with a drawn heading | stand-in since (see "Combat: projectile hits"); the tilt itself is not applied |
| `fx_reclaim_shards` | 3 draws per reclaim step on a wreck | stand-in since (see "Combat: projectile hits") |
| `mo_preventcombomb`, `unit_combomb_full_damage`, `unit_objectify`, `unit_paralyze_damage_limit`, `unit_paralyze_damage_multiplier`, `unit_no_land_damage`, `unit_stun_script`, `unit_reactive_armor`, `unit_area_timed_damage`, `unit_juno_damage`, `unit_custom_weapons_*`, `unit_explosion_spawner`, `unit_lightning_splash_dmg`, `unit_dgun_behaviour`, `unit_shield_behaviour`, `unit_timeslow`, `unit_crashing_aircraft`, `unit_evolution`, `unit_respawning`, `unit_zombies`, `unit_hats`, `cmd_undo`, `map_lava`, the PvE spawners | damage call-ins | read as far as their names; none changed a compared row in the recordings below. Left for the Lua layer |

### Combat scenarios against Recoil

A scenario with `"combat": true` (or a `selfd` order) is recorded with the
construction rows plus, per frame: `"uh"` (per scenario unit: paralysis,
health, maximum health, stunned), `"fh"` (every feature that appeared during
the run or stands in a `"featureWatch"` circle: health, position, velocity,
heading, reclaim, metal) and `"pj"` (every projectile: id, weapon definition,
position, velocity, owner). Orders: `{"cmd": "selfd"}`, and BAR's cheat
commands `{"cmd": "halfhealth"}` (every unit's health halved) and
`{"cmd": "reducewrecks"}` (every wreck and heap damaged by its own health),
which the widget sends as `/luarules ...` and the runner applies itself.
`compare_traces.py` reports the three row kinds with the first differing
frame; `run_oracle.py` reads the map's hardness from its `mapinfo.lua`.
Recordings are under `tmp/sim-oracle/traces-combat/`.

Results on 2026-11-22 (Recoil 2026.06.08, BAR test-30013, Angel Crossing 1.4).
"Exact" rows are compared as 32-bit floats.

| Scenario | What happens in it | Frames | Result |
| --- | --- | --- | --- |
| `selfd_units` | open ground, no trees. An `armpw` self-destructs among four units standing clear of it (11 damage on the nearest, five frames after the blast); a light laser tower self-destructs: a solar collector, a bot and a construction bot die in its blast or of each other's death explosions, a tank, a dragon's tooth and a construction bot 140 elmos off survive; another construction bot repairs the survivor; a third self-destructs next to an enemy construction bot and an enemy solar collector | 2,500 | deaths: 6, on the same frames with the same ids. Health, maximum health, paralysis: 27,564 rows, **0 differ** (flanking, the shock front's delay, the death explosions' chain, experience from the enemy's damage, the repair of the survivor from 258 to full health, idle auto-heal from frame 1,982). Units within 0.000 elmos. Crater: both states the engine showed are exactly native heights; difference on the last frame 0. Flying pieces: 34 with the engine's ids, 3,064 rows of position and velocity, 0 differ. Stream: equal on every frame up to 437, through five deaths and 22 pieces; on frame 436 a piece flies into the tank, which the sim does not test for (below), and the engine draws once more |
| `selfd_wrecks` | every unit's health halved three times; an `armpw` self-destructs 34 elmos from a light laser tower and 60 from a solar collector; a construction bot reclaims the tower's wreck | 1,200 | health 3,133 rows, 0 differ: the tower dies of 88 damage, a seventh of its health, and leaves `armllt_dead` one frame later with the engine's id (24671), position and heading; the wreck sinks with the crater under it and is hit by the solar collector's death explosion: 191 feature rows (health, height, vertical speed, metal), 0 differ; its reclaim: 41 rows, 0 differ, gone on frame 434 in both. Stream equal up to frame 251 (a piece meets the wreck) |
| `selfd_com` | a Cortex commander self-destructs (350 elmos, 5,000 damage) among seven units | 900 | all 7 die on the same frame; health 2,068 rows, 0 differ; the crater, 12.9 elmos deep: the engine's state is exactly native heights, last frame 0; `corcom_dead` appears on the same frame at the same place. Not equal: its id (BAR's gravestone took the one before it; the 732 feature rows are keyed by id and so all count as different), and the stream from the death frame on: the native run is 28 steps ahead at the start of the next frame, 22 pieces fly in both with different ids. Cause not found (not chased: the gravestone and the burning tree draw on the engine's side, which would put the engine ahead) |
| `selfd_basic` | the first layout, with trees in reach of the tower | 2,500 | as `selfd_units` up to frame 407, when the blast fells two trees: they stop blocking on the same frame in both runs; from there the trees burn in Recoil: removed 101 frames later than natively, and a tank next to one keeps losing a little health to the fire (0.18 in all), so it never starts the idle auto-heal that natively adds 20 by the end |
| `selfd_fight_accident` | kept for part B: the same with an enemy bot 26 elmos from an `armpw` on hold fire, which shoots it all the same | 2,500 | not compared (no weapons) |

What the comparisons found and fixed, in the order found:

1. An armed unit next to an enemy fires although the widget puts it on hold
   fire (it had its target before). Scenarios for this part keep enemies
   away from anything armed.
2. Impulse: see `unit_collision_damage_behavior` above. With it, positions
   were exact at once.
3. Damage came out 0.02 % high on two bots and exact on a tank: flanking
   (above). The units' mobility lacked the frames before the scenario.
4. A solar collector took 100 less than in Recoil and died two frames late:
   BAR's open hit volume.
5. 0.49 elmos of crater missing under the same collector: BAR's
   deformation fix.
6. A wreck took 45 where Recoil's took 37: its cylinder stood along z. The
   engine does not export a cylinder's axis; for features it is now taken
   from the scales (the two equal ones are the secondary axes).
7. The oracle's old native traces in a directory are not always the last
   ones; `native_check.jsonl` is, where it exists.

Regression (2026-11-22, `sim/build.nosync`): all 84 earlier recordings (74
under `tmp/sim-oracle/traces/`, 10 under `traces-rng/`) were run again and
their native traces compared line by line with the last ones the code before
this work wrote (`native_check.jsonl` where a directory has one, else
`native_trace.jsonl`; the state hash, which now covers combat state, and the
stream-position keys left out). 80 are identical. The other four
(`feature_trees`, `facing_vp`, `script_walk`, `script_mix` of the older set)
differ in the removal frame of a crushed tree and nothing else, as listed
under "Synced random numbers": their stored traces predate the stream.

Not done in part A, with what each needs:

- A projectile against units and features: done since, see "Combat:
  projectile hits" below (the numbers in the table above are part A's; the
  stream columns are better now).
- Burning trees (above): a Lua gadget with synced effects. Gravestones have
  a stand-in since.
- `SET ACTIVATION` from a script (a solar collector closes when hit): the
  five resource rows that differ in `selfd_wrecks`.
- Feature smoke time (keeps a fresh wreck in the update queue; the
  definition's value is not exported), fire (`StartFire`), resurrection.
- Water damage, transports (release on death), kamikaze,
  `UnitExperience` events, team damage statistics.
- A structure that holds its ground is found by the first object on a
  blocking-map square; a mobile unit that stood there first would hide it.
  BAR switches the rule off altogether.

Tests (`barsim_tests`, `TestDamageAndDeath`, 168 checks): falloff, armor
classes, edge effectiveness, the delayed shock front, the three wreck levels
with position, heading, team and resurrectability, features taking damage
and dying down the chain with the remaining worth, paralysis and its cap,
auto-heal and idle auto-heal, experience, flanking, death-explosion chains,
self-destruct with its countdown and cancel, craters (depth per frame, ten
frames, derived maps, a structure's ground), impulse and skid with its one
draw, every combat stand-in, the state hash, determinism. 32 mutations were
run against them on a copy of the tree (no falloff, armor ignored, front
three frames late, recent damage not wearing off, corpse up to half health,
wreck a level high, heaps resurrectable, paralysis hurting features, a
blasted wreck at full worth, the wrong explosion on self-destruct, countdown
one short, no self-destruct bonus, paralysis uncapped, no idle heal, rest
time not reset, experience from allies, flanking mobility kept, craters
ignoring structures, five-frame craters, no hardness, no refresh of derived
maps, no impulse draw, endless skid, structures taking impulse, chain deaths
without attacker, and seven of the stand-ins' rules and the state hash): 27
failed the first version of the tests, the other 5 after the tests were
tightened; all 32 fail them now (the 27 were not run again after that).

What a Godot client needs (nothing in `godot/` or `sim/godot/` was changed;
the adapter already declares `projectiles_received`, `effect_event_received`
and `match_result_received`):

- per frame `sim.Projectiles()`: `id`, `type` (only `Piece` so far),
  `weaponDef` (-1 for a piece), `ownerId`, `ownerDefId`, `piece` (the owner's
  script piece), `pos`, `speed`, `spinVec` / `spinAngle`: the rows of
  `projectiles_received`;
- `sim.TakeCombatEvents()` once per frame: `Explosion` (`weaponDef` the
  engine's id or -1 for debris, `pos`, `a` owner unit, `f` damage radius,
  `g` damage), `Crater` (`pos`, `f` radius, `g` strength), `PieceExploded`
  (`a` unit, `b` script piece, `c` flags, `pos`), `UnitDamaged` (`a` unit,
  `b` attacker, `f` damage, `g` health left, `c` paralyzer), `FeatureDamaged`,
  `FeatureCreated` (`a` the new wreck, `b` the unit it came from, or the
  feature plus 32,000), `ProjectileCreated` / `ProjectileDestroyed`,
  `SelfDestruct` (`a` unit, `b` countdown; 0 = cancelled): the rows of
  `effect_event_received`;
- unit rows: `Unit::health`, `maxHealth` (it grows with experience),
  `paralyzeDamage`, `stunned`, `isDead` (a dying unit stays for its death
  animation), `cs.selfDCountdown`;
- `sim.TakeUnitEvents()`: `Destroyed` with `attacker` (-1: none) for kill
  feeds and `match_result_received`;
- features: a wreck is an ordinary feature row (`FeatureRevision` changes);
  `Feature::health`, `cs.udef` (non-null: it can be resurrected),
  `cs.speedX/Z` with `speedY` while it moves;
- terrain: craters change `GetMap().corner` for ten frames after a `Crater`
  event; the client has to re-read the heights around `pos` within the
  radius (the same refresh a building's levelling needs);
- orders: `GiveOrder` with a `Command` of id `CMD_SELFD`; to play as BAR
  does, `BarGadgets::Enable` the six combat stand-ins, `InstallCombat`,
  `SetCombatCallins`, and call `CombatGameFrame(sim, frame)` before each
  `Step()` and `OnUnitEvent` for every unit event, as for construction;
  `SetMapHardness` from the map's `mapinfo.lua`.

## Combat: projectile hits (slice 3, part B, item 1)

What flies now meets units and features, not only the ground. This was the
first of the weapon work's items (2026-11-22); the rest (`CWeapon`,
targeting, four weapon types) followed and has its own section, "Weapons".

| File | What it is |
| --- | --- |
| `core/src/collision_handler.cpp` | `CCollisionHandler`: `DetectHit` (unit and feature), `Intersect` (ray segment against ellipsoid / sphere, cylinder on each axis with its end caps, box), `Collision` (a point in a volume, the discrete test), `CollisionFootPrint`, `IntersectPieceTree` / `IntersectPiecesHelper`; `CollisionQuery` (in `combat.h`); `CheckProjectileCollisionFlags`; `CProjectileHandler::CheckUnitCollisions` / `CheckFeatureCollisions` (replaces the stub). Operation for operation. |
| `core/src/piece_volumes.cpp` | Per-piece hit volumes: the box each model piece gets from its geometry, `LocalModel::UpdateBoundingVolume` (the box around the model as its pieces stand, which a ray must cross before any piece is tried), `Spring.SetUnitPieceCollisionVolumeData`, `SetUnitMidAndAimPos`, the projectile and ray bits of `SetUnitBlocking` / `SetFeatureBlocking`, `SetUnitNeutral`. |
| `core/src/weapon_projectile.cpp` | Was a placeholder here; now the weapon projectiles (see "Weapons"). |
| `core/src/command_piece_collision_volumes.inc` | Generated by `oracle/export_collision_volumes.py` from BAR's `collisionvolumes.lua`: `pieceCollisionVolume` (49 definitions) and `dynamicPieceCollisionVolume` (7). |

Things worth knowing, all the engine's and all found in recordings:

- A piece that meets a unit or a feature does what one that meets the ground
  does: `CPieceProjectile::Collision(CUnit*)` ends in `CProjectile::
  Collision(unit)`, whose body is the *virtual* `Collision()`. So it costs
  one draw, two times in three the piece is gone, and one time in three it
  "ground bounces" off the unit, along the ground's normal under it.
- A unit never meets a piece it threw itself; a piece meets nothing in its
  first ten frames.
- 37 unit definitions say `usePieceCollisionVolumes`: their own volume is
  never tested, only their pieces' (a box around each piece's vertices, moving
  with the script's animation), and only behind the model's bounding box. A
  piece volume that reaches outside that box cannot be hit there.
- BAR's `unit_dynamic_collision_volume` then replaces the piece volumes of
  every definition its tables name (and of every definition whose name
  *contains* a table name): the listed pieces get a shape, all others are
  switched off. `armstump` is a box for its hull and one for its turret.
- A feature's volume sits on its model's midpoint. The map's features use
  the map's own models, which `export_scripts.py` now reads too (55 on Angel
  Crossing; `--map`): a fir tree's hit sphere is centred 10 elmos up, and a
  piece flying 26 elmos over its foot hits it. Before, native trees had their
  sphere at their foot, which also moved explosion damage on trees a little.
- `export_scripts.py` also writes each piece's bounds (`mins`, `maxs`).
  **Run it again** (`python3 sim/oracle/export_scripts.py`): without bounds
  every piece volume is a unit box and piece-volume units cannot be hit.

BAR gadgets met here (`BarGadgets`; `run_oracle.py` writes the four new
names into the `"barGadgets"` of new combat recordings):

| Gadget | What it does | What was done |
| --- | --- | --- |
| `unit_dynamic_collision_volume` | per-piece volumes for 56 table entries, at `UnitCreated`; the seven dynamic ones switch with the ARMORED state every 15th frame and move the unit's midpoint and aim point | stand-in (the existing one extended) |
| `fx_reclaim_shards` | `AllowFeatureBuildStep`: two `math.random()` and one `math.random(1, 3)` for every build step on a feature whose definition has `customParams.fromunit` | stand-in. The sim's data has no custom parameters: it takes every unit definition's corpse and what follows down its wreck chain (735 of BAR's 748; the 13 decoy-commander wrecks and `heap` differ) |
| `unit_tombstones` | `UnitDestroyed`: a commander leaves `armstone` / `corstone` / `legstone` 40 elmos north of it, before its blast, tilted by three draws | stand-in (the feature and the draws; the tilt is not applied). The wreck of `selfd_com` now gets the engine's id |
| `mo_preventcombomb` | `UnitPreDamaged`: every unit a `commanderexplosion` reaches costs one `math.random(1, 10)`; a commander in another's blast loses a third of its health at most, takes no impulse and is held for 30 frames | stand-in for the draw and the damage cap; not the hold, not the count of commanders left |
| `gfx_tree_feller` | (`FeaturePreDamaged`, more of it) every feature definition is in its tables: any feature that takes its health in damage costs the draw for a tree's sinking speed, tree or not. A tree a weapon fells is not replaced by a copy, so nothing hears a feature destroyed (the 45 draws of `gfx_reclaim_fx` are for crushed trees only) | both fixed in the stand-in and in `Sim::KillFeature`; burning is still not done |
| `unit_prevent_nanoframe_blocking_hax` | a unit a builder starts lets projectiles through and is neutral until it is 5 % built; ATTACK orders on it are refused | stand-in (`BarGadgets::NanoframeUntargetable` for the order, which nothing asks yet). No recording exercises it |

Results on 2026-11-22 against the part A recordings (same engine, game, map;
`compare_traces.py`; "stream" is the number of scenario frames on which the
native position on the synced stream differs from the engine's). The four
new stand-ins are added to the recorded scenario's `"barGadgets"` for these
runs (recordings made from now on carry them; with the scenarios as recorded
`selfd_units` is the same, `selfd_wrecks` holds until its wreck is reclaimed
from frame 394 on, and `selfd_com` is 17 steps short on the death frame):

| Scenario | Frames | Stream before | Stream now | Rest |
| --- | --- | --- | --- | --- |
| `selfd_units` | 2,500 | off from 438 (1,715 frames) | **0** | 12,664 generator steps in both. 34 pieces, 3,188 rows of position and velocity, 0 differ, none present in one run only (7 were). Three pieces that flew on before now end on a tank's piece volume, a unit and a tree; health 27,564 rows, 0 differ, as before |
| `selfd_wrecks` | 1,200 | off from 252 (931 frames) | **0** | 2,717 steps in both. 9 pieces, 725 rows, 0 differ (5 were in one run only); one meets the wreck and flies on, bounced. The wreck's reclaim draws (`fx_reclaim_shards`) are right; health, feature and reclaim rows 0 differ, as before |
| `selfd_com` | 900 | off from 166, 28 steps | equal through frame 166 (the death frame, 257 draws) | the 22 pieces have the engine's ids, 1,754 rows, 0 differ; `corcom_dead` has the engine's id. From frame 167 the tree the blast felled burns in Recoil (4 draws every few frames); the gravestone's heading differs (tilt not applied) |
| `selfd_basic` | 2,500 | off from 408 | off from 409 | the burning trees, as before; the piece rows that existed in both runs differed in 52 rows, now 0 |

The 28 steps of `selfd_com` were not one cause and not this one: on the
death frame the native run drew 45 too many (shards for a tree it treated as
crushed) and 17 too few (3 for the gravestone, 1 for the gravestone taking
its health in damage from the blast, 7 for `mo_preventcombomb`, and 6 the
pieces' spin vectors then took differently). `BARSIM_RNG_LOG=1` (or `2`, with
who drew) makes `barsim_run` list every draw as the engine's `/DumpRNG` does;
that and `rng_dump.py` found each of these.

`selfd_fight_accident` (an `armpw` on hold fire shoots an enemy 26 elmos
away) is explained from the source, not matched (nothing fires): hold fire is
only a number. `CMD_FIRE_STATE` sets `CUnit::fireState` and drops nothing. A
weapon that already has a target keeps it for as long as `TryTarget` holds
(`CWeapon::HoldIfTargetInvalid`), and `CWeapon::UpdateFire` never looks at
the fire state; the state only stops *new* targets (`AllowWeaponAutoTarget`,
`CMobileCAI::GenerateAttackCmd`). The scenario's units exist with fire at will
for the frames before the widget's order arrives, one slow update is enough
to pick the enemy, and from then on the weapon fires. A recording that wants
hold fire has to give the state before the enemy is in range.

Regression (2026-11-22). Every recording under `tmp/sim-oracle/traces/` and
`traces-rng/` was run with the runner built from the last commit (with the
old `model_pieces.json`) and with this one, both native traces were compared
with the **oracle's** by `compare_traces.py`, and the two comparison outputs
were compared line by line (the final build, `sim/build.nosync`):

| Set | Recordings | Comparison output identical | Changed |
| --- | --- | --- | --- |
| `traces/` | 80 with an oracle trace | 78 | 0 worse. `ai_simple_duel` and `real_opening` were recorded by the Lua work the same evening and need code the last commit does not have (its runner refuses `real_opening`, and an AI match differs in every line under any change): they say nothing about this one |
| `traces-rng/` | 10 | 10 | none |
| `traces-combat/` | 5 | 1 | the four `selfd_*` of the table above, each better or equal in every line (stream, pieces, wreck ids); `selfd_fight_accident` is refused by both runners as before (its scenario file predates a runner check) |

`geo_vent` ends with two rejected orders in both runs, as before.

`compare_traces.py` itself changed in one place: a value below 1 is equal
when both runs print the same nine decimals (the oracle's Lua prints nine; a
float near 0.01 printed that way reads back as its neighbour, which showed as
8 "differing" piece rows of one unit in the last place).

Tests (`barsim_tests`, `TestProjectileHits`, 186 checks): entry and exit
points of a segment against each volume kind (all three cylinder axes, the
caps, a box's corner, offsets, a turned unit), segments that end short, end
inside or start inside, the discrete point tests, a piece ending on a unit
with its one draw, the thrower, a unit projectiles pass through, the first
ten frames, a feature with its model's midpoint, piece volumes (which piece,
the nearest, switched off, reshaped, the bounding box in front), BAR's piece
tables with name containment and the open / closed states, each new stand-in,
and all of it in the state hash while a ray test changes nothing. 37
mutations were run against them on a copy of the tree (own piece hits its
thrower, either collidable bit ignored, no draw on a unit hit, ellipsoid
points left unscaled, a cap normal flipped, the box ignoring the segment's
length, points left in volume space, no ingress/egress swap, offsets or the
feature midpoint ignored, switched-off pieces hit, last piece wins, piece box
on the piece origin, piece transforms ignored, no bounding box, a piece that
cannot be switched off, exact-name table lookup, unlisted pieces kept,
nanoframes never collidable or not neutral, two shard draws, shards for every
feature, the gravestone without draws or in the wrong place, no commander
draw, no damage cap, no lethal-damage draw, a weapon-felled tree reported,
pieces live from frame 1, no inside start, a one-axis cylinder side, and five
on the state hash): 34 failed the first version of the tests, the other 3
after a check was added for each; all 37 fail them now.

What a Godot client gets from this item (nothing in `godot/` or `sim/godot/`
was changed): nothing new to read. Pieces now end on units and features
(`ProjectileDestroyed` where they hit); `CombatEvent::Explosion` rows carry
the hit unit in `b` and the hit feature in `c`. `Projectile` gained `weapon`,
`collisionFlags` and `targetUnitId` for the weapon projectiles to come; they
are false / 0 / -1 for a piece.

## Weapons (slice 3, part B, items 2 to 5; 2026-11-23)

Units aim, fire, hit and kill. `CWeapon`, its targeting, `Game/TraceRay.cpp`,
four weapon classes and their projectiles, and the attack half of the order
code are ported from Recoil's source operation for operation and checked
against recordings frame by frame: the frame of every shot, every projectile's
id, position and velocity, every unit's health, the team's energy, the
weapon's own state (aim, reload, salvo, target, muzzle, direction) and the
position of the synced random stream.

| File | What it is |
| --- | --- |
| `barsim/weapon.h` | `Weapon` (all of `CWeapon`'s synced members, and `CBeamLaser`'s and `CCannon`'s), `WeaponTarget` (`SWeaponTarget`), `UnitWeaponState` (`CUnit::curTarget`, `maxRange`, `reloadSpeed`, the last muzzle flame), the `LOS_*` bits. |
| `core/src/weapon_base.cpp` | `CWeaponLoader::InitWeapon`, `CWeapon::Init` / `UpdateRange` / `UpdateWeaponPieces` / `UpdateWeaponVectors` / `Update` / `UpdateAim` / `CallAimingScript` / `CanFire` / `UpdateFire` / `UpdateSalvo` / `Attack` / `SetAttackTarget` / `DropCurrentTarget` / `AutoTarget` / `SlowUpdate` / `HoldIfTargetInvalid` / `TryTarget*` / `Fire` / `GetLeadTargetPos`, `DynDamageArray::GetDynamicDamages`, `CUnit::AttackUnit` / `AttackGround` / `DropCurrentAttackTarget`, `DependentDied`, `CMeleeWeapon::FireImpl`, and `Spring.GetUnitWeaponState` / `SetUnitWeaponState`. |
| `core/src/weapon_targeting.cpp` | `TestTarget` (with `CTorpedoLauncher`'s), `TestRange` (with `CBeamLaser`'s), `GetRange2D` (with `CCannon`'s and `CStarburstLauncher`'s), `GetShapedWeaponRange`, `CheckTargetAngleConstraint`, `GetTargetBorderPos`, `HaveFreeLineOfFire`, `CGameHelper::GenerateWeaponTargets`, and the one line-of-sight hook. |
| `core/src/trace_ray.cpp` | `CQuadField::GetQuadsOnRay`, `TraceRay::TraceRay`, `TestCone`, `TestTrajectoryCone`, `CGround::TrajectoryGroundCol`. |
| `core/src/weapon_beam.cpp` | `CBeamLaser`: `Init`, `GetFireDir`, `FireInternal` (the trace, the damage scaled per beam frame and by distance, the synced `CBeamLaserProjectile` row that lives `beamTTL` frames). |
| `core/src/weapon_cannon.cpp` | `CCannon`: `Init`, `UpdateRange`, `GetWantedDir` / `CalcWantedDir` (the ballistic solution, cached), `HaveFreeLineOfFire`, `FireImpl`. |
| `core/src/weapon_missile.cpp` | `CLaserCannon` (`UpdateRange`, `FireImpl`) and `CLaserProjectile`; `CMissileLauncher::FireImpl` and `CMissileProjectile::Update` (homing by `turnRate`, `wobble`, `dance`, `trajectoryHeight`'s extra height). |
| `core/src/weapon_projectile.cpp` | `WeaponProjectileFactory::LoadProjectile`, `CWeaponProjectile` (`Explode`, the three `Collision`s), `CExplosiveProjectile::Update`, `CBeamLaserProjectile::Update`. |
| `core/src/weapon_dgun.cpp` | `CDGunWeapon::FireImpl`, `CFireBallProjectile::Update` (its sparks: only their number and remaining time is synced), and what Lua does to a projectile in flight: `Sim::SetProjectilePosition` / `SetProjectileVelocity` / `SetProjectileCollision` / `DeleteProjectile`. |
| `core/src/weapon_starburst.cpp` | `CStarburstLauncher::FireImpl`, `CStarburstProjectile` (constructor, `Update`, `UpdateTargeting`, `UpdateTrajectory`: up for `uptime`, the turn, the flight, out of fuel). |
| `core/src/mobile_attack_cai.cpp` | `CMD_MANUALFIRE` (105) through `ExecuteAttack` / `ExecuteObjectAttack` / `ExecuteGroundAttack` and `CCommandAI::AllowedCommand`; `CCommandAI::ExecuteAttack` (structures), `CMobileCAI::ExecuteAttack` / `ExecuteObjectAttack` / `ExecuteGroundAttack`, `GenerateAttackCmd`, `IsValidTarget`, `CGameHelper::GetClosestValidTarget`, the weapon halves of `ExecuteFight`, `CCommandAI::WeaponFired`, `CGroundMoveType::KeepPointingTo` / `SetMainHeading`. The rest of the order code (`builder_cai.cpp`) lets ATTACK through, drops targets on STOP and clears target locks as `CCommandAI` does. |
| `game_ext/src/command_frame_gadgets.cpp`, `command_continuous_aim.inc`, `command_stockpile_limit.inc` | `BarFrameGadgets` (`barsim/command_frame_gadgets.h`), installed with `Sim::SetGameHooks`: stand-ins for BAR gadgets that act inside a frame, at Recoil's call-in: `map_geofix`, `unit_preaim` (`autoTargetRangeBoost = max(20, range / 10, preaim_range - range)`), `unit_continuous_aim` (`reaimTime` per unit definition; table from `oracle/export_weapon_gadgets.py <BAR source>`), `unit_dgun_behaviour` (below), `unit_stockpile_limit` / `unit_stockpile_script` (table from `compare stockpile`). On with the scenario's `barGadgets` names. |

**Order in a frame** (`CUnitHandler::Update`): after every unit's `Update`,
`UpdateWeaponVectors` for all units (the error vector, and the aim-from and
muzzle positions out of the script's pieces), then each unit's weapons in
turn: take the unit's ordered target, lead it, `AimWeapon` when the wanted
direction left the last one by `firetolerance` or 20 degrees or after
`reaimTime` frames, fire, run the salvo. A unit's weapons are made between
its script's construction and its `Create()`. Draws: one `NextVector` per
salvo in `UpdateFire`; a BeamLaser one `NextVector` per beam frame and an id
for its row; a Cannon one `NextVector` per shell (and one `NextFloat` for a
`burnblow` fuse) and an id; a LaserCannon and a MissileLauncher one
`NextVector` and an id; a DGun and a StarburstLauncher one `NextVector` and an
id; one `NextFloat` against `fireStarter` whenever a weapon projectile meets a
feature.

**The D-gun** is three things. The engine's part is small: `CDGunWeapon`
fires a `CFireBallProjectile` (`noExplode`: it flies through what it hits,
stops colliding once it has gone its range and is deleted when its last
spark has gone), and `CMD_MANUALFIRE` is `ExecuteAttack` with a manual-fire
target, which only a weapon with `manualFire` takes and no other target
reaches such a weapon; the order ends after one salvo (`CCommandAI::
WeaponFired`). BAR's `unit_dgun_behaviour` gadget makes that the D-gun
players know: at the start of every frame a ball within one elmo of the
ground gets its whole speed along the ground and from then on is put one
elmo under the ground each frame; at the end of every frame
(`GameFramePost`) each ball still in flight is made to explode where it is
(`Spring.SetProjectileCollision`: the area damage); a ball is deleted when
it has gone its range from its owner; and a commander's D-gun on a commander
does the weapon's plain damage for the target's armor class (0 in BAR: it is
deflected) and the gadget deletes the ball, which then stays where it is
until its sparks are out, because `CFireBallProjectile::Collision()` clears
the deletion again. In Lua mode the gadget itself runs: the host binds
`Spring.GetProjectileDirection`, `SetProjectilePosition`,
`SetProjectileVelocity`, `SetProjectileCollision`, `DeleteProjectile` and
calls `GameFramePost` (`Sim::Listener::GameFramePost`, last thing in a
frame). Without Lua the stand-in does the same (`BarFrameGadgets`,
on with `"unit_dgun_behaviour"` in the scenario's `barGadgets`; it steps
aside when the listener runs the gadget). The stand-in walks its projectiles
in ascending id where the gadget walks a Lua table, tells commanders and
decoys by the name of their definition, and has no shield half.

**Line of sight** is one function, `Sim::WeaponLosStatus(unit, allyTeam)`,
which answers "in sight, on radar, seen before" for everything. Its callers
are where a real answer will matter: `WeaponTestTarget`,
`GenerateWeaponTargets` (priority and which position is aimed at),
`UnitErrorPos` (`CUnit::GetErrorPos`: lead position, the mobile attack
orders, missiles), `SkipParalyzeTarget`, `GetClosestValidTarget`; and
`UpdateTargetLostTimer` in the order code, which already treated every
target as tracked.

**What the recordings taught** (each was a difference of one unit in the last
place, or one frame, until found):

- `CSolidObject` keeps `midPos` and `aimPos` as members. `Move()` adds the
  step to them; only `SetHeading` and `UpdateMidAndAimPos` recompute. After
  a walk they are not `pos + relMidPos` to the last bit, and every lead
  position, range test and beam starts from them. The sim carries them the
  same way (`UnitCombatState::midPos` / `aimPos`, `Sim::UnitMove`). A
  feature's is computed once, in `CFeature::Initialize`, **before** its axes
  are first set, so with the object's initial axes whatever its heading.
- A feature's axes follow the ground whenever it moves (`UpdateTransform
  AndPhysState`): a wreck that sinks into a crater tilts with it, and the next
  explosion measures its distance to the tilted volume.
- `GMTDefaultPathController::GetDeltaSpeed` is `mix(acc, -dec, braking)`,
  that is `acc + (-dec - acc)`, which in floats is not always `-dec` (0.4 and
  0.7 give -0.70000005). The mover used `-dec`. Every braking unit was one
  step in the last place off on some frames; most of the 59 older recordings
  that moved closer in this pass (below) did so by this.
- `CCobInstance::RealCall` runs the threads a call killed with `signal`
  before the call's own thread reports. An `AimWeapon` that kills its
  predecessor and returns 1 at once (`cormando`, `armpw`) must leave the
  weapon aimed; the port had the two the other way round and such a unit
  never fired.
- `CCobInstance::BlockShot` passes 0, not -1, for "no target unit", and
  what it returns is that first argument: with -1 a script that leaves it
  alone would block every shot at the ground. Read from the source; none of
  the units recorded has a `BlockShot`.
- A weapon that costs energy needs the team's energy as the engine had it:
  weapon scenarios are recorded with `"economy": true`.
- The oracle gave an enemy unit it found by scanning a creation frame one too
  late (fixed in the widget; `selfd_fight_accident`'s stored scenario was
  patched, other older recordings keep the old value).
- `CGround::GetSmoothNormal` scales each of the four normals by its x weight
  and then by its z weight (`n * ifx * ifz`); the port scaled once by the
  product, which rounds differently. That was the "axes of a unit on a slope
  one unit in the last place off" of `armfido` and `corgator`, the missiles
  that steered at the `corgator`, and the last heading unit of `queue_patrol`,
  `path_forest_spread` and `path_long_detour` (found 2026-11-23 by reading
  the recorded up vector of a standing unit: no history could explain it).
- The oracle widget samples in its own `GameFrame`, which the engine calls
  after the gadgets' `GameFrame` of the same frame: what a gadget does there
  at once (the D-gun gadget moving its projectile, a burning tree lighting
  its neighbour) is in the recorded row of the frame before. The runner
  therefore also writes `"pjs"` (the projectiles as they stand after the
  listener's `GameFrame`, `Sim::KeepFrameStartProjectiles`) and `"fes"`
  (feature blocking changes made there, `Sim::SetFrameStartHook`), and
  `compare_traces.py` counts both to the frame before. Deferred effects
  (a feature removed by a gadget) were always in the right row.
- `unit_death_animations` acts in `UnitDestroyed`, before the dying unit's
  script throws its pieces: the stand-in now does so too
  (`ConstructionCallins::unitDestroyed`), which made `wpn_factory_killed`
  exact without Lua.
- The widget cannot read an enemy commander's health (`hideDamage`): it
  records 0 for it (`wpn_dgun_com`).
- A scenario's units stand on fire-at-will for a frame or two before the
  widget sets hold fire. An enemy inside range plus `unit_preaim`'s boost at
  spawn is shot at before scenario frame 0, which the replay of the frames
  before the scenario does not do: spawn enemies outside it.

### Weapon recordings

`sim/scenarios/wpn_*.json`, recorded with `oracle/run_oracle.py trace` into
`tmp/sim-oracle/traces-weapons/`. Rows added to the traces: `"uw"` per weapon
(`angleGood`, reload frame, salvo left, next salvo frame, target type and
unit, muzzle position, wanted direction) and `"uv"` per unit (front, up,
right, mid and aim position). The widget cannot read an enemy unit's weapons
or resources, so those rows exist for team 0 only.

Every number below is "rows that differ / rows compared" against Recoil, for
the stand-in gadgets and for BAR's own gadgets in Lua (`--lua=all
--lua-gaia`); where one cell is given the two modes agree.

| Recording | Frames | Stream (steps) | Unit health | Projectiles | Weapons | Features | Team energy | What is left |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `wpn_s1_llt` (S1: `armllt`, BeamLaser, against a `corak`) | 700 | 0 (2,496) | 0 / 1,043 | 0 / 193 (20 beams) | 0 / 699 | 0 / 355 | 0 / 699 | nothing |
| `wpn_s2_ham` (S2: `armham`, Cannon, shells a wind generator and a radar) | 900 | 0 (2,945) | 0 / 1,900 | 0 / 387 | 0 / 899 | 0 / 542 | 0 / 899 | nothing |
| `wpn_llt_walkby` (4a) | 700 | 0 (2,521) | 0 / 954 | 0 / 217 | 0 / 699 | 0 / 444 | 0 / 699 | nothing |
| `wpn_pw_vs_ak` (4b: two `armpw` against two `corak`, FIGHT orders) | 1,000 | 0 (4,988) | 0 / 2,543 | 0 / 894 (133) | 0 / 1,998 | 0 / 1,453 | 0 / 999 | nothing |
| `wpn_ham_slope` (4c: two `armham` up a ramp at a wind generator and a radar) | 1,000 | 0 (3,867) | 0 / 2,810 | 44 / 428 | 0 / 1,998 | 0 / 851 | 0 / 999 | one flying piece of the wind generator starts 6 elmos off: the generator died while its head was still turning into the wind, and the piece is where the script had turned it (script and wind, not weapons) |
| `wpn_fight_orders` (4g: FIGHT past an enemy, return fire, hold fire) | 900 | 0 (5,276) | 0 / 3,099 | 0 / 1,596 (186) | 0 / 2,199 | 0 / 1,396 | 0 / 899 | nothing |
| `wpn_attack_ground` (4h: ground ATTACK by a Cannon, a BeamLaser and a crater-digging `armfido`, then STOP) | 800 | 0 (3,047) | 0 / 2,397 | 0 / 864 (91) | 0 / 2,397 | none | 0 / 799 | nothing (the `armfido`'s axes: 799 of 2,397 rows differed before the `GetSmoothNormal` fix, 0 now) |
| `wpn_repair_under_fire` (4i) | 900 | 0 (3,783) | 0 / 2,282 | 0 / 206 | 0 / 484 | 0 / 415 | 0 / 899 | nothing |
| `wpn_factory_killed` (4j: a lab shelled to death with a unit in it) | 1,100 | 0 (6,154) | 0 / 4,862 | 0 / 1,533 | none readable | 0 / 633 | 0 / 1,099 | nothing (the stand-in for `unit_death_animations` acts in `UnitDestroyed` now; it was 3 frames of the stream and 374 projectile rows) |
| `wpn_laser_cormando` (5: LaserCannon) | 700 | 0 (2,224) | 0 / 992 | 0 / 82 | 0 / 699 | none | 0 / 699 | nothing |
| `wpn_missile_rock` (5: `armrock` and `corstorm` at a `corgator` driving past) | 800 | 0 (3,405) | 0 / 2,397 | 0 / 403 | 0 / 1,598 | none | 0 / 799 | nothing (207 projectile rows and 356 axis rows differed before the `GetSmoothNormal` fix). Both missiles miss in both runs; two of the six are listed only natively once off the map (the widget lists what is over the map) |
| `wpn_dgun` (6: a `corcom` (COB) and an `armcom` (Lua script) each D-gun a tank by MANUALFIRE on the unit, a solar collector by MANUALFIRE on the ground, then ATTACK a wind generator with the laser) | 1,000 | Lua 0 (7,439) | Lua 0 / 5,298 | Lua 0 / 1,625 | Lua 0 / 5,994 | Lua 0 / 664 | Lua 0 / 999 | Lua: nothing; all six deaths on the same frame. One flying piece is listed only natively once it has left the map. Without Lua the `armcom` has no script (its weapons never aim), so this recording is compared in Lua mode only: the first recording of a Lua unit script's weapon call-ins |
| `wpn_dgun_cor` (6b: the `corcom` half of it alone) | 1,000 | Lua 0 (5,660); stand-in 0 up to frame 664 | 0 / 2,651 | 0 / 1,059 | 0 / 2,997 | 0 / 334 | 0 / 999 | Lua: nothing. Stand-in: everything the D-gun does is equal; from frame 665 the stream is 4 steps behind and one tree is not felled, because a tree felled by the wind generator's death explosion burns, which `gfx_tree_feller`'s stand-in does not do (listed in `command_gadgets.h`) |
| `wpn_dgun_com` (6c: a `corcom` D-guns an enemy `corcom` twice) | 800 | 0 (4,358) | own unit 0 / 799; the enemy commander's is hidden from the widget | 0 / 54 | 0 / 2,397 | none | 0 / 799 | nothing: the ball is deleted by the gadget at its first hit, stays where it is for its sparks' 11 frames and does no damage (0 for the commanders' armor class); nobody dies in either run |
| `wpn_starburst` (7: a `corhrk` and an `armmerl` drive into range of a wind generator and a solar collector 1,600 elmos off and launch; later ATTACK on the ground) | 1,600 | 0 (6,131) | 0 / 4,198 | 0 / 1,721 | 0 / 3,198 | none | 0 / 1,599 | nothing (the `armmerl` stopped 1.9 elmos off until the third pass: below). Both targets die on the same frames |

Unit positions: 0.000 in every recording. Deaths and wrecks: the same frame and id everywhere. The four
recordings added on 2026-11-23 (`wpn_dgun*`, `wpn_starburst`) were recorded
with BAR's own gadgets as every recording is; "Lua" and "stand-in" name the
native run they were compared with.

`wpn_ham_slope`'s flying piece (44 rows) is exact in Lua mode since the third
pass. The older recording `selfd_fight_accident` runs now (the runner
refused it before) but starts in the middle of a fight, with a damaged
`corck` and an `armpw` with experience, which the replay of the frames
before the scenario does not make; it differs from frame 0.

### The older recordings after this pass

All 99 recordings under `tmp/sim-oracle/traces/`, `traces-rng/` and
`traces-combat/` were run again and each comparison's numbers set beside
those of the native trace stored with it from before: 59 are closer to
Recoil, 31 the same, 1 mixed, 2 are discussed below, and 6 have no stored
native trace to compare with (`lua_makr`, `lua_mex_denier`, `lus_armcom`,
`lus_small`, `selfd_basic_r2`, `selfd_fight_accident`). None lost anything
it had.

- Closer (59): unit speeds that were up to 3e-6 off are equal as printed (35
  recordings have that as their largest change), final positions that were
  1e-4 off are within 5e-7 (`backlog_walk`, `build_assist`,
  `collide_enemy`, `collide_headon`, `exit_only`, `move_basic`,
  `script_mix`, `yard_walk`, `facing_lab`), headings one or two units off are
  equal (`guard_builder`, `move_slope`, `path_forest_*`, `queue_repeat`,
  `script_walk`), and the build-frame rows of the unit a vehicle plant or a
  repeating lab is building, which differed on 280 to 1,257 frames
  (`fac_corvp`, `fac_vehicle`, `facing_vp`, `fac_repeat`), are equal.
  `selfd_basic`: a flying piece's 52 differing rows are gone; `selfd_units`:
  wind equal.
- Mixed (1): `collide_crowd`, six units pushing through each other. Its
  largest position error went from 4.9e-4 to 2.2e-4; one unit is closer, two
  are further (6e-5 to 2.2e-4, and 5e-7 to 7e-5).
- `selfd_wrecks`: the stream now leaves Recoil's at frame 394, not 252, and
  no projectile is in one run only (five were); the wind after the stream
  has left is further off (1.4 to 3.4), which is what the classifier flagged.
  `selfd_com` left Recoil's stream at frame 166 before and does now; only
  the wind after that moved (13.03 to 13.15).

### The recordings after the D-gun and starburst pass (2026-11-23)

All 110 older recordings (`traces/`, `traces-rng/`, `traces-combat/` and
the eleven of `traces-weapons/`) were run with the last commit's runner and
with this code, with the stand-ins and with `--lua=all --lua-gaia`, and
compared with the same `compare_traces.py`; per recording the stream
frames, every "rows differ" count, the worst position, heading and speed
difference, units created and removed, routes and feature frames were set
side by side.

| Native run | Closer | The same | Further |
| --- | --- | --- | --- |
| stand-ins | 10 | 100 | 0 |
| Lua | 6 | 104 | 0 |

Closer in both: `wpn_attack_ground` (axis rows 799 to 0), `wpn_missile_rock`
(projectile rows 207 to 0, axis rows 356 to 0), `queue_patrol` (worst
position 0.142 to 0.000 elmos, heading 1 unit to 0), `path_forest_spread`
(0.006 to 0.000, heading 2 to 0), `path_long_detour` (heading 1 to 0),
`end_player_selfd` (seven projectiles that were in one run only are in
both). Closer with the stand-ins only: `wpn_factory_killed` (stream 3
frames to 0, projectile rows 374 to 0), `wpn_llt_walkby` (worst speed
difference 2.7 to 0), `selfd_basic_r2` and `selfd_fight_accident` (axis
rows 2,501 to 2,499). The comparison prints positions to a thousandth of an
elmo, so "0.000" is "under 0.0005".

### Weapons, third pass: stockpiles to torpedoes (2026-11-23)

| File | What it is |
| --- | --- |
| `core/src/weapon_stockpile.cpp` | `CWeapon::UpdateStockpile`, `CMD_STOCKPILE` (100: SHIFT x5, CONTROL x20, right mouse takes off; a state order, never queued), `Spring.Get/SetUnitStockpile`, `GetProjectileTarget`. BAR's `unit_stockpile_limit` and `unit_stockpile_script`: `BarFrameGadgets` (`game_ext`). |
| `core/src/intercept_handler.cpp` | `CInterceptHandler`, `CWeapon::UpdateInterceptTarget`, `CWeaponProjectile::UpdateInterception`. Hitscan interceptors are not in (no BAR weapon is one). |
| `core/src/weapon_lightning.cpp`, `weapon_flame.cpp`, `weapon_torpedo.cpp` | `CLightningCannon` / `CLightningProjectile` (only its draws are synced), `CFlameThrower` / `CFlameProjectile`, `CTorpedoLauncher` / `CTorpedoProjectile`; `CWeaponProjectile::UpdateGroundBounce` (all classes). |
| `core/src/weapon_shield.cpp`, `game_ext/src/command_shield_power.inc` | `CPlasmaRepulser`, `CheckShieldCollisions`, `TraceRayShields`, the quad field's repulser lists. Not in: shields that bounce projectiles or reflect beams (no BAR definition without the "bounce" mod options). The starting power is not in the Lua export; it comes from the unit files (`compare shields`). |
| `core/src/weapon_missile.cpp` | `CMissileLauncher::HaveFreeLineOfFire` along the pursuit curve (it was the straight line). |
| `core/src/weapon_base.cpp` | decloak on fire (`SensorDef::decloakOnFire`, `ScriptDecloak`). |
| `core/src/feature_damage.cpp` | `CFeature::StartFire` (the draw, the burning time, the end), a wreck's smoke time. |

What the recordings taught, beyond the weapons:

- `MoveDef::TestMoveSquareRange` tests terrain under the whole footprint, not
  its centre (`PathFinder::SquareOpen`): a vehicle's goal beside a slope is
  "not open" and gets its footprint radius. That was `wpn_starburst`'s
  `armmerl`, which is exact now.
- The ground move system's single-threaded passes (`UpdatePreCollisions`
  with the skids, `Update`, the heading events) run over an entt storage,
  which iterates from the newest to the oldest entity and fills a removed
  entity's place with the last (`Sim::groundMoveOrder_`; MoveCtrl removes and
  appends). Found with `wpn_impulse`: two skidding bots collide in that order.
- A ship's turn acceleration factor is `mix(0.333f, 0.033f, true)`, one step
  in the last place off 0.033.
- A wreck smokes 300 frames (`FeatureDef::smokeTime`) and stays in the
  feature update queue for it, so it follows ground that sinks or rises
  under it frame by frame.
- The engine's Lua prints nine decimals, so definition values under 2^-7 come
  out of the export coarser than a float: `sprayAngle`, `accuracy`,
  `movingAccuracy`, `turnRate` and `wobble` are made again from the whole
  number the engine made them from (`weapon_defs.cpp`, `ExactSine`,
  `ExactTurnRate`).
- `Spring.CallCOBScript` passes a boolean as 0 or 1 (it was 0 always).
- COB's `set ACTIVATION` switches the unit (a solar collector that is hit
  closes and stops making energy).
- A submarine is blocked only by what is wholly under water, what floats only
  by the rest (`PathFinder::BlockCount(MoveDef)`); structures only, whether a
  structure is under water is worked out from half its height.
- `CSolidObject::IsUnderWater` is `midPos.y + radius < 0` (`Unit::underWater`),
  not the height.

Lua host, new: `SetUnitTarget`, `SetUnitVelocity`, `AddUnitDamage`,
`SpawnProjectile` (Cannon, BeamLaser, Lightning and Flame definitions; others
are counted as a gap), `GetUnitStockpile`, `SetUnitStockpile`,
`GetProjectileTarget`, `GetProjectileIsIntercepted`, `GetProjectileType`,
`GetProjectileTimeToLive`, `GetProjectilesInSphere`, `GetUnitShieldState`,
`SetUnitShieldState`, `SetUnitShieldRechargeDelay`,
`GetUnitCollisionVolumeData`, `Get/SetFeatureVelocity`, `SetFeaturePhysics`;
call-ins `StockpileChanged`, `AllowWeaponInterceptTarget`, `ShieldPreDamaged`,
`UnitEnteredAir` / `LeftAir` / `EnteredWater` / `LeftWater` /
`EnteredUnderwater` / `LeftUnderwater`.

Oracle and runner: orders `"stockpile"` and `"loadmissiles"` (BAR's cheat:
every stockpile to max(5, queued)); rows `"us"` (stockpiles) and `"sh"` /
`"shs"` (shields), and their values at scenario frame 0 are carried into
`native_scenario.json`.

Recordings, compared in Lua mode (`--lua=all --lua-gaia`); "0" everywhere
means stream, unit health, projectiles, weapons, features, directions and team
0's resources, every row:

| Recording | Frames | Result |
| --- | --- | --- |
| `wpn_starburst` | 1,600 | 0 (it was the one open recording) |
| `wpn_nuke` (`armsilo`: stockpile orders, loadmissiles, two launches into a base; ten deaths) | 1,700 | 0; the `cordrag`'s health is hidden from the widget |
| `wpn_antinuke` (`armamd` intercepts one nuke, lets one aimed elsewhere pass: `unit_interceptors`) | 1,900 | 0 |
| `wpn_juno_emp` (`armjuno`, `armemp`, an `armmercury` stockpiling on its own) | 1,800 | 0 |
| `wpn_lightning` (`armzeus`, chain lightning) | 1,000 | 0 |
| `wpn_flame` (`corpyro`) | 1,100 | 0 |
| `wpn_paralyze` (two `armspid`, a driving `corgator`, a firing `corllt`) | 1,500 | 0 |
| `wpn_impulse` (`corlevlr`, `armmav`; thrown units) | 1,100 | 0 |
| `wpn_shield` (`armgate` under plasma, rockets, lightning and a commander's D-gun) | 1,800 | 0, shield power included; the enemy commander's health is hidden from the widget |
| `wpn_tanks_fight` (a tank column on FIGHT) | 1,400 | 0 |
| `wpn_torpedo` (`armtl`, `armsub`, a `corsub` under way, a `cortide`) | 1,200 | 0 |
| `wpn_missile_curve` (`armjanus`, `corban` over their own units) | 1,000 | 0 |
| `wpn_depthcharge` (`armdl` at a `corsub`; the charges bounce) | 1,000 | 0 |

Without Lua the gadget stand-ins do not cover these: of the new recordings
only `wpn_tanks_fight`, and `wpn_torpedo` / `wpn_depthcharge` / `wpn_shield`
but for wrecks, follow the stream to the end (trees set alight by
explosions, chain lightning, `unit_juno_damage`,
`unit_collision_damage_behavior`'s velocity cap, `unit_interceptors` and the
sinking wrecks are gadgets). Fire is supported in Lua mode only.

The 114 older recordings against the previous commit's runner: stand-ins 2
closer (`selfd_com`, `selfd_wrecks`: a solar collector's energy rows), Lua 4
closer (those, `wpn_ham_slope` now exact, `wpn_starburst`); none further.
(`ai_simple_duel` is compared further than before, since aircraft are no
longer cut off: it is equal to frame 4,921 where it was compared to 2,455.)

Not done: `SpawnProjectile` for the remaining classes (done since: "Closing the differences"), Melee (BAR's Melee weapons are range dummies on
mines and crawling bombs; those go off as kamikaze units, which the sim does
not do), `sweepFire` (no BAR weapon has it), `CMD_TRAJECTORY` (no BAR unit
offers it), flares, shields that bounce.

Tests: `TestWeapons3` in `tests/test_core.cpp`. Mutations on this pass's code:
46 changes, 35 caught. The eleven that pass: the missile's leftover progress
after one is finished, a stockpile weapon aiming without a missile, the
interceptor masks and `interceptSolo` in `UpdateInterceptTarget` (`TestTarget`
refuses the same), the interceptor exploding itself, an interceptor keeping a
target that is gone, the torpedo's turn rate and its aim point while it
homes; and three the recordings catch: the newest-first move order
(`wpn_impulse`), the smoking wreck (`wpn_lightning`), `set ACTIVATION`
(`wpn_shield`). The seventeen older uncaught mutations listed below are as
they were.

For the client (additive): `ProjectileType` gained `Lightning` (7: `pos` =
start, `targetPos` = end, lives `beamTTL` frames), `Flame` (8: `pos`,
`radius` grows, `curTime` 0 to 1 over its life) and `Torpedo` (9). `Projectile`
gained `targeted`, `interceptTargetId`, `spread`, `physLife`, `nextBubble`,
`bounced`, `bounceHitPos`, `bounceSpeed`, `bounceFraction`. Combat events
gained `StockpileChanged` (`a` unit, `b` weapon from 0, `c` ready now, `f`
ready before, `g` queued), `ShieldHit` (`a` the shield's unit, `b` weapon,
`c` projectile, `weaponDef` the projectile's, `pos` on the sphere, `f` power
left) and `ProjectileIntercepted` (`a` the intercepted, `b` the interceptor,
`c` its owner or -1, `weaponDef` the intercepted one's, `pos`). Lightning
also sends `WeaponFired` and `BeamFired`. The numeric values of
`CombatEvent::Type` after `ScriptSfx` are new. `Sim::GetUnitStockpile`,
`GetUnitShieldState`, and `CMD_STOCKPILE` through `GiveOrder`; for a match
without Lua enable `unit_stockpile_limit` in `BarFrameGadgets`.

### Weapons: what is not ported

A weapon of a class that does not fire runs everything up to the shot
(target, aim, reload, salvo, the salvo's `NextVector`, `FireWeapon` / `Shot`
in the script) and then fires nothing; `Weapon::unportedSalvos` counts, and
its unit's stream position leaves Recoil's at the first shot.

- **AircraftBomb**: ported, bombs and torpedoes ("Aircraft").
- **Melee** is ported (it damages its target directly) but no recording uses
  it.
- `EmgCannon` and `Rifle` (no BAR weapon is one), `sweepFire` (none has it),
  first-person control, shields that bounce projectiles or reflect beams,
  flares.
- **Lua host**: `Get/SetUnitWeaponDamages` (the weapons read their damages
  from the definition) and the fire tests (`GetUnitWeaponCanFire`,
  `TryTarget`, `TestTarget`, `TestRange`, `HaveFreeLineOfFire`) are still
  stubs; `SpawnProjectile` knows four weapon classes (all that BAR uses since "Closing the differences").

### Weapons: tests

`tests/test_core.cpp`, `TestWeapons` (a beam's salvo, reload and energy; fire
state, STOP, no energy, range, an ally in the line; `TraceRay`; a Cannon's
ATTACK walk, kill, ground attack, crater; the order an idle unit gives
itself, hold position and hold fire; a burst; a LaserCannon; homing with a
fast and a slow turn rate; an unported class; the two gadgets; weapon state
by key; the carried mid position; the salvo's error; a shell's time to live;
braking arithmetic; the state hash).

`TestDGun` (added 2026-11-23): the D-gun alone (no target of its own, one
salvo per MANUALFIRE, 500 energy, the ball's radius, speed and sparks, two
walls killed in a row, the end at range and when the sparks are out, even
steps under the ground), MANUALFIRE on the ground, refused for a unit that
cannot and outside the map, no shot without the energy; the gadget's
stand-in against the engine alone (grounding, an explosion every frame, the
frame to be gone by, the commander and decoy rules); what Lua may do to a
projectile; `forceAim`; a StarburstLauncher's launch, climb, turn, lock,
hit, and homing against a target that walks away; a ridge between a beam
weapon and its target; `GetSmoothNormal`'s arithmetic against both ways of
scaling; and, in the gadget tests, the death animation holding a unit from
the moment it dies.

Mutation checks on that code (one change at a time in a scratch copy, the
tests rebuilt and run, new failing checks counted against the unchanged
tree's): D-gun, MANUALFIRE, the stand-ins and the fixes: 36 changes, 28
caught, and a 29th after the test was tightened (the grounded ball's
speed). The seven that pass: the fire direction without its spray draw (no
test counts the draws of a D-gun shot; the recordings do); `ExecuteAttack`
and `ExecuteObjectAttack` each not marking a unit target as manual fire
(each covers for the other) and MANUALFIRE trying every weapon
(`TestTarget` refuses the others anyway); MANUALFIRE's own in-map check
(ATTACK's catches the same order); the commander rule for any attacker (the
fixture has no second D-gun carrier); the sparks left out of the state hash.
StarburstLauncher: 14 changes, 11 caught; the three that pass: the top
speed's cap during the climb (the fixture's missile does not reach it in
its 14 frames up), the aim error added to a tracked target (the fixture's
weapon has no spray), the missile's state left out of the hash.
Of the eight below, one is now caught: the ground part of the line-of-fire
test (the ridge). The other seven stand as described.

Mutation checks (`run_mut.py` in a scratch copy: one change to the source
at a time, the tests rebuilt and run): 37 changes, 29 caught. The eight that
pass, with what would catch them: `AimWeapon`'s answer ignored and the
order of a COB call's reports (the test fixture has no unit scripts; the
first was not run against the recordings, the second is what kept
`wpn_laser_cormando` from firing before it was fixed); `BlockShot`'s
target argument (no test and no recorded unit has a `BlockShot`); the
ground part of the line-of-fire test (the fixture's units have no
pieces and aim from their feet, on the ground, where that test is
degenerate; no recording has ground between a beam and its target); the
half-gravity term of a Cannon's trajectory check (no test or recording has
an ally under an arc); the `fireStarter` draw (no features in the fixture;
whether a recording has a projectile meet a feature was not checked); a
feature's axes after it sinks (`wpn_s2_ham`, `wpn_ham_slope`); the hold-fire line of
`GenerateAttackCmd` (its caller checks too).

### For the client

- `sim.Projectiles()`: `Projectile::weaponDef` is the engine's weapon def id
  (what `WeaponDefs` is keyed by), -1 for a flying piece. `type` is one of
  `Piece`, `Explosive` (a Cannon's shell), `BeamLaser` (a beam's row: `pos` =
  start, `targetPos` = end, lives `beamTTL` frames, does not move), `Laser`
  (a bolt: `pos`, `dir`, `curLength`), `Missile`. Also `weaponNum`, `ttl`,
  `startPos`, `targetPos`, `targetUnitId`, `ownerId`.
- `sim.TakeCombatEvents()`, new: `WeaponFired` (`a` = owner unit, `b` =
  weapon number from 0, `c` = target unit or -1, `weaponDef` = engine id,
  `pos` = muzzle, `dir` = fire direction, `target` = where it aims), one per
  projectile or beam frame; `BeamFired` (`a` = owner, `b` = projectile id,
  `c` = hit unit or -1, `g` = hit feature or -1, `weaponDef`, `pos` = start,
  `target` = end, `dir`, `f` = length). `CombatEvent` gained `Vec3 target`.
- New on 2026-11-23 (additive; nothing above changed): `ProjectileType`
  gained `FireBall` (5: a D-gun's ball; `pos`, `speed`, `radius` = 10,
  `numSparks`; with BAR's gadget it runs along the ground one elmo under it
  and an `Explosion` event with its weapon def follows it every frame) and
  `Starburst` (6: a vertical-launch missile; `pos`, `dir`, `speed`,
  `uptime` > 0 while it climbs, `turnToTarget` while it turns, `targetPos`,
  `ttl`). `Projectile` gained `numSparks`, `sparkTtl[12]`, `aimError`,
  `tracking`, `maxGoodDif`, `distanceToTravel`, `uptime`, `turnToTarget`.
  No new event types: a D-gun shot and a starburst launch are `WeaponFired`
  (for a starburst `dir` is the launch direction, straight up).
  `CMD_MANUALFIRE` (105) takes ATTACK's parameters (a unit id, or x, y, z);
  it is refused unless the unit's `CombatUnitDef::canManualFire`. For a BAR
  match switch the D-gun gadget's stand-in on with
  `BarFrameGadgets::Enable("unit_dgun_behaviour")` (it steps aside when Lua runs the
  gadget); without it or Lua a D-gun is the bare engine fireball.
  `Sim::Listener::GameFramePost` is called at the end of every frame.
- Orders: `CMD_ATTACK` with one parameter (a unit id) or three (a ground
  position), `Sim::UnitAttackUnit` / `UnitAttackGround` /
  `UnitDropCurrentAttackTarget` for a script.

## Line of sight and radar (2026-11-23)

Each ally team sees what its units see. Recoil's `CLosMap`, `SLosInstance`,
`ILosType` and `CLosHandler`, `CUnit`'s `losStatus` and cloak state, and the
Lua calls and call-ins around them are ported operation for operation and
checked against recordings made with the fog of war on.

**Off by default.** A Sim on which nobody calls `EnableLos` is the Sim as it
was: every unit is in sight of everyone (`UnitLosStatus` answers all four
bits), nothing is computed, hashed or called, the Lua names below stay the
uncounted-for functions they were. Every recording made before this section
keeps running that way, and that is also what Recoil did in them: the oracle
widget sent `/globallos` (all ally teams see everything) whenever a scenario
had units of two teams, and the single-team ones have no enemy to see. With
line of sight on and global LOS set for every ally team the native rows are
the same as with it off (checked on nine recordings, see below).

| File | What it is |
| --- | --- |
| `barsim/los_handler.h` | `SensorDef` (a definition's sensor and cloak values), `LosConfig` (the mod rules), `SLosInstance`, `CLosMap`, `ILosType`, `UnitLosState` (CUnit's sensor radii, `losStatus` per ally team, cloak flags), `LosEvent`, `LosHandler`. |
| `core/src/los_map.cpp` | `CLosMap`: `AddCircle` (air LOS, sonar, jammers, seismic), `PrepareRaycast` / `LosAdd` / `UnsafeLosAdd` / `SafeLosAdd` / `CastLos` (LOS and radar against the terrain), `CLosTableHelper`'s rays (`GetRay`, `GetCircleSurface`, `AddMissing`), and `CReadMap::UpdateMipHeightmaps`. |
| `core/src/los_handler.cpp` | `ILosType`: `UpdateUnit`, `RemoveUnit`, `RefInstance` / `UnrefInstance`, the update queue and its `NEW` / `REACTIVATE` / `RECALC` / `REMOVE` states, `Update`, `UpdateHeightMapSynced`, the instance cache. |
| `core/src/unit_los.cpp` | `CUnit`'s sensor parameters, `ChangeLos`, `UpdateLosStatus` / `CalcLosStatus` / `SetLosStatus`, `GetErrorVector`, `DoSeismicPing`'s events; `CUnitHandler::UpdateUnitLosStates`; `CLosHandler::Init`, `Update`, `InLos` / `InAirLos` / `InRadar` / `InJammer` for positions and units, the radar error sizes; what `LuaSyncedCtrl` sets; the state hash; the client's grid. |
| `core/src/cloak.cpp` | `CUnit::SlowUpdateCloak`, `GetNewCloakState`, `ScriptDecloak`, `SetUnitCloak`. |
| `lua/src/api_los.cpp` | The `Spring.*` calls and call-ins below. |
| `oracle/export_sensor_defs.py` | Writes `data.nosync/sensor_defs.json` from `lua/lua_unitdefs.json` and the mod rules (no engine run). |
| `tools/barsim_run_los.h`, `compare los` | The runner's `"los"` key and trace rows; their comparison. |

```cpp
LosConfig config;                       // BAR: mip levels 3 / 4 / 3, see sensor_defs.json "modRules"
config.numAllyTeams = 2;                // 0 .. n-1, Gaia's included (one that appears later is added)
sim.LoadSensorDefsJsonText(text, error);
sim.EnableLos(config);                  // before the units, or later: they are picked up
sim.UnitLosStatus(unit, allyTeam);      // LOS_INLOS | LOS_INRADAR | LOS_PREVLOS | LOS_CONTRADAR (+ Lua's masks << 4)
sim.UnitVisibleTo(allyTeam, unit, LOS_INLOS | LOS_INRADAR);
sim.IsPosInLos(pos, allyTeam);          // IsPosInAirLos, IsPosInRadar, IsPosInJammer; IsUnitInLos, ...
sim.UnitErrorVector(unit, allyTeam);    // CUnit::GetErrorVector
sim.SetGlobalLos(allyTeam, true);
```

**What is ported.**

- *The maps.* Seven per ally team: LOS and radar are ray cast against the
  terrain (the mip level of the center heightmap that matches the map's
  resolution, heights below water count as 0, a 5-elmo bonus per ray step),
  air LOS, sonar, jammer, seismic and sonar jammer are filled circles. A
  unit's emit height is its midpoint plus the definition's `losHeight` or
  `radarHeight`, kept in buckets of `4 << mipLevel` elmos; an emitter at or
  below the ground of its square sees nothing. Units with the same square,
  radius, height and ally team share one instance; unused ray-cast instances
  are cached (4,096) and reused.
- *The schedule* (`USE_STAGGERED_UPDATES` is 0 in this engine: nothing is
  staggered). Every frame `CUnitHandler::UpdateUnitLosStates` recomputes
  every unit's `losStatus` for every ally team after the movement update and
  before the slow updates, from the maps as the previous frame left them;
  `CLosHandler::Update` runs after the wind and before the teams and moves
  each unit's instances to where it is now. So a unit created in frame *f*
  sees from the end of *f* and is known to see from *f + 1*. A dead unit's
  instances are let go 45 frames after its death, a unit turned back into a
  build frame loses them at once, one under construction or (for everything
  but LOS and air LOS) switched off or stunned has none. After a terrain
  change (`CBasicMapDamage::RecalcArea`) the mip levels follow at once,
  cached instances over the rectangle are dropped and used ones are redone
  60 frames later.
- *Unit state.* `losStatus` with `LOS_PREVLOS` and `LOS_CONTRADAR` memory and
  Lua's masks; cloak (hidden from LOS even under global LOS, still on
  radar), stealth, sonar stealth, units in water (sonar, and
  `requireSonarUnderWater`), jammers (BAR: `separateJammers`, each ally team
  jams its own units), `alwaysVisible`, the radar error
  (`GetErrorVector`: none in sight, allied or for a ghosted building seen
  before; the ally team's radar error size on radar; twice the base size
  otherwise), halved per switched-on targeting facility
  (`isTargetingUpgrade`). `UpdatePosErrorParams`' draws were in already.
- *Events* through `Sim::Listener`, in Recoil's order and with its state at
  the time of the call: `UnitEnteredLos`, `UnitLeftLos`, `UnitEnteredRadar`,
  `UnitLeftRadar`, `UnitCloaked`, `UnitDecloaked`, `UnitSeismicPing`; and
  the questions `AllowUnitCloak(unit, nearest enemy within the decloak
  distance)` and `AllowUnitDecloak`. The same events queue up in
  `TakeLosEvents()`.
- *Cloak is the game's.* The engine keeps `wantCloak` and `isCloaked`; a
  cloaked unit's energy and "an enemy is too close" are BAR's `unit_cloak`
  gadget answering `AllowUnitCloak` on each slow update. Without a listener
  every cloak is allowed, as in Recoil without a gadget.

**Who asks.** One function, `Sim::UnitLosStatus(unit, allyTeam)`:

- the weapons code's hook `Sim::WeaponLosStatus` now returns it, and
  `UnitErrorPos` adds `UnitErrorVector` (two lines in
  `weapon_targeting.cpp`): `WeaponTestTarget`, `GenerateWeaponTargets`, the
  lead position, `SkipParalyzeTarget`, `GetClosestValidTarget`;
- `UpdateTargetLostTimer` (a mobile target off the radar is lost after the
  timer runs out), `FindReclaimTarget` (enemy units it does not see are not
  reclaimed), `TestBuildSquare` (a unit the builder's ally team does not see
  does not block a build order) in `builder_cai.cpp` and
  `build_placement.cpp`;
- `SlowUpdateCloak` in the slow update, `ScriptDecloak` for a unit under
  construction.
- Not connected: `CWeapon::Fire`'s decloak (`weapon_base.cpp` is being
  worked on by the weapons port; the line is `if
  (SensorDefOf(*u.def).decloakOnFire) ScriptDecloak(u, target unit id or -1,
  weapon number);` before the projectiles are made), the four
  `ScriptDecloak` calls of `CBuilder` (build, terraform help, repair,
  reclaim), `CMD_CLOAK` as an order, `kamikazeUseLOS`, features
  (`featureVisibility` is 3 in BAR: all always visible).

**Lua** (registered when the Sim has line of sight on; a LuaRules gadget has
full read access: without an ally team argument a query answers yes).
Read: `GetUnitLosState` (table or raw), `IsUnitInLos`, `IsUnitInAirLos`,
`IsUnitInRadar`, `IsUnitInJammer`, `GetPositionLosState`, `IsPosInLos`,
`IsPosInAirLos`, `IsPosInRadar`, `GetUnitSensorRadius`, `GetUnitIsCloaked`,
`GetUnitSeismicSignature`, `GetUnitLeavesGhost`, `GetUnitPosErrorParams`,
`GetRadarErrorParams`. Control: `SetUnitLosMask`, `SetUnitLosState`,
`SetUnitSensorRadius`, `SetUnitCloak`, `SetUnitStealth`,
`SetUnitSonarStealth`, `SetUnitSeismicSignature`, `SetUnitAlwaysVisible`,
`SetUnitLeavesGhost`, `SetGlobalLos`, `SetUnitPosErrorParams`,
`SetRadarErrorParams`, `AddUnitSeismicPing`. Call-ins: the seven events and
`AllowUnitCloak` / `AllowUnitDecloak`. BAR's gadgets that use them:
`unit_cloak` (`AllowUnitCloak`, `AllowUnitDecloak`, `SetUnitCloak`),
`unit_prevent_cloaked_unit_reclaim`, `unit_stealthy_passengers`,
`unit_minesweeper_detection` (`SetUnitLosMask` / `SetUnitLosState`),
`unit_nanoradarpos` (`SetUnitPosErrorParams`), `unit_seismic_ping`,
`unit_attributes` and `unit_objectify` (`SetUnitSensorRadius`,
`SetUnitStealth`), `unit_target_on_the_move` (`GetUnitLosState`),
`pve_supply_drops` and the scavenger and raptor spawners
(`SetUnitAlwaysVisible`), `game_end` and `game_fogofwar_remover`
(`SetGlobalLos`), `game_territorial_domination`
(`GetPositionLosState`), the AI loader (the four enter / leave call-ins).
Not implemented: `IsUnitVisible` and the other unsynced reads,
`SetFeatureAlwaysVisible`, rules-param visibility levels (every param is
readable).

### Line-of-sight recordings

`"los": true` or `{"grid": [x0, z0, x1, z1, step]}` in a scenario keeps the
fog of war in the recorded match (no `/globallos`) and adds rows to both
traces: `"lu"` per scenario unit (cloaked, position error vector, the raw
`losStatus` of every ally team), `"lr"` (radar error size per ally team),
`"lg"` (a grid of map points per ally team: LOS, air LOS, radar, jammed, from
`Spring.GetPositionLosState` and `IsPosInAirLos`), `"le"` (the call-ins).
Record with `"spectate": true`: a spectator reads every ally team's view.

```bash
python3 sim/oracle/export_sensor_defs.py
python3 sim/oracle/run_oracle.py trace sim/scenarios/los_radar.json --out tmp/sim-oracle/traces-los/los_radar
sim/build.nosync/barsim_run tmp/sim-oracle/traces-los/los_radar/native_scenario.json tmp/sim-oracle/traces-los/los_radar/native_trace.jsonl
"$compare" los tmp/sim-oracle/traces-los/los_radar/native_trace.jsonl tmp/sim-oracle/traces-los/los_radar/oracle_trace.jsonl
```

Results (Recoil 2026.06.08, BAR test-30013, Angel Crossing 1.4; ally teams
0 to 3: the spectator's, the two sides, Gaia; stand-in gadgets, no Lua).
"Differ / compared".

| Recording | What happens | `losStatus` (unit x ally team x frame) | Grid points | Position error, cloak, radar error size | Call-ins | Stream |
| --- | --- | --- | --- | --- | --- | --- |
| `los_ridge`, 1,000 frames | Team 2 stands on a plateau behind a cliff's rim; team 1's `armpw` walks up the ramp onto it and back down, its `armflea` drives along the low ground. Each side sees the other on the frames the terrain lets it (316, 318, 363), loses it (615, 636, 637) and remembers (`LOS_PREVLOS`) | 0 / 23,976 | 0 / 8,827,164 | 0 / 5,994 each | 12 of 12 on the same frames | 0 of 1,000 frames off |
| `los_radar`, 900 frames | An `armrad`; a `corfav` drives in from outside its reach: radar contact (frame 107), lost inside a `corjamt`'s cover (183), back (311), in sight (385), radar only with `LOS_CONTRADAR` (502), jammed again with only `LOS_PREVLOS` left (578), radar without `LOS_CONTRADAR` (717), gone (782). A stealthy `cornecro` is first known when seen (348). An `armtarg` switched off and on: radar error size 48, 96, 48. An `armsd` hears 15 seismic pings | 0 / 32,364 | 0 / 7,943,564 | 0 / 8,091 each; radar error size 0 / 3,596 | 29 of 29 on the same frames | 0 of 900 |

Call-ins are compared by frame, kind and unit: BAR's widget handler does not
hand a widget the ally team. A first version of `los_ridge` had a `corak`
walk past a laser tower on the plateau; its position left Recoil's by up to
4.8 elmos with or without line of sight (units sliding along a structure,
"not yet compared" in slice 1), and the grid differed on six frames around
the moments it crossed into another LOS square. The route was changed.

What the recordings and the source reading taught:

1. Nothing is staggered and nothing is deferred except the two delays above;
   the update is every unit, every type, every frame.
2. BAR's widget handler passes LOS call-ins on without their ally team.
3. Recoil's Lua prints `%.9g` with eight digits: the widget's position error
   vector is compared to 2e-7 of its value.
4. A spectator match has four ally teams; the runner takes them from the
   widget's `"la"` row.
5. Two of fifty source mutations are equivalent, found by running them: the
   first comparison in `CastLos` (the second branch decides the same), and
   the second octant of `GetCircleSurface` (`AddMissing` adds the same rays;
   both recordings stay exact without it).

### The older recordings

All 198 comparisons of the last gate (`tmp/sim-oracle/lua4/final2`: 83 + 83
under `traces/`, 10 + 10 under `traces-rng/`, 6 + 6 under `traces-combat/`,
Lua off and all gadgets) were run again with line of sight off, which is how
they were recorded (see the top of this section): 183 comparison texts are
identical to the gate's, 6 are closer to Recoil (`path_forest_spread` and
`queue_patrol` in both modes, `selfd_basic_r2`, `selfd_fight_accident`), 9
differ in text with the same counts, none is further off. The 15 that
changed are the same with the line-of-sight calls taken out of the tree
again (a control build: the changes are the weapons work that landed in the
tree after that gate, not this section).

With line of sight on and global LOS for every ally team, every row but the
state hash is identical to the run without it in `wpn_pw_vs_ak`,
`wpn_fight_orders`, `wpn_s1_llt`, `wpn_missile_rock`, `wpn_attack_ground`,
`selfd_units`, `collide_enemy`, `eco_enemy` and `fac_rally_orders`.

### Line of sight: what is not done

- **With BAR's gadgets in Lua**: not compared. The two recordings are
  spectator matches, and the runner's replay of BAR's own start does not
  reproduce a spectator match (three teams; `eco_enemy` has the same
  `BARSIM_REAL_START` mismatch in the last gate). A recording as a player
  needs the widget to cope with enemy units it cannot read. Until then the
  Lua calls and call-ins above are ported from the source and run without
  errors in both recordings (210 gadgets, 0 errors), not checked row by row.
- **Cloak** against Recoil: not recorded (scenario d). It is BAR's
  `unit_cloak` gadget that takes the energy and decloaks near enemies, so it
  needs the Lua comparison above. Unit tests cover the engine's half.
- **Terrain change** against Recoil (scenario h), **sonar and units under
  water** (g): not recorded. (Aircraft now use `useAirLos`, "Aircraft".) `IsUnderWater` is computed from the unit's position, Recoil reads
  the bit of the unit's last physical-state update.
- `decloakRequiresLineOfSight` (BAR: off), unit transfers between teams
  (`UnitTaken`), transports (`UnitLoaded`), `losMul` / `airLosMul` (this
  engine version has none), the fog-of-war mod option
  (`game_fogofwar_remover` calls `SetGlobalLos`, which is in).
- Recoil files instances under a hash in an unordered map; the order in
  which that map is walked after a terrain change decides only the order in
  which instances are redone, not the maps. With more than 4,096 cached
  instances the eviction order after such a change could differ.
- Ally teams are their own allies only (`AlliedAllyTeams`), as elsewhere in
  the sim.

### Line of sight: tests and cost

`tests/test_core.cpp`, `TestLineOfSight`: the ray cast against a wall and
inside a walled yard, the circle, shared and cached instances, an emitter
below the ground, sight redone 60 frames after the terrain changed and gone
45 frames after a death, the mip levels' partial update; a Sim without
`EnableLos` (same hash as before, everything seen); sight on flat ground on
Recoil's frames with its events, `LOS_PREVLOS`, the error vector with and
without a ghost, the state hash; a ridge hiding from LOS and radar but not
from air LOS, and a tall emitter seeing over it; radar, jammer on and off,
stealth, the targeting facility, masks, sensor radii, global LOS, cloak with
and without a listener's `AllowUnitCloak`, decloak, seismic pings; a builder
levelling ground; the client's grid.

Mutation checks (a scratch copy, one change at a time, tests rebuilt and
run): 50 changes, 47 caught. The three that pass: the two equivalent ones
above, and dropping the "global LOS: do not update sight instances" early
exit of `ILosType::UpdateUnit`, which changes maps nobody can read while
global LOS is on (it would show after global LOS is switched off again,
which no test or recording does).

Cost: 500 units, all moving, each with a commander's sensors (LOS 600, air
LOS 900, radar 700) on a 1,024-square map with terraces: 0.61 ms per frame
with line of sight, 0.48 ms without (Apple Silicon, one thread, the library
as `run-tests.sh` builds it). Recoil spreads the seven types over threads;
the work per frame is the same.

### For the client (line of sight)

Done (2026-11-23), as listed below: the binding's `enable_los`,
`known_units`, `ghosts`, `los_grid_*`, `take_los_events` and the `ally_team`
arguments of `projectiles`, `take_changed_height_tiles` and
`test_build_square`; the adapter's `los` option and `fog_received`;
`NativeMatchOptionsV1`'s `los` (on in a real start, off in the sandbox and
where a test asks); `godot/bridge/client/command_fog_view_v1.gd` (fog, blips,
ghosts, own cloak). `native_fog_real_test.gd` checks everything the adapter
sends against the sim every frame, the client, and a match won in the fog;
`native_match_start_real_test.gd` and `native_battle_real_test.gd` compare the
state hash with the runner's, with line of sight on and off. Not told to the
client: an enemy's orders and states, who a hidden shooter is, ground changed
out of sight until it is seen. BAR has no separate "explored" shade, so neither
has the client. `sim/godot/barsim_native_rigs.cpp` and
`command_native_rigs_v1.gd` write piece poses straight onto the model nodes
(`native_unit_load_bench.gd` measures frame time with many units). What the
binding had to do, with `allyTeam` the local player's:

1. **Switch it on** when the session is made, before the units: read
   `sim/data.nosync/sensor_defs.json`, `sim.LoadSensorDefsJsonText(text,
   error)`, fill a `LosConfig` from its `"modRules"` (`losMipLevel`,
   `airMipLevel`, `radarMipLevel`, `requireSonarUnderWater`,
   `alwaysVisibleOverridesCloaked`, `decloakRequiresLineOfSight`,
   `separateJammers`) and `numAllyTeams` (highest ally team + 1, Gaia's
   included), `sim.EnableLos(config)`. Create the Lua host afterwards (it
   registers the LOS calls only then). A spectator or a "no fog" option:
   `sim.SetGlobalLos(allyTeam, true)`.
2. **Fog texture**: `sim.LosGridSize(w, h, squareElmos)` once (BAR on Angel
   Crossing: 128 x 128 squares of 64 elmos); each frame, when
   `sim.LosGridRevision(allyTeam)` differs from the last value seen,
   `sim.GetLosGrid(allyTeam, bytes, w, h)`: one byte per square, row by row
   from z = 0, bits `Sim::LOS_GRID_LOS` (1), `LOS_GRID_AIRLOS` (2),
   `LOS_GRID_RADAR` (4), `LOS_GRID_JAMMED` (8). The raw count maps are
   `sim.Los().types[ILosType::LOS_TYPE_*].losMaps[allyTeam].GetLosMap()`
   (`uint16_t`, `sizeX` x `sizeY`) with `.mapRevision[allyTeam]`, each at
   its own mip level (air LOS is half the resolution of the others in BAR).
3. **Per unit**, for every unit row sent to the client:
   `sim.GetUnitVisibility(unitId, allyTeam, vis)`. `vis.inLos`: draw the
   unit. Otherwise `vis.inRadar`: draw a radar blip at `vis.pos` (the
   believed position; it drifts every frame), with the unit's icon when
   `vis.typed`, a plain dot when not. Otherwise `vis.ghost`: keep the
   building's ghost where it was last seen. Otherwise nothing, and the row's
   other fields (health, orders) must not be sent. `vis.cloaked` is for the
   unit's own side (draw it translucent).
4. **Events**: `sim.TakeLosEvents()` each frame: `LosEvent{type, frame,
   unit, allyTeam, pos, strength}` with `EnteredLos`, `LeftLos`,
   `EnteredRadar`, `LeftRadar` (for every ally team: filter on the local
   one), `Cloaked`, `Decloaked` (`allyTeam` -1), `SeismicPing` (`pos` is
   where that ally team hears it, `strength` the ring's size). On `LeftLos`
   of a unit with `vis.ghost` take the ghost's pose from the last row seen;
   on `LeftRadar` without LOS remove the blip.
5. Projectiles, explosions and features: features are always visible in BAR;
   a projectile or an effect is visible where `sim.IsPosInLos(pos,
   allyTeam)` (aircraft-borne ones `IsPosInAirLos`). The old client's
   radar-blip and minimap-contact drawing
   (`docs/COMMAND_OLD_PORTING_CODE_REUSE_SURVEY_2026-11-22.md`) takes exactly
   these inputs.

## Aircraft (2026-11-23)

All 61 of BAR's flying unit definitions that the export knows are simulated:
37 hovering ones (12 builders, 6 transports, 19
others) and 24 strafing ones (9 fighters, 9 bombers, 6 unarmed). Their flight
data is added to `data.nosync/defs.json` by `oracle/export_air_defs.py`
(`run_oracle.py export` runs it); everything else in that file is unchanged by
it. BAR's mod rules as exported: aircraft may leave the map, may hit the
ground, the smoothed height mesh is on (divider 2, smoothing radius 40).

| File | Ported from |
| --- | --- |
| `smooth_height_mesh.cpp` | `SmoothHeightMesh` |
| `defs_air.cpp` | `UnitDef`'s flight members, `ModInfo` |
| `air_move.cpp` | `AAirMoveType`, `GeneralMoveSystem`'s order, `CUnit::SetNeutral`'s listeners, crash state, the hash |
| `hover_air_move.cpp` | `CHoverAirMoveType` (with `HandleCollisions`) |
| `strafe_air_move.cpp` | `CStrafeAirMoveType` |
| `air_cai.cpp` | `CAirCAI` |
| `weapon_bomb.cpp` | `CBombDropper` for bombs, `CExplosiveProjectile` from a moving aircraft (air torpedoes are not ported) |
| `libm/e_logf.cpp` | `logf` (streflop) for the braking distance |
| `lua/src/api_air.cpp` | `GetUnitMoveTypeData`, `MoveCtrl.SetAirMoveTypeData` / `SetGunshipMoveTypeData`, `SetUnitCrashing`, `GetSmoothMeshHeight` |

`tools/barsim_run_air.h` writes the aircraft rows (`"av"`: state, position,
velocity, the three direction vectors, bank, pitch, wanted height, goal,
orders) that `compare air` compares as floats, and the mesh dump for
`compare smooth_mesh`. Tests: `tests/test_air.inc`.

Two engine quirks are kept on purpose. `CSolidObject::GetMapPos(position)`
ignores its argument, so a strafing aircraft looking for a landing spot tests
the squares under itself, not the spot. `CStrafeAirMoveType` never reads the
definition's `wingDrag`. One quirk of the base is also new: a unit's
`buildProgress` is 0 until it is finished, so COB scripts that wait for that
in `Create` sleep as in Recoil.

Against Recoil (`tmp/sim-oracle/traces-air/`; every aircraft's rows, the
synced stream, health, projectiles and weapon rows on every frame). "Lua" is
`--lua=all --lua-gaia`, "stand-in" the gadget stand-ins; "exact" is 0
differences.

| Scenario | What | Result |
| --- | --- | --- |
| `air_smooth_mesh` | the mesh before, after levelling a site and after a crater | 22 dumps of 262,144 samples, 0 differ; stream exact with Lua, off from frame 168 with the stand-ins |
| `air_hover_move`, `air_hover_cross`, `air_con_build` | hovering aircraft: take-off, flight, landing, crossing paths, idle mode; construction aircraft building and repairing | exact, both modes |
| `air_strafe_move`, `air_land_many`, `air_orders` | strafing aircraft and the orders of `CAirCAI` (move, patrol, guard, area attack, wait, repeat, stop); 20 aircraft landing among each other | exact, both modes |
| `air_plant` | two aircraft plants, 6 aircraft | exact, both modes, 3,589 frames |
| `air_llt` | beam towers shoot aircraft down | Lua: exact, the crash included; the stand-ins have neither `unit_crashing_aircraft` nor the aircraft hit volumes and differ. The runner exits 2: the two MOVE_STATE orders to the towers are refused, as Recoil refuses them (`!canmove && !builder`; the recorded move state stays 0) |
| `air_aa` | anti-air missile towers shoot three aircraft down | Lua: exact (exit 2 for the same reason); stand-ins differ from frame 332 |
| `air_fighters` | two fighters shoot two enemy gunships and a construction aircraft | Lua: exact; stand-ins differ |
| `air_bomb` | three bombers | Lua: exact. Stand-ins differ |
| `air_gunship` | three gunships; trees they light | Lua: exact (475 feature rows and 4 health rows are the native row of the next frame: set in a gadget's `GameFrame`) |
| `ai_simple_duel` | SimpleAI against itself, aircraft and all | Lua: the stream equal to frame 4,921 (before: 2,456); then a beam hits a fighter in a burst that misses in Recoil (cause not found) |

The damage to the tank (`corraid`, per-piece hit volumes) was this: an
explosion on a unit of which a piece was hit on the same frame measures its
distance to that piece's volume and pushes from that volume's place
(`GetLastHitPiece` in `DoExplosionDamage`); `explosion.cpp` used the unit's
own. Fixed and proved by the recordings (second aircraft pass): `air_bomb` and
`air_gunship` are exact in Lua mode.

### Aircraft, second pass: transports, air torpedoes, guards (2026-11-23)

| File | What it is |
| --- | --- |
| `barsim/transport.h`, `core/src/transport.cpp` | `CUnit`'s transport half (`CanTransport`, `AttachUnit`, `DetachUnit`, `DetachUnitFromAir`, `Drop`, `UpdateTransportees`, `ReleaseTransportees`, `TransporteeKilled`, `SetMass`, `GetTransporteeWantedHeight` / `Heading`), `CSolidObject`'s void state, `CBuilding::ForcedMove`, `CUnitLoader::RestoreGround`, and `CMobileCAI`'s LOAD_ONTO, LOAD_UNITS (one unit or an area), UNLOAD_UNITS, UNLOAD_UNIT, `FindEmptySpot`, `FindUnitToTransport`, `LoadStillValid`; `SetSFXOccupy` (`CUnit::CalculateTerrainType`); `CGroundMoveType::UpdateControlledDrop`. |
| `core/src/mobile_guard_cai.cpp` | `CMobileCAI::ExecuteGuard`: the guard of everything mobile that is neither a builder nor a strafing aircraft (tanks, bots and ships too). |
| `core/src/weapon_bomb.cpp` | `CBombDropper` with torpedoes: what a TorpedoLauncher on an aircraft is (six BAR definitions). |
| `core/src/map_bounds.cpp` | `CReadMap::UpdateHeightBounds` (the altitude clamp, build heights and ground traces read the result), `CUnit::TempHoldFire`. |
| `lua/src/api_transport.cpp` | `UnitAttach`, `UnitDetach`, `UnitDetachFromAir`, `SetUnitLoadingTransport`, `GetUnitTransporter`, `GetUnitIsTransporting`, `SetUnitMass`; call-ins `AllowUnitTransport`, `AllowUnitTransportLoad`, `AllowUnitTransportUnload`, `UnitLoaded`, `UnitUnloaded`, `UnitStunned`, `AllowBuilderHoldFire`. In `api_rotation.cpp`: `SetUnitPhysics`, `SetUnitDirection`; in `api_spring.cpp`: `SetUnitWeaponDamages` for `"explode"` and `"selfDestruct"` (what `unit_transport_dies_load_dies` calls). |

`oracle/export_air_defs.py` adds `cantBeTransported` and `transportByEnemy` to
every unit definition and the transport members to `"air"` (**run it again**
on data exported before: without them nothing with a move type is refused and
nothing without one is taken). The oracle and the runner know the orders
`loadunits` (`target` or `area`), `loadonto`, `unloadunits` (x, z, r[, facing])
and `unloadunit`, and the scenario key `"transports"`: rows `"tr"`, who
carries whom.

What was found:

- **The last-hit piece, all explosions.** `DoExplosionDamage` on a unit of
  which a piece was hit on that frame measures to that piece's volume, and
  pushes from that volume's place, taken from the *middle* of the unit. This
  was the untested hypothesis for `air_bomb` (frame 506) and `air_gunship`
  (202): with it and nothing else both are exact in Lua mode. It is not
  `ai_simple_duel`'s beam at frame 4,921: that recording is unchanged.
- **Standing units before the scenario.** An aircraft created over water
  stands under the surface for its first frame and is tilted like the sea
  floor; its first update lifts and levels it. `AdvanceIdleUnitDraws` runs
  that update now (`air_fighters` frame 0). A ship is the same at creation
  (the physical state starts as "on ground"): its mid and aim positions keep
  the tilt of the sea floor until something recomputes them, up to half an
  elmo off in `air_torp`, and torpedoes aim there.
- **A player's order counts as synced.** `NetOrder` gives it with
  `fromSynced = true`. So an unload order draws from the synced stream twice:
  when it is checked (`AllowedCommand` looks for a spot) and when it runs, two
  floats per spot tried. (The host still tells `AllowCommand` `fromSynced =
  false`, player 0, for such orders; nothing recorded depends on it.)
- **The unloaded unit's axes.** `ChangeHeading` tilts by the physical state
  bits of the last update, not by the height now, and a unit in the air keeps
  its up vector. (No older recording changed by it.)
- `CUnit::SetStunned` sends `UnitStunned`, and a unit in a transport that is no
  fire platform is stunned; it is de-stunned only outside.
- `unit_prevent_unload_hax` puts every unloaded unit back where it was dropped
  ten frames later, with drag scales of 0: for one row per unload the widget
  (which samples after the gadgets' `GameFrame`) sees the unit in the air and
  the native row, taken at the end of the step, has it back on the ground.
- A unit dropped from the air (`UnitDetachFromAir`; only `unit_hats` uses it)
  hangs where it is until it gets a speed: the engine's drag counts a unit
  that had none as stopped. Kept.
- BAR's `unit_allow_builder_hold_fire` refuses `TempHoldFire` always, which is
  the answer without a listener too.

Recordings (`tmp/sim-oracle/traces-air/`, Lua mode). "Exact": stream, every
aircraft row, health, orders, projectiles, weapons, positions, axes, wind,
who carries whom on every frame, deaths and wrecks on the same frames.

| Scenario | Frames | What | Result |
| --- | --- | --- | --- |
| `trans_load` | 1,100 | `armatlas` with an `armpw`, `corvalk` with a `corgator` (load, queued unload); an `armbull` refused | exact but 3 rows (the hax gadget's frame, above) |
| `trans_area` | 1,200 | three transports area-load three bots, area unload, LOAD_ONTO, move and stop loaded, UNLOAD_UNIT | exact but 3 rows (same) |
| `trans_heavy` | 1,300 | `armdfly` with an `armbull`, `corhvytrans` with a `cormando`, `armhvytrans` with a nano turret; one unload order the gadgets or the engine refuse in both runs | exact but 1 row (same) |
| `trans_shot` | 1,100 | a loaded transport self-destructs (the cargo goes with it), cargo orders while carried | exact |
| `trans_shot2` | 1,100 | three loaded transports shot down by towers, six deaths | exact |
| `trans_tower` | 1,300 | `armhvytrans` pick up a light laser tower, a radar tower and a nano turret (`RestoreGround`); the three unload orders find no free spot (five radii of spread among trees) and are refused in both runs | exact |
| `trans_tower2` | 1,300 | `armdfly` (no unload spread) carry the same and set down both towers, on the build grid and facing as ordered; the nano turret's order is refused in both runs | exact but 2 rows (the hax gadget) |
| `air_transfight` | 900 | `armatlas` with an `armah` (hovercraft); two towers it may not take | exact but 1 row (the hax gadget) |
| `air_torp` | 1,300 | `armlance` and `armseap` drop torpedoes on two ships and a submarine | equal to frame 388: the target's script rocks a standing ship with random numbers from before the scenario, which the replay of those frames draws elsewhere on the stream |
| `air_torp2` | 1,300 | the same on two tidal generators and a submarine under way, three kills, a wreck hit on its way down | exact |
| `air_guard` | 1,200 | `armkam`, `corape` and `armbrawl` guard a moving and a standing tank and a fighter, and kill the tower that shoots it | exact (368 feature rows are falling trees read a row early) |
| `air_dogfight` | 900 | ten `armfig` against ten `corveng`, ten deaths | exact |
| `air_raid` | 1,300 | eight bombers through six anti-air towers at four solar collectors, eleven deaths, two collectors' worth of trees alight | exact but 43 order rows: a MOVE given to an aircraft already crashing, which the widget's `GiveOrderToUnit` swallows (`noSelect`) and the runner gives |

A feature's axes: `air_torp2` found that a feature takes its first axes before
its physical state is known, which starts as "on ground": a heap that appears
under water is tilted as the sea floor far below and keeps that (native was
level, and a torpedo met it a frame early).

Regression (2026-11-23; every recording under `tmp/sim-oracle/traces*/` in
both modes, the runner of the last commit against this code, comparison
outputs line by line): the 146 recordings that existed
before, 292 runs: 284 comparison outputs identical, 8 closer (`air_bomb`,
`air_gunship` and `air_fighters` in both modes; `ai_simple_duel` in both, by
the work on long matches), none further. The one thing found on the way was
`Spring.TestMoveOrder`, which must answer false for aircraft (`pathType ==
-1` is refused first): with true, `cmd_build_bugger_off` sent
`air_con_build`'s helper out of the way

Without Lua the stand-ins cover none of BAR's transport gadgets
(`unit_airtransport_load_unload`'s wider docking radius,
`unit_transport_dies_load_dies`, `unit_prevent_unload_hax`, ...): a transport
loads and unloads by the engine's own rules then.

Tests: `TestTransports`, `TestAirTorpedo`, `TestBuilderHoldFire`,
`TestMobileGuard` in `tests/test_air.inc`. Mutation checks (one change at a
time in a scratch copy, the tests rebuilt and run): 56 changes, 43 caught.
The thirteen that pass: the tower's heading set by `ForcedMove` (the transport
has turned it already), `wantToStop` when a transport's queue ends, the
in-the-void test in `DetectHit` (the volume ignores hits too), no steering
while carried, carried units on the blocking map, transported units as
targets, torpedoes at dry land (other rules refuse the same), the hovering
aircraft's launch speed (its test's aircraft is nearly as fast; a later check
of the direction does not tell either), the guard's stop beside its charge,
a guardee that is gone (`UpdateTargetLostTimer` ends it), the look-ahead while
it moves, and the two axes rules above (`trans_heavy`, `air_torp` and
`air_torp2` are what catch those).

Not done: UNLOAD_DROP and UNLOAD_LANDFLOOD (no BAR definition),
`holdSteady` (commanders, who carry hats), fire platforms (none),
ground and sea transports (BAR has none; `TransportPickup` / `TransportDrop`
are called, nothing exercises them), `SetSFXOccupy` in a recording (only
Legion and scavenger-boss scripts have it), hats and carrier drones that
dock (`UnitAttach` works; no recording), Lua unit scripts' transport call-ins
(they get the model height where Recoil passes the unit id; all six
transports are COB), first-person control, the stand-in for BAR's aircraft
hit volumes and crash gadget (Lua has both).

For the client (additive): `Unit::tr` (`transporterId`, `transported`: unit
and script piece, `inVoid`: do not draw it, `loadingTransportId`); a carried
unit's position and axes follow its transport every frame, its `stunned` is
true. Orders through `GiveOrder`: `CMD_LOAD_UNITS` (75: a unit id, or x, y, z,
radius), `CMD_LOAD_ONTO` (76: the transport's id, to the passenger),
`CMD_UNLOAD_UNITS` (80: x, y, z, radius[, facing]), `CMD_UNLOAD_UNIT` (81: x, y,
z[, unit]). `GiveOrder` answers false for an unload order without a free spot.
`Sim::CanTransportUnit(transport, unit)` for the cursor. GUARD is now taken by
every mobile unit that `canGuard`. `Sim::Listener` gained `AllowUnitTransport`,
`AllowUnitTransportLoad`, `AllowUnitTransportUnload`, `UnitLoaded`,
`UnitUnloaded`, `UnitStunned`, `AllowBuilderHoldFire` (all with defaults).
`StateHash()` changes for every match.


## Known gaps in slice 2

One list for the economy, construction, factories and their use in the Godot
client. (Unit scripts have their own list in their section.)

Economy:

- Wind values are Recoil's when the host gives the match's start vector and
  the stream position (a replayed recording does; a client match starts from
  a direction of its own draw).
- Without Lua no gadget runs, so BAR's energy converters (metal makers) make
  nothing. With BAR's own `game_energy_conversion` loaded they work and match
  Recoil ("Lua", recording `lua_makr`).
- Cloak upkeep, weapon and shield energy, stockpiles, self-destruct, auto-heal,
  paralysis and water damage are not in the slow update (nothing can cause
  them yet). Team statistics are not kept: nothing in the client reads them
  (no use under `godot/bridge` or `godot/sim_native`).
- A killed unit's death sequence is always instant; with unit scripts the
  `Killed` script decides when the unit is deleted.
- A new team starts as Recoil's `CTeam` does (nothing in store, 1,000,000
  storage); BAR's start values come from its gadget and have to be set by
  whoever sets up a match (the Godot client's match set-up does). The same
  goes for the metal map's step (`Sim::SetMaxMetal`): the client's match
  set-up passes the map's `maxMetal` (1.15 on Angel Crossing, written into
  `map.json` by `run_oracle.py export` from the map's `mapinfo.lua`). Nothing
  in a client match edits the metal map, so the step only matters once
  something does.

Construction:

- Not ported: resurrect, capture, restoring terrain, wrecks left by
  anything; GUARD for units that are not builders (it follows
  and defends its charge); the linked waits (time, death, squad, gather:
  `CWaitCommandsAI`, which works on the player's selection).
- Repairing a damaged finished unit is ported and tested natively only:
  nothing can damage one yet (slice 3).
- No line of sight: a builder sees every unit and feature. In Recoil an enemy
  unit it cannot see does not count for its own placement tests (BAR makes
  all features visible, so those agree).
- The Lua commander's build stance is a stand-in that follows its script's
  arm threads (construction section); it matches Recoil in five recordings.
  It cannot follow what needs the rest of the game: the script's weapon
  threads turn the same arm (slice 3). The other Lua-scripted builder
  definitions get the same model, unchecked.
- `GetClosestFriendlyUnit` measures to the unit's position, Recoil to its
  model midpoint; it only decides which build frame a builder joins when its
  build position lies on an open yardmap square of one.
- When levelled ground is recalculated the features of the quads it touches
  go back into the update queue and fall or are lifted to the new ground
  (`CFeatureHandler::TerrainChanged`); ported and tested natively, but no
  recording has a feature on such ground (the one in `build_blocked` is
  reclaimed first).
- A bugger-off after four failed tries picks random spots from the synced
  stream as Recoil does (`NextVector2D`, three numbers per try); no recording
  reaches that branch.

Factories:

- The two Lua-scripted factories (`corlab`, `coralab`) run their `.cob`
  twin with a stand-in for the Lua script's build stance ("Lua-scripted
  factories" above), which matches Recoil in six recordings. The animation
  shown is the `.cob` file's, not the Lua script's; showing the Lua one needs
  a Lua interpreter or a port of each script.
- The other definitions BAR runs a Lua script for name the `.lua` file
  themselves and get Recoil's null script natively: the Armada commanders
  (stand-in for their build stance, construction section), the geothermal
  plants `corgeo` and `corageo`, mines, critters and decorations. Nothing
  they do in Lua is reproduced.
- Ship plants are untested (no water on
  the recorded map's start area; ships load but have never been exercised).
- GUARD as an order for a factory's units is refused (only builders could
  carry it out); self-destruct is not ported; wait orders work but Recoil's
  bookkeeping for linked waits (`CWaitCommandsAI`) is not. CMD_INSERT and
  CMD_REMOVE on the production queue (with `OPT_CONTROL`) are tested natively
  only: the oracle widget has no way yet to name a production-queue entry by
  its tag. (On the list of orders for its units they are recorded, with
  PATROL, FIGHT, REPAIR and RECLAIM as such orders: `fac_rally_orders`.)
- Not ported: stun, groups.
- Rally jitter and the random empty spot come from the synced stream; with
  the stream followed they are Recoil's (`fac_queue` and the other rally
  recordings under "Synced random numbers", nothing replayed).
- The repath on falling out of an exit-only zone (`CGroundMoveType::
  SlowUpdate`: a unit that wants a new route, stands outside such a zone and
  has its current waypoint inside one asks at once) is ported from the
  source and no test or recording reaches it: removing it changes none of
  the recordings. Routes never lead into a yard and a straight-line route
  may not enter one, so only a unit that starts inside (one a factory made)
  has waypoints there, and it would have to leave the yard sideways or
  backwards before reaching one, with a route request pending. Pushing from
  outside cannot do that (`exit_only`: nothing outside may step in), a
  blocked exit does not (`fac_blocked`, `fac_blocked_wall`, `fac_enemy`).
  The step rule itself is covered now (`exit_only` and a native test). Not
  tried here: a rotated factory with a unit pushed across the zone's edge
  while a route request is pending.
- `CGroundMoveType` counts FIGHT with MOVE for how near is near enough
  (`UNIT_HAS_MOVE_CMD`); still no test or recording tells the two apart. Two
  native attempts on 2026-11-13: a goal an enemy stands on is given up after
  98 frames on either order (the occupied-goal rule gets there first), a goal
  behind a row of enemies is not given up within 3,000 frames on either.
- `unit_death_animations` has no stand-in (two rows per cancelled bot); run in
  Lua it makes `fac_stop`, `fac_reclaimed` and `fac_destroyed` exact ("Lua").
- Yard squares that close again are tested natively only, because nothing
  in BAR closes one: 18 definitions (the metal extractors and geothermal
  plants) have `c` squares, their four corners, which two gadgets open when
  the building is finished (`unit_mex_upgrade_reclaimer`,
  `unit_geo_upgrade_reclaimer`: `SetUnitCOBValue(YARD_OPEN, 1)`) and nothing
  closes; no definition has an inverted yard square (`i`), and no factory
  has either kind. Opening is recorded (`mex_yard`).

In the Godot client:

- Refused, because the sim has no weapons and no unit death: attack, manual
  fire, self-destruct. Their buttons are disabled and say so. A factory's
  Patrol, Fight and Guard for its units are not offered. The client has no
  control for the area form of repair (the adapter takes it) or for
  CMD_REMOVE.
- A build frame is the client's own look, not BAR's shader: the model filled
  in up to its progress with a team-coloured lattice above. The bars over
  units (health, build progress) follow BAR's rule for when they show but are
  the client's own drawing, not BAR's health bar shader. A unit BAR runs a Lua script for
  (the Armada commander, the two Lua-scripted labs' own animation) shows what
  the sim holds: its rest pose, or the `.cob` twin's animation.
- Not reproduced: BAR's Lua placement rules (an extractor may be ordered
  anywhere), its disabled menu entries, its Stop Production button, factory
  guard and quota modes. Every factory and mobile unit is offered Repeat (the
  export has no `canRepeat`; the engine's default is true). One definition
  (`volcano_projectile_unit`) has no picture in BAR's package; no builder
  offers it.
- The nano turret behaviour reads a turret's queue through the HUD request,
  one turret every 250 ms: a turret that goes idle gets its FIGHT again up to
  a quarter second per turret later than BAR's widget would give it. Taking
  the standing FIGHT off when the player shift-queues another order is by the
  order's tag on the native backend; the Recoil bridge's HUD lines carry no
  tags, so there it is the engine's by-id form of CMD_REMOVE, which also takes
  off a FIGHT the player queued earlier. The Recoil side of this behaviour is
  tested against a fake backend only (no engine run in this work).
- The adapter does not check that an ordered unit belongs to the local team;
  the client only submits its own.
- The map's trees share one KTX2 atlas bound at load (no feature GLB embeds
  an image any more). A lone tree far off is a few per cent thinner than
  before, because the atlas now has mip levels; a forest reads the same. On
  this Mac a windowed client transcodes UASTC to an ASTC HDR format without an
  sRGB view; the tree material forces the sRGB decode, the unit texture path
  (`gpu_output_path`) uses the same kind of file and has not been checked for
  it.
- `scripts/verify-command-engine-godot-process-bridge-v1.sh` (no engine start) stops
  in `manifest_and_record_integrity`: every file hash it asserts matches again
  (re-pinned 2026-11-22 from the assertions themselves), but eight record
  assertions about generated asset manifests do not: the baseline records 94
  shared textures and 1,982 + 40 piece models, the regenerated manifests hold
  123 and 2,022 + 0, and the texture manifest no longer has
  `source_texture_slots`. Those need the verifier's own expectations changed,
  not a pin.
- Interpolation draws one simulation frame behind the simulation (between
  the last two frames). When the client falls behind and steps several
  frames at once, the blend spans those frames in one display step.

Everything in slice 2 was checked on one machine only (Apple Silicon).

## Lua (BAR's own gadgets)

BAR's game rules are Lua: about 270 gadgets under `luarules/gadgets/`, loaded
by BAR's gadget handler (`luarules/gadgets.lua`). The native sim runs them
instead of re-writing them. `sim/lua` is the host: it builds the synced
`LuaRules` state the way Recoil's `CSyncedLuaHandle::Init` does, runs BAR's
unchanged `luarules/main.lua` in it, and makes the engine's call-ins where
Recoil makes them. The VM is Recoil's own (`sim/third_party/lua`, see its
README: float numbers, streflop's libm, checked bit for bit against Recoil).

| File | What it is |
| --- | --- |
| `lua/include/barsim_lua/host.h` | `barsim::lua::LuaHost`: `Init(sim, config)`, `GamePreload()`, `GameStart()`, the `Sim::Listener` call-ins, the API gap report, Lua errors, the gadget list. |
| `lua/src/host.cpp` | The state and its environment (base libraries cut down as Recoil cuts them, `Script`, `VFS`, `math` extras, `COB`, `SFX`, `LOG`, `Game`, `Engine`, `CMD`, `CMDTYPE`, `UnitDefs` / `FeatureDefs` / `WeaponDefs`, `SendToUnsynced`, `CallAsTeam`), loading, call-ins, hashing. |
| `lua/src/api_spring.cpp` | The `Spring` table: what of `LuaSyncedRead`, `LuaSyncedCtrl`, `LuaSyncedMoveCtrl` and `LuaUnsyncedCtrl` is implemented over the Sim. |
| `lua/src/api_rotation.cpp` | `Spring.Get/SetFeatureRotation`, `Get/SetFeatureDirection`, `GetUnitRotation`: Recoil's matrix, Euler-angle and quaternion code behind them. |
| `lua/src/unit_script_lua.cpp` | Lua unit scripts: Recoil's `CLuaUnitScript` on the core's `CUnitScript`, and `Spring.UnitScript.*`. See "Lua unit scripts". |
| `lua/src/vfs.cpp` | Read-only stand-in for Recoil's VFS over three unpacked archives (game `M`, map `m`, base `b`). |
| `lua/src/budget.cpp` | What one call into a state may use: VM instructions and heap bytes (synced), time (unsynced). See "Lua budgets". |
| `lua/src/command_engine_api_names.inc`, `cob_constants.inc` | Generated from the Recoil source: every function name a synced state finds in `Spring.*`, and the `COB` / `SFX` constants. |
| `lua/oracle/` | `run_lua_oracle.py defs` records `UnitDefs`, `FeatureDefs`, `WeaponDefs` and the constant tables as Recoil's Lua sees them; `numerics` records the VM's results for 8,442 expressions. Both go through `run_oracle.py`'s engine lock. |
| `oracle/export_lua_vfs.py` | Unpacks the text files of the BAR package, the engine's base content and the map archive into `data.nosync/vfs/` (no engine run). |
| `core/src/script_move.cpp` | Core side of what only Lua asks for: `Spring.MoveCtrl` (Enable, Disable, SetVelocity: `CScriptMoveType` with its defaults), `Spring.SetFeaturePosition`, and the spatial queries behind `Spring.GetUnitsIn*` and `GetUnitNearestEnemy`. |

Data, all under `sim/data.nosync/` and never in Git:

```bash
python3 sim/oracle/export_lua_vfs.py            # vfs/game, vfs/map, vfs/base (text files + an index of every path)
python3 sim/lua/oracle/run_lua_oracle.py defs   # lua/lua_unitdefs.json, lua_featuredefs.json, lua_weapondefs.json, lua_constants.json
```

How it fits the Sim. The core knows no Lua. It has one interface,
`Sim::Listener` (`SetListener`), called where Recoil calls its event handler:
`GameFrame` first thing in `Step()` and in `AdvanceIdleFrames`, unit created /
finished / destroyed at the moment it happens, `RenderUnitDestroyed` when a
dead unit is deleted, `UnitFromFactory`, feature created / destroyed,
`AllowCommand` then `UnitCommand` in `GiveOrder`; and the existing
`ConstructionCallins` (`AllowUnitCreation`, `AllowUnitBuildStep`,
`AllowFeatureBuildStep`). The host implements them by calling the global
function of that name in the Lua state, which BAR's handler defines for every
call-in some gadget uses. A Sim without a listener behaves, and hashes, as
before.

What is as in Recoil: the environment's names (a function Recoil has and the
host lacks is still a function, so a gadget's `if Spring.X then` holds; calling
it is counted, see below); `VFS.Include` / `LoadFile` / `FileExists` /
`DirList` / `SubDirs` with modes and lower-case names; `UnitDefs[id]` and
friends with every field Recoil's Lua sees (a table-valued field is a fresh
table on each read, as in Recoil: gadgets write into them); rules params (game,
team, unit, feature); `math.random` from the synced stream; the order and
arguments of the call-ins above; `Spring.CallCOBScript` into the COB engine.

```bash
# the scenario key, or the same on the command line for any recorded scenario
"lua": {"gadgets": "all" | ["unit_reclaim_fix", ...], "modOptions": {...}, "gaia": true, "report": "gaps.txt"}
sim/build.nosync/barsim_run native_scenario.json trace.jsonl --lua=unit_reclaim_fix,cmd_mex_denier \
    --lua-gaia --lua-report=gaps.txt [--lua-echo] [--perf] [--lua-eval='return Spring.GetGameFrame()']
```

A gadget that runs in Lua replaces its `barGadgets` stand-in; without `lua`
the stand-ins are what they were. `--lua-gaia` also runs the map's own
`LuaGaia/main.lua` (after LuaRules, as Recoil does): on BAR's maps that is the
feature placer, which then creates the map's features instead of the runner.
The report lists every `Spring` function BAR's Lua called that the host does
not implement ("missing": it answered nothing) or answers with a neutral value
("stubbed"), with call counts and the calling files, the gadgets loaded, the
call-ins made and every Lua error.

### Gadgets against Recoil (2026-11-22)

Each gadget below is BAR's own file, run by BAR's own handler. "Stand-in
removed" means the recordings that needed the hand-written stand-in were run
again with the Lua gadget in its place.

| Gadget | What it does | Checked how | Result |
| --- | --- | --- | --- |
| `unit_reclaim_fix`, `unit_mex_upgrade_reclaimer`, `unit_factory_unblocking`, `unit_refund_on_lab_reclaimed`, `unit_prevent_lab_hax2` | the five that had stand-ins in `command_gadgets.cpp` | all 74 recordings, the five in Lua and their stand-ins off, against the same run with stand-ins | the comparison output of every recording is byte for byte the one with stand-ins; no Lua error, no API gap |
| `unit_death_animations` | a dying bot is taken off the blocking map, given a STOP and handed to `MoveCtrl` | `fac_stop`, `fac_reclaimed`, `fac_destroyed` | the 2 + 4, 1 + 2 and 1 + 2 rows that differed are equal: all three recordings are exact |
| `game_energy_conversion` | energy converters: `SetUnitResourcing`, `MMStatus` on the unit's COB script, team rules params | new recording `lua_makr` (two `armmakr`, surplus, then four of five solar collectors removed) | team resources: 0 of 1,099 frames differ (1,039 without the gadget); unit resources equal; every piece of all eight units equal on every frame (`compare pieces --shift 1`; without the gadget both converters differ) |
| `cmd_mex_denier`, `api_resource_spot_finder`, `api_build_blocking` | an extractor may only be ordered on a metal spot without an allied extractor | new recording `lua_mex_denier` (two orders off a spot, one on it, a solar collector) | exact: both off-spot orders refused in both runs, units created on frames 45 and 1,035 with the engine's ids, team rows, build rows and the synced random stream equal on every frame (without the gadgets 1,653 team rows differ: the first extractor is built) |
| `game_team_resources` | start resources and storage from mod options | `barsim_lua_tests`: the team's values after `GameStart` against Recoil's on frames 0 to 3 (`lua_constants.json`, `startmetal = startenergy = 10000`) | equal: 10,000 of 10,000 metal and energy, share levels 0.99 and 0.95; with no options 1,000 of 1,000 |
| the map's `FP_featureplacer` (LuaGaia) and `map_geofix` | create the map's 1,180 features 5 elmos up; put the six geothermal vents on the ground on frame 0 | `--lua-gaia` on `lua_mex_denier` | 1,180 of 1,180 features equal to the recorded list in definition, position and heading; the comparison is unchanged but for the vents, which now exist 5 elmos up before frame 0 as they do in Recoil (the recording first sees them on the ground) |

`script_mix`'s `armmakr` (unit scripts section: its covers open on frame 448
in Recoil) is not made equal by the gadget: that recording was made before
match starts and team resources were recorded with unit-script scenarios, so
the native run starts from the wrong energy level and the gadget switches the
converter at other times (193 frames differ with the gadget, 151 without).
`lua_makr` is the recording that has what the gadget needs.

A subset of gadgets is not always a valid BAR: with `unit_death_animations`
(which watches every order) but without `cmd_mex_denier` (the only gadget that
registers for build orders), BAR's handler raises an error in `AllowCommand`
on every build order (`allowCommandList[CMD_BUILD]` is nil; the order is then
allowed, as Recoil allows it when the call-in fails). The twelve above go
together.

Feature ids no longer come from the recording. Recoil hands them out of a
pool of 32,000 shuffled by the same generator right after the unit ids
(`CFeatureHandler::Init`); the Sim has that pool since the combat work
(`Sim::SetUnitIdPool` sets up both, `Sim::CreateFeatureAbove` draws from it).
In all 60 recordings that carry `"unitIdPool"` the map's 1,180 features get
the recorded ids from the pool alone, created by the runner in the recorded
order or by the map's own feature placer under `--lua-gaia` (1,180 of 1,180
equal in id, definition, position and heading). The runner therefore takes
feature ids from the pool whenever the scenario has `"unitIdPool"` and prints
`BARSIM_FEATURE_IDS ... N with another id than recorded` (0 everywhere);
`--feature-ids=recorded` or `"featureIds": "recorded"` brings the replay
back, and the 26 older recordings without a pool still replay their ids.
`HostConfig::featureIds` stays for a host without the pool.

The whole gadget list (`--lua=all`, 2026-11-22). Of 272 gadget files, 210 are
in the handler's list after loading; the other 62 are unsynced-only, disabled,
or remove themselves in `Initialize`. None fails to load. Over eleven
recordings run with all of them (18,921 frames) one gadget raised an error:
`unit_dynamic_collision_volume` in `UnitCreated`, in the one recording that
loads no unit scripts and therefore no models (`eco_basic`; the gadget asks
for the unit's piece list). Three more recordings could not be run this way
(`fac_reclaimed`, `guard_builder`, `mex_yard`): a start-of-match gadget had
taken a unit id the scenario wants for one of its own. So: the gadgets load and
answer their call-ins. That is not yet a correct match: most of them wait for
things the sim does not have (weapons, damage, line of sight), and a recorded
scenario run with all of them does not match its recording, because BAR's
start-of-match gadgets spawn units and set resources in a scenario that sets
up its own. (That paragraph is the state before the real start: see "A whole
match with every gadget" and "Recordings with Lua on" below, where the three
run and the recordings with a replayed match start match with everything
loaded.)

API gaps met in those runs, most called first (calls, kind, function, main
callers):

| Calls | Kind | Function | Asked by |
| --- | --- | --- | --- |
| 14,718 | stubbed | `GetUnitDefDimensions` (model bounds from radius and height) | `map_lava`, `unit_attached_con_turret`, `gfx_wade_fx` |
| 477 | stubbed | `SpawnCEG` (no effect) | `gfx_reclaim_fx`, `game_initial_spawn` |
| 104 | stubbed | `SetUnitWeaponState` | `unit_continuous_aim`, `unit_preaim` |
| 77 | stubbed | `AssignMouseCursor` | `unit_cursors`, `cmd_area_mex` |
| 37 | stubbed | `SetUnitBlocking` on a structure | `map_explosion_deformation_fix`, `unit_prevent_nanoframe_blocking_hax` |
| 26 | stubbed | `GetUnitPosition` mid / aim position | `gaia_critters` |
| 15 | stubbed | `SetUnitCollisionVolumeData` | `unit_dynamic_collision_volume` |
| 14 | missing | `GetUnitWorkerTask` | `unit_resurrected` |
| 11 | missing | `GetSideData` | `game_initial_spawn` |
| 11 | stubbed | `SendLuaRulesMsg` | `game_autocolors` |
| 11 | stubbed | `SetExperienceGrade` | `unit_xp_range_bonus` |
| 10 | missing | `KillTeam` | `game_team_com_ends` |
| 6 | stubbed | `GetUnitExperience`, `SetUnitTarget` (6 each) | `unit_resurrected`, `unit_target_on_the_move` |
| 2 | missing | `TransferTeamMaxUnits` | `game_dynamic_maxunits` |
| 1 | stubbed | `SetUnitPosErrorParams` | `unit_nanoradarpos` |

(`GetUnitArmored` was on that list with 1,398 calls; it and `SetUnitArmored`
now read and set the unit script's ARMORED state, which is what the Sim's
damage code reads.)

The list is short because nothing fights: of the 604 functions Recoil puts in
`Spring.*` (and `Spring.MoveCtrl.*`) for a synced state the host implements
155 over the Sim, answers 52 with nothing because they only draw, sound or
message, and 32 more as counted stubs; all 36 of `Spring.UnitScript.*` are
implemented; the weapon, projectile, damage and
line-of-sight calls are only reached once those exist.

### Lua unit scripts (2026-11-22)

`lua/src/unit_script_lua.cpp` is Recoil's `CLuaUnitScript` on the core's
`CUnitScript`: `Spring.UnitScript.CreateScript` (called by BAR's `unit_script`
gadget in `UnitCreated`) replaces the unit's script with one whose call-ins
are the Lua functions of the table, looked up by Recoil's names
(`LuaScriptNames`: `StartMoving`, `Activate`, `StartBuilding`,
`QueryNanoPiece`, `QueryBuildInfo`, `Killed`, `AimWeapon`, `QueryWeapon`,
`AimFromWeapon`, `FireWeapon`, `Shot`, `EndBurst`, `BlockShot`,
`TargetWeight`, `HitByWeapon`, `setSFXoccupy`, `MoveFinished`, ... 40 in
all). They are the same virtuals a COB script answers, so the Sim (builders,
factories, the mover, wind, and the weapons as they land) calls a Lua script
exactly as it calls a COB one; weapon numbers and pieces are 1-based on the
Lua side as in Recoil. `Turn`, `Move`, `Spin`, `StopSpin`, `Scale` and their
`Multi*` forms, `IsInTurn/Move/Spin/Scale`, `WaitForTurn/Move/Scale`,
`SetPieceVisibility`, `EmitSfx`, `Explode`, `ShowFlare`, `AttachUnit`,
`DropUnit`, `GetUnitValue` / `SetUnitValue` (the COB constants),
`GetPieceTranslation/Rotation/Scale/PosDir`, `CallAsUnit`, `UpdateCallIn`,
`SetDeathScriptFinished` and `GetActiveUnitID` drive the engine's own
animation code, so piece poses flow as for COB. Threads, `Sleep`, `Signal`,
`SetSignalMask`, `StartThread`, `Show`, `Hide`, `GetScriptEnv` and
`GetLongestReloadTime` are BAR's own Lua in `unit_script.lua`, run unchanged.

In the core this needed three small things: `CUnitScript::IsLua()`,
`UnitScriptEngine::ReplaceScript` (the model instance and the script-set unit
state, which Recoil keeps on the unit, carry over to the new script; a COB
script's threads end) and `Sim::ReplaceUnitScript`, which also switches off
the two stand-ins for that unit. A Sim without a script library has no
models, and `CreateScript` is then a counted stub.

Checked against Recoil, with the twelve gadgets above plus `unit_script`
(`--lua=...,unit_script`):

| Recording | What | Result |
| --- | --- | --- |
| `build_armcom`, `build_armcom2`, `armcom_short`, `armcom_long`, `armcom_turn` | the commander's build stance from its real script | the comparison output is byte for byte the one with the stand-in: all eleven build starts on Recoil's frames, every row equal |
| `fac_corlab`, `fac_corlab_gaps`, `fac_corlab_edge`, `fac_coralab`, `fac_coralab_gaps` | the two Cortex labs from `corlab.lua` / `coralab.lua` | byte for byte the output with the stand-in: no row differs |
| `fac_corlab_pieces` | the lab's 12 pieces over 2,449 frames: open, five builds with the cranes swinging, close, re-open | identical (rotation within 5e-10, position within 5e-8 elmos); with the stand-in 2,439 frames were over the threshold, since the `.cob` animation stayed |
| `lus_armcom` (new) | `armcom`: idle, walk, stopped mid-walk, walk on, two builds, walk off; 36 pieces, 1,099 frames | identical (1e-9, 5e-8); the stream, team, build and route rows equal on every frame. Without Lua frame 0 already differs |
| `lus_small` (new) | two mines (`mines_lus.lua`), a penguin and a crab (`scripts/Critters/*.lua`) walking, stopped and sent on | all four identical; the penguin's walk thread draws from the synced stream (`math.random` in `walk()`), and the stream is equal on all 600 frames (589 differ without Lua) |

`barsim_lua_tests` adds: the `Spring.UnitScript` calls and every kind of
call-in on a hand-written script; every one of the 51 definitions created
with `unit_script` on gets a Lua script, walks, stops, dies and is deleted
with no Lua error and no API gap; the host may be destroyed before the Sim.

Recordings made without a replayed match start give units a `scriptAge`;
with Lua the runner lets those frames pass for the gadgets too (the framework
wakes sleeping threads by frame number), each one `GameFrame` and then the
script tick.

Not compared against Recoil: the Lua weapon call-ins in a fight (the combat
work calls them through `CUnitScript`; nothing in these recordings fires),
`Killed` threads and `Explode`, the transport call-ins (`BeginTransport` and
`QueryTransport` get the core interface's model height where Recoil passes the
passenger's id; BAR's transports are all COB), `EmitSfx` by effect name (the host
numbers the names itself). `corgeo`, `corageo`, the high-level commanders,
`chip`, `dice` and `xmasball` run in the test only.

### A whole match with every gadget (2026-11-22)

`real_opening` is the first recording of a match as BAR plays it: nothing
is given by cheat, team 0's commander is the one BAR's `game_initial_spawn`
spawns at the map's start position, start resources are
`game_team_resources`' (1,000 / 1,000), and the scenario only gives orders:
the commander builds two extractors, two solar collectors and a bot lab
(`corlab`, a Lua-scripted factory), the lab makes a construction bot and an
infantry bot, the construction bot builds an energy converter and reclaims a
tree. The native run loads all of BAR's synced Lua (`"lua": {"gadgets":
"all", "gaia": true, "modOptions": ...}`, written into the native scenario
from the start script the engine ran): 209 gadgets in the handler's list,
the map's LuaGaia, `unit_script` with the Lua unit scripts.

Result, 6,000 frames: no row differs. The synced random stream is at the
engine's position on every frame (13,763 generator steps); team resources
equal on all 5,999 frames compared; all 8 units created on the same frame
with the engine's id; 33,955 build rows, builder, factory and order rows,
the reclaimed tree (gone on frame 5,978 in both), all 22 route changes and
both units leaving the lab equal; positions within 0.000001 elmos. No Lua
error. 0.052 to 0.059 ms per frame in `Sim::Step` (17,000 to 19,000 frames a
second); two runs give byte-identical traces.

What a scenario and a host need for this ("real start"):

- Scenario (oracle side): `"realStart": true`, and a unit with `"startUnit":
  true` is the team's own start unit: the widget gives nothing and sends that
  unit's orders to the commander BAR spawned.
- Runner: with a replayed match start and `game_initial_spawn` among the Lua
  gadgets, the recording's `"otherUnits"` (the start commanders) and
  `"startUnit"` units are left to the gadget and checked afterwards
  (`BARSIM_REAL_START units spawned by BAR's gadgets: 1 of 1 recorded (id,
  def, team, x, z)`). The stun the gadget gives a commander wears off in the
  replayed frames (`Sim::AdvanceIdleUnitDraws`).

What it took, in the order found. Each of these was a real difference
between the host and Recoil, not a property of this recording:

1. The stream is seeded again when the match starts. Recoil's server sends
   `NETMSG_RANDSEED` after loading (`GamePreload`) and before `GameStart`;
   what the game's Lua drew or seeded while loading is gone. BAR's
   `game_autocolors` calls `math.randomseed` while it loads, which left the
   native stream on another seed for the whole match (every vector drawn
   took a different number of tries). The runner now puts the stream back
   where it was once the hosts have loaded, and again after `GamePreload`;
   a host must seed there too (before `GameStart` and before it creates any
   unit itself).
2. Teams start at the map's start positions (`mapinfo.lua`,
   `teams[n].startPos`, as `CGameSetup::LoadStartPositions` gives them with
   fixed start positions); the host reads them when a team was given none.
   Before, the commander was spawned at (0, 0).
3. `SetExtraCallins` dropped the caller's `featureDestroyed` and
   `unitDestroyed` hooks, so the `gfx_reclaim_fx` stand-in fell silent as
   soon as any Lua ran; and the `pve_supply_drops` stand-in of the replayed
   frames kept drawing beside the Lua gadget. Both fixed: a stand-in works
   exactly when its gadget is not loaded.
4. A tree the Sim fells itself is reported to the gadgets as destroyed at
   that moment (BAR's `gfx_tree_feller` destroys the tree and puts a copy in
   its place; `gfx_reclaim_fx` draws 45 numbers for it) and not again when
   it finally goes (in Recoil the copy is under ground by then and draws
   nothing).
5. `Spring.GetSideData` (the game's `gamedata/sidedata.lua`) is implemented.

The same mode on the recordings made before (`--lua=all --lua-gaia`; the
start commander of each is then BAR's own spawn): see the table under
"Recordings with Lua on" below.

`--lua-rng-trace` prints every `math.random` call with the frame, the
stream position and the calling file; together with `"syncedRng": {"follow":
true}` that is how item 1 was found (one gadget added at a time to the
verified set).

The 209 gadgets in that match (`tmp/sim-oracle/lua2/gadget_table.tsv` has
the row for each; which call-ins a gadget waits for is read from its source,
not measured):

| Gadgets | Status |
| --- | --- |
| 152 | run without an error. 87 of them get every call-in they define; 36 also define damage, projectile, explosion or line-of-sight call-ins (`UnitPreDamaged` 19 gadgets, `UnitDamaged` 14, `ProjectileCreated` 9, `ProjectileDestroyed` 6, `Explosion` 5, ...), which nothing makes yet; 29 also define other call-ins the host does not make (`RecvLuaMsg` 22 gadgets in all, `UnitGiven` 15, `UnitTaken` 14, `UnitLoaded` / `UnitUnloaded`, `AllowUnitTransfer`, `AllowResourceTransfer`, `TeamDied`, `UnitCmdDone`, `UnitIdle`, `GameOver`) |
| 57 | load and then do nothing in this match: 20 define no synced call-in after `Initialize`, 14 only combat or line-of-sight call-ins, 23 only call-ins the host does not make yet (the broadcast and debug gadgets on `RecvLuaMsg`, the sharing rules on `AllowResourceTransfer` / `AllowUnitTransfer`, the transport rules) |
| 0 | raise an error |
| 63 files | not in the handler's list: unsynced only, disabled, or removed themselves in `Initialize` |

API gaps met in that match (calls, kind, function, callers): 1,338 stubbed
`GetUnitDefDimensions` (`map_lava`, `unit_attached_con_turret`, `gfx_wade_fx`);
18 stubbed `SetUnitBlocking` on a structure; 18 stubbed `SpawnCEG`; 8 missing
`GetUnitWorkerTask` (`unit_resurrected`); 8 stubbed `SetUnitWeaponState`
(`unit_continuous_aim`, `gaia_critters`); 7 stubbed `AssignMouseCursor`; 2
stubbed `GetUnitPosition` mid / aim; 2 missing `TransferTeamMaxUnits`; 1
stubbed `SendLuaRulesMsg`; 1 stubbed `SetExperienceGrade`. None of them
changes a compared row here; each can once the thing it stands for matters
(model bounds for lava and wading, weapon state once weapons fire).

Not done of what a full match needs: the call-ins listed as not made below;
`GetUnitsIn*` in quad-field order; `AllowCommand` for the orders a factory
hands its units; `KillTeam`, `TransferTeamMaxUnits`, `GetUnitWorkerTask`,
`SetUnitCollisionVolumeData`, `SpawnCEG` as an event; an opponent (BAR's
SimpleAI); anything that fights. A subset of gadgets is still only valid as
described above ("A subset of gadgets is not always a valid BAR").

### BAR's SimpleAI as an opponent (2026-11-22)

A team can be played by a Lua AI as in Recoil: the start script's `[aiN]`
section names a short name listed in the game's `LuaAI.lua`, and the game's
own gadget (`luarules/gadgets/ai_simpleai.lua`, unchanged) plays every team
whose `Spring.GetTeamLuaAI` begins with `SimpleAI`. For a host that is
`TeamSetup{isAI = true, luaAI = "SimpleAI"}`; `Spring.GetTeamLuaAI`,
`GetAIInfo`, `GetTeamInfo`'s fourth value and `GetPlayerList` / `GetPlayerInfo`
(`HostConfig::spectator`) answer as `LuaSyncedRead` does.

Two recordings, both from the match's first frame (`"fromStart": true`:
scenario frame 0 is engine frame 0, nothing is given, every unit is BAR's own
spawn; `"matchTeams"` writes the start script, AIs included; the native run
steps every frame from frame 0 and is never put on the engine's stream):

| Recording | Match | Result over 6,000 frames |
| --- | --- | --- |
| `ai_simple_vs_idle` | a player (team 0, Cortex) who gives no order against SimpleAI (team 1, Armada); the recorder is the player and sees the AI's units through the `globallos` cheat, not its resources or orders | the AI builds 3 extractors, 6 wind generators, 6 solar collectors, a bot lab and from it 2 rez bots, 3 `armpw`, an `armwar`, an `armrock` and a flea: all 21 units with the engine's ids, definitions and positions, each on the engine's frame (the widget sees another team's unit one frame after it is created; the 21 are all that one frame behind). 58,754 rows of health, build progress and position (every unit, every frame): 57,612 equal; the flea is 0.0005 elmos off from frame 4,857 (1,142 rows; the position drift of slice 1). 13 trees and rocks reclaimed by the rez bots: 1,503 rows equal. The player's resources: 5,999 frames equal. Stream: equal on 5,909 of 5,954 frames; from frame 5,086 to 5,130 the native stream is 3 to 21 steps ahead and then equal again to the end (35,057 steps in both). Nothing has been shot at by frame 6,000 |
| `ai_simple_duel` | SimpleAI against itself (Cortex, Armada), recorded by a spectator, who sees both teams' resources and orders | exact up to frame 2,455: 13 units on the same frames with the same ids (both commanders' extractors, solar collectors, wind generators, an aircraft plant and a hovercraft platform), both teams' resource rows and the stream equal on every frame. On frame 2,456 the aircraft plant starts its first aircraft; when this was written the Sim had none (now: equal to frame 4,921, "Aircraft") |

The stream difference of `ai_simple_vs_idle`: the commander's order for a
solar collector stands on a tree; it reclaims the tree and then starts the
build. Natively the build frame is created in the commander's slow update of
frame 5,085, before the weapons' draws of that frame (9 steps: a vector that
took three tries there); Recoil creates it one step of the frame order later
(3 steps at the start of frame 5,086). From there each drawn vector may take
another number of tries in the two runs, until the difference happens to be
zero again. No compared row differs. Not fixed: it is the order of
`CBuilderCAI::ExecuteBuildCmd` after a reclaim inside a frame, in the core.

Which seed gives which factory was found natively (the AI picks its first
factory at random among bot lab, vehicle plant, aircraft plant and hovercraft
platform): seeds 1, 6, 7 and 8 give the player's opponent a bot lab or a
vehicle plant. `"seed"` in the scenario is the start script's `fixedrngseed`.

What it took, in the order found (each a difference between the host or the
core and Recoil):

1. A stunned unit takes orders and does nothing with them (BAR stuns each
   commander for three seconds as it spawns, and the AI orders it on frame
   0). `CCommandAI::GiveAllowedCommand`, `ExecuteInsert`, `FinishCommand`,
   `CBuilderCAI::SlowUpdate` and `CGroundMoveType::UpdateOwnerAccelAndHeading`
   now have Recoil's `IsStunned()` checks (`builder_cai.cpp`,
   `ground_move.cpp`).
2. `Spring.TestBuildOrder` and `Spring.GetUnitNearestEnemy` did not exist
   (16,116 and 800 calls); the AI could not place anything but extractors.
3. `Spring.GetUnitsIn*` answered in ascending id order. They now ask the
   Sim's quad field (`CQuadField::GetUnitsExact` over the shape's rectangle,
   then the shape test on each unit's mid position, as `LuaSyncedRead`):
   the AI picks `units[random(1, #units)]`.
4. `Spring.GetTeamUnits` and `GetAllUnits` answered sorted by id. Recoil
   lists a team's units in creation order with the last unit moved into the
   place of a deleted one (`spring::VectorErase`), and all units in creation
   order; the host keeps the team lists (in its hashed state).
5. `Spring.GetUnitHealth`'s paralysis and `GetUnitIsStunned` were constants.

New in the core for this (all in `script_move.cpp`, declared in `sim.h`):
`GetUnitsInRectangle`, `GetFeaturesInRectangle`, `GetUnitMidPos`,
`GetUnitAimPos`, `GetClosestEnemyUnitNoLosTest`, `SetFeatureHeading`,
`ActiveUnits()`.

Not compared: the AI under attack (its commander's D-gun orders, constructors
reclaiming enemies), `SimpleDefenderAI` and `SimpleConstructorAI`, an AI with
aircraft or hovercraft, the AI's orders and resources in the match against a
player (a player's widget cannot read them; the duel has them up to frame
2,455). `GetUnitNearestEnemy` with a line-of-sight test treats every enemy as
seen (the Sim has no line of sight) and counts as a stub when it answers a
unit; that never happened in these recordings.

API gaps met in `ai_simple_vs_idle` (calls, kind, function, callers): 1,338
stubbed `GetUnitDefDimensions` (`map_lava`, `unit_attached_con_turret`,
`gfx_wade_fx`); 39 stubbed `SetUnitBlocking` on a structure; 24 stubbed
`SetUnitWeaponState` (`unit_continuous_aim`, `unit_preaim`); 21 missing
`GetUnitWorkerTask` (`unit_resurrected`); 7 stubbed `AssignMouseCursor`; 1
stubbed `SendLuaRulesMsg`; 1 stubbed `SetExperienceGrade`. `SpawnCEG` (303
calls) is now an event for the client (`LuaHost::TakeEffectEvents`);
`TransferTeamMaxUnits` (`game_dynamic_maxunits`: every team gets 2,000 units,
Gaia the rest, as the recordings' headers show), `SetUnitCollisionVolumeData`,
`SetUnitPieceCollisionVolumeData` and `SetUnitMidAndAimPos` are implemented
on the Sim's combat state.

Regression after this pass (same binary, `--lua=none` and `--lua=all
--lua-gaia`, comparison text against `tmp/sim-oracle/lua2/final/`): all 79
earlier recordings under `traces/` that have a native scenario and all 10
under `traces-rng/` are byte for byte what they were, in both modes. The
five under `traces-combat/` have no earlier all-gadgets text to compare with
and the combat code under them is being changed by the weapons work; they
were run and are listed in the hand-over, not here.

Still not done of the list this pass was given: `UnitIdle`, `UnitCmdDone`,
`UnitGiven` / `UnitTaken`, `RecvLuaMsg`, `AllowCommand` for the orders a
factory hands its units, `GetUnitWorkerTask`, `GetUnitDefDimensions` from
the model, `SetUnitBlocking` on structures, `KillTeam`, `SendLuaRulesMsg`,
`SetExperienceGrade`, the weapon-state calls; team death and `GameOver`; the
effect gadgets in place of the combat stand-ins (the damage call-ins are not
wired to `SetCombatCallins`); the re-recordings of `script_mix`, `eco_enemy`
and `eco_share` and the default mode of the oracle; thread state in
`StateHash()`, the heap digest, the rapid-pool VFS and native definitions.

Debugging aids added on the way: `BARSIM_LUA_FRAME_EVAL='return ...'` runs a
chunk after every `GameFrame` and prints what it returns;
`BARSIM_LUA_CALLIN_TRACE=first-last` prints every call-in of those frames
with the stream's position before it.

### The end of a match (2026-11-23)

Who loses and when a match is over is BAR's own Lua (`game_end`,
`game_team_com_ends`, `game_team_death_effect`, `game_selfd_resign`,
`game_dynamic_maxunits`; the mod options `deathmode`, `fixedallies`,
`shareddynamicalliancevictory` are theirs). The engine's part is small and is
now in the core (`team.cpp`):

- `Sim::KillTeam(team, gaiaTeam)` is `CTeam::Died`: the listener hears
  `TeamDied` while the team still counts as alive, then the team's unit limit
  goes to the living teams of its ally team (`CTeamHandler::
  UpdateTeamUnitLimitsOnDeath`; none left: the limit is 0, so a dead team
  starts nothing more) and the team is dead. Its units and resources stay:
  what becomes of them is the game's business. BAR neutralises them and
  destroys them over the next seconds on frames it draws from the synced
  stream (`GG.wipeoutAllyTeam`), commanders with a wreck, the rest as a
  self-destruct. Gaia never dies.
- `Sim::GameOver(winningAllyTeams)` is `CGame::GameEnd`: the first call
  decides, the listener hears `GameOver`. The simulation goes on, as Recoil's
  does.
- `Sim::GetGameResult()` is what a client reads: `over`, `frame`,
  `winningAllyTeams` (empty: undecided) and `teamDeaths` (team, frame) in
  order. The result is part of `StateHash()` once the match is over (not
  before, so earlier hashes stand); a team's `isDead` and unit limit always
  were.

The host: `Spring.KillTeam`, `Spring.GameOver` (only valid ally teams count;
it answers how many), the call-ins `TeamDied(teamID)`, `GameOver({allyTeam,
...})` and `PlayerChanged(playerID)`: the players of a team that dies become
spectators before `TeamDied` (`CPlayer::StartSpectating`), which is what
`Spring.GetPlayerInfo` and `GetPlayerList` then answer for the one local
player. `Spring.GetUnitSelfDTime`, `UnitWeaponHoldFire` and `SetUnitNeutral`
on the Sim's own state came with it (the wipe-out uses them);
(Since "Closing the differences" `Spring.GetTeamStatsHistory` is implemented.)
`Spring.GetTeamStatsHistory` is a counted stub with one entry of zeros (the
Sim keeps no team statistics; only BAR's end-of-game awards read it).

Two recordings, both real matches from their first frame with every gadget:

| Recording | Match | Result |
| --- | --- | --- |
| `end_player_selfd` (2,300 frames) | a player (team 0) against SimpleAI; the player's commander builds an extractor and two solar collectors, walks off and self-destructs on frame 1,500 | the commander dies on frame 1,651 and team 0 with it (`TeamDied` in the next frame's `GameFrame`) in both runs; its three structures are blown up on frames 1,694, 1,703 and 1,713 in both; `GameOver` for ally team 1 on frame 1,823 in both. Synced stream: 0 of 2,254 frames differ (7,983 steps in both). Team rows equal but for one row (the recorder turns spectator on that frame and reads the dead team's share levels as 0); 11,881 build rows, both features and all projectiles equal |
| `end_ai_selfd` (1,900 frames) | SimpleAI against itself, a spectator records; team 1's commander is told to self-destruct on frame 900 | commander and three structures in its blast die on frame 1,050, team 1 dies there, `GameOver` for ally team 0 on frame 1,195, all in both runs. Stream: 0 of 1,854 frames differ (5,603 steps). All three teams' resource rows equal on 1,899 frames; 7 of 7 units created on the same frame with the same id; 6,504 build rows equal |

Found on the way: the widget wrote each team's unit limit as it stood when
the recording ended (0 for a team that had died), which the native scenario
then set from the start: the limit is now taken at scenario frame 0.

What a row of a recording can and cannot say about a frame's start. The
oracle's widget reads its row for frame n in its own `GameFrame(n)`, after
the gadgets' `GameFrame(n)`; the native runner writes its row after the frame
is simulated. Something a gadget does in `GameFrame` (BAR kills a team there,
destroys a wiped-out team's units there, moves a sinking tree there)
therefore shows one row earlier in Recoil's trace than what happens while the
frame is simulated. The Sim marks such events (`UnitEvent::atFrameStart`,
`TeamDeath::atFrameStart`, `GameResult::atFrameStart`), the runner writes
them under `"ud0"`, `"td0"`, `"go0"` and `compare_traces.py` counts them a
frame back; for feature rows it reports how many of the differing rows are
exactly the native row of the next frame.

### Damage, order and message call-ins (2026-11-23)

Made now, each with Recoil's arguments and in its place:

| Call-in | Where the core makes it | Arguments as in |
| --- | --- | --- |
| `UnitPreDamaged`, `UnitDamaged` | `CUnit::DoDamage` (`damage.cpp`) | `CSyncedLuaHandle::UnitPreDamaged` (the attacker's three values only when there is one; answers `newDamage, impulseMult`, both 0 drops the damage), `CLuaHandle::UnitDamaged` (attacker or three nils) |
| `FeaturePreDamaged`, `FeatureDamaged` | `CFeature::DoDamage` (`feature_damage.cpp`) | the same pair for features |
| `Explosion` | `CGameHelper::Explosion`, before any damage | watched weapon definitions only, never a piece of debris; owner or nil, projectile id |
| `ProjectileCreated`, `ProjectileDestroyed` | `CProjectileHandler::AddProjectile` / `DestroyProjectile` (`projectile.cpp`) | watched weapon definitions, and the pieces of dead units when `Script.SetWatchProjectile(-1, true)` |
| `AllowWeaponTargetCheck`, `AllowWeaponTarget`, `AllowFeatureCreation` | where `CombatCallins` asked before | watched weapon definitions (the two target call-ins); weapon numbers count from 1 in Lua |
| `UnitDestroyed` | as before | the attacker when there is one, and the cause Recoil names: a weapon definition id, or `-DAMAGE_*` (self-destruct -10, reclaimed -12, factory cancel -16, decay -19, `Spring.DestroyUnit` -21, ...), 0 when the engine names none |
| `UnitCmdDone`, `UnitIdle` | `CCommandAI::FinishCommand` (`builder_cai.cpp`) | the order that left the queue; idle when the queue is empty after it |
| `AllowCommand`, `UnitCommand` for an order the engine gives | `CFactory::AssignBuildeeOrders`, `SendToEmptySpot` (`Sim::GiveCommandSynced`) | player -1, `fromSynced` true, `fromLua` false |
| `RecvLuaMsg` | before the next frame's `GameFrame` | `Spring.SendLuaRulesMsg` from synced code and `LuaHost::SendLuaRulesMsg(msg, player)` from a client (Recoil sends both over the net) |
| `AllowResourceTransfer`, `AllowResourceLevel` | `LuaHost::ShareResources`, `LuaHost::SetShareLevel` | what Recoil asks when a player shares or sets a share level (`NetCommands.cpp`); a client calls these two instead of the Sim's own |
| `TeamDied`, `GameOver`, `PlayerChanged` | see above | |

How they reach the host: `Sim::Listener` gained the virtuals
(`UnitPreDamaged` ... `AllowWeaponTarget`, `ProjectileCreated` /
`Destroyed`, `UnitCmdDone`, `UnitIdle`, `TeamDied`, `GameOver`). The combat
questions are asked of the callins a host gave `Sim::SetCombatCallins` (the
stand-ins) first and of the listener after them
(`Sim::ComposeCombatCallins`, `script_move.cpp`): a binding keeps calling
`SetCombatCallins` as before and does not have to know of the host.

`Script.SetWatchUnit`, `SetWatchFeature`, `SetWatchExplosion`,
`SetWatchProjectile`, `SetWatchAllowTarget`, `SetWatchWeapon` (the last sets
the three weapon masks, `GetWatchWeapon` answers whether any is set) and
their `GetWatch*` are Recoil's masks per definition id; an id out of range
is ignored.

Not made, with the reason: `UnitGiven` / `UnitTaken` / `AllowUnitTransfer`
(the Sim has no `CUnit::ChangeTeam`: a unit cannot change team yet);
`TerraformComplete` (never asked in the recordings; the hook in
`CBuilder::Update` is missing); `MoveCtrlNotify` (the Sim's
`CScriptMoveType` has none of the settings that notify: no ground tracking,
no limits); `ShieldPreDamaged` (no shields; nothing to hook yet);
`UnitUnitCollision`, `UnitFeatureCollision`, `UnitMoveFailed` (the watch
masks are kept, the collision code does not ask); `CommandFallback`;
the line-of-sight call-ins.

`barsim_lua_tests` checks the order and arguments of all of the above on a
small match (team death and its unit limits, a second `GameOver` ignored,
both pre-damage answers, the watch masks, a round trip of the seven values
of `GetUnitBlocking` / `SetUnitBlocking`).

### BAR's combat gadgets themselves (2026-11-23)

With the damage call-ins made, the stand-ins of `command_gadgets.cpp` are not
needed when BAR's Lua runs, and each has its own switch: before it acts a
stand-in asks `BarGadgets::RealGadgetRuns(sim, "<gadget file>")`, which asks
the Sim's listener (`Sim::Listener::RunsGadget`; the Lua host answers for
every gadget file BAR's handler has loaded), and does nothing when the real
gadget is there. A host may leave its chosen stand-ins enabled when it turns
Lua on. The runner also leaves their names out (`luaRuns(name)`), which is
the only switch for the three stand-ins that are not asked each time:
`SetFactoryUnblocking` (`unit_factory_unblocking`) and
`BarFrameGadgets`' `unit_preaim`, `unit_continuous_aim` (off with Lua
now that `Spring.SetUnitWeaponState` reaches the Sim's weapons). With
`--lua=all` none acts.

| Gadget (real, in Lua) | What it needed from the host |
| --- | --- |
| `gfx_tree_feller` | `FeaturePreDamaged`, `Spring.SpawnExplosion` (table and positional form), `SetFeatureResources`, `SetFeatureBlocking` with all seven values, `GetProjectilePosition` / `Velocity`, the feature's real direction vectors. Trees burn: the fire's draws, its explosions and the trees it lights come out as in Recoil (the gadget walks a Lua table with `pairs`; the VM is Recoil's) |
| `unit_tombstones` | the gravestone's tilt: `Get/SetFeatureRotation` now read and set the Sim's own direction vectors of the feature (`FeatureCombatState::frontdir`, `rightdir`, `updir`, which its hit volume turns with; `Sim::SetFeatureDirVectors`). Before, the host answered an upright feature where Recoil's leans with the ground, which put the stone's heading off by 2 to 4 units and its damage off by 0.005 |
| `map_explosion_deformation_fix`, `unit_prevent_nanoframe_blocking_hax` | `GetUnitBlocking` with the real seven values and `SetUnitBlocking` setting them (`blockHeightChanges`, the projectile and ray bits). Before, a structure kept the ground under it: 0.53 elmos of crater, 191 rows of a wreck's height in `selfd_wrecks` |
| `unit_collision_damage_behavior`, `mo_preventcombomb`, `unit_death_animations`, `unit_dynamic_collision_volume` | `UnitPreDamaged` and what was there before |
| `gfx_reclaim_fx`, `fx_reclaim_shards`, `pve_supply_drops` | `FeatureDamaged`; nothing new |
| `unit_footprint_clearance` | nothing new; found because it removes the trees under a structure as it is created, which the stand-in runs never did |
| `feature_debris_physics` | `Spring.SetFeatureMoveCtrl` (the masks) |

The four combat recordings with every gadget (`--lua=all --lua-gaia`), no
stand-in:

| Recording | Before this pass | Now |
| --- | --- | --- |
| `selfd_units` (2,500 frames) | stream off from frame 411 | stream 0 frames differ; unit health 0 of 27,564 rows; 34 projectiles 0 of 3,188 rows; 6 of 6 deaths on the same frame |
| `selfd_wrecks` (1,200) | 191 feature rows, 1 health row | stream 0; health 0 of 3,133 rows; the wreck 0 of 191 rows; projectiles 0 of 725 |
| `selfd_com` (900) | stream off from frame 166 | stream 0 (3,109 steps in both); health 0 of 2,068; the gravestone and the wreck 0 of 1,466 rows; projectiles 0 of 1,928; 7 of 7 deaths |
| `selfd_basic` (2,500) | stream off from frame 177 | stream 0 (14,208 steps); the three burning trees stop blocking and are removed on Recoil's frames (407 / 754, 407 / 761, 759 / 1,107); projectiles 0 of 3,132. 391 feature rows differ and all 391 are the native row of the next frame (the sinking tree is moved in `GameFrame`, see above). Unit health: one hit of 124.78 differs by 0.00012 from frame 760 (1,739 rows) in this recording, 0 of 27,564 rows in a new recording of the same scenario (`selfd_basic_r2`): the old one was made before the widget fix for the creation frame of another team's unit |

What each difference was: the damage call-ins not being made (all four
streams: the tree feller, the reclaim effects and `mo_preventcombomb` draw
in them); `SetUnitBlocking` not reaching structures (`selfd_wrecks`, and
0.53 elmos of terrain in `selfd_units`); the feature rotation
(`selfd_com`); and for `selfd_basic` also the runner handing the map's own
feature placer the recorded feature ids one by one, which shifted every id
after the first tree that was gone before the scenario began (with the id
pool set up the placer now draws from the pool: 1,178 of 1,178 recorded
features with the recorded id).

`selfd_fight_accident` could not be run ("scriptAge grows along the creation
order": the same widget error, the other team's units recorded a frame
young). Its scenario was written back from the recording
(`sim/scenarios/selfd_fight_accident.json`) and recorded again; it runs in
both modes. It is the scenario in which armed units of two teams stand next
to each other and shoot from frame 3 on, so it differs from there until the
weapons work covers it (stream off from frame 3 in both modes); kept for
that work.

### The API after this pass, and what is left (2026-11-23)

New or made real: `KillTeam`, `GameOver`, `GetUnitSelfDTime`,
`UnitWeaponHoldFire`, `SendLuaRulesMsg`, `SpawnExplosion`,
`SetFeatureResources`, `SetFeatureMoveCtrl` (masks), `SetFeatureBlocking`
and `SetUnitBlocking` with all their values (`GetUnitBlocking`,
`GetFeatureBlocking` answer the Sim's), `SetUnitNeutral` on the Sim,
`GetProjectilePosition` / `Velocity` / `DefID` / `OwnerID`, and the
weapon-state calls on the Sim's weapon objects: `Get/SetUnitWeaponState`
(every key `Sim::Get/SetUnitWeaponState` knows, the table form, and the
keyless form), `GetUnitWeaponTarget`, `GetUnitWeaponVectors`. What the
Sim's weapons do not have yet goes through one named adapter per field group
in `api_spring.cpp` (`WeaponAdapterForceAim`, `WeaponAdapterUnknownStateKey`,
`WeaponAdapterGetDamages` / `SetDamages`, `WeaponAdapterFireTest` for
`GetUnitWeaponCanFire`, `TryTarget`, `TestTarget`, `TestRange`,
`HaveFreeLineOfFire`): each counts a stub under its group's name.
`AssignMouseCursor`, `SetCustomCommandDrawData` and `SetFeatureNoSelect`
only concern the UI and are no-ops.

Gaps met in a whole match now (`end_player_selfd`, 2,300 frames, all
gadgets; calls, kind, function): 1,338 stubbed `GetUnitDefDimensions` (still
from radius and height: the model's bounds are in `model_pieces.json` per
piece, summing them as `S3DModel` does was not done because there is no
recorded value to check it against); 16 stubbed `SetUnitSensorRadius`; 9
missing `GetUnitWorkerTask` (21 in `ai_simple_vs_idle`); 6 stubbed
`GetTeamStatsHistory`; 5 stubbed `SetUnitTarget`; 4 stubbed
`GetUnitExperience`; 2 stubbed `SetUnitBlocking` clearing the solid-object
bit (kept and handed back, not read by the Sim's collisions); 1 stubbed
`SetExperienceGrade`; 1 stubbed `SetGlobalLos`. None changes a compared row.

Not done of the list this pass was given: `GetUnitDefDimensions` from the
model, `GetUnitWorkerTask`, `SetExperienceGrade`, `GetFeaturesIn*` in
quad-field order (still ascending ids); `UnitGiven` / `UnitTaken` /
`AllowUnitTransfer` (no unit transfer in the Sim), `TerraformComplete`,
`MoveCtrlNotify`, `ShieldPreDamaged`; crushed trees through the real tree
feller (the core fells them itself); the stream difference of
`ai_simple_vs_idle` on frames 5,086 to 5,130 (unchanged: 45 frames; the
build frame after a tree reclaim is created in the commander's slow update
natively and a step of the frame order later in Recoil; where exactly
Recoil's `CBuilderCAI` starts it was not found); the re-recordings of
`script_mix`, `eco_enemy`, `eco_share` with a real start and "all gadgets"
as the default mode of the oracle and the runner; unit-script threads in
`StateHash()`, the heap digest, a VFS on the rapid pool, native definitions.

(Since the aircraft are in, this is history: "Aircraft".) Done besides:
`ai_simple_duel` is compared up to the first unit the Sim does not simulate. The native trace's header lists the definitions it cannot
simulate (`"unsupportedDefs"`: aircraft), and `compare_traces.py` stops at
the frame Recoil first creates one and says so: "equal up to the first
unsupported unit is all that is compared: frames 0 to 2455". Up to there:
stream 0 of 2,410 frames differ, all three teams' resource rows equal, 13 of
13 units created on the same frame with the same id, 17,044 build rows equal.

Regression after this pass (2026-11-23; every recording under
`tmp/sim-oracle/traces/`, `traces-rng/` and `traces-combat/` with a native
scenario, `--lua=none` and `--lua=all --lua-gaia`, comparison text against
the previous gate `tmp/sim-oracle/lua3/final/`; the weapons work changed the
core in the same days, which is where the improved positions come from):

| Set, mode | Same text | Fewer differing rows | More | Other text, same counts | New |
| --- | --- | --- | --- | --- | --- |
| `traces`, Lua off | 58 | 11 (`fac_repeat` 13,147 to 0, `fac_corvp`, `fac_vehicle`, `facing_vp`, `queue_repeat`, ...: unit positions that drifted by 0.0005 elmos are exact) | 0 | 12 (the frame a zero maximum is reported on) | 2 (`end_*`: need Lua) |
| `traces`, all gadgets | 56 | 12 (the same, and `ai_simple_duel` now compared to frame 2,455 only) | 0 | 13 (`eco_share`, which needs a real start, among them) | 2 (`end_player_selfd`, `end_ai_selfd`) |
| `traces-rng`, both modes | 8 | 2 (`fac_repeat`, `script_walk`) | 0 | 0 | 0 |
| `traces-combat`, Lua off | 2 | 0 | 0 | 2 (one new line of text) | `selfd_basic_r2`; `selfd_fight_accident` runs now (it was refused) |
| `traces-combat`, all gadgets | 0 | 4 (`selfd_units`, `selfd_wrecks`, `selfd_com`, `selfd_basic`: see above) | 0 | 0 | the same two |

One unit in `selfd_basic_r2` has a midpoint height one float step off on
every frame in both modes (63.2049103 against 63.204906464, an `armck` that
never moves): the core's carried midpoint, not Lua.

### Long AI matches and the leftovers of a match (2026-11-23)

Comparisons of whole matches go much further now (`--lua=all --lua-gaia`, real
gadgets, stream never put anywhere after the match starts):

| Recording | Before | Now |
| --- | --- | --- |
| `ai_simple_vs_idle`, 6,000 frames | stream off on 45 frames (5,086 to 5,130) | stream 0 of 5,954 frames, 58,754 build rows, 1,503 reclaim rows equal |
| `ai_simple_duel`, 6,000 frames | equal to frame 4,858 | stream 0 of 5,954 frames (50,970 steps); 31 of 31 units created on the same frame with the same id; 2 of 2 removed; 95,813 build rows 0 differ. The 30 + 14 differing team rows are SimpleAI setting a team's energy in `GameFrame`, which the oracle's widget sees a row early |
| `traces-left/duel_long_s1`, 15,500 frames (seed 1, projectiles recorded) | - | stream equal to frame 14,399 (236,960 steps); the first difference is a construction aircraft's speed, 9e-6 off at frame 14,356. Both runs end in `GameOver` for ally team 1, natively on frame 15,255, in Recoil on 15,324 |

Causes found, in order:

1. `Spring.DestroyFeature` only marks (`CFeatureHandler::DeleteFeature`); the
   feature goes, and `FeatureDestroyed` is heard, in that frame's feature
   update (`Sim::DeleteFeatureLater`). BAR's `unit_footprint_clearance` does
   this to the tree under a new building: that was the "build frame after a
   tree reclaim" of `ai_simple_vs_idle`.
2. A match recorded by a spectator runs with the fog of war on; the native
   run did not. `run_oracle.py` now writes `"los"` and `"sensorDefs"` for
   them. `GetUnitNearestEnemy` tests line of sight and sight distance.
3. Builders decloak while they level, build, repair and reclaim
   (`CUnit::ScriptDecloak` in four places of `CBuilder`).
4. With `gfx_tree_feller` running a crushed feature takes
   `CSolidObject::Kill`'s lethal damage and the gadget decides; the core's
   own tree felling is for runs without Lua. Crush events are issued newest
   unit first (`GroundMoveSystem`).
5. The map's hardness (600, not 100) was only in recordings with `"combat"`.
6. `LineGroundCol` tests against the stored face normals
   (`CReadMap::faceNormalsSynced`, `Map::faceNormal`), which follow the
   corners only when a crater or levelling is finished: bombs hit the ground
   0.07 elmos elsewhere while it sinks.
7. `Spring.TestMoveOrder` did not exist (`cmd_build_bugger_off`).
8. COB `SET HEADING` turns the unit (three `corbw` at frame 11,288).
9. Reclaiming a unit resets its `restTime` (no auto-heal while reclaimed).

Also: COB `GET KILL_UNIT` kills (crawling bombs), a unit under construction in
a shipyard floats at its definition's waterline, not its move class's.

New calls, in `lua/src/api_match.cpp` over `core/src/unit_admin.cpp`,
`unit_transfer.cpp` and `builder_resurrect.cpp`: `GetUnitExperience`,
`SetUnitExperience`, `AddUnitExperience`, `SetExperienceGrade` and the call-in
`UnitExperience` (BAR's range bonus), `GetUnitWorkerTask`,
`GetProjectileTimeToLive`, `GetUnitDefDimensions` from the model's pieces,
`GetFeaturesInRectangle` / `Sphere` / `Cylinder` (quad order, and a feature's
own radius counts), the three weapon tests and `GetUnitWeaponHaveFreeLineOfFire`,
`SetUnitMaxRange`, `SetUnitBuildSpeed`, `AddUnitImpulse`, `AddFeatureDamage`,
`TestMoveOrder`, `TransferUnit`, `ShareTeamResource`, `Set` / `GetFeatureResurrect`,
capture progress in `Get` / `SetUnitHealth`; call-ins `AllowUnitTransfer`,
`UnitTaken`, `UnitGiven`, `AllowUnitCaptureStep`. The gap report of the long
duel has one entry left: `SetUnitBlocking(not solid)` (2 calls).

Units change hands (`Sim::ChangeUnitTeam` is `CUnit::ChangeTeam` with
`ChangeTeamReset`; a factory's unit under construction goes along;
`Sim::GiveEverythingTo` is `CTeam::GiveEverythingTo`). RESURRECT, CAPTURE and
RESTORE orders are carried out, single and by area.

Recordings (`tmp/sim-oracle/traces-left/`, scenarios of the same names):

| Recording | Result |
| --- | --- |
| `rez_capture` (2,400 frames): a wreck raised and repaired, an enemy solar collector captured, a crater restored | everything equal: stream 0 of 2,400 (13,470 steps), team rows 0 of 2,399, the raised unit on the same frame with the same id (1,662 rows), 10,334 health rows, 7,197 builder rows, the capture on frame 236 in both |
| `cloak_com` (800): commander and spy bot cloak by `unit_cloak` (`CMD_WANT_CLOAK`), walk, build, stand by an enemy, decloak | stream 0 of 800, team energy (upkeep, moving cost) 0 of 799, all 3,995 unit rows |
| `ship_move` (700): five ships and submarines | positions, headings, rest frames and all 21 routes equal (largest error 0.000 elmos). The stream is off from frame 269 by one step; the scenario has no `"teams"` and its commander's start is not reproduced (`BARSIM_REAL_START` 0 of 1), which may be why: not checked. Settled since: stream 0 ("Closing the differences") |
| `ship_yard` (1,500): a shipyard builds a ship and a submarine, a construction ship a tidal generator | everything equal: stream 0 of 1,500, 3 of 3 units, 3,625 build rows |
| `mines_crawlers` (500): mines walked over, crawling bombs | 4 of 4 deaths on the same frame; stream 498 of 500 (off by one on two frames, 206 on); team energy from frame 77: one of armmine2's cloak refusals comes a slow update later natively. Not explained |
| `give_units` (600): what a player shares | not usable: with both teams allied BAR ends the match on frame 198 in Recoil and not natively. Transfers are verified by `rez_capture` (captured) and the unit tests (given), since then equal, with `give_units2` ("Closing the differences") |

`"probe": "return ..."` in a scenario runs a Lua chunk every frame in the
oracle's widget (`"pr"` in the row); `BARSIM_LUA_FRAME_EVAL` runs the same
chunk natively: that is how 2, 5, 6 and 8 were found. The widget writes its
rows to disk as it goes (a 15,500-frame match did not fit in LuaUI's memory).
New runner orders: `raw` (any order id), `shareunit`, `shareres`; a refused
order is named on stderr. The one refused order of `wpn_shield` is an ATTACK
on a unit that died 118 frames before, which Recoil's `AllowedCommand`
refuses too (`attackee == nullptr`); that of `wpn_tanks_fight` is for a unit
that is itself dead by then, which Recoil's `GiveOrderToUnit` ignores.

Tests: `tests/test_transfer.inc` (42 checks). Mutations: 20 changes, 16
caught; the four that pass: `StopBuild` keeping the capture target, which
triangle's face normal `LineGroundCol` reads (no sloped projectile test), the
quad-field removal in a transfer, the neutral flag.

Regression (base: this tree before the pass, with the aircraft work of the
same day; comparison counts): all gadgets, 152 recordings, 121 traces
identical; better: `ai_*`; `wpn_starburst` and the aircraft recordings list
feature rows that were absent before (crushed trees now exist as copies; the
differing rows are the next frame's, see "The end of a match"); none worse
otherwise. Stand-ins: 137 of 152 identical. The `air_torp*`, `air_guard` and
`trans_*` differences are the aircraft work in progress in the same tree.

Not done: engine `kamikaze` (no unit a player can build has it: only raptors;
mines are Lua scripts, crawling bombs COB), `GetTeamStatsHistory` (zeros),
`Get` / `SetUnitWeaponDamages`, `SpawnProjectile` for the remaining classes,
what happens when a player leaves (`PlayerRemoved`, idle players' `/take`),
(GUARD for other units came with the aircraft work, `mobile_guard_cai.cpp`,)
line-of-sight rows with Lua, sensors after a
terrain change, ships fighting each other (torpedoes and depth charges are in
`wpn_torpedo` and `wpn_depthcharge`), the seventeen older uncaught mutations,
more seeds of the long duel (`duel_long_s2`, `duel_long_s6` are written, not recorded).

### Recordings with Lua on (2026-11-22)

Every recording (83 under `tmp/sim-oracle/traces/`, 10 under `traces-rng/`)
run three ways with the same binary and compared with its Recoil trace:
Lua off (`--lua=none`), the thirteen verified gadgets (the twelve above and
`unit_script`), and everything (`--lua=all --lua-gaia`: 209 or 210 gadgets,
the map's LuaGaia, and with a replayed match start BAR's own spawn of the
start commander). "Same" means the comparison text is byte for byte that of
the Lua-off run; for the last column the line about the six geothermal vents
(placed 5 elmos up by the map's own Lua, see above) and the count of
pre-scenario stream corrections are left out.

| | Lua off | 13 gadgets | all gadgets + LuaGaia |
| --- | --- | --- | --- |
| same as Lua off | - | 85 | 79 |
| closer to Recoil than Lua off | - | 8: `fac_stop` (both recordings), `fac_destroyed`, `fac_reclaimed` (death animations), `lua_makr`, `lua_mex_denier`, `real_opening` (the gadgets they need), `lus_small` (the stream) | the same 8 |
| piece poses | `fac_corlab_pieces`, `lus_armcom`, `lus_small` fail (no Lua scripts) | all three pass | all three pass |
| further from Recoil | - | 0 | 2: `eco_enemy`, `eco_share` (two teams, no replayed match start: the sharing and start gadgets act on a team state the recording did not set up) |
| a crushed tree removed a frame or two elsewhere | - | 0 | 4: `feature_trees`, `facing_vp`, `script_walk`, `script_mix` of the older set (no stream position recorded; the frame is a drawn number, as before) |
| synced stream, the 15 recordings that carry one | 0 frames differ in 12; `lus_small` 589, `lua_makr` 600, `lua_mex_denier` 977 | 0 in 14; `lua_makr` 600 (its scenario lists no reclaim-effect stand-in) | 0 frames differ in all 15 |
| could not run | 0 | 0 | 0 (`fac_reclaimed`, `guard_builder`, `mex_yard` and `lus_armcom` could not before: the start gadget took a unit id the scenario wanted; with a real start the commander is the gadget's) |
| Lua errors | - | 4 recordings without a script library, one each (`unit_script`) | those and `unit_dynamic_collision_volume` in the same Sims without models |

Lua off against the comparison texts kept from before this work: 80 of 86
byte for byte; five differ because the kept text was the twelve-gadget run
of a recording that needs gadgets; `fac_stall` lost its nine frames with an
energy difference of 9e-10 (not from this work). The ten `traces-rng`
recordings are byte for byte their recorded comparison.

No default was changed: a recording runs with Lua when its scenario says so
(`real_opening` does, with everything) or the command line does.

Known differences and gaps of the host:

- Call-ins made: `GamePreload`, `GameStart`, `GameFrame`, `UnitCreated`,
  `UnitFinished`, `UnitDestroyed`, `RenderUnitDestroyed`, `UnitFromFactory`,
  `FeatureCreated`, `FeatureDestroyed`, `AllowCommand`, `UnitCommand`,
  `AllowUnitCreation`, `AllowUnitBuildStep`, `AllowFeatureBuildStep`,
  `Shutdown`, and since 2026-11-23 the damage, projectile, order, message
  and match-end call-ins of "Damage, order and message call-ins" above. Not
  made, because the Sim has no hook or no such event yet: `UnitGiven` /
  `UnitTaken`, `AllowUnitTransfer`, `AllowStartPosition`,
  `TerraformComplete`, `MoveCtrlNotify`, `CommandFallback`,
  `ShieldPreDamaged`, the collision and line-of-sight call-ins.
- A gadget that creates or destroys features from inside `FeatureDestroyed`,
  or units from inside a call-in the Sim makes in the middle of a unit loop,
  is not guarded against beyond the unit table being pre-sized
  (`Sim::SetListener`); none of the checked gadgets does.
- `Spring.GetUnitsIn*` answer in quad-field order (see "BAR's SimpleAI as an
  opponent"); `GetFeaturesIn*` still answer in ascending id order
  (`Sim::GetFeaturesInRectangle` is there for the rectangle; the cylinder and
  sphere forms need `CQuadField::GetFeaturesExact(pos, radius)` made public).
  `GetTeamUnitsByDefs`, `GetTeamUnitsSorted` and `GetTeamUnitsCounts` still
  go by id.
- A custom command whose description says `queueing = false` (BAR's
  `WANT_CLOAK`, which the AI sends its commander every 15 frames) is refused
  by the Sim after `AllowCommand` and `UnitCommand`; Recoil calls
  `CommandFallback` for it and leaves the queue alone, which comes to the
  same as long as no gadget answers `CommandFallback`.
- (`UnitDestroyed` names the attacker and the cause, and the orders a factory
  hands a finished unit are asked about, since 2026-11-23.)
- Mid and aim positions are the Sim's (`CSolidObject::midPos`, `aimPos`);
  unit definition dimensions (`GetUnitDefDimensions`) are still derived from
  radius and height.
- A feature Lua turns (`Spring.SetFeatureRotation`, `SetFeatureDirection`:
  BAR's gravestones and falling trees) is turned in the Sim
  (`Sim::SetFeatureDirVectors`: the three direction vectors its hit volume
  uses, and the heading); `api_rotation.cpp` has Recoil's matrix, Euler and
  quaternion code and reads the Sim's vectors back. As in Recoil a feature
  that moves afterwards is put back along the ground (front and right from
  its heading).
- One host has one state. `--lua-gaia` runs LuaGaia as a second host that
  keeps nothing after loading; rules params are not shared between the two,
  and `Script.LuaGaia` / `Script.LuaRules` cross calls are not connected.
- A tree a unit drives over is still felled by the Sim's own rule (the core
  does not send crush damage through `FeaturePreDamaged` with weapon -7), and
  the Sim keeps the tree where BAR's `gfx_tree_feller` destroys it and puts a
  copy with a new id in its place; gadgets hear `FeatureDestroyed` once, when
  the tree is felled. A tree an explosion fells or sets on fire goes through
  the real gadget (see "BAR's combat gadgets themselves").
- `unit_script` needs the script library on the Sim (it asks for each unit's
  pieces): in a Sim without one every Lua-scripted unit logs one error in
  `UnitCreated` and keeps the null script.
- A gadget whose file raises an error while the handler loads is left out and
  the handler is loaded again without it (`LuaHost::LoadFailures`). In Recoil
  it would take LuaRules down; the host keeps going so that one missing
  function does not hide the rest. Side effects of the failed attempt on the
  Sim stay.
- `SendToUnsynced` is counted and digested, not delivered; there is no
  unsynced state.
- Team info (side, leader, Lua AI) and the single player (or spectator) come
  from the scenario or the recorded constants; there are no start boxes,
  native skirmish AIs or player changes.
- The threads of Lua unit scripts are coroutines in the Lua heap and not in
  `StateHash()`; what they do to pieces, animations and unit state is.

Determinism. `Sim::StateHash()` includes what the host holds: every rules
param (game, team, unit, feature), per-unit flags and command descriptions
Lua set, the count and a digest of everything sent with `SendToUnsynced`, and
through the Sim everything a gadget did to it (including the position of the
synced random stream). The Lua heap is not hashed: a gadget's own tables only
matter through what they make the gadget do. Two runs of a recorded scenario
with twelve gadgets give identical traces, hash included, on every frame
(`lua_mex_denier` 1,700 frames, `fac_chain` 4,600, `lua_makr` 1,100), as do
two runs with all gadgets (`fac_chain`, `lua_makr`); `barsim_lua_tests` runs a
small match three times, once with a full garbage collection before every
frame, and requires equal hashes on all 240 frames.

Cost (`--perf`, time inside `Sim::Step`, `fac_chain`, 4,600 frames, Apple
Silicon, three runs each): 0.072 to 0.074 ms per frame without Lua, 0.074 with
the five gadgets, 0.073 to 0.075 with twelve, 0.095 to 0.109 with all 210
(about 13,700, 13,500, 13,400 and 10,000 frames a second). Loading (the three
definition files, 8 MB of JSON, BAR's handler and the gadgets' own start-up)
adds about 0.1 s to the runner's start for five gadgets, 0.2 s for twelve and
0.7 s for all of them.

The binding's three Lua modes (written from the client agent's note, not
re-verified here): the client defaults to all gadgets plus LuaGaia with BAR's
real start; it can also run the verified gadget list or the `barGadgets`
stand-ins without Lua. The match-start state hash through the binding equals
the runner's in all three.

Changes a binding has to follow since the list below was written, third
pass (2026-11-23). `LuaHost` is constructed as before; `HostConfig` and
`TeamSetup` are unchanged:

- The match result: `sim.GetGameResult()` (`over`, `frame`,
  `winningAllyTeams`, `teamDeaths`). Read it once per frame after `Step()`.
  With `allGadgets` BAR's own rules decide it (commander ends, `deathmode`):
  the client's stand-in rule (local commander dead means defeat) can go. The
  local player has lost when his team is in `teamDeaths` (BAR then blows up
  what he has left), the match is over when `over` is set, and he has won
  when his ally team is among `winningAllyTeams`.
- Combat call-ins: keep calling `sim.SetCombatCallins(standIns)`; the Sim
  asks the stand-ins and then the host (`Sim::ComposeCombatCallins`). The
  `BarGadgets` stand-ins switch themselves off one by one when the host runs
  the gadget (`BarGadgets::RealGadgetRuns`), so `set_bar_gadgets` may keep
  its list. The Sim's own three flags do not: with `unit_preaim`,
  `unit_continuous_aim` or `unit_factory_unblocking` among the Lua gadgets
  (they are, with `allGadgets`) leave those two `BarFrameGadgets` and
  `SetFactoryUnblocking` off, as the runner does.
- `StateHash()` with Lua on changes with this pass: the host's flag for a
  local player who became a spectator, the solid-object bit Lua cleared on a
  unit, and through the Sim the match result (once over) and everything the
  now-called gadgets do.
- A feature's rotation for drawing: `Feature::cs.frontdir`, `rightdir`,
  `updir` (gravestones lean, falling trees turn); `heading` alone is no
  longer the whole of it.
- `host.SendLuaRulesMsg(msg)` for what the UI sends to LuaRules;
  `host.ShareResources(from, to, metal, energy)` and `host.SetShareLevel(team,
  metal, energy)` for the player's sharing, so that BAR's sharing rules are
  asked (`AllowResourceTransfer`, `AllowResourceLevel`).
- `Sim::UnitEvent` gained `weaponDefId` and `atFrameStart`;
  `Sim::KillUnitBy` a fifth argument (default 0); `Sim::Listener` new
  virtuals with defaults (a binding with its own listener needs no change).
- `Spring.GetGameFrame()` answers 0 while a host loads (Recoil loads LuaRules
  before the match): a host created on a Sim that is already at a later
  frame no longer looks like a `/luarules reload` to the gadgets (BAR's
  `game_team_com_ends` then killed every ally team without a commander).

Second pass (2026-11-22). Nothing in the order of construction changed:

- `TeamSetup` gained `aiName` (after `luaAI`); `HostConfig` gained
  `spectator` (after `playerTeam`). Both default to what was there before.
  A team played by BAR's SimpleAI is `isAI = true, luaAI = "SimpleAI"` with
  `leader` the hosting player (0); nothing else is needed, the gadget does
  the rest from `GameFrame`.
- The pathfinder no longer keeps a number that depends on the map's size in
  a static (`QTNode::MAX_DEPTH`): a second `Sim` on a map of another size
  (the client's scratch state for effect names) changed the routes and the
  state hash of the first. Sims and hosts are independent now; the scratch
  state may be created at any time (`barsim_lua_tests`: a match's hashes with
  and without another host alive, created before or during the match).
- `StateHash()` with Lua on changes with this pass: the host's team unit
  lists and the direction vectors Lua gave features are in it.
- `host.TakeEffectEvents()` (new): the `Spring.SpawnCEG` effects since the
  last call (`frame`, generator `name`, `pos`, `dir`, `radius`, `damage`),
  for `effect_event_received`. Take them once per frame after `Step()`.
- `Spring.GetFeatureRotation`, `GetFeatureDirection`, `SetFeatureRotation`,
  `SetFeatureDirection` and `GetUnitRotation` exist (`unit_tombstones` no
  longer raises an error when a commander dies).

What the Godot side needs to turn Lua on (nothing under `godot/` or
`sim/godot/` was changed):

1. Link `barsim_lua` (which brings `barsim_luavm`) into the GDExtension:
   `sim/godot/CMakeLists.txt` pulls in `sim/CMakeLists.txt`, where both
   targets exist but are excluded from the default build; add
   `target_link_libraries(<binding> PRIVATE barsim_lua)`.
2. Hold one `barsim::lua::LuaHost` next to the binding's `Sim` and create it
   in match set-up after `Sim::Init`, the ally teams, the metal map and the
   script library, and before any feature or unit: `host.Init(sim, config,
   error, callins)`, where `callins` are the binding's own construction
   call-ins (today `BarGadgets::Install`; with Lua the five stand-ins are left
   off and `set_bar_gadgets` becomes the list of Lua gadgets). The host sets
   the Sim's listener and construction call-ins itself.
3. `HostConfig`: `vfsDir` = `sim/data.nosync/vfs`, `luaDefsDir` =
   `sim/data.nosync/lua` (both next to `defs.json`, so
   `native_match_options_v1.gd` can derive them from `scripts_dir`), `gadgets`
   (start with the twelve of the table above plus `unit_script`, which needs
   the script library set on the Sim first: it is what gives `armcom`,
   `corlab`, `coralab` and the other 48 Lua-scripted definitions their real
   scripts; their piece poses are on the unit's `CUnitScript` (`localModel`,
   `GetPieceMatrix`) exactly as for COB units), `modOptions` as strings (BAR
   fills its defaults; `startmetal`, `startenergy`, `startmetalstorage`,
   `startenergystorage` replace the start values `native_match_options_v1.gd`
   hard-codes today, which must then not be set again after `GameStart`),
   `teams` (number, ally team, side, leader, `isAI` and `luaAI` for a team a
   Lua AI plays) and `gaiaTeam`, `playerTeam`, `spectator`.
4. Seed the stream once all Lua has loaded and before anything of the match
   is created: `sim.SetSyncedRandomSeed(matchSeed)` right after `host.Init`
   (and after the LuaGaia host, if one runs), before the binding creates a
   unit. That is Recoil's `NETMSG_RANDSEED`: BAR's Lua seeds and draws from
   the stream while it loads (`game_autocolors` calls `math.randomseed`), and
   without it the match runs on another stream than Recoil's. Then, just
   before the first `Sim::Step()` (frame 0), call `host.GamePreload()` and
   `host.GameStart()`. Do not seed between those two once units exist: their
   creation draws are on the stream already (seeding there, which an earlier
   version of this list asked for, puts the wind's first target and
   everything after it on other numbers; the runner saves seed and position
   before `GamePreload` and puts them back after it, so that only what
   `GamePreload` itself drew is dropped). Everything else arrives through
   the Sim.
   With `game_initial_spawn` among the gadgets (it is, with `allGadgets`),
   `GameStart` spawns each team's commander at the team's start position
   (the map's, read by the host; or `TeamSetup` once it carries one) and
   stuns it for three seconds: the binding must then not create start units
   itself, and `game_team_resources` sets the start resources.
5. For the map's features, either keep `create_feature_above` as now (and
   add `map_geofix` to the gadgets only if the vents are created 5 elmos up
   too), or run LuaGaia (`HostConfig::handle = "LuaGaia"`, `secondary = true`)
   in place of the feature loop.
6. The match result is `sim.GetGameResult()` (see the third pass above).
   New binding calls worth exposing: `lua_errors()` (`host.Errors()`),
   `lua_api_gaps()` (`host.ApiGapReport()`), and for the client's UI the rules
   params (`Spring.GetTeamRulesParam` is how BAR's widgets read `mmLevel`,
   `mmCapacity`, `mmUse`): `host.RunString` can read any of them today.
7. The state hash changes when Lua is on (rules params are in it), so the
   adapter tests that compare a hash with the runner's must run both with the
   same `lua` setting.
8. Destroy the host before or after the Sim, either works; a host destroyed
   first leaves its Lua unit scripts in the Sim as scripts that do nothing.
9. Nothing in the binding has to know about Lua unit scripts: the stand-ins
   stop per unit when `unit_script` creates its script. The binding's own
   checks of `IsCob()` (if any) should treat `IsLua()` scripts as scripted.

### Closing the differences (2026-11-23, later)

**Sampling or real.** The oracle widget writes a row in its own
`GameFrame(n)`, after BAR's gadgets have run theirs; the native row of frame
n - 1 is written before that. `barsim_run --sample=widget` writes the native
row at the widget's moment instead (compare with `--shift 1` as before). What
is left with it is a real difference. The default is unchanged (traces byte
for byte as before).

Found and fixed, by what recorded it:

| recording | what was wrong natively |
| --- | --- |
| `duel_long_s1` | a builder aims from the carried midpoint; `asin` bits; `SetNextWayPoint` tests one square of each waypoint, not the footprint |
| `duel_long_s2` | crashing aircraft could be reclaimed; the model's bounding box is refreshed on slow updates only; `UnitTrapCheckSystem` (a wreck next to a standing unit: `unit_trap_check.cpp`); `SetProjectileTimeToLive` / `Gravity` |
| `duel_redcomet` | `CLightningCannon` leads no target (`GetPredictedImpactTime` is 0) |
| `duel_titan` | RECLAIM, REPAIR and CAPTURE on a unit outside the map are refused |
| `duel_comet` | `Spring.SetUnitMidAndAimPos` takes the unit out of the quad field and puts it back: it goes to the end of its cells, which is the order `GetUnitsInCylinder` and every other query gives (found with "unitProbes", the new "qp" rows) |
| `duel_legion` | a ground unit against a moving (sinking, thrown) wreck pushes both apart (`feature_push.cpp`) |
| `give_units2`, `los_terrain`, `los_real` | the map's Lua set the teams' ally teams back to the recorded constants' (allied teams were enemies); `Spring.CreateUnit` ignored the unit limit; `SetAllyTeamStartBox`; Gaia's team number in a spectator's recording (runner) |
| `mines_crawlers` | `SetUnitBlocking` on structures |
| `duel_stats` | its scenario lacked `"combat": true`: with it all 9,000 probe rows are equal |

Recordings against Recoil, `--lua=all --lua-gaia --sample=widget` (all in
`tmp/sim-oracle/traces-left/`):

| recording | frames | result |
| --- | --- | --- |
| `duel_long_s1` (Angel Crossing) | 15,500, to game over | stream, resources, 114 units created, 63 removed, projectiles (21,027 rows), weapons, features, orders: 0 differ; 902 of 903 routes (settled since: see "Lockstep, Legion, and what was left") |
| `duel_long_s2`, `duel_long_s6` (neither ends) | 30,000 | stream and all rows compared 0 differ (s2: 205 units, 1,466 routes; s6: 225 units, 1,782 of 1,783 routes) |
| `duel_redcomet` (neither run ends) | 30,000 | 0 differ: 189 units, 1,688 routes, 31,247 projectile rows |
| `duel_titan` (neither run ends) | 30,000 | 0 differ: 235 units, 1,497 routes, 54,530 projectile rows (one feature speed at the ninth printed decimal: the recorder prints nine, 0.0087890625 has ten) |
| `duel_comet` (neither run ends) | 30,000 | stream and all rows 0 differ: 175 units, 29,878 projectile rows; 4 of 1,483 routes of one unit (1039, from 14,095) differ by when they are refreshed (settled since) |
| `duel_legion` (Legion against Armada) | 20,000 | equal to frame 11,923 (80 units created). At 11,919 a Goblin whose target died takes a solar collector natively and, by the direction of its shot, a wind generator in Recoil; the two would swap if the collector were on radar but not in sight. Settled since: equal through all 20,000 frames, see "Lockstep, Legion, and what was left" |
| `duel_stats` | 9,000 | 0 differ, team statistics included |
| `ship_move`, `ship_move2`, `ship_fight`, `ship_sub`, `air_torp`, `mines_crawlers`, `give_units2`, `end_resign`, `hover_hit` | 500 to 1,854 | stream 0 and all rows 0, but for ships' mid and aim heights by one float step (30 to 1,729 rows, 2e-6) |
| `los_terrain`, `los_real` (every gadget, craters, radar, jammers, cloak, seismic) | 1,100, 900 | stream 0; losStatus, cloak, error vectors, error sizes, 17.2 and 7.9 million grid points: 0 differ; events equal |

`give_units` is equal too with the ally teams right (0 rows differ; the match it
is in ends as in Recoil); `give_units2` adds an enemy team. BAR's unsynced half of
`unit_cancel_orders_on_share` has the clients stop what is given: the runner
gives those orders after a "shareunit" (see the client's part below). A player
who leaves (`LuaHost::PlayerLeft`) is implemented and cannot be recorded with
one player; resigning (`PlayerResigned`, order "resign") is `end_resign`.

**Legion.** `sim/oracle/export_variant.py legion experimentallegionfaction=1`
exports definitions, scripts and models to
`sim/data.nosync/variants/legion/` (820 unit definitions; the shared files are
byte-identical afterwards). A scenario's "variant" names it.

**API.** `GetTeamStatsHistory` and the team statistics; `SpawnProjectile` for
bombs, lasers, missiles, starbursts, torpedoes and D-guns;
`GetUnitPiecePosition` / `PosDir` / `Matrix`; projectile calls
(`api_projectile.cpp`); `SetUnitRadiusAndHeight`; `GetPlayerList` as Recoil's.
`BARSIM_LUA` reports 0 API gaps and 0 errors in the matches on all four maps.

**x86-64.** Built with `-DCMAKE_OSX_ARCHITECTURES=x86_64` and run under Rosetta:
unit, COB and Lua tests pass; all 181 recordings in both native modes
(362 runs) write byte-identical traces.
`string.format` with out-of-range numbers answers as x86-64 gcc does on every
machine (`third_party/lua`, the only change there besides Recoil's own).

**Speed.** The client's battle (800 units of its 20 kinds, 400 a side, FIGHT
into each other, the dead replaced every 15 frames, fog on) on the native
runner, all gadgets; a loaded machine (load average 30):

| | before | after |
| --- | --- | --- |
| whole run, 1,000 frames | 10.8 ms a frame | 5.0 ms |
| frames 500 to 999 (the battle) | about 18 ms | about 9 ms |
| p50 / p95 / p99 | 8.0 / 29.5 / 39.5 ms | 5.0 / 10.9 / 12.8 ms |
| frames over 10 ms | 472 | 102 |
| weapon slow updates (targets, lines of fire) | 52% of a step | 27% |
| `UpdateWeapons` | 7.7% | 6.2% |
| unit scripts | 8.6% | 15% |
| paths | 4.7% | 8.7% |
| projectiles | 4.1% | 7.6% |
| Lua `GameFrame` (the bench's own included) | 3.3% | 5.5% |
| line of sight | 0.9% | 1.4% |

The cost was rays through crowds: 280,000 units looked at per frame. Now a line
of fire asks for any blocker instead of the nearest (`TraceRayBlocked`), tries
what blocked the same shooter last, and passes by everything whose reach
(`ray_cull.h`) the line misses; friendly checks come before the ground. A
target's range is tested before its other conditions. Unit fields every query
reads share a cache line. No result changes: traces and hashes of the battle
are byte-identical before and after, `TestTraceRayBlocked` compares 60,000 rays
with `TraceRay`, `TestRayCull` 400,000 with the exact test. Not reduced: the
frame on which hundreds of units are created and ordered at once (44 ms for
800: path requests).

**Mutation checks of this part**: lead of a lightning weapon, out-of-map
reclaim and repair, the unit limit, both halves of the ray test, the cheap
tests' margins, ray-transparent units and features, the owner's own volume: all
caught. Equivalent: a hit's distance check, `QuadInsertUnitIf`'s first exit.
Caught by recordings only: the quad-field order, the moving wreck, the ally
teams of `LuaGaia`. Of the older uncaught ones the COB report order,
half gravity, `fireStarter`, the feature axes, the eleven of the third weapons
pass and the thirteen of the aircraft pass were not attempted.

**For the client.**

1. `unit_cancel_orders_on_share`: after a unit is given (`ChangeUnitTeam` with
   captured = false) the client gives STOP, and for a factory one build order
   with `OPT_RIGHT` per queued entry, on the same frame.
2. `LuaHost::PlayerResigned()` / `PlayerLeft(reason)`; a "LuaGaia" host set up
   without teams leaves the ally teams alone now, so restoring them after
   `lua_run_gaia` is no longer needed (harmless).
3. The state hash of every match changes (new synced state); recordings of
   matches and their hashes have to be made again.
4. `Projectile::teamId`; `SetAirUnitSolid` is `SetUnitSolid`;
   `SetUnitMidAndAimPos` has a fourth argument.
5. Comet Catcher's exported gravity is 70 (`map.json`), was rounded differently.
6. Legion needs the variant's data directory for definitions, scripts and
   models, and the mod option.

### The rest of the synced API: lane L (SIM-LUA, 2026-11-28)

Owner: "we want every recoil feature to work even if bar doesn't use it" (R-0277). The
synced stubs of `docs/SIM_RECOIL_FEATURE_INVENTORY.tsv` (166 of `Spring.*`, 26 of
`Spring.MoveCtrl.*`, 2 pathfinder reads) and the 12 synced call-ins it lists as missing,
ported from Recoil 2026.06.08. Per row status and proof: `docs/SIM_LUA_API_STATUS.tsv`
(written by `sim/lua/oracle/lane_l_status.py`, read by `sim/tools/sim_recoil_inventory.py`).

| File | What |
| --- | --- |
| `lua/src/api_game.cpp` | players, teams, cheats, god mode, start positions, player rules params, tooltips, CEG ids, the synced path-cost overlays; the synced call-ins below; `LuaHost::GamePaused`, `TeamChanged`, `Load` |
| `lua/src/api_objects.cpp` | unit, feature and projectile reads and setters over the Sim (costs, storage, flanking, physical state, move goals, bugger-off, wrecks, pieces, `GetFactoryCounts` packed as Recoil packs it, `ClosestBuildPos`, ...) |
| `lua/src/api_terrain.cpp`, `core/src/lua_api_terrain.cpp` | heightmap, original heightmap and smooth-mesh writers, terrain types, building mask, tidal, wind, ground rays |
| `lua/src/api_movectrl.cpp`, `core/src/script_move.cpp` | all of `CScriptMoveType` and `MoveCtrlNotify` |
| `core/src/lua_api_objects.cpp` | the core side of the objects file, `Spring.SetAlly`'s ally matrix, the collision call-ins' issue order |

Call-ins (`Sim::Listener`): `UnitArrivedAtGoal`, `UnitMoveFailed` (watched definitions),
`UnitUnitCollision`, `UnitFeatureCollision` (recorded only while `Script.SetWatchUnit` has a
definition: `Sim::SetCollisionCallins`), `UnitConstructionDecayed`, `UnitReverseBuilt`,
`UnitHarvestStorageFull`. `UnitMoved` and `FeatureMoved` are not Lua call-ins in Recoil
(Skirmish AIs only). BAR's handler passes none of these on (they are not in its list), so
BAR's own matches never see them.

Nothing changes unless Lua calls it: host state is hashed once set (`laneL.touched`), core
state (`allyAllies_`, `unitLuaCosts_`) only when not empty. Core hooks outside lane L's files:
`AlliedAllyTeams` (the matrix), per-unit costs in `builder.cpp`, `builder_resurrect.cpp`,
`factory.cpp` (`UnitBuildTime` / `UnitMetalCost` / `UnitEnergyCost`), the build-power mask in
`synced_rng.cpp` (`Unit::buildPowerMask`), the call-in calls in `ground_move.cpp`,
`collisions.cpp`, `builder.cpp`, `economy.cpp`, `sim.cpp`; the terrain and MoveCtrl hooks
are listed in `docs/SIM_LUA_API_STATUS.tsv`'s notes and the commits.

Proof: `sim/lua/oracle/run_lua_api_oracle.py record | native --runner ... | compare`. A real
start on Angel Crossing through `run_oracle.py trace`, with the probe gadget
(`lua/oracle/barsim_lua_probe.lua`) and the probes (`lua/oracle/probes/*.lua`) in a mutator
archive the start script names as its game (BAR test-30013 as its dependency); the same files
reach the native run through `--lua-add`. Every step's result is one Echo'd line on each side.

## The client of a whole match (2026-11-23)

What the client has on the native backend, beyond "Slice 2 in the Godot client":

- **Drawing.** `command_native_world_view_v1.gd` (the world view where the backend
  says which rows changed: `BarSimNative.unit_changes`, sent in the snapshot as
  `unit_changes`) visits only changed units. Where a unit is, its axes
  (`frontdir`, `rightdir`, `updir`: a banking aircraft, a tank on a slope) and
  its pieces are written by the binding (`bind_unit_body`, `set_unit_batches`,
  `take_unit_batches`); a finished unit's pieces are MultiMesh instances, one
  batch per mesh, material and damage step (`command_native_rigs_v1.gd`), its nodes
  hidden. `sync_unit_nodes` brings the hidden nodes to the drawn pose for a
  reader. Features travel as the binding's own delta (`feature_changes`).
  `native_unit_load_bench.gd`, 802 units in view, 1600 x 900, "max" quality, on
  a machine under a load average of 20 to 30: 49.8 ms a frame before, 15.7 after
  (p95 67.9 and 22.1).
- **Crushed trees.** BAR's feller destroys the crushed tree and creates another
  (a new id) that it tips over and sinks; the view draws the replacement's axes,
  blended between frames.
- **Aircraft.** Rows carry `is_air`, `front`, `right`, `up`, `crashing`,
  `landed`, `autoland`, `transporter_id`, `in_void`, `carrying`. Orders: Land
  mode (145), Area attack (21), Load (75), Unload (80) and, with a core that has
  them, Guard for every mover, Resurrect (125) and Capture (130).
  `native_air_real_test.gd`.
- **Play.** `command_play_controls_v1.gd`: BAR's grid keys and grid menu (layout
  read from the game's `gridmenu_layouts.lua`), no selection limit, formations,
  area orders, rows of buildings, queues and ranges drawn over the map, camera,
  speed, pause, settings (`user://bar_settings.cfg`), statistics.
  `native_controls_real_test.gd`.
- **Match setup.** `native_match_setup_v1.gd`: map, faction (Armada, Cortex or
  Legion: "Legion, TitanDuel and Comet Catcher, the app" below), start position,
  AI opponents and allies. Start positions other than the map's are a copy of the
  map's game files under `user://` whose `mapinfo.lua` names them. Other maps:
  `python3 sim/oracle/export_map.py "TitanDuel 2.2" ...` (Recoil through
  `run_oracle.py`'s session and lock), drawn from that export
  (`command_sim_terrain_v1.gd`).
- **A whole match.** `native_full_match_test.gd`: an automated player with the
  client's controls and the fog builds up and beats SimpleAI (seed 6, Angel
  Crossing: won on frame 26,826; the same state hash headless and windowed); a
  player who does nothing loses to the AI's attack on frame 15,608, twice with
  the same hashes. On the four maps (headless): Red Comet
  seeds 1, 3, 6 and 7, Comet Catcher 1, 3, 6 and 7, TitanDuel 1 and 6. Its
  earlier losses on Red Comet were the player's own play (no wind there: it
  spent the metal on solar collectors before a factory, sat on unspent metal,
  sent equal waves at a growing defence); it also sent its army after aircraft
  the army cannot hit, which jammed it on Comet Catcher.
- **Starting.** `scripts/play-command-native.sh` delegates to the matching
  Command Game checkout. That checkout builds CommandSim and checks the data
  before opening the menu. Use `--check` for a preflight without a window.
  The menu makes a match on a thread behind a loading screen
  (`background_open`, `command_loading_screen_v1.gd`); the map's picture loads on
  another; the clock starts when the world is drawn (`hold_clock`); weapon looks
  are kept for the next match. `native_launch_real_test.gd`: the same state hash
  as on the main thread.

### Replays, saved games, the interface, long matches (2026-11-23, later)

- **Replays and saves.** `native_match_record_v1.gd`: a match is its set-up
  (seed included) and every order that reached the simulation, with its frame
  (the adapter's `_give_order`; spawns of tools too), and a state hash every 900
  frames. A replay plays it (`watch_record`: no orders taken, everything in
  sight or with `watch_full_view: false` the player's fog, up to 20 times the
  speed, stops at its end); a saved game plays it to its last frame on the
  loading thread (`resume_record`, `_catch_up`) and hands the match back. A
  record whose hashes do not come out is refused as a save and said in a replay.
  Every simulation step and order goes through the adapter's `_step` and
  `_give_order`; nothing else may step or order a match. The menu's matches keep
  a replay (from 900 frames on) and save by themselves every three minutes
  (`user://replays`, `user://saves`); F9 or Save saves. Measured: 60,000 frames
  of a match with four AIs and up to 729 units play again in 22 s, so there is
  no snapshot of the simulation's memory. `native_replay_real_test.gd`.
- **Allies.** The map's Lua (`lua_run_gaia`) put the definitions' own two teams
  back, each for itself, so team 1 as an AI ally was an enemy; the binding
  restores the match's ally teams.
- **Soak.** `native_soak_test.gd`: 60,000 frames, four AIs (two a side) and the
  client; memory, frame times, stalls, and the record played again to the same
  hash.
- **Interface.** `command_hud_v1.gd`: metal and energy (the old client's
  `ResourceStat`), commander and idle builder / factory buttons, alerts (attack
  out of sight, losses, stalling, full storage; F5 looks there), what the
  factories make, players, and at the end `command_match_statistics_v1.gd` from the
  simulation's own team statistics (`team_stats`). BAR's radar icons
  (`command_unit_icons_v1.gd` reads `icontypes.lua` and the package) on the minimap,
  for radar contacts and, zoomed out, for every unit (`command_icon_view_v1.gd`).
  Marks on the map (key left of 1: draw, ping, label, erase). Keys: set target
  S / Alt+S / Ctrl+S, cloak K, restore M, gather wait P (done by the client, as
  Recoil's WaitCommandsAI is), blueprints Alt+C / Alt+B / Alt+D / Alt+[ ].
  Set target and cloak are BAR's gadgets' orders (34922 to 34924, 37382): the
  gadget acts on them and refuses them to the engine. `native_hud_real_test.gd`.
- **First match.** A guide that moves on by itself (`command_guide_v1.gd`), the keys
  (F8), settings and the last match set-up kept in `user://bar_settings.cfg`,
  what is missing said in the menu (`command_data_check_v1.gd`).
- **Loading.** Models and textures a match draws at once are loaded on a thread
  (`command_asset_warmup_v1.gd`), frame 0 is simulated on the thread, features are
  made over several frames, the effects set up one part a frame. Leaving while
  the map loads no longer waits for the loading thread (it needs the main thread
  to finish: that was a deadlock).
- **Large battles.** Projectile and effect rows are made in the binding
  (`barsim_native_fx.cpp`: the fixed half of a row once per weapon,
  `set_presentation_looks`; a projectile keeps its row), effects go out as one
  list (`effect_events_received`), flying pieces are moved by the binding, unit
  rows are written into in place, particle rows live in `BarFxRows`. A consumer
  that keeps a row across snapshots must copy it. A flying piece whose node the
  binding moves has no new place written into its row.
  - *The step on a thread* (`barsim_step_ahead.h`, `begin_step` / `end_step`,
    the adapter's `begin_step_ahead`): when the next frame will want a step, it
    runs while the rest of this one is made and drawn. It is `step(1)` from its
    beginning to its end; the binding reaches the simulation and the Lua host
    only through `SettledPtr`, which waits for a step under way, so orders,
    reads, hashes and saves meet the state between two steps. An order given
    meanwhile belongs to the frame after (at most one display frame later than
    before) and is recorded there. `ground_height` alone does not wait: it
    answers from the heights before the step. Not used in replays, above normal
    speed, or for the step to a checkpoint. `native_replay_real_test.gd` plays
    the same match with and without (hash, orders, checkpoints equal) and again
    from a record with orders given while a step ran. Whoever needs the state
    of the last snapshot must not ask the simulation while `is_ahead()`.
  - *What a snapshot tells is compared on the step's thread* (2026-11-24,
    `godot/barsim_published.*`, no Godot in it: `tests/test_published.cpp`, also under
    `-fsanitize=thread`). Units, what flies and features are put down as plain values
    after the step and compared with what the last snapshot told; the main thread
    writes the differences into its rows (`barsim_row_write.h`). New projectiles'
    rows and the effect rows are made there whole (nobody else has them yet). An
    aircraft's row is written into like any other's. What touched the simulation
    after the step (`SettledPtr`: whoever is given something not const is counted)
    makes it be looked at anew (`step_thread_stats`: `prepared`, `remade`); code that
    only reads goes through a const binding method, `lua_read` or `quiet()`.
    `native_published_view_real_test.gd` compares every frame of a battle with rows
    made from nothing (`known_units_anew`).
  - *Combat effects are drawn by the binding* (`barsim_battle_fx.*`; the CEG rows and
    ground flashes in `barsim_fx_rows.*`): weapon projectiles, their trails and
    lights, piece trails, smoking wrecks and most effect events, from columns kept
    beside the rows of the last `projectile_frame` and `effect_rows`. The client's
    code is the same rules and what other backends use; `native_battle_fx_real_test.gd`
    holds one against the other. A flying piece over the client's limit
    (`leave_piece`) keeps the row it was thrown with, as a bound one does.
  - *What need not follow every snapshot* (`bridge/client/command_publish_rates_v1.gd`:
    minimap, the selection's text, nano turrets' orders, the fog's grid, by quality
    level) waits for a display frame without a step.
  - *Units are whole instances* (`command_native_rigs_v1.gd`, `set_unit_skin`): a
    model's pieces are merged into one mesh whose second texture coordinate is
    the piece, and the binding writes every unit's piece transforms, team colour
    and damage into one float texture. All units of a kind, both sides, are one
    draw call a pass. `skinned_code` derives the shader from the unit shader's
    own text (it wants `team_color`, `damage` and `vertex()` as they are written
    there); a material it cannot derive is drawn piece by piece as before. Under
    construction or cloaked a unit is drawn by its own nodes. The hidden nodes
    are top level, so they do not follow the unit until `sync_unit_nodes`.
  - *Contact shadows* of units on the ground are one MultiMesh of boxes that
    darken what the depth buffer shows (`SHADOW_SHADER`), units kept out by the
    stencil; over water and under aircraft they stay decals. 800 decals cost the
    GPU 9 of 21 ms and were more than the renderer's limit of 512, so some (and
    selection rings) were missing.
  - *No process per file*: the provider asked `/usr/bin/stat` about every file it
    opened, eleven milliseconds each, four a model and two a texture. The binding
    answers the same (`file_metadata`). All unit materials share their shaders.
  - *Loaded ahead* (`command_asset_warmup_v1.gd`, `run_ahead`): in a running match a
    thread loads what the factions that play can build with its wrecks, a
    factory's own list first once one appears (at most 560 models; 127 in the
    first ten seconds). *Made over several frames*: units 5 ms a snapshot,
    features 3 ms (`unit_budget_usec`, `feature_budget_usec`; off when headless);
    a gone unit's nodes serve the next of its kind (`MAX_SPARE_UNITS`).

  - In a match that runs by itself the sight grid goes out every other frame (the
    view fades between grids anyway) and the selection's text every third.

  `native_unit_load_bench.gd -- --battle 800` (1600 x 900, "max" quality, M3
  Max), the machine under another job's load average of 7 to 9 (before) and 16 to 22
  (after):

  | | before | after |
  | --- | --- | --- |
  | mean frame (the bench's own search for voices left out: 10 ms) | 70 ms | 25 to 26 ms |
  | median / p95 / longest | 68 / 103 / 123 ms | 24 / 41 / 58 ms |
  | simulation step on the main thread | 9.3 ms | 1.1 ms waited (8.9 on its thread) |
  | publish + client a step | 20.5 ms | 14.9 to 15.3 ms |
  | of it listeners: snapshot / projectiles / effects | 6.5 / 3.5 / 2.4 | 3.3 / 3.0 / 2.3 |
  | draw calls (units of them) | 11,878 (11,000) | 1,054 (110) |
  | render setup (CPU) | 4.7 ms | 1.4 ms |
  | nodes freed, moved instances (`update_dirty_instances`) | about 10 ms | about 2 ms |
  | GPU, the battle standing still | 21 ms | 19 ms (12 without scars) |
  | first unit of a type nobody loaded | 160 to 185 ms | 17 to 33 ms (60 ms for one with a new effect) |

  The state hash is the same (428f3b1a6da515b3). What is left of a frame: the
  GPU (four times MSAA 7 ms, 96 scars as decals 6 ms, terrain 5 ms, sun shadows
  4 ms at this quality), so 16.7 ms is out of reach at "max" without changing
  the picture; then GDScript of the snapshot's listeners.
- **The D-gun.** Its flares have `drawOrder` 0 in BAR and its puffs 1, and BAR
  adds them in display space to what is there: the flares of `dgunprojectile`
  take rows that are drawn first (`LAYERED`), and the rows of `dgunprojectile` /
  `expldgun` and the ball are blended with the real background (`OVER_SCENE`)
  where every other effect takes it as a quarter grey. Compared with the
  definition's own components composited as the engine does (8 bit, `GL_ONE`,
  `GL_ONE_MINUS_SRC_ALPHA`; the ball and its trail, not the explosions it leaves)
  the halo above the ball goes from (207, 184, 164) to (234, 207, 159) against
  (245, 217, 156): yellow instead of pink, as hot as it should be.
- **Giving units and resigning.** `share_units` (the player list's "Give units"
  at an ally, for what is selected): the team changes (`Sim::ChangeUnitTeam`),
  then BAR's `unit_cancel_orders_on_share`, STOP for each and one `OPT_RIGHT`
  build order per queued entry of a factory, on the same frame. `resign` (the
  settings panel, asked twice): `LuaHost::PlayerResigned`. Both are in the
  match's record (`SHARE`, `RESIGN`).

### Legion, TitanDuel and Comet Catcher, the app (2026-11-23, evening)

- **Legion.** BAR's third faction is a mod option that adds definitions, so a
  match with Legion in it (the player's or the AI's) plays on
  `sim/data.nosync/variants/legion/` with `experimentallegionfaction=1`
  (`NativeMatchSetupV1.data_for`); every other match plays on the shared
  definitions as before. A map other than Angel Crossing has feature definitions
  and Lua tables of its own, which that option changes too:
  `python3 scripts/export-native-variant-maps.py legion` writes them to
  `variants/legion/maps/<slug>/` (Recoil twice a map, through `run_oracle.py`'s
  session and lock). Without the export the menu does not offer Legion.
  Nothing had to be converted: the 2,022 piece models, textures, unit texts,
  build pictures, sounds and effects made from the BAR package cover Legion.
  Checked for all 196 units its commander can come to build: model, colour,
  shading and normal texture, picture, name, radar icon, and for every Legion
  weapon its explosion effect and sounds. 70 of them (ships and the newest) have
  no reply sounds in BAR's own table either. `native_legion_real_test.gd` (59
  checks: menu, commander and start, BAR's grid, a building built and a Goblin
  produced through the controls, a battle against Armada, the record played again);
  its pictures are in `sim/data.nosync/captures-legion/`. Records of Armada
  and Cortex matches made with this client play to the same hashes on the client
  and library before it (eight matches, four maps).
- **Looking at a building site changed the match.** `Sim::TestUnitBuildSquare`
  brings the blocking map up to date for the mobile units near the site, as the
  engine does for its own tests; the client's preview asked the same and so
  moved synced state no record has (found by a replay of Comet Catcher seed 1
  that ended in another hash; one checkpoint of another healed by itself).
  `KeepGroundBlocks` (`sim/godot/barsim_native.cpp`) puts it back, as the engine
  leaves it out for a question that is not synced. `native_replay_real_test.gd`
  asks about sites beside every moving unit and compares hashes.
- **Matches won.** `native_full_match_test.gd -- --threaded 1` takes every step the
  game would take on its thread there, with the player's orders given while one is
  under way; `--faction`, `--enemy` and `--map` choose the match. Headless, against
  SimpleAI, on the core as it is now ("Lockstep, Legion, and what was left"), each won by
  BAR's rules and then played again from its record to the same hash
  (`native_replay_real_test.gd -- --play`):

  | map, sides | seeds (frame of the end) |
  | --- | --- |
  | Comet Catcher, Cortex against Armada | 1 (33,646), 3 (30,445), 6 (26,835) |
  | TitanDuel, Cortex against Armada | 1 (40,623), 3 (21,866), 6 (25,103) |
  | Red Comet, Cortex against Armada | 1 (25,789), 3 (25,210), 6 (33,075) |
  | Angel Crossing, Legion against Armada | 6 (24,711) |
  | Comet Catcher, Legion against Armada | 3 (26,346) |
  | TitanDuel, Legion against Legion | 1 (36,126) |
  | Angel Crossing, Cortex against Legion | 3 (22,583) |
  | Angel Crossing, Armada against Cortex | 6 (27,415) |

  TitanDuel 3 and 6 were not won within 60,000 frames at first, by the player's
  own play: with wind it sent every wave after the first at 14 units, sat on
  2,000 metal and built 87 wind generators. Its waves now grow, unspent metal
  becomes factories, and it stops at the energy it can use. On the core of commit
  05a8bdd the same player still does not win TitanDuel 6 (the other fourteen yes).
- **A match that was not always the same (fixed).** The record of that TitanDuel 6
  ended in one of two hashes, threaded or not. A script's thread sets ACTIVATION to 0
  in its own `Tick`; `Sim::Deactivate` calls the script's Deactivate, which signals the
  caller, and `CobInstance::RealCall` ends, as Recoil's does, in
  `ProcessQueuedThreads`, which erased it: the `Tick` went on in freed memory, and a
  thread started by the same call could take that memory and be run on, a tick early.
  Recoil has the same call there. Its `emilib::HashMap::erase` runs the destructor in
  place (the callback, off the owner's list, Dead) and keeps the slot, so its `Tick`
  stops after the opcode, unless another thread took the slot (undefined). The core now
  does that with the memory kept until the `Tick` is over (`RemoveThread`,
  `TickThread`); `TestKilledInItsOwnTick` (fails without it, also without ASan).
- **Local Mac app.** `scripts/build-command-native-app.sh` delegates to Game.
  Game creates `dist/command-native/Command.app` in its own checkout and
  uses the selected Studio 4.8 stable build. Rebuild older launchers there.
- **BarSim for Deck and Original.** These reference projects still load
  `barsim.gdextension`. To repair it, set `GODOT_CPP_DIR` to the clean
  godot-cpp checkout pinned by `sim/cmake/studio48.cmake` and run the
  following commands from the Engine root. On macOS the output is
  `godot/bin/libbarsim_gdextension.dylib`.

  ```sh
  cmake -S sim/godot -B sim/build-godot.nosync -G Ninja -DGODOT_CPP_DIR="${GODOT_CPP_DIR:?Set GODOT_CPP_DIR}"
  cmake --build sim/build-godot.nosync --target barsim_gdextension
  ```

- **Graphics quality.** Low, medium, high (the default) and max in the settings also
  set how many scars explosions leave (0, 32, 96, 96) besides edges (none but a
  blur, 2x, 4x, 4x), shadows and the rest (`_apply_quality`). `native_unit_load_bench.gd
  -- --battle 800`, 1600 x 900, M3 Max, load average about 20, same battle
  (428f3b1a6da515b3):

  | | low | medium | high | max |
  | --- | --- | --- | --- | --- |
  | mean frame | 11.5 ms | 17.0 | 22.8 | 25.2 |
  | median / p95 | 7.8 / 25.1 | 16.1 / 28.5 | 21.7 / 32.4 | 24.2 / 33.3 |
  | draw calls | 603 | 799 | 1,013 | 1,054 |

- **The frames on which the dead are replaced** (bench only; a factory's units come
  out of the step). They were 30 to 47 ms of work: 4 to 9 creating and ordering, 8 to
  15 of a step that was not on its thread, because the bench changed the match just
  before it, and 18 to 28 of publishing. The bench now replaces them right after a
  step is taken, so the next one is on its thread; same battle, same hash: 17 to 29 ms,
  and p95 49.9 to 38.5 ms (both under a load average of 35 to 40). The game itself
  is unchanged there.

## Slices to come

1. Ground movement: in, with unit collisions, map features and Recoil's
   pathfinder ("Known gaps in slice 1").
2. Economy and construction: in. Resources, mobile builders, factories and
   build queues are ported, compared with Recoil and playable in the Godot
   client ("Known gaps in slice 2").
3. Weapons, projectiles, damage, death, wrecks; unit scripts (COB) for aiming
   and animation state. Begun: the synced random stream and the combat
   definitions are in ("Synced random numbers", "Combat definitions");
   nothing fires yet.
4. Line of sight, radar, stealth.
5. Ships, submarines, transports. (Hovercraft move as ground units with their
   own speed rules; see "Known gaps in slice 1".) (Aircraft are in: "Aircraft".)
6. Game-specific rules BAR implements in Lua gadgets: BAR's own Lua now runs
   ("Lua"); twelve gadgets are checked against Recoil, Lua unit scripts are
   not in yet.
7. Skirmish AI.
8. Lockstep multiplayer between Godot clients; later, cross-play.

Each slice is finished when the existing Godot client can play it through the
adapter surface in `godot/bridge/command_engine_process_ui_adapter_v1.gd` with either
backend, and a recorded Recoil trace of the same scenario agrees within stated
tolerances.

## Slice 2 in the Godot client

With the native backend the client's build menu, placement, builder orders
and factory production are live. `native_match_options_v1.gd` sets a match up
as the runner sets up a recorded scenario: unit scripts and the script index
from `scripts_dir` (`sim/data.nosync`), unit ids from Recoil's pool (seed 1,
396 draws) and the five gadget stand-ins (`unit_reclaim_fix`,
`unit_mex_upgrade_reclaimer`, `unit_factory_unblocking`,
`unit_refund_on_lab_reclaimed`, `unit_prevent_lab_hax2`), all through the
binding (`load_script_library`, `set_unit_id_pool`, `set_bar_gadgets`).

Match start. A client match starts as a match in Recoil does (construction
item 7), by the runner's own steps: the map's gravity from the export
(`set_gravity`, 100 on Angel Crossing), every map feature created 5 elmos
above the ground (`create_feature_above`; geothermal features at 0, where
BAR's `map_geofix` leaves them), the pathfinder finalised once they exist and
before the units do (`finalize_pathing`), each feature's exported blocking
state applied after the units and only where it differs. The adapter option
is `match_start: {"feature_drop": 5}`; without it features are put on the
ground as before. The trees fall for ten frames, which the client draws (4.9
elmos up on frame 0, 2.7 on frame 5, on the ground from frame 10), and the
pathfinder works off about 44,000 queued blocks until frame 399.
`native_match_start_real_test.gd` plays 460 frames of such a match through
the adapter, with move and build orders given inside the backlog, writes the
same set-up as a runner scenario with `"matchStart"` and requires the runner's
state hash to be the adapter's. The metal map's step goes in the same way
(`set_max_metal`, from the export's `maxMetal`).

Mobile units. Every unit that moves is offered, in the engine's order, Stop,
Wait (5, type 0), Repeat (115, type 5), Move, Patrol (15, type 10) and Fight
(16, type 14, without weapons a move that looks for nothing); the adapter
lists what it passes on in `MOBILE_ORDERS_WIRED`. `queue_front: true` on an
order (the client sets it while ALT is held) puts it at the front of the
unit's queue: the engine's CMD_INSERT at index 0. The HUD record of a mobile
unit carries `repeat_enabled`, `repeat_available` and `waiting`; the unit row
`activated`, `repeat` and `waiting`. Attack, manual fire and self-destruct
are not offered, and `command_unavailable_reason()` tells the client why.

Nano turrets. A builder that cannot move is offered Stop, Wait, Patrol,
Fight, Guard, Repair and Reclaim (and its build options, if it has any), and
the adapter takes MOVE_STATE (50, one parameter) and CMD_REMOVE (2, tags, or
order ids with ALT) through `live_generic_command`. BAR's ImmobileBuilder
widget is the client's own code (`bridge/client/command_immobile_builder_v1.gd`),
because the Recoil bridge switches every BAR widget off
(`godot_bridge_widget_config_v1.lua`, `["ImmobileBuilder"] = 0`): for each of
the local player's units it learns once per definition from the command
descriptors whether it is an immobile builder (no Move, no factory entries,
and Repair, Reclaim or a build entry), gives such a unit MOVE_STATE 1 and a
FIGHT order 50 elmos toward the middle of the map with META when it first
sees it, gives the FIGHT again when the unit's queue (read through the HUD
request) is empty, and takes the standing FIGHT off before a shift-queued
order of the player's. It uses only what both adapters have
(`request_unit_commands`, `request_unit_hud`, `request_command`), one request
of a kind at a time and none while the controller has its own in flight.

Mobile builders. The adapter gives a mobile builder the engine's descriptors
in the engine's order (the above, then Guard 25/type 12, Repair 40/type 16,
Reclaim 90/type 19, then one type-20 entry per build option, id minus the
definition id), fills the HUD record's `build_options` (cost, footprint, the
definition's name, and BAR's description of the unit from the client's unit
text), takes `build` (x, y, z, facing) and, through
`live_generic_command`, REPAIR with a unit id or an area (x, y, z, radius),
GUARD with a unit id and RECLAIM with a
unit id or feature id + 32000, or an area (the engine's area order). Ground levelled
under a building reaches the client on the Recoil bridge's terrain stream
(`recoil.terrain_state.v1`, 16-corner tiles).

Factories. The contract is the Recoil bridge's
(`godot/bridge/command_engine_luaui/gui_godot_bridge_v1.lua`):

- Descriptors: Stop, Repeat (115, type 5, not queueing), Move (type 10,
  `CFactoryCAI`'s: where finished units go), then one type-0 entry per build
  option (id minus the definition id, the definition's name, action
  `buildunit_<name>`). The client's production menu is built from the type-0
  entries and the HUD record's `build_options`.
- Orders: the client sends `live_generic_command {engine_command_id: -def,
  params: []}` with the engine's option bits unchanged, as the Recoil bridge
  passes them to `Spring.GiveOrder` (`Command.h`: 16 RIGHT_MOUSE_KEY takes
  entries off, 32 SHIFT_KEY is five, 64 CONTROL_KEY twenty, both a hundred,
  128 ALT_KEY puts them in front). Repeat is `{115, [0|1]}`. A move order to
  a factory is its rally point (with option 32 a further one), Stop clears
  the rally orders and leaves the queue.
- HUD record: `is_factory`, `repeat_enabled` (a bool, factories only),
  `building_unit_id` (the unit on the pad; the client reads its progress
  from that unit's row), and `queue_total` / `queue_excerpt` from the
  factory's production queue, as `Spring.GetFactoryCommandCount` and
  `Spring.GetFactoryCommands` give it. As in Recoil an entry that was taken
  off stays in that list as a Stop until it reaches the front; the counts
  without them are `Sim::GetRealBuildQueue` / `GetFactoryCounts`, which the
  adapter exposes to tools as `unit_factory()` (the client does not use it).
- Units a factory makes are ordinary units from the frame they appear: in
  the snapshot (`being_built` until finished), selectable, with their own
  commands.

Animation. The adapter serves piece poses in the Recoil bridge's contract
(`request_piece_poses`, records of schema `recoil.provided_piece_pose.v1`):
per unit one row per model piece, in Recoil's LocalModel order, with the
piece's model-space matrix as the unit's script holds it (16 floats, column
major, Recoil's axes) and the script's show/hide. The binding reads them from
a copy (`unit_piece_pose`), so asking changes nothing in the sim. The piece
order and parents of the client's 1,982 piece models equal the sim's exported
piece trees. Because the backend is in the client's process the controller
does not wait for a request round trip: on every new simulation frame it
asks for every posed unit (`piece_poses_now`), and the adapter leaves out the
units whose pose has not changed since it last sent it. Bots walk, factories
open and close, builders raise their arms.

What the client draws, with either backend where the data is in the row:
a unit under construction is filled in from the ground up to its
`build_progress` with a team-coloured lattice above it. Bars sit just above
a unit's own model and show as BAR's do: a health bar only over a damaged or
selected unit, a build progress bar over a unit under construction (a build
frame counts as damaged when it has less health than its progress gives it),
nothing over a whole, finished, unselected unit. The build and production
menus show BAR's pictures of the units (PNG files written from the BAR
package by `godot/tools/extract_bar_unitpics.py`, which follows each
definition's own `buildpic`, shared pictures and subfolders included; read
directly, no Godot import needed) over name and cost; Wait and ON/OFF have
buttons.

Smooth motion (native backend). The simulation runs at 30 frames a second
and the display faster. The adapter says how far the wall clock is between
the last simulated frame and the next (`frame_alpha()`), and the view draws
every unit's position and heading, every piece pose and every settling
feature that far between the last two simulation frames
(`command_engine_world_view_v1.gd`, `interpolation_enabled`; positions linearly,
rotations along the shortest arc, `Transform3D.interpolate_with`). Nothing is
blended across a unit's creation, a jump its speed does not explain or a
unit's first pose; a pose that did not change is held. While the match is
paused or stepped by hand the fraction is 1: the last frame as it is. The
Recoil backend's snapshots are drawn as they arrive, as before. With the native
backend the map's metal spots get a thin ring (`world_info.metal_spots`; the
pale patches under them are the map's own picture).

Tests. `native_piece_pose_real_test.gd` plays `scenarios/script_walk.json`
through the adapter and through `barsim_run` and requires equal state hashes
and, for all eight units on eight frames, the adapter's pose rows equal to
the runner's piece matrices (992 matrices, to the nine digits the runner
prints). `native_match_start_real_test.gd` is described under "Match start" above.
`native_sim_adapter_v1_test.gd` covers the contract on made-up
definitions (417 checks, among them each of the five gadget stand-ins played
with and without it: a reclaim of 501 frames takes 197 with
`unit_reclaim_fix`; a finished extractor's yard is open only with
`unit_mex_upgrade_reclaimer`; a unit on a factory's pad is off the blocking
map only with `unit_factory_unblocking`; a factory reclaimed by its own side
gives back the pad unit's metal times its progress only with
`unit_refund_on_lab_reclaimed`; a killed factory's queue is emptied on its
last slow update only with `unit_prevent_lab_hax2`. Also: descriptors, every option bit, removal, front
insertion and the cancelled unit's refund, repeat, rally, Stop, the queue
run dry and the units at the rally point; pose requests, Wait, patrol,
fight, area repair, `queue_front`, the reasons for refused orders, start
resources for a team that appears later). `bridge/tests/
command_immobile_builder_v1_test.gd` plays the nano turret behaviour against a
fake backend that answers in the Recoil bridge's shapes, and
`bridge/tests/command_engine_world_view_v1_test.gd` checks the interpolation (alpha 0
and 1 give the two frames exactly) and the bars. `native_local_play_real_test.gd`
plays the slice on real data through the client controller's own paths: the
Cortex commander builds a solar collector, a metal extractor on a real metal
spot and a bot lab; the lab's menu queues one `corak`, then five with Shift
of which four are taken off with the right button, then a `corck`; Repeat is
switched on (the finished `corak` goes to the back of the queue) and off; a
rally point is set; the first unit is selected and moved; the produced
`corck` builds a wind generator. Costs taken are compared with the exported
definitions at each step. Measured on 2026-11-12: the lab's first unit
appears 97 frames after the order (the Lua stand-in), three `corak` and one
`corck` cost 246 metal and 4,210 energy plus the extractor's upkeep, and the
whole chain from the solar collector's order to the finished wind generator
takes about 5,550 frames (just over three minutes of game time; it varies by
a few dozen frames with the wall-clock moment each order is given).

The same run checks what the client shows: the walking scout's piece nodes
against the sim's matrices (largest difference 0.000003), the open lab's
pose, the build frame's progress in the shader at 30 and 80 per cent, the
labels of the lab and of the unit on its pad apart on screen, a picture and
a description on all 26 entries of the commander's menu, the ON/OFF and Wait
buttons, patrol and an order put in front of the queue, the reasons on the
disabled Attack, Manual fire and Self-D buttons, the crushed tree tipping
away from the tank; the trees near the start 4.9 elmos above the ground on
frame 0, 2.7 on frame 5 and on it on frame 15; a walking scout drawn at
exactly the earlier frame's position and piece pose at alpha 0 and the later
one's at alpha 1; the bars (a build bar on the unit on the pad, a health bar
on the selected lab, none on whole unselected units); the extractor's income
against the exported metal map brought to the map's `maxMetal` steps; and a
nano turret put next to the lab, never ordered by the test, which the client
sets up and which then helps the lab's production and a solar collector the
commander starts 158 elmos from it. It also accounts for every feature that leaves the
match: of 1,180, the tank's tree, the trees of the reclaim order (those the
engine's area order reaches), and a second fir tree the tank drives over on
its way to the first (at (2033, 1467)): that tree is the "one feature more"
earlier runs left unexplained. With `--capture` it
writes the pictures named at the top of the test file.

## Lockstep, Legion, and what was left (2026-11-23)

**Fixed, by what recorded it.**

| recording | what was wrong natively |
| --- | --- |
| `duel_legion` | `CSolidObject::curArmorMultiple` followed the armoured state only when the unit was next hit: a solar collector that had closed kept looking unarmoured to target priorities (`SetUnitVal(ARMORED)`, `SetUnitArmored` set it at once now). `~CBuilding` takes a structure off the blocking map before `~CUnit` leaves its wreck; the pathfinder hears of the two in that order. A builder's FIGHT resurrects (OPT_ALT), reclaims what cannot be resurrected, attacks an enemy instead of repairing it |
| `legion_land`, `duel_legion` | the pathfinder's layers were in the order of the exported file (by name). `MoveDefHandler` numbers them in the order `gamedata/movedefs.lua` returns them, a Lua hash order; layers queue refreshed paths in that order. `defs.json` carries `"pathType"` now (`run_oracle.py export`; `sim/oracle/export_path_types.py` adds it to definitions exported before, with the sim's Lua VM, and checks the numbers against the 27 the engine shows). Definitions without it keep their order |
| `legion_air` | `EmitSfx` 2048 + n and 4096 + n were effects for the client only: a script fires or detonates a weapon from a piece with them (Legion's heat rays; of the shared units Korgoth's, the Bantha's, the Can's stomps and shotguns use the same) |
| `duel_long_s1`, `duel_long_s6` | `CSolidObject::Block` on a structure that stands elsewhere than when it was blocked (a nanoframe that Lua blocks again, a crater under it) takes it off and puts it back |
| `duel_comet` | MOVE orders off the map were clamped; they are refused (`AllowedCommand`), and an order to the last squares keeps its place: the engine restarts such a move every slow update |
| `los_ridge`, `los_radar` with Lua | the runner set up two teams; a spectator's recording has the start script's three (team 0 dead). The distance of 100 elmos was BAR's gadgets playing another match |

| recording | result |
| --- | --- |
| `duel_legion`, 20,000 frames | stream and all rows 0 differ, 1,885 of 1,885 routes |
| `legion_land`, 1,500: cluster napalm, shotgun, heat ray, gauss, rockets, minigun, cluster artillery, rapid napalm, rail guns, Incinerator | stream, 547 projectiles, features, weapons, axes: 0 differ; 112 of 112 routes |
| `legion_air`, 1,500: gunship, napalm bomber, fighters, Phoenix, Stronghold, drone hive, Bastion, minigun and cluster towers, mobile flak | stream, 15,831 projectile rows, weapons, stockpiles, order queues: 0 differ; six flak shots that leave the map are listed natively only (the widget asks for a rectangle), as in `duel_titan` |
| `duel_long_s1`, `duel_long_s6`, `duel_comet`, `duel_titan` | 903, 1,783, 1,483 and 1,497 routes, all identical |
| `los_ridge`, `los_radar`, with and without Lua | 0 differ |

What the widget cannot see of an enemy (weapon rows, resources) is native only in
the two Legion scenarios, as in every two-team recording of a player.

**Recordings for which the runner exits 2** (orders that are refused; every
recording's `cq` rows show the engine's queues unchanged by the same orders):

| recording | refused | why |
| --- | --- | --- |
| `air_aa`, `air_llt` | 50 (MOVE_STATE) to rocket and laser towers | towers do not move |
| `air_raid` | 45 (FIRE_STATE) to eight bombers; 10 (MOVE) at 700 to the dead | `UnitDef::CanChangeFireState` (BAR's bombers have `canFireControl` off); the dead are gone |
| `trans_area`, `trans_heavy`, `trans_tower`, `trans_tower2` | 80 (UNLOAD_UNITS) | no place within the circle where the cargo may be set down |
| `cloak_com`, `los_real` | 37382 (BAR's WANT_CLOAK) | `unit_cloak` takes it in AllowCommand and cloaks: the order itself ends there |
| `wpn_shield`, `wpn_tanks_fight` | 20, 45 | explained in their section |
| `geo_vent` | -108 | not on a vent |
| `lua_mex_denier` | -149 | `unit_mex_denier`: not on a metal spot |
| `legion_land` | 45 to a solar collector | has no weapon |

**Lockstep (no sockets).** `core/include/lockstep/` (library `lockstep`, knows no
game): `wire.h` (varints, framed messages, a stream decoder that takes bytes in
any pieces; every length bounded, a malformed message ends the stream),
`session.h` (`Sequencer` closes frames from the players' inputs with a fixed
input delay, waits, drops who is lost; `Peer` simulates them, sends hashes;
`ReplayLog` / a log prefix is how a peer joins late). `barsim/net_orders.h`:
one player's action as bytes (unit orders, sharing, giving, Lua messages,
resigning) and `ApplyAction`, which reaches only the player's own units. A
desync is reported for the first frame whose hashes differ (the sequencer
compares; with more than two peers the odd one out is named). `LuaHost` takes
`HostConfig::players`; `PlayerLeft(id, reason)`, `PlayerResigned(id)`,
`SetActingPlayer(id)`. Tests: `tests/test_lockstep.inc` (two and three peers,
late bytes, forced desync found on its frame, leave, lost connection, timeout,
join by replay, 200,000 mutated or random bodies: what is accepted encodes to the
same bytes again, 2,000 damaged streams) and, with
BAR's data, `TestLuaLockstep` (every gadget, two players, one lost,
`PlayerRemoved` on the same frame everywhere, a third peer from the log with the
same hash). Run under address and undefined-behaviour sanitizers.

**Speed.** Same results byte for byte (`cmp` of both benchmark traces before and
after). CPU time, 800 units: the frames that create and order units at once
37 to 39 ms before, 33 after; battle frames p50 3.4 to 3.1 ms, p99 5.4 to 5.2;
the only battle frame over 10 ms is the one that creates the 800 (54 to 48).
Not reached: that frame. 84% of it is BAR's own Lua (`UnitCreated`,
`UnitFinished`, `AllowCommand` of some sixty gadgets per unit). What was done:
the VM without its lock (`BARSIM_NO_LUA_LOCK`), definition proxies in C,
command-option tables with interned keys, unbuilt pathfinder nodes skipped, piece
transforms in one pass, scratch lists and an active-ally-team list in targeting.

**Mutation checks.** `tests/test_mutations2.inc`, `TestReportOrder`
(`test_cob.cpp`), `TestLuaGaiaTeams`, `TestLuaLockstep` (`test_lua.cpp`): every
mutation listed as uncaught in the sections above was applied again (59 changes
in a scratch copy, plus 12 to this section's code) and fails a test now, whose
expected value is worked out from Recoil's source. Equivalent, and why:
a guardee that is gone (`UpdateTargetLostTimer` answers 0 for it and the next line
does the same), the order of `UpdateMover` (it
reads and writes its own unit and the terrain only; the order that counts is
`UpdatePreCollisions`'s, which is caught), putting a muzzle back after
`EmitSfx` (`Attack` recomputes it). Duplicate tests found that way are
removed: the void test in `Block` (what is in the void is not solid, which Recoil
asks), MANUALFIRE's second in-map test. `SimTestAccess` is a friend of `Sim`: the
tests' way to its private functions.

**Regression** (before: the tree before this section; 181 recordings, with Lua as the
widget samples, with Lua, without: 543 runs): 524 comparison texts identical, 12
better, 4 with another late route only, `duel_legion` (three runs) equal where it
was not, none worse. x86-64 under Rosetta: all 555 runs (the four new recordings
included) and the unit, COB and Lua tests give the same bytes as arm64.

**For the client.** Everything is source compatible; `sim/godot` was not touched.

1. State hashes of every match change (path-layer order, armour, blocking).
   Saved games and pinned hashes have to be made again. `defs.json` must be the
   numbered one (it is, under `sim/data.nosync`).
2. A MOVE (or area attack, resurrect, restore) off the map is refused.
3. Legion: definitions, scripts, piece models, sensor definitions and Lua tables
   from `sim/data.nosync/variants/legion` (they number units and weapons anew),
   mod option `experimentallegionfaction=1`, start unit `legcom`, side
   `legion` (BAR's `sidedata.lua`), and for maps other than Angel Crossing the
   map's feature definitions and Lua tables exported with the option on
   (`variants/legion/maps/<slug>`). The menu of `native_match_setup_v1.gd` does
   all of that. All 238 Legion units have a model in the piece-model catalog; five
   have no build picture (`legdecomlvl3`, `6`, `10`, `legmohobp`, `legmohobpct`).
   New to see: beams that a script fires (`BeamFired` comes with a muzzle that is a
   piece's place, not the weapon's), drones (`legdrone`, `legheavydrone`: units of
   their own, made and flown by `unit_carrier_spawner`, not selectable), cluster
   munitions (`SpawnProjectile` of `*_cluster_munition`).
4. `PlayerLeft(id, reason)` / `PlayerResigned(id)` beside the one-player forms;
   `HostConfig::players`.

Not done, not proven: network transport, a lobby, snapshots instead of replaying a
log, save games across versions; a player who leaves cannot be recorded with one
engine player, so `PlayerRemoved` follows the source only. Legion's ships,
commanders above level 1 and its long-range guns are in no recording.

## Network matches (2026-11-23)

Two or more copies of this game play one match over a LAN or by IP address. Not
with stock BAR. The host is player, sequencer and relay; guests talk to it only.

| file | what |
| --- | --- |
| `godot/bridge/net/net_transport_v1.gd`, `net_tcp_transport_v1.gd` | the transport as the session knows it, and the one there is (Godot's TCP; a message is a u32 length and its bytes). Replaceable: `Session.host` / `join` take another |
| `net_codec_v1.gd`, `net_session_v1.gd` | game-neutral: joining, members, the lobby as bytes, chat, pauses, match bytes. Plain numbers and bounded texts; no Variant, path, script or object is decoded from the network |
| `net_link_conditions_v1.gd` | a bad line, for tests |
| `sim/godot/barsim_net.*` | `BarLockstepSequencer`, `BarLockstepGame`: `lockstep/session.h` and `net_orders.h` for GDScript; a frame's orders, step and hash run on the step thread |
| `sim_native/native_net_identity_v1.gd` | what must be alike: version, digest of the sources (compiled in, `source_digest`), digest of the exported data |
| `native_net_lobby_v1.gd`, `native_net_room_v1.gd`, `native_net_match_v1.gd` | this game's lobby and its match set-up (the same on every machine), the room before a match, the running match |
| `bridge/client/command_net_menu_v1.gd`, `command_net_overlay_v1.gd` | Multiplayer in the menu (bind address and port shown, 8452 by default; nothing listens before Host), chat (Enter; Shift+Enter or Tab to allies), pings, whom the match waits for |

- **Orders** of the adapter (`_give_order`, `share_units`, `share_resources`,
  `resign`) go out as `PlayerAction`s and happen `input_delay` frames later
  everywhere (4 to 20, from the pings at the start). Orders to several units that
  are alike are one action. One that no unit took when its frame came is said as
  `order_refused`. Giving takes BAR's `unit_cancel_orders_on_share` with it
  (`BarLockstepGame::give`), to allies only, as does sharing. Lua messages from
  the network are dropped: nothing in the client sends any and BAR's gadgets take
  some from anybody with the right name.
- **Clock.** The host steps thirty times a second and a frame is closed at the
  latest `input_delay` ahead of it; guests run a little faster or slower by how
  many frames have arrived, and as fast as they can when far behind. Nobody can
  change the speed; it follows the slowest machine (below). A pause is everybody's clock standing still: the host's at
  once, a guest's by more than half of the players. It is not part of the match,
  so it changes no hash.
- **State.** Every frame's hash goes to the sequencer. A desync stops the match on
  every machine, says whose state differed since which frame, and writes to
  `user://desync` both hashes, this machine's last 1,800, and the match as a
  record. What a match begins with (the state after frame 0) is compared before
  the first frame.
- **Who leaves** (left, lost, kicked, 30 s without input) is out from the same
  frame everywhere and BAR is told (`PlayerRemoved`). In a match of two teams BAR
  lets his side stand there (it waits for him to come back). He, or anybody, can
  come in as a watcher: the match so far is played to him at full speed and he
  sees everything (since 2026-11-24 he can come back as himself and another host
  takes over: next section).
- **Records.** A network match's replay holds the frames that had something in
  them (`MatchRecord.NET`); the menu plays it like any other. It cannot be saved
  and gone on with.
- **What the network may do.** A length over the limit ends a connection (2 KB
  until admitted, 64 KB after) before anything is kept; one connection is read at
  256 KB and 300 messages a second, the rest waits in its own socket; eight
  connections an address; 8 s to say who one is, 45 s of silence; chat and wishes
  are limited; a malformed message ends the connection that sent it.

Tests: `net_session_v1_test.gd` (refusals, chat, votes, rubbish, floods,
timeouts, a host that lies), `native_net_real_test.gd` (real client processes,
127.0.0.1 only): `main` two players and SimpleAI, 9,300 frames, hashes compared on
every one, giving, sharing, a pause, a thousand rubbish orders, a resignation that
ends it, a watcher from about frame 2,500, all three records played again to the
same hash; `line` 80 to 130 ms each way with 2% of the messages lost (over TCP a
loss is a later message and everything behind it); `desync`, `lost`, `refused`,
`rubbish`; `TestLockstepSessions` (`WaitingFor`). `-- --only NAME`, `-- --shots DIR`.

Not done here: shared map marks. Not tried between two machines or between arm64
and x86-64.

## Network matches: encryption, other hosts, returning players (2026-11-24)

| file | what |
| --- | --- |
| `bridge/net/net_keys_v1.gd` | this installation's key and certificate, hosts it knows, matches it may come back to (`user://net`, 0600 in a 0700 folder) |
| `net_pake_v1.gd`, `sim/net_crypto` | the password: CPace (draft 21) on libsodium, in a library of its own (`libcommandnet_gdextension`, class `CommandPake`) that the simulation is not linked with |
| `net_access_v1.gd` | how often somebody may try |
| `net_succession_v1.gd` | who takes over when the host is gone; coming back from a new process |
| `net_discovery_v1.gd` | games in the local network (UDP 8453) |
| `net_session_v1.gd` | protocol 4: the handshake, places, the roster, the changing of hosts |
| `lockstep/session.h` | `Sequencer::Resume`, `Peer::Resume`, `SetInputDelay`, `SetHashEvery` (wire version 3) |

**Access.** The menu's matches are always encrypted: TLS over TCP and WebSocket, DTLS
over ENet, RSA 2048, no accounts. First contact asks a host for its certificate and
nothing else, shows the SHA-256 fingerprint, and only connects (with that
certificate pinned) when the player says it is the host's; afterwards it is known by
address and port, and another key there is refused with both fingerprints. Guests
need not open anything. A password is proved, not sent: CPace, suite `CPACE-RISTR255-SHA512/draft-21`
(protocol and reasons: `docs/NETWORK_OPEN_SOURCE_EVALUATION_2026-11-24.md` section 5).
`JOIN` has the guest's nonce and suites, `CHALLENGE` the host's nonce and Ya, `AUTH` Yb
and Tb, `ADMITTED` Ta; bound to the host's certificate, all of JOIN, both nonces and
the rest of AUTH. The guest proves first and the host counts a guess when Yb arrives,
whatever comes after it. A guest that hears no right Ta says "Wrong password, or not
the host." and does not try again by itself. Nothing on the line can be used to try
passwords with; whoever the guest takes for the host has one guess a joining. There is
no other way of proving it and protocol 3 is refused. Places and takeovers keep their
secrets and signatures. A build without libsodium hosts and joins no match with a
password and says so; one that takes over such a match lets nobody new in. A password
is an RFC 8265 OpaqueString as far as it goes without Unicode tables: forbidden
characters refused, spaces made U+0020, 1 to 128 bytes; **no NFC** (Godot has none: "é"
as one code point and as two are two passwords), no check for unassigned code points,
none of the context rules that need scripts; joiners are refused.

libsodium 1.0.22 is not in Git and never downloaded by a build:
`NET_CRYPTO_LIBSODIUM_DIR` (default `tmp/net-src-20261124/src/libsodium-1.0.22`) is its
unpacked source, of which ten .c files are compiled after a comparison with
`sim/net_crypto/libsodium-1.0.22.sha256`.

After four wrong passwords an address waits 5 s, doubling to 5 minutes; 60
in a minute from everywhere and nobody new may try (a player with his place may).

*Threat model.* Protected against: listening and changing on the line; somebody in
between, if the fingerprint was compared once; guessing a password online, or offline from anything that was said; replayed
handshakes; a stranger or another guest posing as a player (the secret of the place
or the player's key); floods, half-open connections and malformed messages of anybody
who reaches the port. Not protected against: a player who accepts a wrong
fingerprint of a fellow player (who knows the password can be the host to a newcomer;
anybody else has one guess); nor, in a session that is not encrypted (the menu's always
are), against somebody in between who takes the connection over after the proof;
a host that cheats: it sequences and could give orders in anybody's name, drop or
delay them; a modified client that shows its owner what the simulation knows; when
hosts change, the last player to have heard the old one could make up at most the
frames that were on their way (130 at the very most); a flood bigger than the line. Who plays learns the addresses of
those who allow their computers to take over. Whoever can read the user's files can
be him. The optional social layer (marks, typing) is authenticated, not encrypted,
and ends with the first host. Godot prints `mbedtls error` / `TLS handshake error`
for what strangers send; nothing secret is in it.

**The host leaves.** Every peer has the log. The host gives out a roster (player
number, address as it sees it, port, certificate, key). When its connection ends (a
host that only lost the line is tried first, 12 s), the players are tried in the
order of their numbers; the first that is there listens, gathers the others (14 s at
the most), fetches frames one of them has and it has not, and opens a `Sequencer`
from the longest log: the match goes on with the next frame after the last that any
of them has (nobody can take back a frame he has simulated; all have it then).
Inputs that no frame holds are sent again, those that one holds are not. Who is not
there has left. It goes on only with at least half of those who played (counted with
who was reached), so a guest whose own network is down does not make a match of its
own; **of two players either goes on**, and nothing can tell a dead host from a dead
line then. Otherwise: a clear message, and the replay is kept. Nobody listens before
it has to. A guest behind a router without a forwarded port cannot take over over the
internet; the next one does. The menu's box says no: then the address is not shared
and that computer never takes over.

**Coming back.** A place is kept for 20 minutes, with a secret given at joining
(12 returns in 10 minutes). A lost line: the copy that still has its simulation
reconnects by itself and gets the frames it has not. A lost process: the menu's
"Come back to the match of ..." (the seat file), the match is made anew and the log
played to it as fast as it goes, while the others go on; 300 s, then he is sent away
and may try again. He is in from the same frame everywhere (`PlayerJoined`). Under
another host he proves himself with his key. `LuaHost::PlayerReturned` follows
Recoil: a returning player's `SendJoinTeam` (`CTeam::AddPlayer`, `CPlayer::JoinTeam`:
`PlayerChanged`, leader if there is none) unless he is a spectator, then
`NETMSG_PLAYERNAME` (`active`). No `PlayerAdded`: the engine calls that only for
players created during the match. In Recoil the two come at connecting and after
loading, here on one frame. The host may have the match paused for up to 60 s when
somebody is lost (off by default); it or a vote goes on sooner; who comes back
catches up during a pause too.

**Slow lines and machines.** Beside every name: ping, how far behind, `slow`,
`catching up`; under them who is away and what the orders' delay is. The delay
follows the worst player's ping (4 to 20 frames; longer after two looks, shorter by a
frame after ten seconds) by an event in a frame. Somebody waited for a quarter of ten
seconds is named to everybody; 30 s without input and he is out; the host has "Send
away". When a machine's step and hash take over three quarters of a frame, hashes
are compared every 10th or 30th frame (a desync is found so much later) until it has
been easy for 30 s; watchers and replays are not affected.

**Finding and reaching a game.** LAN announcements only while a host ticks the box
(one broadcast to 255.255.255.255 a second); looking for games only listens. Directly:
address and port. Over the internet the host forwards **TCP 8452** (TCP or WebSocket)
or **UDP 8452** (ENet) on its router to its computer and allows Godot/the game in the
computer's firewall; whoever may have to take over needs the same. Announcements need
UDP 8453 inbound at the one who looks. Messages tell "answers, but not on that port"
(nobody hosts, wrong port) from "does not answer" (firewall, forwarding, wrong
address). No service outside is used: no NAT punching, no relay.

Tests: `TestLockstepChanges`, `TestLockstepMigration` (24 seeds, up to six players,
until one is left: no frame or order lost or doubled), `TestLockstepReturns`, damaged
logs; `TestLuaLockstep` (a player back under BAR's gadgets); `net_secure_v1_test.gd`
(the proof, all transports encrypted and looked at on the line, changed keys,
passwords, counting, a proxy with its own certificate, fake hosts, downgrades,
malformed and damaged proofs, in between, claims, half-open, returns, successions, partitions, liars,
fuzz of every new message, lossy/doubling/reordering UDP, discovery);
`native_net_processes_test.gd` (2, 3, 5 and 8 processes killed and back, bad lines, a
9,000-frame soak; equal hashes and records); `native_net_real_test.gd` `goes_on` and,
by name, `soak` (9,000 frames of the real game).

Not done: shared sight of who may be trusted beyond the fingerprint; an outside reading of
the CPace composition; snapshots for joining (a late return replays everything); orders signed by
their players; a match whose halves met again (they stay two). Needs two real
machines: broadcast through real switches and Wi-Fi, firewalls' prompts, forwarded
ports, addresses as a router shows them, Windows file permissions, arm64 with x86-64.

## Network matches: the lockstep stream as datagrams (NET-NEXT, 2026-11-28)

Over the internet transport the lockstep stream no longer goes on the reliable, ordered
channel, where one lost packet holds everything behind it for SCTP's retransmission
timeout (200 ms and more). `lockstep::DatagramLink` (`core/include/lockstep/datagrams.h`)
cuts the stream into numbered chunks; every datagram (at most 1,200 bytes) carries the
other side's acknowledgement and again every chunk not acknowledged yet, as GGPO does: a
lost datagram costs the next tick. Bulk that does not fit in one datagram (a returner's
catch-up) is sent again only after `resendMsec`. The other side hands the stream on in
order, once. It goes on a second negotiated channel of the same DTLS connection
(`net_rtc::Peer::SendDatagram`, id 1, unordered, `maxRetransmits = 0`; at most 256 KB
waiting to be read, older ones dropped); `native_net_match_v1.gd` keeps one
`BarLockstepDatagrams` per connection when `session.datagrams()`. TCP+TLS on the local
network is unchanged (no datagram channel there). Content transfer stays reliable.
Tests: `TestLockstepDatagramLink` (the stream at 0, 10 and 30 % loss with jitter and
doubles; 20,000 damaged datagrams refused) and `TestLockstepOverLossyLines` (three players,
10 % loss, 25 +- 10 ms: worst gap between frames 165 ms over datagrams, 825-1,617 ms over
a modelled reliable ordered channel, the same match); `net_rtc_tests datagrams`;
`optional/tests/rtc_match_test.gd` (3,000 frames clean and with 15 % of datagrams lost
each way, both copies the same).

## Network matches: frames on the host's clock (NET-NEXT, 2026-11-28)

`lockstep::Sequencer::Config::clocked` (the default in `native_net_match_v1.gd`;
`COMMAND_NET_CLOCKED=0` waits for all as before): the host closes a frame on each tick of its clock (30 a second times the
match's speed and the pace's share) with whatever orders have come, as Recoil's server and
Factorio do. An input that comes after its frame closed goes into the next open frame, after
what is there (`LateInputs`); nobody is waited for, so one slow machine or line holds nobody
up (NET-8/NET-9's stalls); the pace (`match_pace_v1.gd`) slows the clock for a player whose
input lags (`Lag`, `MostLag`) more than a second or grows. Only one who lags `maxLagFrames`
(10 s) holds the clock, and is lost after the timeout. A returner is in from the first frame
his input is in time for; one on a machine slower than the clock is let in after a while
even before he has what there was when he was welcomed (`Peer::CatchUpNow`, NET-9's rule):
the clock never waits for one who is out, so he might never get there; once in, his lag
slows the clock and, past `maxLagFrames`, holds it while he gets on. The Welcome says `clocked` (bit 1 of its `active` byte); a clocked
peer forgets sent input only when a closed frame holds it, and sends again what no frame
holds after a takeover once the new host's frames have come (no order lost or doubled:
`TestLockstepMigration` with clocked). Tests: `TestLockstepClocked` and the session tests
(Changes, Migration, Returns, LateReturn) in both modes; `native_net_processes_test.gd`.
Known: the host's own orders reach the clock without a line (an advantage Recoil and Factorio accept).

## Network matches: the speed follows the slowest machine (2026-11-24)

`bridge/net/match_pace_v1.gd` (the host's; no network, no clock of its own). Every
machine says once a second (PONG; protocol 4, which is not released, was extended) what
nine of ten of its last 60 steps stay under (`BarLockstepGame.load`, hash included) and
which share of the last second's frames it left undone though they were there. The
host's clock falls when that is 5 % or more twice, or a lot once and the step times say
so too, **and** the host itself ran out of frames waiting for that player's input; a
machine that only says it is slow changes nothing. Down within a second to what that
machine did less 5 % (at most a tenth at once when the step times do not explain it),
up over ten. It stays until the step times have said for 10 s that more would do, twice
as long each time that was wrong (to 240 s); if they never do, a try every 120 s.

- **Limits.** The host's floor (50 % by default), and 300 s (`hold_limit`) in which one
  player may hold the match below full speed, a second of it back for every four he does
  not, kept when he leaves and comes back or another host takes over. Then he no longer
  counts until half of it is back; "slows the match down", "Send away" and 30 s without
  input are what is left. Machines that cannot do the floor stall at it as before.
- **Who counts.** The players of the moment, the host's own machine too; not who watches
  or is catching up, nor for 10 s after a player is back. Nothing moves during a pause.
- **Told.** PACE, at most seven times a second while it changes: the guests' clocks run
  at the same share (before, a guest only guessed from how many frames had come). The
  next host goes on at that speed with the same settings, player and seconds. A line in
  the chat when it slows, when it is full again and when somebody no longer counts; the
  list of people says the speed. The host's settings are in the lobby.
- **Apart from.** The input delay counts frames, so it follows the share. Frames hold
  what they held: records, saves and hashes do not know of it.

Tests: `match_pace_v1_test.gd` (simulated machines: a Pi, a deficit of a tenth, drawing
too slow, spikes, a liar, one that holds back, flapping, recovery, a bad line, taking
over, random reports); `native_net_processes_test.gd` `pace`, `pace_line`,
`pace_takeover` and by name `pace_off`, `pace_line_off`, `pace_back`, `pace_bad`
(`BarLockstepGame.set_step_delay` makes a machine slow). Not tried on a Pi.
## Network matches behind routers: the internet transport (2026-11-24)

| file | what |
| --- | --- |
| `sim/net_rtc` | `libcommandrtc_gdextension`, classes `CommandRtcPeer`, `CommandRtcEnvelope`, `CommandRtcPortMapper`: libdatachannel (ICE, DTLS, SCTP) on Mbed TLS, and libplum; not linked with the simulation |
| `bridge/net/net_rtc_transport_v1.gd` | the session's transport over it: invitations, answers, rooms, limits |
| `net_rtc_v1.gd` | the codes; `net_rtc_settings_v1.gd` what is allowed; `net_rtc_keys_v1.gd` a host met by a code |
| `net_rtc_meeting_v1.gd` | how two meet in a room of a server that is trusted with nothing |
| `net_introduction_v1.gd` | the interface (no server: the default), `_memory_v1` the tests' double, `_relay_v1` a relay for this computer and its network |
| `net_port_mapping_v1.gd` | asks the router for a port |

**Off by default.** There is no built-in server. With nothing set an invitation has only
public addresses this computer has itself (IPv6 mostly), or is refused with the reason.
`stun:` and `turn:` servers, the local network's addresses, relay only and port mapping
are each a setting. Names are looked up only of servers the player has named.

**How two connect.** The host's copy makes an invitation for one guest (about 1,100
characters, copied or a file), the guest's an answer, which goes back; or both meet in a
room (`room + secret`, 13 letters): CPace over the secret first (one guess a knock, 20
wrong ones close the room), then both descriptions encrypted with X25519 keys that CPace
has authenticated. The invitation has the host's certificate, the same as over TCP: DTLS
accepts no other, so nobody has to compare fingerprints. The guest's is made for the
connection. DTLS 1.2, ECDHE, AES-GCM or ChaCha20. Passwords (CPace), places and all else
of the session are unchanged on top. The SDP that libdatachannel reads is made here from
a checked description of at most 1 KiB and 16 addresses; a stranger's text never gets
there. Multicast, link-local, reserved and translated addresses are never tried, private
ones only with "local network".

**Limits.** 64 KiB a message, 2 KiB before trust (refused by its announced length), one
message at a time before trust, 256 KiB and 300 messages a second, 16 MiB unsent, 8 s to
say something. SCTP does not let a reader hold back one peer, so there is a window above
it (32 KiB, 512 KiB when trusted, 1 MiB for a guest's host): who sends more than he was
allowed is cut off, and what waits is bounded also while nobody polls. One channel, 16
KiB frames; libdatachannel's threads only fill that queue.

**What reading the sources found**, and the files around them (nothing of theirs is
changed; calls are redirected at compile time):
- libdatachannel with Mbed TLS lets in a DTLS client that shows no certificate
  (`dtls_guard.c`; the test fails without it);
- "relay only" in libdatachannel only filters what is told: libjuice still sends checks
  from its own socket to whatever address the other names, which shows him ours
  (`juice_guard.c`; the test fails without it);
- ICE gives up after 39.5 s, people do not: a guest with a code goes on trying for as long
  as the invitation lasts (`juice_guard.c`);
- usrsctp has data races that ThreadSanitizer reports (counters and timers of its own;
  none outside it in `net_rtc_tests`), which are left as they are;
- libplum uses freed memory in every UPnP answer, writes PCP lifetimes in the wrong
  byte order (two hours become 17 years), believes answers from anybody, follows URLs in
  them to any computer (`plum_guard.c` says all).

**Addresses.** Directly connected players see each other's address; that is what a
direct connection is. Relay only sends nothing to the other side but through the relay
(he sees the relay's address, the relay sees ours); it needs a TURN server of the
player's choice. The roster has no addresses over this transport, so players do not
learn each other's from the host. A DTLS 1.2 handshake shows the host's certificate to
who listens on the line: the same host can be recognised by it.

**Not there.** Taking over a match when the host is gone (no standing connections yet:
the match ends with a message, or goes on alone for one of two); the social layer; one
host for TCP and this at once; TURN over TCP or TLS, ICE-TCP; the introduction server;
all guests share one measure of wrong passwords, because addresses say nothing. A lost
datagram at a low rate costs about a retransmission timeout (200 ms and up): at 5 % loss
a match will feel it.

Tests: `net_rtc_tests` (C++; `NET_RTC_FUZZ=N`, `-DNET_RTC_SANITIZE=ON`),
`bridge/net/net_rtc_v1_test.gd`, `optional/tests/rtc_match_test.gd` (a match between two
processes). 127.0.0.1 only; the router in the mapping tests is made up, nothing is sent
to a real one. **Not tried**: real routers, two machines, real STUN or TURN servers,
Linux, Windows, the Pi; nobody outside has read it.

The sources are not in Git and no build downloads them: `NET_RTC_SOURCES_DIR` (default
`tmp/net-src-20261124/src`); `sim/THIRD_PARTY_NOTICES.md` has archives and licences.

## Network matches: games found by themselves, game files sent (2026-11-26)

| file | what |
| --- | --- |
| `bridge/net/net_discovery_settings_v1.gd` | looking and announcing on or off, sending files on or off, the most taken (user://net/discovery.json) |
| `bridge/net/net_content_transfer_v1.gd` | the host's and the guest's side of sending files: the list, asks, pieces, checks |
| `bridge/net/net_content_store_v1.gd` | the guest's folder for them (user://downloaded_content): files by SHA-256, sets of links |
| `sim_native/native_net_content_v1.gd` | which files a match of a map and factions plays on; which paths a guest takes |
| `net_session_v1.gd` | CONTENT (30): bytes of the above, in the lobby only; a guest whose data differ is let in |
| `bridge/net/net_content_transfer_v1_test.gd`, `sim_native/native_net_content_test.gd` | the tests (no network; processes on 127.0.0.1) |

**Finding games.** The page to host or join looks for games in the local network while
it is open (it listens on UDP 8453 and sends nothing; nothing listens before the page
opens, and it stops when the page closes or the lobby opens). A game hosted for the
local network says once a second that it is there; one hosted on 127.0.0.1 or over the
internet transport does not. Both are on by default, each turned off with its box, and
that is remembered. What is heard is anybody's word as before: joining shows the host's
fingerprint and proves the password. IPv6 is not looked in: Godot's `PacketPeerUDP` can
join an IPv6 multicast group (`join_multicast_group`, ff02::1), but only on an interface
named for each network, and Godot has no mDNS; IPv4 broadcast reaches home networks.
Left for later.

**Files a guest lacks.** The lobby says which data it plays on (the digest of
`native_net_identity_v1.gd`). A guest whose own differ, or who lacks the map or a
faction, asks the host for its list of that match's files: the map's folder, the
definitions, scripts and Lua tables of the factions in it (Legion's own folder when he
plays), the Lua file system with its `.vfs_index` files: exactly what the digest is made
of, and the rest of the map's folder (its ground pictures). The guest compares
(its own file at the same place, or the same one further up where a folder of the data
is a link, or one sent before) and asks only for files it does not have alike, by number
in the list, a range of 240 KB at a time, at most two ranges on the way (the lobby's chat
is never far behind). The host sends 60 KB pieces of files of its list alone, to whom
asked, at most 32 MB/s for everybody and 4 GB to one guest while the lobby's data are the
same (settings of the room); it can turn sending off (a box in its lobby). The guest
takes at most 4 GB for one match (setting, 16 MB to 64 GB), refuses a list with a path
that is absolute, has `..`, a drive, a backslash or a control character, is not of that
map or its factions, or is both a file and a folder; checks each file's SHA-256 when it
is whole (a file that is not what the list says is thrown away and asked for once more,
then the guest gives up), and keeps them in a folder of its own,
`user://downloaded_content`: `store/<sha256>` (`.part` while coming: a guest that left
goes on where it stopped), and `sets/<digest>/`, the match's data laid out as in the
data folder, links to those files and to the player's own alike files. When the set's
digest is the lobby's, the guest can say he is ready and plays from it; it is kept (the
newest four sets, the store's files they use). Nothing is written through a link or
outside that folder; removing a set removes links, never what they lead to; the game's
installed data are only read. Encrypted sessions carry it encrypted, like everything
else; it goes over TCP, ENet and WebSocket (tested) and the internet transport (the same
session messages; not tested there). Maps there is only a bundle of (no export) are not sent: their
files are made from the bundle and BAR's game pack where they are played; the player
is told the map is not there. BAR's art (models, textures, sounds) is not part of a
match's data here and is not sent: it comes from the BAR package in the player's data
folder (the first-start page); without it the units are stand-ins, and the match is the
same. Content packs (PACK-1, not merged here) are not sent; their files are to be added to
`native_net_content_v1.gd` when they land.

The files are the host's copy of the game's data, which is BAR's content: passing it to
other players is the owner's (and each host's) responsibility; nothing here checks
whether that is allowed.

Since a guest whose data differ is let in, the match's number no longer has the data's
digest in it (it had the default map's): the lobby has the digest of what it plays on, and
a guest plays only on data of that digest.

Tests: `net_content_transfer_v1_test.gd` (no network: what differs comes, the rest is the
guest's own; a second time nothing comes; resumed; a changed piece; too much for the
guest, for the host; sending off; paths out of the folder; a file that is a folder; a
piece nobody asked for; asks for what is not there; links planted in the folder; the
settings), `native_net_content_test.gd` (Godot processes on 127.0.0.1: a guest without
the map, without Legion, with one Legion file changed (that file alone comes), stopped
half way and back; a changed piece, too much, a path outside; over ENet and WebSocket;
the match runs 600 frames and both copies have the same state; the host's list made
late while its lobby changes to data whose digest it is still working out (`busy`);
games found as soon as one hosts, gone when it stops).

The host's list of files is made on a thread from the lobby key and digest it was
asked for, never from the lobby as it is when the thread runs: on a busy machine the
lobby may have changed by then (a faction of the same data: same digest, still being
worked out), and a list made of that state was refused ("other data") and kept, so the
guest could not get the files at all until the lobby's data changed (NET-7). A list
that could not be made is not kept: who asks again has it made anew, and a guest the
host said no to asks again when the host's next lobby comes. A guest asks at most 100
times a second (`ASKS_PER_SECOND`) and waits for the rest: the host sends away a member
who sends more than 120 content messages a second, and at the host's 32 MB/s the 240 KB
ranges would need 140. While the host is still working out what its lobby's data are
(the lobby's digest is empty after a change), a guest cannot say he is ready ("Checking
game data…"), and when the lobby's data become other than those the guests said they
were ready for, the host makes everybody say it again: before, a guest with other data
of that map could be ready in between and the host could start a match the guest's data
did not make ("The match was set up differently on your machine").

## Direct control: Recoil's FPS mode (2026-11-28)

A player drives one of their units with the keys and aims its weapons along the view
(`core/src/direct_control.cpp`; the client is `godot/bridge/client/command_first_person_v1.gd`,
the whole design `docs/FIRST_PERSON_MODE.md`). Recoil's `NETMSG_DIRECT_CONTROL` and
`NETMSG_DC_UPDATE` are three orders here (`CMD_DIRECT_CONTROL`, `CMD_DIRECT_STATE`,
`CMD_DIRECT_RELEASE` in `sim.h`), caught in `Sim::GiveOrder` before Lua and the command
AI, so the match record, replays and the network carry them unchanged; only the player
who took a unit (`Sim::SetActingPlayer`, set by `ApplyAction`) steers or releases it. A
frame system `players` after `teams` runs `FPSUnitController::Update`. Hooks: path
following and obstacle avoidance skipped, `UpdateDirectGroundControl` in
`UpdateUnitPosition`, `ChangeSpeed(..., fpsMode)`, the FPS strafe and bounce scales,
the fire gate in `WeaponCanFire`, the cannon range rule, beam lasers 5 % shorter, the
hover and strafe aircraft parts, release on death, team change, resignation and a
player lost from a network match (`BarLockstepGame::PlayerLeft`). Command's own rule: a
ground unit without a reverse gear gets one at `DIRECT_REVERSE_SHARE` of its top
speed while driven; and, also only while driven, mouse flight for planes (key bit 64),
hovercraft drift and ships that turn by their speed (`DIRECT_*` in `sim.h`), and Zero-K's
jump jets for a driven walker (key bit 128: `StartDirectJump`, Zero-K's parabola under the
script mover, `DIRECT_JUMP_*`; it lands if let go, `directJumps_`), armour and mending
(`DIRECT_DAMAGE_TAKEN` in `DoDamage`, `DIRECT_REPAIR_SHARE`), one picked weapon (the state
order's fourth number, `WeaponCanFire`) and a walker's sprint (`DIRECT_SPRINT_*`). Match option `direct_control` (on by default;
`Sim::SetDirectControlAllowed`). Nothing runs while `directControlled_` and `directJumps_` are 0: every
recording is byte-identical. Tests: `barsim_lua_tests` (`TestDirectControlLockstep`),
`native_first_person_real_test.gd`.

## Low-end machines (2026-11-24)

Goal: Raspberry Pi 4 (Cortex-A72) and 5 (A76). No result changes: every number
below is from runs whose traces (state hash of every frame) are byte-identical to
the ones before.

**Measuring.** `-DBARSIM_COUNTERS=ON`: instructions, cycles and allocations per phase
and Lua call-in (`BARSIM_COUNTERS_OUT=file.json`, `_FROM`, `_TO`); unlike time they do
not depend on what else the machine does. `-DBARSIM_CACHE_MODEL=ON`: an A72's and an
A76's caches along with the runner (`BARSIM_CACHE_PCS=1`: who misses).
`barsim_run --threads=N --thread-jitter=SEED --view=ALLYTEAM,bytes,every,from`.

Million instructions a step, 20 unit kinds a side, all gadgets, one thread:

| | before | after | after p50 / p95 / p99 / max | allocations | Pi 4 estimate, ms before / after | Pi 5 |
|---|---|---|---|---|---|---|
| fight 100 | 5.7 | 5.0 | 4.9 / 8.4 / 9.4 / 13.6 | 451 / 185 | 4.6 / 4.2 | 1.6 |
| fight 200 | 9.2 | 7.7 | 7.7 / 11.7 / 12.9 / 18.8 | 728 / 260 | 7.9 / 6.8 | 3.0 |
| fight 400 | 16.2 | 13.0 | 12.8 / 17.5 / 20.4 / 29.6 | 1312 / 424 | 14.4 / 12.0 | 5.9 |
| fight 800 | 34.4 | 26.4 | 26.0 / 33.1 / 41.7 / 47.4 | 2728 / 875 | 32 / 26 | 13 |
| move 800 | 22.1 | 15.1 | 14.3 / 20.4 / 24.6 / 70.7 | 847 / 200 | 22 / 16 | 8 |
| idle 800 | 13.1 | 8.9 | 6.7 / 32.2 / 34.7 / 39.4 | 413 / 109 | 13 / 9 | 4 |
| economy 800 | 14.6 | 13.4 | 11.3 / 28.6 / 34.1 / 41.2 | 725 / 524 | 15 / 13 | 7 |

50 to 100 idle or building units cost up to 5% more (0.1 million: `SnapshotQuads`
goes over all cells). LTO on top: 24.5; LTO and PGO: 23.2; `-mcpu=cortex-a72` code
(run on the Mac): 24.6, same trace.

The estimate is instructions / 1.3 + 10 cycles a miss of 32 KB + 75 ns a miss of 1 MB
at 1.5 GHz (A76: 2.0 at 2.4 GHz, its own caches, 60 ns). 1.3 and 2.0 are assumptions;
no prefetcher, no TLB (units lie by id, one to a page), the caches to itself, no
other work on the board. Take it as plus or minus 40%. Nothing was run on a Pi.

**What was done.** Piece transforms only when asked for (the hash has positions and
angles, not transforms); script threads without allocations, dense opcodes, constant
Query functions answered at once; cells of the quad field count ally teams; queries of
steering and collisions from one array; cheap conditions first; what every phase reads
of a unit together (L2 misses of the model: 162,000 to 136,000 a step in fight 800);
scratch lists in ray tests; Sin and Cos together; small math inlined.

**Threads** (`Sim::SetThreads`, default 1, `worker_pool.h`): pathfinder layers, queued
searches, steering, collisions, animations, weapon vectors. The caller's own
instructions, fight 800: 26.4 (1), 21.5 (2), 19.8 (3), 19.0 (4) on a machine whose
load average was 50. Frame phases that draw random numbers or call Lua stay serial.

**State hash.** See "The state hash, version 2" below (it was FNV-1a byte by byte and
cost more than a step). `Sequencer::Config::hashEvery` / `Peer::SetHashEvery(n)` compare
every n-th frame only (1, the default).

**View** (`view.h`, prototype binding `godot/barsim_publish.*`, not in its CMake list):
made on the step's thread, 0.34 million instructions a frame for 534 units seen, 409
rows due, 298 projectiles; what is left for the main thread is copying about 50 KB.
Hooks it needs: `BarSimNative` owns a `BarViewPublisher`, `step()` ends with
`Publish(*sim_)`, `register_types` both classes; in the adapter `_publish_snapshot`
takes the arrays instead of `known_units` / `projectile_rows` and listeners
(`bar_native_world_view`, `recoil_projectile_trail_batch`, HUD, minimap) read columns;
`set_focus` from the camera; effects stay `effect_rows` until they are columns too.
That the main thread falls to 3 ms is not shown: it is the listeners' GDScript.

**Thin client** (`view_stream.h`): one side's view as bytes, fog-safe (handles, rows
only from what the side may see), bounded, in lockstep framing; orders go back as
`PlayerAction`s. Fight 800, 534 seen, 10 Hz: 32 KB/s at 4,096 bytes a message (mean
place error 1.5 elmos, 15 at worst), 14 KB/s at 1,500 (16 and 209: too little). The
server's part is 0.84 million instructions a frame. Not in the stream: features,
terrain, resources, piece poses (the client runs scripts for show from `flags` and
`aim`), effects; no transport is wired to it.

**What a board carries** (30 Hz without slowing down, from the estimates, p95 within
20 ms of a step's 33): Pi 4, 1 thread, about 450 fighting or 800 moving units; 3
threads, about 600 (drawing then has one core); 800 fighting has p95 near 33 ms: it
will slow down in peaks. Pi 5: 800 fighting, about 1,200 with 3 threads
(extrapolated). Above that: thin client. What may adapt without changing results:
threads, view rates and focus, `hashEvery`, the step ahead, game speed.

## Engine fixes from recorded matches, unsynced state, demos, one answer on every processor

### What differed between arm64 and x86-64, and is fixed

A rules parameter that Lua set to 0/0: an invalid operation makes the NaN 7fc00000 on
arm64 and ffc00000 on x86-64, and `StateHash` took the bits. Nothing else of the match
differed. Now a NaN or an infinity given where Recoil reads `lua_tofloat` is the error it
is there (`LuaToFloat`, REPORT_LUANAN), and a hash knows one NaN (`HashBits`). The same
class, found by calling every `Spring.*` function and giving orders with numbers that are
none or too large, and comparing the hashes of both processors:

- A float out of an integer's range is undefined when cast; arm64 saturates, x86-64 does
  not. `ToInt`, `ToInt64`, `ToSquare` (fmath.h) and Lua's `lua_number2int(eger)` give
  x86-64's answer everywhere (`ToSquare`: off the map). `("abc"):sub(1e30)`, `VFS.Pack*`,
  order parameters (options, unit ids, tags) and Lua's setters went through such casts.
- `Sin`, `Cos` beyond 2^7 pi/2 use streflop's reduction, as Recoil; before, they called
  themselves without end from about 5.8e19 on.
- `tostring` and `string.format` no longer ask the C library for `log10` and `pow`. (On
  macOS both processors gave the tables' answers already; other libraries need not.)

### The unsynced state

`LuaHost::StartUnsynced(config, error)` after `Init`, before the match: the unsynced half
of the handle (`draw.lua`) in a second Lua state with Recoil's unsynced environment.
`Spring.*` only reads; random numbers and path searches are its own; `gl` does nothing.
It reaches the match by `Spring.SendLuaRulesMsg` alone. `UnsyncedConfig::deliver = false`
leaves the messages to the host (`TakeUnsyncedMessages`) to send as a player's.
`barsim_run --lua-unsynced[=seed]`.

### Demos (.sdfz)

`oracle/demo.py info FILE`, `scenario FILE OUT.json`, `selftest [FILE ...]`. Only the
engine and game a demo was recorded with can replay it (`--force` tries). Packets whose
effect is not ported are counted by name in the runner's `BARSIM_NET` line.
`run_oracle.py` records one with `"demo": true` and plays one with `"demoFile"`.

### Known gaps

Unknown order ids below 1000 are refused (Recoil queues them for `CommandFallback`).
`SetUnitHealth{build < 1}` of a finished unit turns it into a nanoframe again, as in Recoil
(QUICK-START-1, 2026-12-03: BAR's Quick Start spawns its buildings so; before, it was a counted gap
and they stood finished at once, their income early).

## Cheaper steps, second pass (2026-11-24)

Nothing here changes a result (state hash of every frame in every recording).

- *Target searches* go over bits of the cells that hold a side's units
  (`Sim::ForQuadsWith`), not over every cell in range.
- *The pathfinder's blocks* (`NodeLayer::UpdateOpenBlock`): without structures or
  exit-only zones, dry ground is worked out per 2 x 2 squares (slopes and types are).
- *Weapon vectors* are kept while the unit, its axes and the two pieces are as they
  were (`Weapon::vectorSource`, `LocalModel::Version`). `-DBARSIM_CHECK_CACHES` works
  them out all the same and stops on a difference.
- *Collisions* test a row of neighbours at once (compilers make it NEON or SSE; what
  it lets through is decided by the scalar test). Headings, new speeds and the last
  part of a move are shared out among the workers too.
- *The smooth mesh's digest* is made when a hash asks for it.
- *Lua's memory* comes from lists of free blocks by size (`sim/lua/src/lua_pool.h`).
- `StepThreadsFor(FastCores())` (`worker_pool.h`) is the rule for `Sim::SetThreads`:
  fast physical cores less the host's main and drawing threads, 4 at most; a
  Raspberry Pi gets 2. Not switched on by the core: a host calls it.
  `barsim_run --threads=auto`.
- `python3 sim/tests/counter_gate.py`: instructions, allocations and Lua calls a step
  of four scenes against limits (`tests/data/counter_gate.json`). Not times.
- Builds: preset `x86-64-v3` (`BARSIM_CPU=x86-64-v3`), beside `cortex-a72`,
  `cortex-a76`; same results, no fused multiply-add. The default needs no newer CPU.

## Shared paths for groups, an option (PATH-2, 2026-11-25)

Not Recoil's, off by default. Off, nothing of it runs: 190 recordings, with and without
BAR's Lua, give byte-identical traces to the build without it, on arm64 at 1 and 4
threads and on x86_64. On, a match is the same on 1, 2, 4 and 8 threads and on both
processors (the same 190, and the fuzz below).

**What it does** (`core/include/barsim/group_path.h`, `core/src/group_path.cpp`, hooks in
`qtpfs_manager.cpp`). Requests of one move class whose goals lie within 96 squares of each
other share one search: a cost field grown from the goal outwards over that class's quad
tree leaves, heading for where the units are. Its leaves are the sectors of a hierarchical
graph; each knows the next one towards the goal, so a unit's route is a walk, not a
search. The route is an ordinary QTPFS path (nodes, points, smoothing, repath trigger), so
following, steering, repairs and dead-path marking are those of the port. Where it helps:

- The straight-line test of a group's members is asked of the leaves (open leaves along
  the line) instead of square by square: about 50 times fewer instructions; on 4,000
  random lines fewer than 1% differ, at corners (`test_group_path.cpp`).
- One field instead of a bidirectional search per unit, and no node limit: routes are
  whole where QTPFS gives partial ones.
- The first leaf is left by the neighbour best for the unit's own position; the last part
  is a straight line to the unit's own goal from as far back as it is in sight (a short
  search back from the goal otherwise); the beginning is straightened when going straight
  costs no more. No leaf twice.

Everything else searches itself as with the option off: fewer than 6 requests, a goal or
start that is closed or exit-only, a start the field cannot reach within 131,072 leaves, a
route longer than 1,024 leaves, repairs of paths the ground changed under, a request that
has waited 30 frames.

**Work in counted units**, never time: 16,384 leaves a frame for all fields, 128 routes,
64 own searches of requests a field could not serve; the rest waits a frame, moving as a
queued request does. **Fields** are kept for 300 unused frames, 24 at most (the one unused
longest goes, then the older), and end when the layer re-tesselates a 16 x 16 block the
field looked at (terrain, buildings, features). **State**: every field's contents (a digest
of each expansion), its use and the waits per path are in the state hash. A saved game and
a replay are the record played again, so they are covered by the option being part of the
match: `Sim::SetGroupPaths` (before the first step), `barsim_run --group-paths` or
`"groupPaths": true`, the binding's `set_group_paths`, the match option `group_paths`
(`native_match_options_v1.gd`, from the setup choice `group_paths` of
`native_match_setup_v1.gd`), and in network matches the lobby's format byte (2: on; an
older build refuses such a lobby).

Also changed for everybody, with no change of result: `IPath::RemovePoint`/`RemoveNode`
erase with one move instead of element by element.

**Measured** with `tools/path_lab.cpp` (instructions of the step's thread, 1 thread;
`time` frames to arrival; `stuck`: further than a block from its goal when its order
ended; `crowd`: units within 240 elmos of the map's middle, per frame where any were).
Off → on; one order on frame 0 (`spam`: again every 20 frames to frame 200, `split`: half
sent elsewhere on frame 240, `spread`: from all over the map, `far`: corner to corner,
`mix`: eight classes, `same`: one goal for all, else a block of goals 48 elmos apart).
`gaps`: a building row closes one of two gaps on frame 200 and goes on frame 1200.

| scene | units | step, mean (M) | first 300 frames (M) | worst step (M) | time mean | time p95 | stuck | length (elmos) | crowd max | off = base; on: 1 = 4 threads = x86 |
|---|---|---|---|---|---|---|---|---|---|---|
| open  | 10 | 0.05→0.05 | 18→17 | 1.6→0.3 | 1453→1453 (+0%) | 1453→1453 | 0/0 | 4210→4210 (+0%) | 10/10 | yes / yes |
| open  | 100 | 0.45→0.45 | 185→174 | 14.0→2.5 | 1453→1453 (+0%) | 1453→1453 | 0/0 | 4210→4210 (+0%) | 70/70 | yes / yes |
| open  | 1000 | 4.04→3.99 | 2018→1838 | 210.2→31.5 | 1191→1191 (+0%) | 1344→1344 | 0/0 | 3518→3518 (+0%) | 89/89 | yes / yes |
| maze  | 10 | 0.06→0.06 | 47→25 | 30.0→7.8 | 3828→3764 (-2%) | 3897→3844 | 0/0 | 11098→10900 (-2%) | 0/8 | yes / yes |
| maze  | 100 | 0.65→0.65 | 338→224 | 144.0→28.6 | 3919→3820 (-3%) | 4136→4053 | 0/0 | 11211→11007 (-2%) | 0/36 | yes / yes |
| maze  | 400 | 3.06→3.01 | 1353→938 | 490.8→47.5 | 3914→3833 (-2%) | 4441→4354 | 10/10 | 11017→10883 (-1%) | 5/77 | yes / yes |
| choke  | 100 | 0.41→0.44 | 195→193 | 14.2→6.0 | 1106→1103 (-0%) | 1150→1142 | 0/0 | 3190→3180 (-0%) | 95/96 | yes / yes |
| choke same=1 | 400 | 2.50→2.55 | 878→834 | 60.0→20.8 | 1166→1154 (-1%) | 1364→1351 | 0/0 | 3747→3674 (-2%) | 230/240 | yes / yes |
| choke  | 1000 | 4.50→4.63 | 2458→2237 | 164.8→31.3 | 1123→1124 (+0%) | 1277→1312 | 0/0 | 3170→3161 (-0%) | 492/504 | yes / yes |
| gaps  | 400 | 1.95→1.99 | 910→856 | 57.0→14.6 | 1410→1435 (+2%) | 1624→1636 | 0/0 | 3982→4038 (+1%) | 86/96 | yes / yes |
| gaps:spam  | 400 | 1.95→2.00 | 918→865 | 57.0→14.8 | 1410→1435 (+2%) | 1624→1636 | 0/0 | 3982→4038 (+1%) | 86/96 | yes / yes |
| comet_catcher_remake_1_8  | 10 | 0.05→0.05 | 23→19 | 5.3→1.7 | 2580→2580 (+0%) | 2644→2644 | 0/0 | 7450→7450 (+0%) | 10/10 | yes / yes |
| comet_catcher_remake_1_8  | 400 | 1.98→2.05 | 913→785 | 127.1→24.0 | 2623→2644 (+1%) | 2720→2782 | 0/0 | 7575→7608 (+0%) | 104/107 | yes / yes |
| comet_catcher_remake_1_8:spread  | 1000 | 3.35→3.36 | 1751→1496 | 326.6→38.4 | 1578→1584 (+0%) | 2672→2676 | 3/3 | 4601→4635 (+1%) | 11/9 | yes / yes |
| titanduel_2_2  | 400 | 1.90→1.85 | 839→747 | 64.3→18.1 | 1863→1848 (-1%) | 1916→1883 | 0/0 | 5340→5286 (-1%) | 46/50 | yes / yes |
| titanduel_2_2:spread mix=1 | 400 | 1.49→1.47 | 747→649 | 133.1→25.9 | 1481→1486 (+0%) | 3114→3185 | 6/6 | 3411→3436 (+1%) | 4/5 | yes / yes |
| titanduel_2_2:split mix=1 | 400 | 1.97→1.93 | 1054→908 | 151.1→29.0 | 2247→2236 (-0%) | 3406→3413 | 0/0 | 4931→4938 (+0%) | 11/12 | yes / yes |
| angel_crossing_1_4 mix=1 | 100 | 0.49→0.49 | 279→281 | 79.5→42.0 | 4176→4185 (+0%) | 6092→6056 | 1/1 | 9274→9274 (-0%) | 18/12 | yes / yes |
| angel_crossing_1_4 mix=1 | 400 | 2.12→2.10 | 1180→1040 | 272.1→48.2 | 4214→4267 (+1%) | 5864→5986 | 2/2 | 9375→9474 (+1%) | 55/63 | yes / yes |
| angel_crossing_1_4:spam mix=1 | 1000 | 5.77→5.66 | 3136→2787 | 565.1→40.6 | 4360→4370 (+0%) | 5965→5997 | 4/7 | 9513→9575 (+1%) | 91/91 | yes / yes |
| red_comet_remake_1_8  | 400 | 1.85→2.12 | 969→973 | 45.6→17.9 | 2003→2018 (+1%) | 2131→2222 | 0/0 | 5746→5790 (+1%) | 101/155 | yes / yes |
| red_comet_remake_1_8:far mix=1 | 400 | 2.12→2.24 | 1093→1042 | 138.6→53.3 | 2832→2872 (+1%) | 6000→4876 | 32/24 | 5769→5889 (+2%) | 70/97 | yes / yes |

So: the worst step of a group order is 2 to 14 times smaller (the straight lines and the
one field instead of a search each); a whole match costs about the same (from 3% less to
15% more: red_comet, where more units take the same lanes and collide more). Travel times
are within 3% either way: shorter in the maze (whole routes instead of partial ones),
slightly longer where many units follow one route (lanes are shared, crowds at chokepoints
grow: `crowd max`). Not better at everything; it stays off by default. A wish for later:
spreading a group over several lanes.

Not done: a Pi, Linux or Windows machine; 2 threads on the recordings (2 and 8 threads on
the scenes and in the fuzz). With SPD-2's state hash (`spd2a.patch`) the one line in
`Sim::StateHash` becomes `if (GroupPaths()) sink.U64(pathManager_.GroupPathDigest());`.

## Bad input, long random matches, the odd battle hash (2026-11-25)

- **`barsim_run --fuzz-orders=SEED[,PER_FRAME]`** (`tools/barsim_run_fuzz.h`): every
  frame, rubbish arrives as a network order's payload and goes the way a match's
  does (`DecodeAction`, `ApplyAction` for one of the teams, BAR's gadgets asked as
  in `BarLockstepGame`), and the same bytes go through the wire's `StreamDecoder`
  framed and torn. `scripts/run-native-fuzz-orders.sh` runs it on the recorded duels'
  full scenarios at 1 thread and at 4 with jitter and compares every frame's hash.
- **Found by it:** `Sim::TestUnitWeapon` read `weaponDefs[-1]` for a weapon without
  a definition (a scenario without `combatDefs`): BAR's `unit_target_on_the_move`
  asks `GetUnitWeaponTestTarget` from `AllowCommand` for a ground target, and the
  runner crashed (SIGSEGV in `WeaponTestTarget`). Such a weapon now answers nothing,
  as an unknown weapon number does. Nothing with definitions changes.
- **`scripts/run-native-match-soak.sh`**: the recorded duels (Angel Crossing,
  Comet Catcher, TitanDuel) with seeds of the synced stream nobody recorded, for
  thousands of frames at 1, 2 and 4 threads (with jitter), optionally an x86_64
  runner; every frame's hash must be equal.
- **The 800-unit hash of 2026-11-23** (`b3ce2e48ef191863` once, `428f3b1a6da515b3`
  otherwise): one windowed run of a development build made while the step on its
  own thread was being written, before the bench ignored input and before
  `KeepGroundBlocks` and the COB thread fix. Not seen since in any run of the bench
  (the battle's hash has since changed with the code: `7da4a88f43859ec1` on
  `8d7304d`, the same at 1 and 4 threads). Explained as far as the
  records allow in `_recovery/engine-patches-20261124/investigate-STATUS.md`.

## Recoil's sync checksum and the exact profile (XP-1, XP-4; 2026-11-25)

Recoil's clients answer every frame with a checksum of a chain of writes
(`CSyncChecker`: every assignment to a synced vector or short, the animation
record of each frame, the path layers' checksum at load). Cross-play needs our
chain equal to theirs, write by write. Plan and facts:
`docs/NEXT_ENGINE_ARCHITECTURE_2026-11-25.md`, 4.7.

- `barsim/sync_writes.h`: the chain (XXH3, reset every 4,096 frames, the
  animation record) is always compiled and tested (`barsim_sync_writes_tests`).
  The sink that writes every logged write to a file is compiled only with
  `-DBARSIM_SYNC_WRITES=ON`; the runner then takes `--sync-writes=FILE`.
  Without the option the objects are those of a build without it.
- **The exact profile, now the only behaviour** (2026-12-03,
  `docs/UPSTREAM_SYNC_2026-11.md` 6.8). It was `Sim::SetRecoilExact` (runner
  `--recoil-exact`, still accepted and ignored), off by default only to keep the
  2026.06.08 recordings' hashes; the corpus manifests were remade with it. Where
  the notes below say "the exact profile" or "the default profile", that is
  history: the sim always does what the exact profile did. It includes:
  - the sign of a zero where Recoil multiplies by `XZVector` (`Vec3::TimesXZ`):
    a move goal's y (`StartMoving`; below the water line it is -0 and reaches
    the checksum as a waypoint: the one difference of `stai_duel`, frame
    13,016), the flat front direction, and `Here()` in `StopMoving`;
  - an extractor's script hears `ExtractionRateChanged` in the three places
    Recoil calls it (the spin of a metal extractor; missing before);
  - `Spring.SetFeaturePosition` moves by the difference, as `Move(d, true)`;
  - the runner makes geothermal vents 5 elmos up like every other feature of a
    replayed match start and puts them down in frame 0 as BAR's `map_geofix`
    does (`Sim::SetBarGeoFix`, its stand-in, when the gadget is not run in Lua).
- Comparing: a write-logging build of the oracle engine (XP-1's hook, private,
  offline) and `run_oracle.py` make the reference log; the native run plays the
  recording's own packets (`demo.py scenario`). Results are in
  `_recovery/engine-patches-20261124/xp4-STATUS.md`.
- **Scope.** Real starts (a match from frame 0: the three demos, scripted
  openings, AI against AI, PvE) are compared write by write. Equal to the end so
  far: the demos, the scripted openings with bots, vehicles and aircraft, and
  SimpleAI on Comet Catcher and with Legion. PvE is not yet; see
  `_recovery/engine-patches-20261124/xp5-STATUS.md` for where each stops.
- **Craters need the map's hardness** (XP-5). `run_oracle.py` wrote the
  map's `maphardness` and each terrain type's hardness only for scenarios
  marked `combat`; a match from its start fights without that mark, so its
  native scenario dug craters with hardness 1 (Angel Crossing's ground is 1
  to 8): `pve_raptors_x`'s first difference (frame 2,534, a unit's ground
  normal on a crater's rim four times too high). The writer now always adds
  them; with them the raptor match is equal to frame 2,729.
- **Spawned scenarios** (XP-5). In the exact profile the runner replays the
  frames before scenario frame 0 of a replayed match start as whole frames
  (`Sim::Step`) instead of idle ones (`AdvanceIdleFrames`; the idle start,
  `"idleMatchStart"`, is gone since the client starts as BAR does, UPSTREAM-SYNC
  2026-12): the commanders' drop under
  `MoveCtrl`, the given units' scripts and slow updates. A match the Godot
  client starts (`"matchStart": {"fresh": true}`, startFrame 0) has no such
  frames: its units are made as the scenario lists them, and its start units
  are dropped in by the same stand-in as the client's
  (`barsim/command_spawn_drop.h`, frame 90 in the main loop). Script-moved units
  are walked in GeneralMoveSystem's storage order together with the aircraft
  (`Sim::ScriptMoveFrame`), as the engine does. With BAR's Lua (`--lua=all`)
  `wpn_tanks_fight` is then equal write for write over all 1,520 frames.
  Without Lua it is not: the commanders' drop is BAR's `game_initial_spawn`,
  which has no stand-in.
- **Unit scripts calling Lua** (XP-5). A COB script's `call-script
  lua_<name>(...)` goes to BAR's synced Lua global `<name>(unitID, unitDefID,
  teamID, ...)` in the exact profile (`Sim::Listener::Cob2Lua`, Recoil's
  `CLuaHandle::Cob2Lua`); the default profile still answers it with failure,
  so the recordings' hashes stay. BAR's advanced solar collector asks
  `unit_sunfacing` this way and turns to the sun: the animation sum that ended
  `pve_scavengers_x` at frame 150 and `script_mix` at frame 57 (now 2,384 and
  555). Not yet in the default profile because recordings with Lua and such a
  unit would change.
- In the game (XP-5): the match setup's choice and the network lobby's format 3
  were no longer in `godot/` by 2026-12-03, and `BarSimNative.set_recoil_exact`
  was removed then; the game runs the one behaviour.
- `sim/net_crossplay/` (CMake option `BARSIM_CROSSPLAY_LAN`, off; XP-3): the
  native simulation watches a live match of a stock Recoil 2026.06.08
  dedicated server on a private network as a spectator (`barsim_run
  --watch-recoil`, `lan_watch.py`), answers every frame with its own sync
  checksum and compares it with the server's. Private addresses only, checked
  in C++ before anything is sent. In the game: `BarRecoilWatch`, behind a
  developer's option in the multiplayer menu. Details, rules and the live test:
  `sim/net_crossplay/README.md`.
- **Legion's commander** (XP-6). `legion_land`'s difference before frame 0
  was not model data: the native run gave team 0 no side, so BAR's
  `game_initial_spawn` rolled its commander among Legion's three start units
  and got `armcom` where Recoil (start script `side=Cortex`) spawned `corcom`.
  `run_oracle.py` now writes the start script's sides as `"teamSides"`
  (`{"0": "cortex", ...}`) and the runner gives them to the Lua host's teams
  when nothing else names a side. New recordings only; with it `legion_land`
  is equal to frame 725.
- **The commanders' drop without Lua** (XP-6, exact profile only). With a
  whole-frame match start and no `game_initial_spawn` in Lua the runner does
  what that gadget does to the start units ("otherUnits"): `MoveCtrl.Enable`,
  the stun and every blocking flag off at GameStart, and at frame 90
  (`spawnWarpInFrame`) `MoveCtrl.Disable`, no stun and the flags back. Not stood
  in for: `GG.ComSpawnDefoliate` at frame 60 (trees within 125 elmos of a
  spawn; none in the compared recordings). With it `wpn_tanks_fight` without
  Lua has every frame's writes equal to Recoil's except the animation sum:
  Armada's commander is animated by a Lua unit script (`armcom_lus.lua`), which
  only runs with BAR's Lua. Plain mode cannot be write-exact with such units.
- **Unit scripts calling Lua stay in the exact profile** (XP-6, measured): with
  the call answered in the default profile too, 57 of the 190 recordings change
  their `--lua=all` trace (no exit code changes; `_recovery/xp6-logs/gate-cob.log`),
  so making it the default means re-recording those hashes.
- **A spawned recording's start options** (XP-6). Its start script sets
  `startmetal=10000; startenergy=10000` (and `minimalsetup`), which BAR's
  `game_team_resources` turns into every team's resources and storage; the
  native scenario did not carry them, so a `--lua=all` run started with BAR's
  defaults (9,000 energy and storage less). In `script_mix` the metal maker's
  gadget then never switched it on (its `MMStatus` animation: the animation
  sum that ended the comparison at frame 555). `run_oracle.py` now writes them
  as `"startModOptions"` (into the variant's `lua.modOptions` for a variant) and
  the runner gives them to the Lua host when the scenario's `"lua"` names none.
  With them `script_mix` is equal to Recoil write for write over all 706 frames.
- **XP-6's three open differences** (XP-7, all in the exact profile only: the
  scavenger data changes `pve_scavengers`' default trace, measured; the drag
  and `GetGameSeconds` changes were not measured in the default profile; the
  team-state timing only exists with a whole-frame match start):
  - `pve_scavengers_x` f2384: BAR's scavengers copy every unit definition as
    `<name>_scav` after the unit files are read, so the export has none of
    their file tags ("raw"). The scavenger boss's hit volume (`CylY`, 111 wide,
    207 high) became a Z cylinder 207 wide, which swallowed the scout next to
    it: its line of fire started inside the boss. `DefTable::UseRecoilExactData`
    (called by `Sim::SetRecoilExact` and `Sim::Init`) gives a `<name>_scav`
    without tags those of `<name>` (cylinder axis, `holdsteady`,
    `usepiececollisionvolumes`, the weapon mounts' tags; `decloakonfire` true,
    as BAR's scavenger post-processing sets it), and `maxSlope` and
    `pushResistant` in the unit definitions. With them the match is equal to
    frame 2,393 (an animation sum).
  - `pve_raptors_x` f2729: not the crater's shape. Above its top speed a ground
    unit slows by drag and rolling resistance; Recoil takes the unit's physical
    state bits of its last update (`CUnit::Update`'s `UpdatePhysicalState`),
    ours looked at the ground under it now. The commander's death explosion dug
    the ground away under it that frame: in Recoil it was still on the ground
    (friction, speed 1.324), natively in the air (1.394). The exact profile
    calls `GetDragAccelerationVec` with the state bits and the unit's mass.
    Then f4003: `Spring.GetGameSeconds()` is `frame * INV_GAME_SPEED` in Recoil
    (a float product, one bit off the quotient on most frames); BAR's raptor
    spawner compares it with its wave timer and sent a wave 30 frames early.
    In the exact profile the Lua host answers as Recoil. Now equal to frame
    4,137 (a new path's first waypoints; not chased).
  - `legion_land` f725: the team's energy. With whole frames before scenario
    frame 0 the runner set the recorded team resources before those frames,
    which then added their income again (45 energy). The Incinerator's heat
    ray costs energy per shot: in Recoil the team ran dry three frames longer
    and the ray stopped. The runner now sets the recorded team state once the
    sim is at scenario frame 0 (whole-frame match start only). Equal over all
    1,620 frames.

- **XP-7's open differences** (XP-8; exact profile unless said otherwise):
  - `pve_scavengers_x` f2393: not the boss's weapon. A Recoil probe of its
    twelve weapons (`Spring.GetUnitWeaponState` without a key; Recoil knows no
    `"angleGood"` key and answers nothing for it, which is what broke XP-7's
    probe) is equal on every frame: weapon 3 fires on frame 2,392 in both. The
    animation differs because the boss's `AimWeapon3` returns at once while
    `get WEAPON_RELOADSTATE(3)` is ahead of the frame, and natively every
    `WEAPON_*` value (`RELOADSTATE`, `RELOADTIME`, `ACCURACY`, `SPRAY`, `RANGE`,
    `PROJECTILE_SPEED`) was answered -1: the re-aim after the shot went on and
    turned the arm back over `FireWeapon3`'s recoil animation. The exact profile
    answers them as `CUnitScript::GetUnitVal` (`UnitScriptHost::WeaponValue`;
    a negative weapon number sets the value and answers the old one). Then
    f8499: a floating building with waterline 0 is moved to its waterline by
    `CStaticMoveType::SlowUpdate`'s relative `Move`, which leaves its height +0;
    natively it was set to `-waterline`, -0, which its wreck inherited. The exact
    profile keeps the sum (`StaticMoveTypeSlowUpdate`). With both the match is
    equal over all 8,999 frames.
  - `pve_raptors_x` f4137: a raptor ordered to PATROL from the point it was spawned on. Recoil's
    `AMoveType` constructor sets the goal to the unit's position, height and
    all; natively it was flat. `CGroundMoveType::IsMovingTowards` compares the
    whole goal with the order's position * `XZVector`, so in Recoil the patrol's
    FIGHT sets the goal again (a path is asked for) before the order finishes;
    natively the goal looked reached and the path was skipped. The exact
    profile keeps the height of the first goal and compares it
    (`ExecuteMove`, `SetGoal`). Now equal to frame 5,094: a ground unit at
    x = -1.2 (outside the map's edge) is moved in Recoil before unit 8793 and
    not natively; not chased.
  - `cloak_com` f48: the oracle gives the scenario units hold fire and hold
    position when they are all there (frame 47); the orders reach them two
    frames later. Natively they were held from their creation, so a spy on fire
    at will (BAR's default) did not look for a target in its slow update on frame
    48. With a whole-frame match start the runner now gives them on the frame
    they took effect (`"holdStatesFrame"`, which `run_oracle.py` writes for new
    recordings; older ones: the last unit's creation + 3). Equal over all 920
    frames, also without Lua.
  - `trans_area` (a new reference) f540: an UNLOAD_UNITS order with a facing
    sets the cargo's `buildFacing`, a synced short in Recoil; the sync log now
    has that write. Equal over all frames.
  - Plain mode (no Lua): `fac_corlab` f131 is the lab's animation: without
    `unit_script` the lab runs its `.cob` twin, whose animations are not
    `corlab.lua`'s (with only `--lua=unit_script` it is equal over all 1,820
    frames). `trans_load` f226: BAR's `unit_airtransport_load_unload` stops the
    transport as it picks up (its `MoveRate` callin then differs); with only
    that gadget in Lua the run is equal to f403, where another gadget sets the
    commander's physics. Plain mode lacks these gadgets; not stood in for.
- **Which exact-profile items could be the default** (XP-8, measured: the 190
  recordings' whole-trace hashes with one item on in the default profile,
  plain and `--lua=all`, arm64 1 thread):
    | item | plain | `--lua=all` |
    | --- | --- | --- |
    | drag by physical state bits (XP-7) | 3 (`pve_raptors`, `pve_scavengers`, `duel_legion`) | the same 3 |
    | `Spring.GetGameSeconds` as a product (XP-7) | 2 (`pve_raptors`, `pve_scavengers`) | the same 2 |
    | unit scripts calling Lua (XP-6) | 14 (the AI and Legion matches, which run Lua in plain mode too) | 57 |
    | `WEAPON_*` values for unit scripts (XP-8) | 1 (`pve_scavengers`) | 1 |
    | structure height by relative move (XP-8) | 2 (`pve_scavengers`, `wpn_torpedo`) | 2 |

    No exit code changed. Each would need those recordings' hashes re-made, so
    all five stay in the exact profile. The hold-order frame, the goal's height
    and the `buildFacing` write only exist with a whole-frame match start or in a
    sync-writes build: the default build is unchanged.

- **XP-8's open differences** (XP-10; exact profile unless said otherwise):
  - `wpn_juno_emp`, `air_aa`, `air_raid` (load time): a structure given on a
    map tree before scenario frame 0 has BAR's `unit_footprint_clearance`
    destroy the tree in UnitCreated, so the recording (features at scenario
    frame 0) lacked it and the native match start made one feature fewer: the
    map's creation order and the feature id pool shifted. `run_oracle.py` now
    lists such features from the map's export with `"gone": true`; the runner
    makes them in the map's order and, without that gadget in Lua, destroys them
    as it does when a structure is created over them (any left go at scenario
    frame 0). All three are equal over all frames (`--lua=all`, on copies of
    their native scenarios with the features added).
  - `rez_capture` f858: `CBuilder::UpdateResurrect` calls the new unit's
    `SetHeading(heading, !upright && IsOnGround(), false, 0)`: the heading, the
    direction vectors (no smoothing) and the mid and aim points. Equal over all
    2,520 frames.
  - `wpn_torpedo` f46: `CUnit::PostInit` moves a unit that floats and is in
    water to its waterline whatever its position came from; natively only units
    not put on the ground and not under construction were. Equal over all 1,320
    frames.
  - The long live match (XP-3 live6) f17,728: not the factories' stun check
    (native factories still lack Recoil's `IsStunned()` tests; not needed so
    far). `CUnitHandler::SlowUpdateUnits` fixes its slice before the loop, from
    the number of units before it; a unit created during the last slice of a
    round (a builder's new structure) waits for the next round. Natively the
    loop read the count again and updated it at once.
  - Re-recording a reference does not give the same recording: the oracle's
    /give lands on frames that follow the machine's load (XP-10 reran XP-4's
    `wpn_tanks_fight` and `xp_vehicles` under load 100-900 and got other unit
    creation frames). A write log is remade from a recording's own demo
    (`recording.sdfz`, replayed by Recoil with the hook), or a rerun is a new
    recording with its own native scenario.

## The state hash, version 2 (2026-11-24)

`core/include/barsim/state_hash.h` has the definition, `tests/state_hash_reference.py` the
same once more in Python. One walk over the state (`Sim::StateHash`) says words to a
`StateSink`; version 2 digests them in four 64-bit lanes (XXH64's step), version 1 is the
FNV-1a there was and stays callable (`StateHash(STATE_HASH_FNV)`, `barsim_run --hash=1`;
`--hash-log=FILE` writes the other version beside every frame).

Million instructions a hash (arm64), one before / one now: fight 800 41.1 / 10.7 (cycles
28.0 / 6.5).

- *What is in it* is what was in it: `tests/state_hash_fields.inc` lists 666 fields of
  units, weapons, features, projectiles, teams (made from the sources;
  `state_hash_fields.py --check`), besides them the order of units and of the mover list,
  orders, blocking cells, reclaimers, the id pools, height and metal edits (their running
  digests), the random stream, path layers' queues, paths and searches, script threads,
  static variables and animations, piece poses, sight maps and instances, the smooth mesh,
  explosions and waiting damage, the stand-ins, wind, and the Lua host's (rules
  parameters, command descriptions, team lists, messages). Version 2 also says the
  length of lists version 1 only said the members of. A NaN is one value in both, on
  purpose. Still not in it: the Lua heap.
- *What it detects*: a change confined to one lane (one number, one bit) always; anything
  else but for one chance in 2^64. Planted in every field: low bits, signs, NaN payloads,
  -0, denormals, orders, lengths; version 1 and 2 see the same (`test_state_hash.inc`).
- *Kept from hash to hash*: a unit's pose digest (while no setter of `LocalModel` was
  called) and the smooth mesh's. Every 30 frames (`STATE_HASH_FULL_EVERY`; checkpoints at
  900 among them) and with `full` they are made anew; a wrong one is counted
  (`StateHashFaults`) and replaced. `-DBARSIM_CHECK_CACHES` does it on every hash and stops.
- *Cheating*: the hash is not cryptographic and need not be: a client that lies says any
  number, one that only looks changes no state. It finds machines that came apart.
- *Versions*: lockstep `PROTOCOL_VERSION` 3 (another is refused); the session stays at its
  unreleased `PROTOCOL` 4: a build with the old hash is refused by its source digest, match files `VERSION` 3: older
  saves and replays are refused ("written by another version of the game"), because their
  checkpoints cannot be compared through the binding.

## Scripts: less work in the VM and the host (2026-11-24)

No game script is touched and nothing gives another result. Measured by call-in and
gadget (`-DBARSIM_COUNTERS=ON`; its zones are themselves dear in frames that do little:
in a long match two thirds of a "Lua frame" were the counters'). Unit creation is the VM
running BAR's gadgets; the engine's own part was: a definition's tables copied key by key
on every read (`UnitDefs[id].customParams`), the options table built key by key for each
command, each step of `ipairs` a call, each field a call or two, whole numbers printed
through `sprintf`. See `third_party/lua/README.md`; `host.cpp` keeps the first copy of a
definition's table and of an options table and hands out copies of those.

Creating, ordering and destroying 200 units every ten frames (`churn`), million
instructions a step: 17.02 / 15.02; gadgets' own part 8.22 / 6.23; a unit's creation in
gadgets 176,000 / 123,000.

## What came apart (desync sections, 2026-11-25)

Version 2 of the state hash digests twelve parts each by itself (`HashSection`: units,
terrain, random, features, paths, economy, scripts, combat, projectiles, sight, smooth,
lua); the hash is made of their digests. `Sim::StateHashHistory` / `StateHashReport` keep
those of the last 16 hashes, off the wire. The binding hands them out
(`BarLockstepGame.hash_sections()`), and a match that comes apart writes them into its
desync file (`"sections"`, `native_net_match_v1.gd`); the two machines' files side by side
say which part, from which frame on (`native_net_real_test.gd`, desync: the planted
metal shows in `economy` alone).

Which unit, and in what (R-0412 item 18, 2026-12-03): `Sim::UnitDigests()` / `UnitReport()`
give each unit's digest now and those of its eight parts, in the hash's order (body, orders,
mover, construction, command ai, air and transport, weapons, factory and blocking). The
units section says each unit through `Sim::HashUnit`, the same words in the same order as
before (per-frame hashes byte for byte the same as before: the corpus at 1 and 4 threads, 0 changed);
a report cuts its own sink after each part and never touches the hash or its ring. The
binding hands it out (`BarLockstepGame.unit_report()`), the desync file has it (`"units"`),
and `sim/tools/desync_compare.py A.json B.json` puts two players' files side by side: the
sections that differ at the reported frame, then (when both unit reports are of one frame)
the units only one has and, for each that differs, which parts, with its place and health on
both sides (`units_compared`, `units_only_in_a`/`_b`, `different_units` in its JSON).
An idea from OpenRA's SyncReport and 0 A.D.'s OOS dumps, written fresh. Tests:
`test_state_hash.inc` `TestUnitDigests` (a change in one unit shows in that unit and part
alone; asking leaves the hash as it was; two runs report the same), `tools/test_desync_compare.py`.

## Lua: the same walk and the same collections on every machine (2026-11-25)

A table keyed by a table, function, coroutine or userdata was hashed by the object's
address, so `pairs` walked it in an order that came from where the allocator put things:
the same on one build and machine, not between x86-64 and arm64 or after a change of
allocator. Such an object now gets a serial number the first time it is a key
(`ltable.cpp`, `keyserial`, in what was padding) and is hashed by it; a light userdata
(none in a synced state) goes to one chain. A collection starts by bytes requested, which
are the same on every 64-bit machine (`lstate.cpp` asserts the sizes of Lua's objects),
and `LUAL_BUFFERSIZE` is 1024 instead of the platform's `BUFSIZ` (it decides in what
pieces long strings are made). `barsim_run --lua-alloc=N` scatters Lua's memory and
collects at other times (tests); `--hash-log` writes Lua's heap in bytes beside each
frame. `-DBARSIM_LUA_ADDRESS_KEYS` is the old way, for the test that shows the difference
(`test_lua.cpp`, `TestKeyOrder`: 20 of 20 orders differ with addresses, none with serials).
Every recording gives the same trace as before.

## Lua budgets: a script that runs away ends with an error (2026-11-26)

A gadget that loops forever used to hang the match, and one that keeps allocating took
the process down with it. Every call the host makes into a Lua state (a call-in, a Lua
unit script's call-in, loading `main.lua`, `RunString`; what it leads to, nested call-ins,
coroutines and included files, counts with it) now has a budget (`LuaBudgets` in
`host.h`, `lua/src/budget.cpp`):

| | Default | Counted in |
| --- | --- | --- |
| Instructions per call | 250,000,000 | VM instructions, by a count hook every 1,000 |
| Instructions loading `main.lua` | 2,000,000,000 | the same |
| Heap in use | 1,536 MiB (Recoil's `LuaAllocLimit`) | Lua's heap bytes after a full collection |
| One block past | 2,048 MiB | Lua's heap bytes, garbage included: the allocator refuses the block |
| Unsynced call (`draw.lua`'s half) | 3 s | wall-clock time; nothing it does is synced |

The synced counts never involve time, threads or addresses: Lua's heap bytes are the same
on every 64-bit machine (see the section before), and the hook is called without a frame
of its own (`LUA_MASKBUDGET`, `lvm.cpp`), so it allocates nothing and a state is
collected at the same moments with it as without (`TestBudgetHookHeap`). A budget
therefore runs out at the same instruction on every machine and at any number of threads,
and every peer of a match must use the same numbers (the source digest covers the
defaults). The heap check runs at the hook: past the limit the state is collected in full,
and only what is still in use counts; one request too big for that (a `string.rep`) is
refused by the allocator, and the thread that asked is noted (`lua_setallocfailf`,
`lmem.cpp`).

When a call runs out, it ends with a Lua error there
(`...: instructions budget of the call exceeded (GameFrame)`, or LUA_ERRMEM for a refused
block). Nothing of the call goes on: from then on every instruction of it raises the
same error, so a `pcall`, an `xpcall` handler or a coroutine that catches it is ended by
its next instruction. Then, at the same point on every machine: the state is collected in
full (Recoil does that after LUA_ERRMEM), the gadget whose file is innermost on the stack
where it ran out is removed (`gadgetHandler:RemoveGadgetRaw`, without its `Shutdown`,
which may be what ran away; no memory limit while it is removed), the state is collected
again, and the event is logged: a line `[lua budget] ...` on stderr, an entry in
`Errors()`, and `LuaHost::BudgetTrips()` (frame, kind, call, instructions, heap, where,
gadget). The match goes on; the other gadgets' call-ins after the culprit's in that one
call-in are missed on that frame, as with any Lua error in Recoil (BAR's handler runs
with `SAFEWRAP = 0`). Recoil itself has no instruction limit, and after LUA_ERRMEM it
kills the whole `LuaRules` handle; removing the one gadget is what lets the match go on.

What a normal match uses, measured on the 190 recordings in both modes (380 runs, 225 of
them with Lua; the AI matches `traces-ai/*`, SimpleAI and STAI among them): the most one
call used is 96,000 instructions (`pve_scavengers`, a `GameFrame`), loading at most 48
million (`los_ridge`), the heap's peak 249 MB (`pve_scavengers`). The speed scenes
SPD-2 measured (fight 800, move 800, churn 200 frames from the start of `duel_long_s1`,
all gadgets) use more in one call: 1.83 million instructions in a `GameFrame` (frame 60),
heap 92 MB. The defaults are 136 times the most one call used, 41 times the most loading
used, and 6 times the heap's peak. No run tripped a budget, and every trace is byte for
byte the one the build before LIM-1 gave (arm64 at 1 and 4 threads, x86-64 under Rosetta
at 1 and 4).

The count costs 0.2 to 0.8 % more instructions retired (medians of 5, one thread, arm64:
fight 800 112.42 to 112.65 billion, move 800 55.57 to 55.73, churn 200 45.32 to 45.67);
cycles and user time moved by less than the noise (-1.3 to +0.6 %, on a machine with a
load average of 20 to 35).

`barsim_run --lua-budget=N` (instructions per call, 0: none), `--lua-memory=MB` (the
hard limit a third more), `--lua-add=VFSPATH=FILE` (a file added to the game archive,
for a gadget of one's own; `HostConfig::addedFiles`). The run prints
`BARSIM_LUA_BUDGET` (calls, the most one call used, loading, the heap's peak, trips) and
a `BARSIM_LUA_BUDGET_TRIP` line per trip. Tests: `test_lua.cpp` `TestBudgets` (six
gadgets that run away in different ways, the same trips and hashes again and with Lua's
memory scattered, the host's own calls, the unsynced half's timer).

A gadget that runs away while `main.lua` loads (in its file or its `Initialize`) ends the
load with that error, naming the file: `Init` fails and the match does not start, where it
used to hang.

Not covered: a single C function that runs long without allocating (`string.rep('', 1e9)`,
a `table.sort` of a huge table without a Lua comparator) is not counted in instructions;
many calls that each stay under the budget are not limited per frame.

## Profile-guided builds, an option (2026-11-25)

Off by default. `python3 sim/tools/profile_build.py [--arch x86_64]` builds a program that
records where it spends its time, runs it on fixed scenes (fight 400 and 100 units, move
400, idle 200, churn 200; all gadgets, one thread, from the recording `counter_gate.py`
uses), merges the counts into `barsim.profdata` and builds `barsim_run` with
`-DBARSIM_PGO=that -DBARSIM_LTO=ON`. Any build may use such a profile, the Godot binding
too (`-DBARSIM_PGO=FILE` reaches the core and the Lua VM through `sim/`); CMake refuses it
without clang or without the file, and a new profile rebuilds what used the old one.

- *No result changes*: the floating-point rules stay; every recording gives the same trace
  with the profiled program as without, arm64 and x86-64.
- *The same profile every time*: two trainings on one machine wrote the same file (digest
  printed), since Lua's table keys go by serial numbers. Two builds from it have the same
  code and data byte for byte; the debug map's timestamps and the program's UUID differ.
- *Measured* (arm64, one thread, median of 5, instructions are what counts on a loaded
  machine; load average 30 to 420 during the runs, times only as a hint), billion
  instructions a run, before SPD-2 / SPD-2 / with LTO / with LTO and the profile:

  | scene | before | SPD-2 | + LTO | + LTO + PGO | cycles before / PGO |
  |---|---|---|---|---|---|
  | fight 800 (800 frames) | 133.4 | 112.4 | 107.2 | 104.6 | 51.7 / 37.9 |
  | move 800 (700) | 66.1 | 55.5 | 51.0 | 48.5 | 24.3 / 15.4 |
  | churn 200 (500) | 51.4 | 45.3 | 41.2 | 39.0 | 16.2 / 11.7 |

  The profile on top of LTO: 2.4% (fight), 5.0% (move), 5.3% (churn) fewer instructions.
  SPD-2's own part (state hash version 2 every frame, Lua's less work) is 12 to 16%.

## Command's fair AI (AI-FAIR, 2026-11-29)

An opponent of Command's own, in native code: `game_ext/include/barsim/fair_ai.h` and
`game_ext/src/fair_ai.cpp`. Its shape is godot-open-rts's SimpleClairvoyantAI (MIT;
design only, no code taken): economy, defence, offence and scouting parts that only
*request*; one budget (what is in store plus `planAhead` seconds of income, less what
nanoframes, unstarted build orders and factory entries still need) grants them in order:
economy (two extractors, energy, the first factory, more extractors, constructors), then
defence (light laser towers in front of the base), then offence (a scout, then the army);
the first request it cannot pay for stops the rest. Units join a forming battlegroup; a
full group fights its way to the nearest enemy its ally team sees or has seen, then the
next player; without any, the start across the map and then the metal spots. A few
numbers (`FairAISettings`: workers, extractors, defences, groups, units per group; "easy"
and "medium") make it stronger, and grow every two minutes of a match.

Fair: it acts only through `Sim::GiveOrder` (build, produce, move, fight, guard, repair)
for its own units, the call players' orders reach the sim through; it never sets
resources (BAR's SimpleAI tops its team up to 25% of storage) and never makes a unit;
it knows enemies only through its ally team's line of sight and radar (structures it
saw are remembered until it sees the place empty) and what every player knows (the map,
its metal spots, the start across the map). `tests/fair_ai_check.py` checks the last
by the calls the source makes.

How it reaches the sim: `Sim::ComputerPlayer` (sim.h), a list the host fills with
`AddComputerPlayer`; each is called in `SysGameFrame` after the game's `GameFrame` and its state (groups,
scouts, remembered structures, spots tried) is hashed after the listener's, in the Lua
section. Empty by default: no call, no hash, BAR's results unchanged (corpus). It thinks
every 15 frames (`(frame + 3 * team) % 15`), in unit creation order, with no clock, no
unordered container and no draw from the synced stream.

Hosts: `barsim_run` with the scenario's `"fairAI": [{"team": 1, "level": "easy",
"factory": "bot"|"vehicle", ...}]` or `--fair-ai=TEAM[:LEVEL]` (it prints
`BARSIM_FAIR_AI`, `BARSIM_FAIR_AI_AT` every minute and `BARSIM_FAIR_AI_RESULT`); the
binding's `fair_ai_add(team, {"level", "gaia_team", "factory"})` before the first step;
in the game, match setup's "Easy (fair)" (`CommandFairAI` in `ai_teams`; the options
carry `fair_ai`). With BAR's Lua its team is a skirmish AI's (`isAI`, no Lua AI name).
