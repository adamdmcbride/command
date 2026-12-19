# Command Engine Studio runtime selection

The central source checkout uses `scripts/godot-bin.sh` for native play, pack export and headless tools. A missing build must stop an engine-backed operation before it loads assets. Optional source-only checks can still run. Hardware-specific binaries share the same Studio source and Command fork. A separate platform build does not qualify other devices.

The device owner records a verified local build in `~/.local/share/command/studio48/active.json` after checking the executable, graph and loaded Mesa Vulkan libraries. The file belongs to the user and is writable only by that user. It contains the absolute canonical `executable` path, its lowercase `sha256`, the exact `version` output, the official stable `upstream` commit, the Command `fork` commit, the `studio_tree` Git object ID and `mesa_vulkan` set to true. Keep device paths and receipts outside Git.

The resolver checks the local receipt and executable digest before asking for a version. It accepts only a 4.8 stable Command build linked to the expected fork. A changed executable or Studio tree requires fresh qualification. The receipt records prior driver validation. It cannot replace checking loaded libraries and rendering on the target.

Run `python3 -B scripts/test-studio-runtime.py` to check rejection cases and a simulated version response without launching a game. Run the full hardware checks separately.

For Mac selection before any probe, approve the exact regular-file inventory under `Contents` as `mac_files` or use the existing `mac_package.files`. Both must agree if present. Runtime enrollment alone cannot authorize export. The approved graphics metadata must match the checkout’s `godot/foundation/render_graph_v1.gd`, both profiles, the local Mesa ICD and graphics files. Requalify after changes to those bytes. A loose non-Mac POSIX device receipt requires the approved `graph_sha256` alongside the executable digest. This does not qualify the separate Command OS capsule or a Windows runtime.
