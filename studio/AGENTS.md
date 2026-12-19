# Working on the studio

One program, `ces`, that an AI drives to make games. You are its user and its maker: use it, notice what got in your way, fix that.
What it is and where it goes: `docs/COMMAND_ENGINE_STUDIO_PLAN.md`.

## The loop

1. Choose one thing: an owner's request, a line in `WISHES.md`, or something that slowed you down making a game.
2. See it fail first: the smallest game or test that shows it.
3. Change it. `cargo test --release` (seconds), then `./build.sh` (seconds: links `dist/ces`).
4. `./gate.sh`: everything at once, one line at the end, `GATE PASS` or `GATE FAIL` and why. Use the game you started with again.
5. Take out whatever it replaced, and its line in `WISHES.md`. One change, one commit, with the gate's line and before and after numbers in
   the message. Another AI reviews it before it lands.

## Where things are

| To change | Look in | Language because |
| --- | --- | --- |
| a tool, what it says, what it takes | `src/tools/list.rs` | Rust: it must be right |
| starting games, importing, problems | `src/tools/game.rs` | |
| what a game may do to the machine | `src/tools/shut_in.sb`; what a red team tried: `tests/attacks.py` | |
| what happens inside a running game: steps, pictures, state | `binding/command_driver.cpp` | C++: it lives in the engine |
| games in JavaScript: scenes, rules, saving | `script/`, `src/script.rs`, `binding/command_game.cpp` | JavaScript runs the same in the app and a browser |
| games in a web page | `web/`, `src/tools/page.rs` | |
| physics | `src/physics/`, `binding/command_physics.cpp` | Rust, and a thin C++ face |
| models | `src/models/`, `binding/command_model.cpp` | Rust, and a thin C++ face |
| models painted, their parts changed | `binding/command_garage.cpp`, `command_paint.cpp` | C++: on the engine's own meshes and pictures |
| how models are cut | `src/models/cut.rs`; `manifold/` is others' work (`THIRD_PARTY.md`) | |
| what is told of text on the screen | `binding/command_screen.cpp` | |
| reading pictures, sounds, models | `binding/command_files.cpp` | |
| what an agent is told in a new game, and when it looks something up | `template/AGENTS.md`, `src/tools/guide.md`, `src/tools/own.txt` | |
| whether all that is enough: ten games to make | `tests/exam/` | |
| Godot itself, rarely | `engine/kit.sh` | about ten minutes |

## Rules

- An agent pays for every word and every call. A tool answers in the fewest words that let it take the next step; an error says what to
  do instead. A new tool must save more calls than it costs to read about: make an old one better first.
- Same input, same result, on every machine and number of threads. A test that sometimes fails is a fault.
- Nothing is there twice. Before you write something, look for it (`grep`, `ces lookup`); after, delete what it replaced.
- Simple names, short comments saying why. No setting where one way is best.
- Games made before must still run: `examples/` and the template are the proof.
- Never in here: BAR's or PA's art or sound, keys, anyone's personal details.
- Changing the gates, licences or signing is for the owner.
