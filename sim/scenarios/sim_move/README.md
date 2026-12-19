# SIM-MOVE test games (lane M of R-0277)

Recoil movement and transport features BAR leaves off are recorded on BAR with a few definitions
changed through BAR's own `tweakdefs` mod option (base64 Lua run on `UnitDefs`).

| File | What |
| --- | --- |
| `lane_m_tweakdefs.lua` | kamikaze (armflea; corfav with `kamikazeUseLOS`; armck, which has no weapon), a fire platform (armatlas), `UNLOAD_DROP` (corvalk, capacity 2, `fallSpeed`; corak `unitFallSpeed`), `UNLOAD_LANDFLOOD` (armhvytrans, capacity 2) |
| `lane_m_tweakdefs.b64` | the same, base64 (padded with spaces so that it has no `+`, `/` or `=`) |

Export the variant once (runs Recoil twice, writes `sim/data.nosync/variants/simmove_m/`):

```bash
python3 sim/oracle/export_variant.py simmove_m tweakdefs=$(cat sim/scenarios/sim_move/lane_m_tweakdefs.b64)
```

Then record `sim/scenarios/move_kamikaze.json`, `move_unload.json` and `move_fireplatform.json` with
`run_oracle.py trace ... --out tmp/sim-oracle/sim-move/<name>`. Keep them out of `traces*`, so the
corpus does not list them as new.

Not recordable this way: the MoveDef keys (`speedModMults`, heat and flow mapping,
`allowDirectionalPathing`, `preferShortestPath`). They live in `gamedata/movedefs.lua`, which
`tweakdefs` does not reach and which reads no mod option, so they are unit-tested only
(`sim/tests/test_lane_move.inc`) and stay unproven against Recoil.
