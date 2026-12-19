# The exam: can an agent make a game with this?

Ten requests as a person would make them, easiest first. Take one with nothing but `ces` and the AGENTS.md that `new_game` writes; then
`./grade.sh NAME GAME_FOLDER` (no NAME: every game in a folder of them). Count calls, failed calls and wrong guesses: each is a fault in a tool, a
message or AGENTS.md, to be mended there. The names in `code` are the main script's, so that a machine can look.

| Name | Kind | The request |
| --- | --- | --- |
| roll | 3d | A ball rolls downhill by itself into a goal; then it starts again. Show the `score`. |
| catch | 2d | A title; then apples fall, left and right move a basket. Caught: `score`. Three `missed`: `over`, and a screen that says so. Sounds. |
| jump | 2d | A platform game: run, jump, five `coins` to take; spikes send you back (`falls`); the door opens with all five: `won`. A title and a pause. |
| tower | 3d | A tower of 20 blocks; space throws a ball at it; `down` is how many blocks have fallen. With sounds of wood. |
| isle | 3d | An island to walk about. A day takes two minutes (`hour`, 0 to 24); at night lamps light (`lit`, how many) and it can rain. |
| maze | 3d | Seen through the eyes: three `keys` in a maze, then the way `out`. Something hunts you when it sees you (`hunted`). |
| race | 3d | Drive a car round a road: `laps`, `best` time, a foe that drives itself (`foe_laps`). |
| pong | 2d | Two players on two machines (`host()`, `join(address)`): a ball and two bats; `left` and `right` are the same for both. |
| war | 3d | A small strategy game: your works make tanks, click to choose them, right click to send them; a computer foe (`tanks`, `foes`, `ended`). |
| page | js | In a browser: walk about, gather ten gems (`state.gems`) before sixty seconds are over (`state.over`). |
