# SIM-WEAP test games (lane W of R-0277)

Recoil weapon features BAR leaves off are recorded on BAR with a few weapon definitions changed
through BAR's own mod options: `tweakdefs` (base64 Lua run on `UnitDefs`) and, for the repulsor,
BAR's `experimentalshields=bounceeverything` (shields bounce instead of absorbing; BAR's
`unit_shield_behaviour` then leaves the hit to the engine).

| File | What |
| --- | --- |
| `lane_w_tweakdefs.lua` | EmgCannon (armpw), Rifle (corak), sweep fire (armllt), a hitscan interceptor (armbeamer: `interceptor`, `coverage`, `collisionSize`), tracking targetable rockets (corstorm), flares (armstump: `canDropFlare` and the rest), a repulsor's push (armgate: `shield.force`, `shield.maxSpeed`) |
| `lane_w_tweakdefs.b64` | the same, base64 (padded with spaces so that it has no `+`, `/` or `=`) |

Export the variant once (runs Recoil twice, writes `sim/data.nosync/variants/simweap_w/`):

```bash
python3 sim/oracle/export_variant.py simweap_w experimentalshields=bounceeverything \
    tweakdefs=$(cat sim/scenarios/sim_weap/lane_w_tweakdefs.b64)
```

Then record `sim/scenarios/weap_*.json` with `run_oracle.py trace ... --out tmp/sim-oracle/sim-weap/<name>`
(outside `traces*`, so the corpus does not list them as new), run them on the native sim and compare:

```bash
for s in emg rifle sweep repulse flares intercept_beam; do
  python3 sim/oracle/run_oracle.py trace sim/scenarios/weap_$s.json --out tmp/sim-oracle/sim-weap/weap_$s
  sim/build.nosync/barsim_run tmp/sim-oracle/sim-weap/weap_$s/native_scenario.json tmp/sim-oracle/sim-weap/weap_$s/native_trace.jsonl
  python3 sim/oracle/compare_traces.py tmp/sim-oracle/sim-weap/weap_$s/native_trace.jsonl tmp/sim-oracle/sim-weap/weap_$s/oracle_trace.jsonl
done
```

Not recordable this way:

- `collideCloaked`: Lua's `WeaponDefs` does not show it, and the exporter reads it from BAR's unit
  files (`raw_collidecloaked`), which `tweakdefs` does not change. Unit-tested only.
- The Lua calls (`SetProjectileIgnoreTrackingError`, `SetProjectileIsIntercepted`, `UnitWeaponFire`):
  they need a gadget in the match; unit-tested only.
- `collideFireBase` needs a fire platform; that code is lane M's (claude/sim-move,
  `collision_handler.cpp`), recorded in `move_fireplatform.json`.
