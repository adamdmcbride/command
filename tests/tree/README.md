# Pine export fixture

Run from Studio with a fresh output directory. The Mac check builds one app at a time,
launches each exported app headlessly for three requests and retains only packs and manifests.

    python3 -B tests/tree/check.py target/pine
    studio="$(python3 -B ../scripts/studio-runtime.py)" || exit 1
    "$studio" --headless --main-pack "$PWD/target/pine/full.pck" --quit-after 3 -- far
    "$studio" --headless --main-pack "$PWD/target/pine/base.pck" --quit-after 3 -- near

The final argument selects `near`, `base` or `far`. Expect `PINE far -> far` and
`PINE near -> base` respectively. For a visual comparison use the same pack with
the renderer team's windowed launcher and pass the requested variant after `--`.
There is no automatic distance policy. Each launch constructs only one representation.

To generate editable source, run `python3 tests/tree/make.py target/pine-source`
(optionally append `--base`), then import through Studio before previewing.
The original PINE table describes a trunk and four foliage tiers in metres.
Each mesh JSON face contains three XYZ positions and one sRGB byte triplet.
The far PNG is an orthographic depth bake of the near faces from +Z at 32 pixels
per metre. Its upright billboard shares the ground pivot and frontal dimensions.
The manifest bounds describe the tree volume, not billboard thickness.
Hashes and byte counts in tree.json describe inputs before Godot texture import.
The adjacent base.json and full.json are copies of the corresponding tree.json.
The required base mesh is present in both. Optional variants absent from the
manifest resolve to base. Damaged assets are errors.
