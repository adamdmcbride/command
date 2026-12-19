# What the web pages use that is not ours

| Name | Version | From | Licence | Where |
|---|---|---|---|---|
| three.js | 0.187.0 | https://github.com/mrdoob/three.js (npm `three`) | MIT, `three/LICENSE` | `three/`: build/three.webgpu.js, three.tsl.js and three.core.js, unchanged |

`build.sh` puts the licence in `dist/three/` and a notice of it at the top of the scripts. Bun, when there is one, only joins the files.
