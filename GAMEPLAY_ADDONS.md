# Gameplay add-ons

Open the gameplay add-on window with `ces addon window`. Choose an installed game, then select an action. For the bundled [BAR/Recoil add-on](addons/bar-recoil/README.md), choose Replay to compare a stock recording with the native simulator. The manifest still lists Play, but Studio refuses BAR Play until it can verify the player selection.

To configure a bundled game, select **Configure** and choose its JSON configuration. To register another game, choose **Register add-on…**, select its folder and choose its configuration. The same operations are available locally:

```sh
ces gameplay
ces addon install bar-recoil /absolute/path/to/bar-config.json
ces gameplay '{"addon":"bar-recoil","action":"replay","options":{"demo":"duel/stock.sdfz","checksums":"duel/engine-sync.tsv","seat":0}}'
ces addon remove bar-recoil
```

## Supply another game

Keep the package in a stable directory. Put an executable named `runner` beside an `addon.json` manifest. For example, a game that opens a local map can declare:

```json
{
  "schema": 1,
  "id": "my-game",
  "name": "My Game",
  "actions": ["play"],
  "parameters": {
    "play": [{"key": "map", "label": "Map", "type": "file"}]
  }
}
```

Install it with `ces addon install /absolute/path/to/package /absolute/path/to/settings.json`. Each machine keeps its own configuration, which must be a JSON object. Registration records the paths. Keep both in locations you control. Reinstall to change either path. `CES_GAMEPLAY_ADDONS` can select a separate absolute registry directory for tests.

Studio invokes the registered runner in the package directory with one argument, the declared action. It supplies options as a JSON object on stdin and the absolute configuration path in `CES_ADDON_CONFIG`. Write a single JSON object with a boolean `ok` to stdout and diagnostics to stderr. Return exit code zero for success. Failures can include structured details such as the first divergent tick. A runner that opens a long-lived player should detach it, redirect its streams and report the startup state and process ID.

Identifiers start with a lowercase ASCII letter and use lowercase letters, digits and hyphens, up to 64 characters. Actions are unique, and `list` is reserved. Optional parameter descriptions map action names to lists of fields with a unique key, display label and type of `string`, `integer` or `file`. An empty list means no inputs. Omit a description to allow raw JSON in the window. Runners validate their inputs and implement the game's launch, rules, content loading and any multiplayer protocol.

The CLI and MCP share the `gameplay` operation. Installing and removing executable packages are local user actions. Only install trusted packages, which run with the user's privileges. Studio game projects retain their existing sandbox.

## What a tick comparison establishes

`CommandBattle.step_hashes(n)` returns one native state hash for every tick it advances. Use it to find the first difference between two runs of a Studio simulation. The BAR adapter separately compares the checksums expected by Recoil on the wire. Its replay verifier takes a stock demo plus an independent per-tick capture and reports the checked interval, inputs and first missing or different answer. Matching on one map, game release and order sequence qualifies that match.

Run `cargo test --release --test gameplay_addons` from `studio/` to exercise the host through the CLI and MCP. After building the linked Mac executable, run `python3 tests/gameplay_window.py dist/ces` in a desktop session to exercise registration, form validation and launching an action through the graphical window. The window test uses its own temporary registry.

## Historical BAR matches

Two private Angel Crossing 1.4 duels used BAR test-32224-d0f6d91 and Recoil 2026.09.03. Studio launched Command as a playing team on an Apple Silicon M5. The opponent was the stock BAR client on Windows. Both players issued orders, with a third machine hosting the match. An independent spectator observed commander team, position and health. The second duel used the native player library freshly compiled from the integrated Studio source.

| Game ID | Victory tick | Identical live tick checksums | Identical commander fields | Identical ticks in full Windows replay |
| --- | ---: | ---: | ---: | ---: |
| 68241b6b0bd30e9ea585493bb4b0d1f2 | 994 | 1,056 | 9,575 | 1,115 |
| 73251b6b122d93a5fa7a47ce8383de2a | 991 | 1,052 | 9,555 | 1,112 |

Both live comparisons started at tick zero and covered every tick through the Command player's exit. The Windows client recorded additional ticks after victory. Replay verification covered the complete recordings, including those final ticks. Other maps, game versions and larger battles need their own comparisons.
