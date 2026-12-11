# Vulkan Courtyard

A native C adaptation of Sascha Willems' MIT shadow-mapping example, pinned at
`4415c09b08f3042d12c018944cc6641e1cca07d3`. The original reference subset and
hashes live in `vendor/willems-shadowmapping`. This port retains its two-pass
depth-map/projective-PCF approach, with original procedural meshes and textures
and a Pinstant platform layer. No upstream model assets are redistributed.

The scene contains 47 objects, 1,788 indexed vertices and 9,540 indices. Two
128x128 material textures have eight uploaded mip levels; a separate atlas draws
the alpha-blended HUD. A 512x512 D16 shadow attachment is rendered first and
sampled in the main pass. Camera/light matrices use a uniform buffer, per-object
transforms/materials use push constants, and the main image uses the standard
native KHR surface/swapchain path at the SDK display extent (1920x1080 on the test Pi), without internal
upscaling. The HUD scales with the display and uses a higher-resolution atlas.

## Controls

| Action | Keyboard | Controller |
| --- | --- | --- |
| Orbit | Arrows, or drag with left mouse button | Left stick |
| Zoom | W / S | Right stick vertically |
| Automatic orbit | Space | A |
| Toggle shadows | X | X |
| Move the light | Y | Y |
| Reset camera | R | — |
| Hide HUD for screenshots | H | — |
| Exit | Esc | Back |

Home uses the OS overlay and pauses/resumes the native workers. The demo does
not save or suspend its scene. Pipeline creation runs through the OS loading-job
helper; its in-memory Vulkan pipeline cache lasts for the process lifetime.

## Build and verification

Requires an OS with PTH1 minor 4 (worker-safe graphics submission). LJB1 adds
OS-managed setup progress and cancellation; older PTH4 firmware uses bounded
setup on main. Use the pinned SDK submodule, Windows LLVM/WSL Ubuntu, glslangValidator,
spirv-val and Pillow. Build the optional native archive first:

```text
python tools/build_v3dv.py --arch aarch64 --profile pinstant-native
python tools/link_native_mesa.py --library
python tools/check_courtyard.py
python tools/check_courtyard_native.py
python games/vulkan-courtyard/make_media.py
python tools/build_courtyard.py
```

The x86 native contract also needs the x86_64 `pinstant-native` Mesa build.
The ordinary host test renders on a real Vulkan GPU with validation and checks
that shadows and camera movement change the pixels. The native contract links
the actual patched V3DV driver to a checked, fake-completion OS fixture: it
verifies supported job types and ownership/cleanup, but cannot prove GPU pixels.
The separate Pi report records real scanout, controls and resource retirement.

The native profile previously emitted unsupported TFU jobs for texture uploads.
Patch `0010-native-texture-upload.patch` selects Mesa's existing TLB/blit fallback
when the OS reports no TFU provider. Upload and draw jobs then use the tested
graphics queue. Hardware TFU and compute/CSD execution remain unsupported.
This incomplete Vulkan profile is not a conformance claim.

Generated shader/dispatch/font headers and media are checked in. Regenerate the
font with `make_font.py` using DejaVu Sans (see FONT-LICENSE); the runtime needs
neither a font library nor a model parser. Media generation uses the actual GPU
readback and includes a text-free hero for the OS's separate launch wordmark.

Install `dist/org.pinstant.game.vulkan-courtyard-2.tar.zst` with `pinctl deploy-app`.
This development package is a local Pi installation, not a public store release.

## License

MIT; see LICENSE and NOTICE for the sample attribution and source pin. The HUD
atlas has its own FONT-LICENSE. SDK Mesa/Khronos notices are included by the
packager. The full renderer and platform source is in this directory and the
companion repository's `graphics/mesa-patches` and native adapters.
