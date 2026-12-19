# Planetary under nested Gamescope

The workload is the installed Linux x86-64 Planetary Annihilation TITANS client and its offline server. It exercises FEX. It does not use Proton. The game, Steam libraries and user profiles stay outside this repository.

## Test configuration

Use the private ARM64 build of Anatase Gamescope documented in [the Pi guide](../README.md), with both patches in order. Keep the installed Gaming Mode launcher separate. A nested Wayland session under KWin hosts Gamescope, which supplies the private X11 display for the game. Input must target the focused PA window on that private display. The session uses the ordinary game browser settings. Record any helper failures even if the menu recovers.

The game-specific [offline GPU path](../planetary/gpu/README.md) uses the installed Mesa driver, the Steam FEX emulator, its scoped context handler and the guest GL request observer. Use the [compatibility guard](../compat/README.md) before FEX and all its descendants. The guard must be present before any x86 client starts. Run in a disposable home and network namespace with only loopback and read-only game content. Keep the host desktop, server, locks and hardware health under one operator. No Steam sign-in, remote multiplayer, persistent settings, automatic startup or changes to application files.

## Evidence required per run

1. Verify the game, server, FEX, guard, graphics provider and Gamescope build. Check reservation, display ownership, both locks, thermal and power state and the starting graphics allocation counters.
2. Bind the actual compositor and client to the expected files and hardware renderer. Confirm render activity and the focused game window. A successful standalone GL probe covers neither the browser nor the game.
3. Select the offline skirmish, identify the opponent and map, and verify the local server reaches landing and live play. Check the game clock, unit selection and the visible response to an order.
4. Quit normally and verify that the game, helpers and compositor have gone. Recheck the original desktop, installation, locks, temporary files and memory. Keep a memory shortfall open even if the visible game exits.
5. Report helper errors separately. An intentional quit can produce game_over without a battle victory or defeat. Gamescope's primary-child shutdown message does not supply the game's numeric exit status.

## December 15, 2026 result

**Interactive skirmish passed. Browser stability and exact memory restoration remain open.** The r26 Pi 5 used the private Gamescope build `2ad622fe2a1757ab1163ba8bf786a74ffbd96d80a7e6419486e3cc954dfdeb03`, 1920×1080 output and a 1280×720 client. The compositor mapped Broadcom Vulkan. Planetary and Xwayland mapped the installed Mesa 27.0.0-devel Gallium provider from 5040b58efe. Planetary selected V3D 7.1.10.2, desktop GL 3.1. No experimental GL 3.3 driver was used.

The operator selected Normal AI Acheron on Disparity. The server progressed through lobby and landing into play. At 2:19 the selected commander was near (640,340). A right click at (795,376) moved the unit near that destination by 2:32. It remained there at 2:40. The operator quit to the menu, then exited. The game and its server disappeared, Gamescope closed and the existing KDE session remained intact. The game was ended manually. Extended combat, win or loss, sound, frame rate, physical controller navigation, the ordinary Steam Play button and persistent rollout remain unverified.

The default browser reported three GPU exits with code 139. The UI still responded. Dedicated contiguous memory fell to 160 KiB free during landing. Allocation failures stayed at zero. Free memory returned from 25,304 KiB before the run to 25,308 KiB after exit. The exact equality check failed by one page in both post checks. Both locks were released and the three temporary files were removed. Keep this result separate from performance comparisons.

## Reading the record

Compile [the Rust reader](tests/gamescope-match.rs) with Rust 2021. Pass a single closed, sanitized operator log in the same format as the December 15 abi534 record. It checks the recorded state changes and the stopped unit. It reports the browser separately. Return 0 means the sequence is present without a recorded helper failure. Return 1 means incomplete or conflicting evidence. Return 2 means live play and return were recorded alongside browser failures. The real run returned 2.

The reader cannot recover omitted journal messages, identify a process from a line of text, validate a screenshot, certify power or temperature, or prove cleanup. Inspect the original trace, hashes, process mappings, focused input, unit and independent post checks separately. The local operator manifest match541.sha has SHA-256 `11397ea092447e3c6885397808e5201e6cfccbc7628d5ebda76ae75b225a1cf2`. Its 310 entries include the input and output files, the selected frames and both failed post checks.
