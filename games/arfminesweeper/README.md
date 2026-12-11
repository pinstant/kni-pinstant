# ARF Minesweeper for Pinstant

A native C/Vulkan port of [arf20's arfminesweeper](https://github.com/arf20/arfminesweeper),
pinned at `b6eca4ba58f89fc1ce0fcddf515e13b2ae9f3d23` in the repository submodule.
The original board rules and Vulkan pipeline/descriptor/render-pass frontend
are retained. The upstream fragment shader did not implement cleared tiles;
this port completes tile drawing, numbers, flags, mines and the game interface.
It adds a narrow Pinstant window/input adapter rather than a GLFW dependency.

Use arrows or the left stick/D-pad to select a tile, Enter/A to reveal, and
Space/B to flag. R/X starts another field. Keys 1/2/3 select 9x9/10 mines,
16x16/40 mines or 24x24/99 mines; Y cycles sizes. P/Start pauses. Esc/Back exits.
The mouse supports left reveal and right flag. Every safe tile must be revealed
and every mine flagged to win, following the upstream rule. The first reveal
is safe. Difficulty changes and new fields discard the current board.

## Build

Requires the optional native Vulkan SDK archive, PTH1 minor 4 OS firmware,
Python, WSL Ubuntu/patch, glslangValidator, spirv-val and the SDK toolchain.

```
git submodule update --init vendor/arfminesweeper
python tools/build_v3dv.py --arch aarch64 --profile pinstant-native
python tools/link_native_mesa.py --library
python tools/check_mines_vulkan.py
python games/arfminesweeper/make_media.py
python tools/build_mines_vulkan.py
```

The host check uses the real GPU pipeline and Vulkan validation across cold,
warm, corrupt, stale-device and oversized cache cases (525 frames total). It replaces
native WSI with optimal host images in GENERAL layout; it cannot prove the
Pi scanout path. Package art comes from its actual GPU readback. The media
script currently uses the Windows Segoe UI font. Checked-in media lets other
hosts build without regenerating art. Generated shader headers and entrypoint
bindings are reproducible from the GLSL and build script.

The build applies `upstream.patch` to an isolated `build/arfminesweeper/upstream`
copy, leaving the public submodule unmodified. In addition to rendering and
input integration, the patch fixes hardcoded flag counts, board allocation
checks, freed-board lifetime, coordinate/state guards, and first-click safety.
Input changes CPU board state; GPU uploads occur only after the frame fence.
Startup runs shader compilation through the optional OS LJB1 loading-job service.
The pipeline cache is bounded, validated and atomically replaced in SAVE;
firmware without LJB1 uses the bounded legacy setup path.

Install the resulting `dist/org.pinstant.game.arfminesweeper-2.tar.zst` using
`pinctl deploy-app`, then launch **ARF Minesweeper** from the Games tab.
This prototype does not save or suspend a field. The private package is not a
public store release or a Vulkan conformance claim.

## Hardware status

Four consecutive Pi launches of the corrected shader now render and exit cleanly.
Pipeline compilation takes approximately 0.78 seconds. The shader's original
per-label font switch expanded excessively during native compilation; glyph
bitmaps now live in the existing read-only GPU buffer instead. This keeps the
same interface and avoids the startup reset. No firmware change was needed.
Keyboard, controller and mouse controls and Home open/resume were exercised.
Every exit left zero open GPU buffers/files and the same 8,196 KiB pool usage.
The current full-screen renderer runs at approximately 10-12 fps on this Pi;
further rendering optimization remains separate from functional acceptance.
See `reports/mines-vulkan-native.json` for hashes, timing and screenshots.

The earlier unsuccessful runs are retained in that report as history. Device
creation completed in milliseconds in the startup trace; the stall was narrowed
to the shader pipeline. The OS-managed loading job and fullscreen launch cover are implemented on the
native branches; see `graphics/OS-LOADING-JOBS.md`. Their hardware acceptance is
separate from those original four launch cycles.

`python tools/build_mines_vulkan.py --trace-init` prepares a separate private
package under `build/arfminesweeper/init-trace`. Link-time wrappers timestamp
device initialization, queue-thread creation, meta setup and event/query
allocation. The traced archive does not replace the regular SDK archive.
`python tools/check_mesa_queue.py --wsi --trace-init` verifies those wrappers
against the actual native driver on the host. This diagnostic is not a release.

## License and source

Copyright (C) 2023 arf20 (Ángel Ruiz Fernandez), with the Pinstant port by
Pinstant contributors. Combined game: GPL-3.0-or-later. The common board files
retain their LGPL-3.0 notices. See COPYING, COPYING.LESSER and NOTICE.
Full corresponding source comprises this directory, `tools/build_mines_vulkan.py`,
the pinned upstream submodule, and this repository's SDK/Mesa patches and
native platform adapters. The package includes the original license notices
and the SDK Vulkan driver's third-party notices.
