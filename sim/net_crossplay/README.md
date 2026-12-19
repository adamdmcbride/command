# Native Command players and spectators on a private Recoil server

Cross-play step XP-3 of `docs/NEXT_ENGINE_ARCHITECTURE_2026-11-25.md` (4.7.8,
owner's answer 2 in section 7): the native simulation watches a match hosted by
an unmodified Recoil 2026.06.08 dedicated server on this machine's private
network, as a spectator. It plays the server's frames as a Recoil client would,
answers every frame with its own sync checksum and compares it with the answers
the server passes on. The spectator sends no orders. Off by default (CMake option
`BARSIM_CROSSPLAY_LAN`; in the Godot game a developer's option).

## Joining as a player on Recoil 2026.09.03

The Godot binding accepts `role="player"` and `protocol="2026.09.03"` in
`BarRecoilWatch.start`. The server's start script must reserve the supplied name
as a non-spectator. The binding verifies the assigned player number, team and
ally team against the received start script. Use native data exported from the
same game and engine as the host. The console entry point is
`barsim_run --play-recoil=HOST:PORT,NAME`. Both builds require
`BARSIM_CROSSPLAY_LAN=ON` and `BARSIM_SYNC_WRITES=ON` for player sessions.

One export directory can hold multiple maps for the same game release. Map terrain
and Lua data live under `maps/<slug>/`. If a map changes resolved unit or weapon
data, place its `defs.json` and `combat_defs.json` together in that map directory.
Both files must identify the release with `engine`, `game` and `mapName`. The
combat export's native `gameConstants.mapName` must agree. For example, Red Comet
Remake 1.8 gives basic metal extractors a range of 120, while Angel Crossing 1.4
gives them 90. Player sessions and demo replay read the same validated pair.
Existing exports still use their shared definitions. A Legion export looks for
its own map pair under `variants/legion/maps/<slug>/`.

`submit_order(selection, command_id, params, options)` sends the stock SELECT
and COMMAND messages together. The game applies the order when the server
broadcasts it. The binding accepts Stop, Move, Fight, a visible enemy or ground
Attack, and a build order supported by the selected builder. It checks team
ownership, the play area and the queue modifier. `state()` exposes the assigned
seat, last received server frame, remote comparison count, and first server-reported
divergence. Player orders wait until the local simulation is within two received
frames. The local log
contains the native answer for every simulated frame. Recoil's echoed answers
normally sample every 60 frames. Comparing every tick requires a separate
stock player's per-frame record or a replay of the same input stream.

The viewer's `advance(n, budget_usec)` grants up to `n` received frames. A
call can return zero while the server is loading or between ticks. With a
one-frame grant, callers can record each completed frame even when several
server frames arrive between polls.

In the Godot deck, open **Multiplayer**, select **Beyond All Reason (stock)**
under **Server type**, enter the address, port and reserved player name, then
choose **Join game**. Enter the matching native export in the stock data field
or set `COMMAND_RECOIL_PLAYER_DATA`. The development entry also requires the
stock package data directory (`-- --data-dir PATH`) and the checkout's Python
scenario converter. The adapter binds the server-assigned team and ally team
before it enables selection or shows units through that team's sight.

To run the Godot seat, selection, clock and input regression from the engine
checkout, use the normal Godot binary and native GDExtension:

```sh
GODOT_GAME_CONTENT_ROOT="$PWD" "$(scripts/godot-bin.sh)" --headless --path godot \
  --script res://sim_native/native_recoil_player_controls_test.gd
```

Run `barsim_lan_spectator_tests --player-orders` for the ordinary player
handshake and order encoding fixtures. The spectator results below cover the
earlier release and retain their original scope.

## Rules (4.7.7), and where the code holds them

1. **Private LAN only.** The server's address must be a numeric loopback or
   private address (`IsPrivateLanAddress`: 127/8, 10/8, 172.16/12, 192.168/16,
   169.254/16, ::1, fc00::/7, fe80::/10); names are refused, nothing is resolved.
   `LanClient::Start` connects its UDP socket to that one address and port
   (datagrams then go there only and come from there only), binds to the
   loopback address for a loopback server, and refuses to send when the local
   address the system picked is not private either. `lan_watch.py` and the
   Godot menu check the same before they start. A stock dedicated server on our
   own machine, no lobby server, no internet; never a public, rated or
   stranger's match (no operator has given written consent).
2. The spectator uses `2026.06.08`; the player uses the implemented
   `2026.09.03` protocol and identifies itself as `Command Engine native player,
   Recoil protocol 2026.09.03`.
3. Our checksum is computed from our own state by the exact profile
   (`--recoil-exact`, the sync-write chain of `barsim/sync_writes.h` in a
   `BARSIM_SYNC_WRITES` build). Sending a value not computed so is forbidden: a
   build without the chain answers nothing.
4. The first difference stops the watch (`RecoilWatch::FrameDone`), is said, and
   QUIT is sent; nothing carries on silently.
5. Fog: a spectator of Recoil sees everything, so does this one.

## The parts

| File | What |
| --- | --- |
| `lan_wire.h/.cpp` | Recoil's UDP layer as a client speaks it: the 7-Zip CRC-32 packet checksum, chunks of 254 bytes, in-order delivery and reassembly of messages at the protocol's lengths, acknowledgements, requests for missing chunks both ways (`nakType`), resends after 400 ms. No socket: tested with a lossy, reordering line. |
| `lan_client.h/.cpp` | The connection: the address rules, the socket, a thread that keeps the line alive, `ATTEMPTCONNECT`, `QUIT`. |
| `lan_feed.h/.cpp` | The server's messages read as `sim/oracle/demo.py` reads a demo (`decode`, `by_frame`), into the runner's "net" actions frame by frame; the start script out of `GAMEDATA` (its own inflater: no zlib); the stream kept as a Recoil demo file that is still being written (`demo.py` reads it). Checked against `demo.py` on the three recorded demos: every action of every frame equal. |
| `lan_spectator.h/.cpp` | Message ids, `ATTEMPTCONNECT`, `SYNCRESPONSE`. |
| `../tools/barsim_run_watch.h` | `barsim_run --watch-recoil`: connects, writes the demo, takes the scenario, sends `PLAYERNAME` once the match is set up, plays each frame when the server has sent it, answers `SYNCRESPONSE` and `KEYFRAME`, compares the echoed answers, reads the server's own "Sync error" messages. Also the hooks the Godot binding uses. |
| `lan_watch.py` | Runs the watch: starts the runner, makes the scenario from the live demo with `demo.py`'s own `build_scenario`, passes it on, prints `LAN_WATCH {...}`. |
| `xp3_live_test.py` | The live test (below). |

Build: `cmake -S sim -B sim/build-watch.nosync -G Ninja -DBARSIM_SYNC_WRITES=ON
-DBARSIM_CROSSPLAY_LAN=ON && ninja -C sim/build-watch.nosync barsim_run
barsim_lan_spectator_tests`. POSIX sockets only so far (macOS, Linux).

## What a watch does, in protocol order

| Step | Recoil (2026.06.08) | Here |
| --- | --- | --- |
| `ATTEMPTCONNECT` in chunk 0 of a packet with `lastContinuous -1`, `nak 0` | `UDPListener::Update`, `CGameServer::HandleConnectionAttempts`, `BindConnection` | `LanClient::Start` |
| `GAMEDATA` (start script, map and game SHA-512, load seed), `SETPLAYERNUM`, then the cached packets (`GAMEID`, `RANDSEED`, ...) | `BindConnection`, `packetCache` | `LiveFeed::Add`; the demo is written once script and game id are there |
| the scenario | `PreGame` loads the match | `demo.py scenario` on the live demo, as for a recorded one |
| `PLAYERNAME`: "in game" | `CLoadScreen` | `RecoilWatch::Loaded` |
| `STARTPLAYING n`, `STARTPOS`, `STARTPLAYING 0` | `CheckForGameStart`, `StartGame` | the actions before frame 0 (`WaitStarted`) |
| `NEWFRAME` / `KEYFRAME`, orders and Lua messages between them | `CGameServer::CreateNewFrame`, `NetCommands.cpp` | `WaitFrame`; `KEYFRAME` answered with its number |
| `SYNCRESPONSE (player, frame, checksum)` after every frame | `CGame::ClientReadNet` | `FrameDone`, from `sync_writes::Answer()` |
| the server compares every client's answer of every frame and says "Sync error for NAME in frame N" | `CGameServer::CheckSync` (spectators: also privately) | read from `SYSTEMMSG`; stops the watch |
| answers of frames divisible by 60 passed on to everyone | `syncResponseEchoInterval` | compared with ours |
| `QUIT` | | `LanClient::Stop` |

Not sent: `CLIENTDATA`, `PATH_CHECKSUM`, `CPU_USAGE`, player statistics and the
game's unsynced Lua messages a Recoil spectator's client would send. None of
them is needed by a spectator; the match every client plays is the stream the
server sends, which then lacks only what our spectator would have added.

## The live test

`python3 sim/net_crossplay/xp3_live_test.py --dedicated PATH [--frames 3000]
[--speed 2] [--ai STAI] [--out DIR]`: a stock `spring-dedicated` on 127.0.0.1
hosts BAR with two Lua AIs (start script as the recorded STAI duel's, plus the
native spectator and `minspeed = maxspeed`), a stock `spring-headless` client
hosts the AIs as a spectator, the native runner watches as a second spectator.
Passes when the watch ran its frames with no difference, the server reported no
sync error (it compares both clients' answers of every frame), every answer
the server passed on equals ours, and the server's socket was bound to
127.0.0.1 only. Every process it starts is stopped at the end. Not in
`run-tests.sh`: it needs a stock dedicated server, which Recoil 2026.06.08 does
not link on macOS as shipped (`rts/builds/dedicated/CMakeLists.txt` leaves out
`Platform/Linux/ThreadSupport.cpp` and `Platform/Linux/SoLib.cpp` for Apple; the
headless build has them). Built here from the oracle's source tree with those
two files added to that list, nothing else changed (see
`_recovery/engine-patches-20261124/xp3-STATUS.md`).

## Results (2026-11-26, arm64, this machine, 127.0.0.1 only)

| match | frames watched | compared | result |
| --- | --- | --- | --- |
| STAI vs STAI, Angel Crossing, speed 2 | 6,000 | the server's check of both clients every frame; 100 echoed answers | equal throughout |
| SimpleAI vs SimpleAI, Comet Catcher, speed 2 | 6,000 | as above, 100 echoed | equal throughout |
| STAI vs STAI, Angel Crossing, speed 3 | 17,747 | as above, 296 echoed | equal to frame 17,727; the server reports frame 17,728 |

The first live divergence (frame 17,728) is reproduced offline: Recoil replaying
the spectator's own live demo with XP-1's write log, against the native runner
on the same demo, equal for 10,761,547 writes. The first different write: a factory
has just started a unit; Recoil does not move the new nanoframe in that frame
(`CFactory::UpdateBuild` not reached or returning early), the native factory does.
Open: whether Recoil's factory lost `curBuild` in the new unit's `UnitCreated`
call-ins or was stunned (native factories never check `IsStunned`, Recoil does in
`StartBuild`, `UpdateBuild` and when opening or closing the yard).

Found and fixed on the way: the runner read the unit id pool's seed (GAMEDATA's
loading seed) as an int; a dedicated server draws it at random, so above an int's
range, and every id of the match differed (frame 0). Recordings with small seeds
are unchanged.

## In the game

`BarRecoilWatch` (sim/godot/barsim_recoil_watch.h) runs this same runner inside
the library on a thread of its own (`BarsimRunMain`); a `BarSimNative` is given
the runner's simulation to draw and reads it only while the runner waits
between frames. The multiplayer menu shows "Watch a Recoil match (developer)"
only with `COMMAND_DEV_RECOIL_WATCH=1` in the environment or
`[developer] recoil_watch=true` in `user://bar_settings.cfg`
(`godot/sim_native/native_recoil_watch_v1.gd`). It needs this checkout's
`sim/oracle/demo.py` (Python 3) to make the scenario, and a library built with
`BARSIM_SYNC_WRITES` to check the checksum; without that the match is drawn and
the session says it is not compared.

## Licence

Everything here is new code written from a reading of Recoil's source (GPL v2 or
later), as the rest of the native simulation; no Recoil source is copied. The
inflater follows the structure of Mark Adler's `puff.c`
(zlib licence), written anew. The native simulation is GPL v2 or later, so
these files are too; whoever passes the program on passes its source on with it.
