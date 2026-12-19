# Other people's work in this folder

## ozz-animation

Version 0.17.0, commit 744eb9d99f606eda849acb0b1204f7a3dc20bca1, https://github.com/guillaumeblanc/ozz-animation. Licence: MIT.
Used for: `soften` in ik.rs, ported from `SoftenTarget` in src/animation/runtime/ik_two_bone_job.cc. The library itself is not
linked: its estimate instructions (`RSqrtEst`, `RcpEst`) give other bits on other processors.

```
ozz-animation is hosted at http://github.com/guillaumeblanc/ozz-animation and
distributed under the MIT License (MIT).

---

Copyright (c) 2020 Guillaume Blanc

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.```


## Motion-Matching

By Daniel Holden, https://github.com/orangeduck/Motion-Matching (code only; its motion data is under another licence and is not
used). Licence: MIT. Used for: how a change of state dies away (inertialization) in crowd.rs, after its
`inertialize_transition` and `decay_spring_damper_exact`, and how steps are found in recordings (motion matching) in pick.rs, written anew.

```
MIT License

Copyright (c) 2021 Daniel Holden

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Open 3D Engine's recordings

https://github.com/o3de/o3de, Gems/MotionMatching/Assets/Animations (development branch, December 2026): Walk1, WalkStopTurn1, Jog1, Run1,
RunPivotTurn1 and TurnOnSpot1. Copyright (c) Contributors to the Open 3D Engine Project. Licence: Apache 2.0 or MIT; here MIT (its words are as
Motion-Matching's, above). Used for: how people walk: `recorded/people.bin`, which `recorded/make.gd` made of them.
