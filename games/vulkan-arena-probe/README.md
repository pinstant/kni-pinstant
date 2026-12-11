# Vulkan pool arena diagnostic

Private diagnostic for the kernel's second GPU buffer-object arena
(`0x1C000000` + 256 MB). It fills the first arena with raw BOs, so that
everything allocated afterwards comes from the second, then checks CPU
readback, runs the blend probe (`../vulkan-blend-probe/src/probe.c`), shows
a scanout BO for 2.5 s and frees everything. Result line: `ARENA PASS ...`.

It contains no game data. Build with `pin.py build` and `pin.py package`
after `tools/build_blend_probe.py --prepare-only` has generated the blend
probe's shader and dispatch sources.
