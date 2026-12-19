# Beyond All Reason / Recoil

Compare a stock BAR recording against Command’s native simulation at every requested tick. Use a Recoil 2026.09.03 recording with matching definitions and map data. The [historical match results](../../GAMEPLAY_ADDONS.md#historical-bar-matches) cover BAR test-32224-d0f6d91 on Angel Crossing 1.4.

## Install

Keep the add-on folder together. Install it with an operator-owned configuration file:

```sh
ces addon install /absolute/path/to/bar-recoil /absolute/path/to/bar-config.json
```

Use absolute paths to trusted local tools and data. Replay needs Python 3 and the following four settings. No BAR game data ships with the add-on.

```json
{
  "engine_root": "/games/Command-Engine",
  "native_data": "/games/bar/export",
  "runner": "/games/Command-Engine/build/barsim_run",
  "recordings": "/games/bar/recordings"
}
```

- Set `engine_root` to the matching checkout containing `sim/oracle/demo.py` and `native_data` to its release-matched export with definitions, map data, scripts and Lua rules.
- Set `runner` to the native `barsim_run` built with `BARSIM_SYNC_WRITES=ON` and `recordings` to the directory containing the demos and independent checksum captures.

## Play is disabled

The manifest still lists Play. Studio refuses it before invoking the registered runner. The bundled runner also refuses valid Play requests before creating a session or starting a player. The message is `BAR Play requires verified Studio player selection`. Setting a player path cannot enable Play. Existing configurations may retain `godot`, `project` and `stock_data`, which replay ignores.

## Replay

```sh
ces gameplay '{"addon":"bar-recoil","action":"replay","options":{"demo":"duel/stock.sdfz","checksums":"duel/engine-sync.tsv","seat":0}}'
```

Supply relative or absolute paths within `recordings`. A stock player's independently captured checksum TSV contains one row per tick, starting at zero. The three whitespace-separated columns are numeric player seat, tick and eight-digit hexadecimal checksum. The decoder for the stock client's ordinary SYNCRESPONSE packets can produce this format. The replay alone contains only occasional broadcast answers and cannot supply an every-tick comparison.

Keep the full stock capture when checking a shorter prefix. The add-on checks the selected seat's replay echoes across the recording, uses the native simulator to replay the authoritative orders and compares every requested checksum. It reports the game ID, engine and game versions, map, SHA-256 digests, checked range and any recorded native victory. A missing or different answer produces a failed result with the first affected tick, both values and the preceding orders. `through` selects an inclusive final tick; the default covers the entire recording. A truncated file or prefix can only demonstrate the ticks it contains.

Run `python3 test_runner.py` for the adapter's input and comparison tests.
