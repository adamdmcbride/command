# SIM-WEAP results against Recoil (lane W of R-0277)

Variant `simweap_w` (`README.md`: `experimentalshields=bounceeverything` and `lane_w_tweakdefs.b64`),
exported 2026-11-28 with this branch's `barsim_oracle.lua`. Each scenario recorded once with
`run_oracle.py trace` (Recoil 2026.06.08 headless, BAR test-30013) into
`tmp/sim-oracle/sim-weap/<name>/`, replayed with this branch's `barsim_run` (the variant's Lua on:
the native scenario sets `"lua": {"gadgets": "all", ...}`), compared with `compare_traces.py`.
The comparison summaries are in `evidence/<name>.compare.txt`. Each feature also has a negative
control (`evidence/<name>.negative*.compare.txt`): the same native run with the feature taken out of
the variant's definitions, which must then differ from Recoil, so that "equal" is not equal by
not using the feature.

| Scenario | Feature | Synced random stream | Health | Projectiles | Weapons | Result |
| --- | --- | --- | --- | --- | --- | --- |
| `weap_emg` | EmgCannon (armpw) | 900 frames, 0 differ | 0 rows differ | 331 compared, 0 differ | 0 differ | equal; with Cannon in its place: stream from frame 643 |
| `weap_rifle` | Rifle (corak) | 900, 0 differ | 0 | 1 (a wreck piece), 0 | 0 | equal; with BeamLaser in its place: stream from frame 163 |
| `weap_sweep` | sweep fire (armllt) | 1100, 0 differ | 0 | 91, 0 | 0 | equal; sweepFire off: stream from frame 251 |
| `weap_flares` | flares (armstump; corstorm's rockets track) | 1200, 0 differ | 0 | 27, 0 | 0 | equal; canDropFlare off: stream from frame 208 |
| `weap_intercept_beam` | hitscan interceptor (armbeamer) | 1100, 0 differ | 0 | 58, 0 (every rocket taken in the air on the frame of a beam) | 0 | equal; interceptor off: stream from frame 291. collisionSize 0.05 instead of 24 is still equal: the beams pass through the rocket itself, so this run does not tell the width apart |
| `weap_repulse` | repulsor push (not a spectator) | 1200: equal to 959 | equal to 962 | 137, 0 rows differ | 0 | see the frame-960 note below |
| `weap_repulse_spec` | repulsor push, recorded as a spectator (both teams' resources in the trace) | 1200, 0 differ | 0 | 109, 0 | 0 | equal; every team's resources equal on all 1199 frames; shieldRepulser off: projectiles differ from frame 218 |
| `weap_reflect` | beams reflected off a repulsor (corllt, shield damage 75; corhlt, 261; shield power about 1,200), spectator | 900, 0 differ | 0 | 265, 0 (111 beam rows in Recoil's trace start on the sphere: the reflected pieces) | 0 | equal, every team's resources and the shield's power too; shieldRepulser off: stream from frame 14, 386 beam rows in one run only |

"equal" means 0 rows differ over the whole recording. A row that only one recorder writes (the
oracle writes weapon rows for some units only) is not a difference.

## The frame-960 difference of `weap_repulse`

Cause: the test setup, not the port. A player can read only his own (allied) team's resources, so a
recording that is not a spectator's gives the native run team 0's state and leaves the enemy team at
the defaults (energy 1,000). In Recoil the attacking team had 1,030 at scenario frame 0 (the spectator
recording shows it), so its armmanni had the 1,000 energy for its second shot earlier: Recoil fired at
960, ours at 1004. `weap_repulse_spec` is the same game recorded as a spectator (`"spectate": true`,
teams 1 and 2); the native run gets every team's state and matches on every frame, team resources
included.

A check that is suggestive but not clean (`evidence/weap_repulse.team1_from_spectator.compare.txt`):
the non-spectator native run with the enemy team's state taken from the spectator recording draws as
many random numbers as Recoil (7,362) but still differs from frame 960. The two recordings are two
matches with different team numbering, so the enemy team's state at frame 0 need not be the same in
both.

Tooling: `run_oracle.py` now writes the start script's team set-up (teams 0-2, Gaia 3, spectator) into
a variant's native scenario when it is recorded as a spectator; before, the native Lua took Gaia's
team 3 for a playing team and BAR's spawn gadget used up a recorded unit id ("requested unit id is in
use"). The two spectator recordings here were patched the same way by hand (they were recorded before
the fix).
