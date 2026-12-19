# SIM-FULL test games

Recoil features BAR leaves off are recorded on BAR with a few definitions changed through BAR's own
`tweakdefs` mod option, which is base64-encoded Lua run on `UnitDefs`.

| File | What |
| --- | --- |
| `lane_r_tweakdefs.lua` | lane R: ground friction (armflea, corak, armpw), `slideTolerance` (armck, corck), `canSelfDestruct = false` (armsolar) |
| `lane_r_tweakdefs.b64` | the same, base64 (padded with spaces so that it has no `+`, `/` or `=`) |

Export the variant once, which runs Recoil twice and writes `sim/data.nosync/variants/simfull_r/`:

```bash
python3 sim/oracle/export_variant.py simfull_r tweakdefs=$(cat sim/scenarios/sim_full/lane_r_tweakdefs.b64)
```

Then record `sim/scenarios/rule_friction.json`, `rule_slide.json` and `rule_selfd_off.json` with
`run_oracle.py trace ... --out tmp/sim-oracle/sim-full/<name>`. Keep them out of `traces*`, so the
corpus does not list them as new.

Two lane R recordings need no variant:

- `rule_water_damage.json`: Angel Crossing's own map option `waterdamage=1` (`"mapOptions"`).
- `rule_factory_selfd.json`: plain BAR.
