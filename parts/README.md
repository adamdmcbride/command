# Parts

Engine parts written in GDScript: what Command made and any game can use, where a script is fast enough (R-0414). Each is one file here,
named as its class: `CommandTouch.gd` has `class_name CommandTouch`. A game uses one by naming it, as it does a class of the engine's. Only
those it names (and those they name) go into it, so the others cost it nothing (`src/tools/parts.rs`).

A part knows no game: no node of a game's by its place, no names of units, no file of a game's. It says what it needs (an argument, a
Callable, a signal). A picture or sound that it cannot do without is not a part's; the game has it. Its calls are listed in `src/tools/own.txt`
(a test looks that they are), and `template/AGENTS.md` says how to use it only if a lookup does not.

`sources.txt` says which file of Command's each was made from. There is to be one copy: when Command loads the part from here in place of its
own file, its line goes. Until then `tests/parts.sh`, in the gate, fails when Command's has changed, so that the change is brought here.
