# vkQuake renderer/platform bring-up

This is the first native integration step for the pinned vkQuake 1.37 source,
commit `c7ed7272dd230175383b8870f9a6ef856febd903`. It is a diagnostic executable,
not the complete playable engine. No Quake game data is bundled.

The GLSL water-warp shader is compiled directly from the unmodified upstream
file. An original checker texture provides reproducible input. The same code
runs on a host GPU and Pinstant, checking sampled textures, RGBA8 storage-image
writes, shader/transfer visibility, GPU blits and linear scanout. Three time
values each check all 262,144 output pixels. At least 97% must match exactly;
remaining pixels must match an adjacent texel, allowing `sin` precision at
nearest-sampling boundaries.

The Pi path also uses vkQuake's `COLOR_ATTACHMENT | TRANSFER_SRC` swapchain
usage. It clears a color/depth/stencil render pass, reads back every color
pixel, transitions to present, and verifies cleanup. Each preview frame is
detached before its linear backing is reused.

```
python tools/audit_vkquake.py
python tools/check_vkquake_probe.py
python tools/check_vkquake_native.py
python tools/build_vkquake_probe.py
```

The native contract links actual Mesa and the actual OS admission checker with
fake hardware completion. It proves routing, pipeline setup and cleanup, not
pixel execution. Host validation and the Pi readback test provide pixel proof.
Two Pi launches matched all 1,572,864 water pixels exactly and passed the
swapchain color readback and depth/stencil attachment/clear path, with zero
BOs/files after teardown. Depth/stencil values themselves are not read back.
See [hardware evidence](../../reports/vkquake-pi.json) and
[the Pi preview](../../reports/vkquake-water-pi.png).
The hardware runner requires an existing exclusive Pi lock:

```
python tools/test_pi_vkquake.py --pinctl build/pinctl-current.py
```

If the console transport interrupts polling, `--recover-log FILE` strictly
checks complete launch, PASS, pixel-count, exit and cleanup traces from a
recovered console log. The initial live runner hit its shorter deadline during
connection resets and screensaver activation; both completed launches were
verified from the recovered log. The runner now allows longer recovery and
wakes an idle saver when checking the return to the dashboard.

`SOURCE.json` records the exact source and SPIR-V hashes. `LICENSE.txt` and
`NOTICE` retain the GPL license and attribution. The SDK's placeholder media
identifies this private QA program; it is not published to the store.

The next engine work is the SDL/native platform boundary: input, audio, window
state, filesystem/userdirs, task workers and shutdown. The audit in
`reports/vkquake-audit.json` separates those dependencies from the renderer
paths exercised here. The current baseline uses Vulkan 1.0, ordinary binary
semaphores, the CRT allocator, and optional advanced features disabled when
unsupported. A complete engine build and gameplay acceptance remain required.
