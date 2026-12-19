# Skirmish AI host

Lane A of the "every Recoil feature" programme (ledger R-0277). Owner: "we want
every recoil feature to work even if bar doesn't use it." Goal: Recoil's native
C/C++ Skirmish AIs, BARb first, play on our native sim, in a process of their
own, with their orders on the normal command path so a match stays
deterministic and replayable.

Source of truth: Recoil 2026.06.08 (`.codex/recoil-clean/2026.06.08-rehydrated`,
commit `2a7f5c5df`, GPL v2 or later), the oracle's version. The interface
headers are copied verbatim into `ai_interface/` (`SHA256SUMS`).

Status, 2026-11-28 (night): **BARb plays on our sim.** In the BAR match of
`barb_duel` (Angel Crossing, BAR's Lua on, both teams BARb, BAR's own build,
`--skirmish-ai-defs` with Recoil's definition answers) BARb runs 3,600 frames
in its host and gives 332 orders; its first 12 orders are those of the oracle
run, the same content on the same frames; the first that differs is order 12
at frame 76 (team 1's first solar collector: z 6,816 here, 6,864 on Recoil).
BARb on Recoil is not deterministic over 15,000 frames, in BAR's build or in
an in-order build (P1): its threads, a `random_device` and containers ordered
by pointer.

## What Recoil does (read from the source)

| Fact | Where |
| --- | --- |
| An AI library exports `init(id, callback)`, `release(id)`, `handleEvent(id, topic, data)`, all C | `SSkirmishAILibrary.h`; BARb `src/AIExport.h` |
| The callback table has **590** entries. The header names 596, but 6 are commented out (`File_locateForReading`, `File_locateForWriting`, `Unit_getResourceInfos`, `WeaponDef_getDamages`, `WeaponDef_Damage_getType`, `WeaponDef_getTdfId`). The inventory's "596" counts those 6 | `SSkirmishAICallback.h` |
| 27 events (28 topics with `EVENT_NULL`); 94 command topics, 90 with a struct (`GROUP_ADD_UNIT`, `GROUP_REMOVE_UNIT` are "unused") | `AISEvents.h`, `AISCommands.h` |
| Every engine-state change goes through `Engine_handleCommand(id, toId, commandId, topic, data)`; unit orders become a `Command` (`AISCommands.cpp newCommand`) and `CAICallback::GiveOrder` checks the id (-1), the AI's right (-2), the unit (-3) and the team (-5), then **sends NETMSG_AICOMMAND** (`_TRACKED` when the AI gave a command id). Nothing changes until the packet comes back | `SSkirmishAICallbackImpl.cpp:641`, `AICallback.cpp:351` |
| The AI runs inside the engine process and is called synchronously: events at the place in the frame where they happen (`eoh->UnitDamaged` inside the damage code, ...), `EVENT_UPDATE` after `SimFrame` (unsynced part, not while skipping) | `EngineOutHandler.cpp`, `Game.cpp:1729` |
| Callbacks read the live state at the call, filtered for the AI's ally team: allied units fully; others in LOS, or LOS or radar for positions, with the radar error (`GetErrorPos`). With the AI's cheat flag on (any AI may set it) it reads everything | `AICallback.cpp`, `AICheats.cpp` |
| `eoh->UnitIdle` fires only for a unit in no UI group; `CommandFinished` also fires for PATROL in `CMobileCAI` / `CBuilderCAI`; `WeaponFired` from `CCommandAI::WeaponFired`; `UnitMoveFailed` from `CGroundMoveType::Fail` | `CommandAI.cpp:1106,1786`, `MobileCAI.cpp:482`, `BuilderCAI.cpp:1206`, `GroundMoveType.cpp:2502` |
| BARb seeds its own `rand()` from the AI option `random_seed`, else `time(nullptr)`, and runs path and script jobs on worker threads (at least 2), whose results come back when they are done | BARb `CircuitAI.cpp:1693`, `scheduler/Scheduler.cpp` |

The last row matters for the proof: **BARb is not frame-reproducible even on
Recoil** unless its worker timing is removed. See "Proof".

## Design

```
 match process (runner / Godot)                 AI host process (one per AI)
 ------------------------------                 ----------------------------
 Sim (core, unchanged)                          barsim_ai_host
   | Listener calls (eoh sites)                   dlopen(libSkirmishAI)
 AiEvents  (EngineOutHandler port)                init / handleEvent / release
   | Deliver(event) -- blocks --> Event  ------>  DecodeAndDeliver -> handleEvent
 AiLink                                            | AI calls cb.Unit_getPos(...)
   Dispatch <------------------------- Call  <--  proxy: args -> frame
   callbacks_impl (CAICallback port)  Answer ---> answer -> AI
   HandleCommand <------------------- Command <-- Engine_handleCommand(struct)
     -> AiNetPacket (NETMSG_AICOMMAND)
   <------------------------------------ Done
 runner applies packets before the next frame (as CGame::ClientReadNet)
 and writes them into the match record
```

- **Two processes, one source of truth.** The host process knows nothing of
  the sim: every callback entry is a generated proxy that sends its arguments
  and copies the answer back. The match side answers from the live Sim. So
  there is one implementation of the 590 entries (`link/callbacks_impl.cpp`),
  and it reads exactly the state Recoil's would at that moment. A crash of the
  AI ends the host only; the link logs it and the team plays on (architecture
  doc 4.3).
- **Exact call order.** The match delivers each event where Recoil's eoh does
  and waits; while the AI handles it, it answers the AI's calls. Mid-frame
  events see mid-frame state, as in Recoil. This is the only mode now.
  A faster mode (a per-frame mirror in the host, events batched) can come
  later; it changes what the AI sees mid-frame, so it would be its own,
  documented profile.
- **Kept answers.** Entries whose answer cannot change during a match
  (definitions, map constants: 390 of 590, `kCallbackKeep`) are kept by the
  host after the first call, keyed by the request bytes, so the per-call cost
  falls on the 161 live entries.
- **Orders on the normal path.** `HandleCommand` turns an order into the packet
  Recoil sends (`AiNetPacket`: `AiCommand`, `AiShare`, `StartPos`), never into a
  Sim call. These are the shapes `sim/oracle/demo.py` reads from Recoil demos
  and `barsim_run` already replays (`AINetOrder`, `"aicommand"`, `"aicommands"`,
  `"aishare"`). The runner applies them before the next frame and records
  them, so a replay needs no AI and is bit-for-bit the match.
- **Determinism.** The Sim's hash never includes the AI. Given the same AI
  behaviour, the packets and the frame they apply at are fixed by the
  protocol (commands issued while handling frame N's events apply before
  frame N+1). In Recoil the frame an AI order lands on depends on network
  timing; in a recorded oracle demo it is in the packet stream, which is what
  the comparison uses.

### Protocol

`include/ai_host/wire.h`: frames over a socket pair, little-endian, checked
lengths (64 MB limit), a bad frame ends the host. Kinds: `Hello`, `Event`,
`Answer`, `Bye` (match to host); `Call`, `Done`, `Command`, `Log` (host to
match). Arrays the AI passes for filling go back only up to the last element
the match wrote (a mark value), so what Recoil leaves unwritten stays the
AI's own. Strings handed to the AI are interned for the process's life.

### Generated code

`tools/ai_callbacks.py` reads the three interface headers and writes, into
the build folder: `host_proxy.inc` (590 proxies, the table fill),
`link_dispatch.inc` (the match-side switch: an `AIH_IMPL` function or a
counted stub with a neutral answer), `events.inc` (27 encoders and the
host's decoder), `commands.inc` (90 command structs both ways). It also
writes `generated/callbacks.tsv` (in Git): per entry the group, where the
answer comes from, implemented or stub, and BARb's name-match estimate.
`--check` fails when a generated file is out of date (a ctest).

## Coverage now

| | Count | Answered |
| --- | --- | --- |
| Callback entries | 590 | 423: 157 written by hand, 263 from the exported Lua definitions, 3 carried by hand (`Engine_executeCommand` refused: it takes Recoil's internal `RawCommand`) |
| Definitions (369) | 193 unit, 116 weapon, 22 feature, 32 game, 2 resource, 4 lists | all but 2 sub-entries; with `--skirmish-ai-defs` Recoil's own answers (below) |
| Events | 27 | routing for all 27 (`link/ai_events.cpp`), fed by the listener; `Load`, `Save`, `LuaMessage` have no caller yet |
| Command topics | 94 | the 43 unit orders case for case, start position, text, resources, units, drawing (accepted, no effect); refused and counted: groups, AI path requests, Lua calls, cheats, trace rays, pause |

Definitions, two ways:

- `tools/def_fields.py` reads Recoil's `SSkirmishAICallbackImpl.cpp` and the
  Lua definition sources: 263 entries are a plain read of a member the Lua
  table exposes as it is, so the oracle's `lua_*defs.json` answers them
  (`generated/def_fields.tsv`; the 64 others with the reason in
  `def_fields_unmapped.tsv`; the hand-written ones are in `link/defs_impl.cpp`).
  Checked against Recoil's own answers: all 152 unit and move-data entries
  equal for all 581 unit definitions (`tools/check_def_fields.py`); weapons and
  features in the status file.
- `BarsimDefExport` (`tests/def_export_ai.cpp`): a Skirmish AI that asks the
  oracle every definition entry for every definition through the interface and
  writes the answers. `barsim_run --skirmish-ai-defs=FILE` then gives Recoil's
  own answers, including what the Lua tables do not show (category bits, yard
  maps, flanking direction, custom params in Recoil's order).

Two entries Recoil 2026.06.08 leaves unset in its table (null pointers):
`Game_getMode` and `WeaponDef_isSoundTrigger`. An AI that calls them takes
Recoil down; here they answer neutrally and are counted.

What BARb asks, measured: in the BAR match of `barb_duel` on our sim (BAR's
Lua on, both teams BARb) it made 9,742 calls of 42 entries in its init before
stopping on stubs; with the definitions in, the remaining stubs at init were
`UnitDef_isAbleToHover`, `UnitDef_isFloater` (520 each; in the export),
`Game_getCategoriesFlag` (the export's categories), the slope map, elevation,
water damage and team side (written since).

## BARb

| | |
| --- | --- |
| Source | already here: `AI/Skirmish/BARb` in the oracle's Recoil checkout (the CircuitAI line, `VERSION` "stable"). **No download needed.** |
| Licence | GPL v2 (`AI/Skirmish/BARb/LICENSE`); bundled AngelScript (zlib licence) and asbind20 under `src/lib` |
| Size | 26 MB tree, 9.8 MB source, 220 .cpp files, about 256,000 lines with its libraries |
| Needs to build | the Cpp wrapper generated by Recoil's awk scripts from the same headers, `CUtils`, three `rts/System` files, C++20: Recoil's own CMake does it. The oracle's build tree has the BARb target configured but never built |
| BAR's own build | the oracle's AI data already holds BARb 1.6.24 (`dist/.../data/AI/Skirmish/BARb/stable`, BAR's Mac package) and the C interface; the runs above use it, and it also loads in our host |
| Built | `barb/build_barb.sh`: an APFS clone of the checkout in this lane's build folder, Recoil's CMake there, only `BARb` and `C-AIInterface` built (RelWithDebInfo, arm64): `libSkirmishAI.dylib` 8.6 MB. Two build fixes for the current Xcode, in `barb/build-fixes.patch`, applied to the clone only: a `const` on `SPullMtoS::operator<` (libc++ now requires it), and AngelScript's `as_callfunc_arm64_xcode.S` added on Apple arm64 (BARb's CMake leaves it out); C warnings about `scandir` not made errors. Neither changes what BARb does |
| Both processors (CX-PORT-3) | `barb/make_universal.sh`: the same build for arm64 (macOS 14.0) and x86_64 (macOS 13.3: BARb's `std::format` needs libc++'s `to_chars`), joined with `lipo` into `dist/barb-universal/libSkirmishAI.dylib` (17.6 MB, `BUILD.json` beside it), which `tools/macos-game/stage_content.py` puts in the content in place of BAR's arm64-only build. The x86_64 build needs `CMAKE_SYSTEM_PROCESSOR=x86_64` (Recoil's CMake picks sse2neon from it) and a third fix in `build-fixes.patch`: AngelScript's x64 call code drops its two `.cfi_def_cfa_register` lines on Apple (Apple's assembler refuses them: "invalid CFI advance_loc expression"; only unwind information, the file is not built for arm64). `barb/cross_arch_check.py`: a live BARb match on each processor (x86_64 under Rosetta), each replayed with no AI on both |
| Version pinned | Recoil 2026.06.08 pins BARb at `0ef3626` (2025-12-17), the tree used |
| Options BARb needs | `profile`: the script folder; only `dev` exists in BARb's data and BAR's game files have no scripts, so `dev`. `game_config=true`: BAR's `luarules/configs/barb/stable/config` (in `sim/data.nosync/vfs/game`). `random_seed`: else it seeds from the clock |

Not done: the oracle side. Running BARb on the oracle needs the two built
libraries and BARb's data put into the oracle's AI data folder and an `[ai]`
section with `version` and `[options]` in `run_oracle.py`'s start script;
both touch shared oracle files, so they wait for the coordinator.

## The check (what proves the host, and how to run it)

Live BARb is not deterministic, on Recoil or here (P1 below), so the exact
proof has two parts that do not need it to be:

1. **Its recorded orders on our sim** (the Sim with BARb's play). Record BARb
   on the oracle with the engine's demo, turn the demo into the replay's
   packets, play them through `barsim_run` on the trace's native scenario and
   compare per frame:

   ```
   sim/oracle/run_oracle.py trace sim/scenarios/barb_duel.json --out OUT
   sim/oracle/demo.py scenario OUT/recording.sdfz OUT/demo_scenario.json
   # put demo_scenario.json's "net" (and "lua".players) into OUT/native_scenario.json
   barsim_run OUT/native_with_net.json native.jsonl --net-refusals=refusals.tsv
   sim/oracle/compare_traces.py native.jsonl OUT/oracle_trace.jsonl
   ```

   Pass: the synced random stream equal on every frame; positions within the
   comparison's threshold; every refused order classified (README, "Refused
   orders").
2. **The same question, the same answer** (the host). Every callback entry
   BARb asks, asked of the oracle and of our host, must answer the same.
   Today: the definition entries through BarsimDefExport
   (`tools/check_def_fields.py`: 258 of 263 Lua-derived entries equal, the
   host gives Recoil's export, so all 369 match by construction). Still to
   build: a tracing shim (`libSkirmishAI` that loads BARb and logs each call
   and answer) for the live entries.

## Refused orders (the replay of `barb_duel`, 2026-11-29)

The replay of a recorded BARb match (`tmp/sim-oracle/sim-ai/barb_duel`, 3,600
frames, `--net-refusals`) has 143 orders the Sim did not take. By class, with
what Recoil 2026.06.08 does with the same order:

| Orders | What | Recoil | Gap? |
| --- | --- | --- | --- |
| 52 CMD_REMOVE (ALT+CTRL, a WAIT or a build id) | nothing in the queue matches | takes it and removes nothing (`ExecuteRemove`); the runner counts "removed nothing" as refused | no |
| 23 CMD_FIRE_STATE | wind generators, extractors, constructors, all unarmed | refuses: `CanChangeFireState()` false (`CCommandAI::AllowedCommand`) | no |
| 21 CMD_MOVE_STATE | wind generators, extractors, a laser tower: immobile, not builders | refuses: `!canmove && !builder` | no |
| 23 CMD_ONOFF | commanders, constructors, factories, wind: none `onoffable` (Recoil's own definition answers) | refuses: `!ud->onoffable` | no |
| 20 PRIORITY (34571, BAR's) | builders | BAR's `unit_builder_priority` AllowCommand sets it and answers false, in Recoil too (the Lua is the same) | no |
| 2 CMD_IDLEMODE, 2 CMD_AUTOREPAIRLEVEL | ground factories (corlab, armvp) | takes them into the factory's orders for its new units (`CFactoryCAI::GiveCommandReal`: no description makes them non-queueing, `AllowedCommand` has no check); the oracle's units leaving those factories carry them | **yes**: sent to lane R |

## Proof

The references the task names, `stai_duel` and `stai_vs_simple`, are matches
of **STAI and SimpleAI, which are Lua AIs**, not native ones; they already
replay equal on our sim (docs/PARITY.md, reported). A BARb reference has to be
recorded. Steps:

- **P0 plumbing** (`barsim_ai_host_tests`): the fake AI in its own process;
  events in, callbacks with arrays and strings, a move order and a share out
  as Recoil's packets; a library that does not load ends the host, not the
  match. **Passes** (`barsim_ai_host_tests`, `barsim_ai_callbacks_table`).
- **P1 oracle control: done; BARb is not deterministic on Recoil.**
  `sim/scenarios/barb_duel.json` (BARb against itself, Angel Crossing,
  profile `dev`, BAR's game-side config, `random_seed` 1, `fixedrngseed` 1),
  run on the oracle twice at 3,600 frames and twice at 15,000. At 3,600 the
  two were equal but for one order arriving a frame later. At 15,000 they are
  equal to frame 3,721; then the same BARb orders come 8 frames later in the
  second run (3,722 against 3,730) and the sync checksums differ from frame
  3,780. BARb's worker threads hand back path and script results when they
  are done, so the frame it acts on depends on timing. The in-order build
  (`barb/in-order.patch`, `build_barb.sh IN_ORDER=1`, version `inorder`: jobs
  run on the AI's own thread at its next update), run twice at 15,000 frames
  (`sim/scenarios/barb_duel_inorder.json`), is **not deterministic either**:
  the same order at frame 2,352 in one run and 2,380 in the other, sync
  checksums apart from 2,640. BARb also draws from `std::random_device`
  (`util/math/EncloseCircle.cpp`) and iterates 115 containers ordered by
  pointer (`std::set<CEnemyUnit*>` and the like), whose order follows the
  heap of that process. So live BARb cannot be compared frame by frame with
  Recoil or with itself; the frame-exact proofs are P2 (its recorded orders
  on our sim) and P3 (the same question, the same answer).
- **P2 sim parity with BARb's orders: run.** The oracle's demo of run 1
  (`demo.py scenario`), its packets put into the trace's native scenario and
  played by `barsim_run` (BAR's Lua on): the synced random stream equal on all
  3,554 compared frames, both commanders' positions equal to the last frame;
  5 units from factories, first beyond the threshold at frame 2,619 (unit 1015,
  definition 295). Of BARb's 329 orders the Sim refused 145 (the runner's
  count also takes a CMD_REMOVE that found nothing as refused); finding which
  are real refusals is the next step.
- **P3 host parity**: a tracing shim library (`libSkirmishAI` that loads the
  real BARb and logs every call with its answer, frame and event) run on the
  oracle and on our host; first differing call, then first differing packet,
  then first differing frame of state. Feeding our host the oracle's own call
  list answers "same question, same answer" even where BARb's threads differ.
- **P4 play**: BARb vs BARb and BARb vs SimpleAI on our sim to game end;
  stubs called, refusals, game result, frame time.

P1 to P4 have not been run. First differing frame: **not known yet**.

## What the Sim and the runner have

- Core hook (commit "SIM-AI core hook"): `Sim::Listener::AiWeaponFired`,
  `AiCommandFinished` (PATROL), no-ops in a section of their own at the end of
  the Listener. `UnitMoveFailed` is lane L's (claude/sim-lua, the same call
  site); the AI listener uses it once it is in `sim.h`.
- Not AI events in Recoil: `UnitMoved`, `FeatureMoved`, `MoveCtrlNotify` are
  eventHandler call-ins only (no `eoh->` call, no topic in `AISEvents.h`).
- `barsim_run --skirmish-ai=TEAM,LIBRARY,DATADIR` (off by default), with
  `--skirmish-ai-option=K=V`, `--skirmish-ai-defs=FILE` (the oracle's definition
  export), `--skirmish-ai-record=FILE` (the packets), `--skirmish-ai-host=PATH`.
  `link/ai_runner.cpp` puts a listener in front of the Lua host's; it is
  generated from `sim.h` at build time (`tools/listener_tee.py`), so new
  Listener calls pass through.
- `run_oracle.py`: a `matchTeams` entry may carry `aiVersion` and `aiOptions`
  (a native AI's `[ai]` section); without them nothing changes.

The game (CX-PORT-2, R-0385): the Godot binding links `barsim_ai_link` too
(`sim/godot/barsim_native_ai.cpp`, `BarSimNative.skirmish_ai_start`, not on iOS) and
its build puts `barsim_ai_host` beside the library (`godot/bin/ai`; the Mac app's
`Contents/Resources/bin/ai`). The menu offers BARb where the host, BAR's build of BARb
(the BAR package's `data/AI/Skirmish/BARb/stable`) and Recoil's definition answers
(the oracle's `def_export.json`, staged as `sim/data.nosync/ai/barb_def_export.json`)
are here: BARb stops on its first callbacks without the answers or without a start
script (`Game_getSetupScript`, made by `native_skirmish_ai_v1.gd`). The feature answers
are left out in the game (`AiLinkConfig::defExportFeatures`): they are one map's. The
packets go into the match record (`AI_PACKET` rows) and, in a network match, out as the
hosting player's `AiPacket` actions (`barsim/net_orders.h`), checked on every machine
against the team's leader. Per-link answer caches are now dropped with their link
(a later match's link may come at the same address).

A match with BAR's unit multipliers (CX-PORT-3, R-0396): Recoil's AI callback reads the
live, multiplied `UnitDef`/`WeaponDef`, so BARb's answers must be the multiplied ones too.
`MakeMultipliedDefs` (`sim/lua/src/multiplied_defs.cpp`) patches the export with the same
two passes it uses for the definitions: an entry is replaced only where the base pass and
the multiplied pass differ, after checking the base pass gives the export's own value
(speeds, ranges, sight, radar, build and repair speeds, storage, extraction, energy make,
wind and tidal, weapon range, speed, flight time, shields, damages by armour, custom
params in Recoil's order). The result is `ai_def_export.json` in the multiplied folder;
`native_skirmish_ai_v1.gd` gives BARb that file when the match's definitions are a
multiplied folder made from the base data. Checked against Recoil's own answers under
`mult_a` and `mult_b` (BarsimDefExport run with the mod options): 194,703 answers, 0 differ
(`sim/oracle/multiplied_defs_check.py --ai-export`).

Still open: `AI_STATE_CHANGED`, `EVENT_UPDATE` at creation and `PostLoad` for
units that exist already (`CEngineOutHandler::CreateSkirmishAI`); the AIs
start before frame 0 here.

## Known gaps

Decoy definitions (`decoyDef`) are not in the Sim, so a decoy answers its own
definition; dynamic alliances (lane R) are taken as "same ally team";
`Cheats_setEventsEnabled` is not kept; UI groups; AI path requests; unsynced
Lua calls (lane L); Java AIs and the legacy C++ wrapper (`executeCommand`) are
out (architecture doc 4.3).

## Files

| File | What |
| --- | --- |
| `ai_interface/` | Recoil's interface headers, verbatim, with `SHA256SUMS` |
| `tools/ai_callbacks.py` | the generator and coverage table |
| `generated/callbacks.tsv` | per entry: group, source, status, BARb estimate |
| `include/ai_host/wire.h`, `src/wire.cpp` | the protocol |
| `src/host_main.cpp` | `barsim_ai_host` |
| `include/ai_host/ai_link.h`, `link/ai_link.cpp` | the match side of one AI |
| `link/callbacks_impl.cpp` | the implemented entries |
| `link/commands_impl.cpp` | `Engine_handleCommand` |
| `include/ai_host/ai_events.h`, `link/ai_events.cpp` | eoh routing |
| `tests/fake_ai.cpp`, `tests/test_ai_host.cpp` | P0 |
| `tests/ai_probe.cpp` | `barsim_ai_probe`: one AI on a tiny match, the entries it called |
| `barb/build_barb.sh`, `barb/build-fixes.patch` | BARb's build (`ARCH=x86_64`, `MACOS_MIN=`) |
| `barb/make_universal.sh`, `barb/cross_arch_check.py` | BARb for both processors; the check across them |
| `CMakeLists.txt` | stand-alone (host only) or under `sim/` (all) |
