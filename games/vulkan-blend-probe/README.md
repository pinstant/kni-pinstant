# Independent MRT blend diagnostic

This private diagnostic requests `independentBlend` and renders two separate
RGBA8 targets. Four cases alternate additive and multiplicative/revealage
equations and red/green write masks, with two draws per case. It checks all
32,768 pixels after a real GPU fence, allowing two UNORM rounding steps, and
checks readback-buffer guards. Shaders never read CPU-generated expected data.

```powershell
python tools/check_blend_probe.py
python tools/build_blend_probe.py
```

The desktop test uses the installed Vulkan loader and enables Khronos
validation when available. Its negative control makes both attachment states
identical; valid GPU work must then fail the independent-output pixel checks.
The native test runs the same draw/readback code through the SDK driver and
writes `save:/blend-result.json`. It does not pretend a native validation layer
is present. Build artifacts and packages remain ignored.

The Pi passed all four cases with zero mismatches and intact guards. This
supports exposing the hardware feature already implemented by pinned V3DV;
it is not complete Vulkan conformance or exhaustive format coverage. See
`reports/vulkan-blend-pi.json` for the hardware evidence.
