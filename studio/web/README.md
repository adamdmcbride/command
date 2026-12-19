# Games in a web page

`ces build '{"project": ..., "kind": "page"}'` makes a game whose rules are JavaScript (`../script/game.js`) into one web page file. It holds the
game, the engine's own physics and modelling (WebAssembly) and three.js, and opens by itself in a browser or from any web server.

- `stage.js`: three.js for drawing (one sun with shadows, colours, camera), and keys, mouse and touch as the game's actions; a tap is `fire`,
  `act` or `jump`. Saves are kept by the browser. `page.html`: the page. `build.sh`: makes what `ces` carries of these. Needs bun.
- `crowd.js`: people of one look are drawn together, a few draws a paint however many they are. Those out of view are not drawn, small ones have
  fewer triangles, and only those whose shadow can be seen are in the shadows.
- `../src/web.rs` adds only memory and fault messages to the engine's calls. No threads. `three/`: three.js 0.187.0, see `THIRD_PARTY.md`.

## The same as the app

`../tests/web/run.sh` plays scenes in the app's build and in the page's, in Chrome's engine (node) and Safari's (bun), and compares
every step's hash and every answer bit for bit; then it plays the examples' own tests. The scenes: 43 of physics, 104 models, 12 of
people moving, 12 of paths, 8 lands, 8 of minds, the 18 surfaces and 24 sounds. All are the same.

`src/numbers.rs` has the one `sin` and `cos`. A game's own `Math.sin` and `Math.cos` are these too.
`../tests/web/look.mjs` makes a picture of a page after some steps, in Chrome without a window.

## Measured

Before the page was one file (now 1.2 MB, before compression). M3 Max, the app's built-in Chromium, 1920 x 1080 dots, server on the same Mac, 9 December 2026.

| | hills | knockdown |
|---|---|---|
| Download, compressed (as it is) | 260 KB (873 KB) | 259 KB (872 KB) |
| Page opened to first frame sent to be drawn, files already kept by the browser | 59 ms | 38 ms |
| A frame: physics step | 0.1 ms | under 0.1 ms |
| A frame: drawing, waiting for the graphics chip (99th of 100) | 0.9 ms (1.4) | 1.2 ms (2.2) |

Not measured: frames a second (the pane was hidden, which holds any page that changes to 30), a first visit over a real network,
Safari itself and a real phone.

## Colours

`stage.js` makes three.js colour as the app does: its film curve, Burley's scattering, and shine from the sky's colour. Against the
examples' own pictures (`examples/*/picture.png`), sky, ground and shadows are mostly within 2 levels of 255, at most 5 on ground seen edge on.
96 of 100 dots or more of each whole picture are within 8; the rest are edges and things caught mid-move. The frame times above are from before.
