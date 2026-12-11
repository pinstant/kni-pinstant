# KNI / Pinstant runtime investigation

An isolated first step toward a native Fissure port. This is not a working KNI
platform or a completed .NET runtime. SDK work is isolated on the
kni-v3dv-platform feature branch; no Fissure game source was changed. Native
threading work uses the separate console-native-threads OS checkout and PR.
The user authorizes SDK/OS changes as the real port establishes their requirements.

Target: the planned three application cores. Single-threaded execution is only
a bootstrap configuration. Read SDK-REQUEST-managed-runtime.md for the proposed
threading, GC, memory, TLS, exception and lifecycle contracts.

The graphics investigation now targets Mesa V3DV/Vulkan as a separate native
workstream. See SDK-REQUEST-vulkan.md for existing GPU services, synchronization
gaps, HVS presentation and the KNI renderer options. The current pgl path remains
unchanged. A native Mesa V3DV prototype now renders the acceptance triangle on
the Pi, waits for a real GPU fence, verifies readback pixels, and presents using
the SDK's HVS display service. See graphics/NATIVE-RUNTIME.md for its limits.

V3DV now builds as x86_64 and ARM64 Linux reference drivers. A separate
port-preparation profile removes Linux display support; the native pinv3d SDK
helper is independently tested and compiled. See graphics/BUILDING.md and
reports/v3dv-prep-build.json. The native profile additionally links a checked
Pinstant static PIE without Linux libraries. It is an incomplete experimental
Vulkan profile, not a conformance claim or a game-ready SDK release.

The OS integration adds the graphics ownership/worker foundation and an
optional `pinvulkan` SDK library, with a side-by-side Vulkan Pipes screensaver
client. The dashboard renderer stays pgl. See graphics/OS-INTEGRATION.md for the
build, host checks, hardware acceptance procedure and remaining restrictions.

## What exists

- managed/InteropProof.cs: objects, arrays, inherited virtual dispatch and native
  callbacks. Compiled to ARM64 and linked into a valid Pinstant static PIE.
- src/bridge.c: real SDK integration plus an intentionally non-collecting
  bootstrap allocator. The screen states that GC and exceptions are missing.
- managed/RuntimeContract.cs: actual GC/weak-reference/cycle/exception/finally
  acceptance contract. Runs on the host; not yet on the Pi.
- managed/ThreadedContract.cs: main and two workers; TLS isolation, rooted object
  graphs across GC, barriers, joins and atomic updates. Host baseline only.
- tools/audit.py: compile full contracts to ARM64, inventory runtime imports and
  TLS relocations. Archive-wide imports overestimate final reachable needs.
- graphics/host/offscreen.c: real host Vulkan 1.0 render-to-texture acceptance
  fixture, checked pixels and synchronization, optional Khronos validation.
- graphics/pinstant/capabilities.c: SDK capability query logs, ready for the Pi.
- tools/build_v3dv.py: pinned reference and port-preparation builds in Linux/WSL.
- tools/check_platform.py: real pinv3d SDK source, host contract and freestanding
  ARM64 compilation. SDK helper changes are isolated in PR #1 on pinstant-sdk.
- Pinned SDK, bflat reference source and dotnet/runtime reference source as Git
  submodules. The runtime source checkout is an audit reference, not a built port.

## Reproduce on Windows x64

```
git submodule update --init --recursive
python tools/setup.py
python tools/check.py --aot-host --package
python tools/audit.py
```

With a host Vulkan SDK/driver, glslangValidator, spirv-val and Pillow installed:

```
python tools/check_vulkan.py
python tools/audit_v3dv.py
```

The Vulkan test writes an actual GPU-rendered image under build/vulkan/ and
records the host result. The source audit pins the inspected Mesa mirror commit
and hashes, but neither builds nor installs Mesa. Reports are in reports/.

Requires .NET SDK 10, LLVM tools on PATH, Python and zstandard/Pillow for SDK
packaging/artwork. The AOT host contract pins .NET 10.0.15; normal host execution
uses the installed .NET 10 runtime. All output goes under ignored build/dist.

setup.py verifies the SHA-256 of the bflat 8.0.2 MIT binary distribution. That
compiler/runtime pin is for bootstrap/dependency inspection only. ZeroLib has no
GC and is not a viable KNI BCL. Do not mistake a successful bootstrap for a
collecting runtime. The separate full contracts must pass on the Pi first.

Package: dist/org.pinstant.csharp-bootstrap-1.tar.zst. It has diagnostic
placeholder art and is not intended for store publication. Install with pinctl
only while holding the console lock; it exits with B / Esc. Hardware results
belong in VALIDATION.md. Existing programs and firmware must remain intact.

## Implementation sequence

1. Validate native C# ABI and executable loading (host and package checks pass).
2. Boot the diagnostic on hardware when the console is available.
3. Port a real runtime PAL, co-designing missing SDK/OS services; run GC/EH and
   the three-thread contracts on hardware. Select Mono AOT versus NativeAOT
   from this evidence, not from the bootstrap's tiny size.
4. Add a reusable KNI backend, first sprites/input/audio/save, then effects and
   render targets. Measure one representative Fissure room before a full port.

No public store upload is part of this bootstrap. Native threading diagnostics
use temporary Pi firmware deployments followed by restoration and verification.

The experimental native Mesa buffer transport now routes BO allocation,
mapping, release and waits through the SDK. Reproduction and limits are in
[graphics/BUILDING.md](graphics/BUILDING.md); submission synchronization remains
the next integration gate, described in [graphics/NATIVE-SYNC.md](graphics/NATIVE-SYNC.md).

The OS threading provider and its companion native test are documented in
[NATIVE-THREADS.md](NATIVE-THREADS.md). SMP builds provide up to 16 cooperative contexts over two worker cores by default.
The SDK now provides synchronized allocation and generation-local errno through
pinthread; the eight-context native diagnostic passed on the Pi. See
[reports/native-thread-libc.json](reports/native-thread-libc.json) for evidence.
The native Mesa adapter now supplies its own pthread/TLS support. Full
preemption and a complete managed runtime remain separate .NET requirements.

The native Mesa CPU vk_sync backend now passes host sanitizer tests and the Pi
diagnostic, including payload reuse, deadlines and device loss. The native device uses this backend with real OS GPU fences for the triangle
and Pipes clients. Binary semaphore payload capture and asynchronous OS CL
execution are implemented with PTH4 worker-safe GPU admission/polling. See
[graphics/NATIVE-SYNC.md](graphics/NATIVE-SYNC.md) and
[reports/native-vulkan-async-host.json](reports/native-vulkan-async-host.json)
and [reports/pipes-vulkan-native.json](reports/pipes-vulkan-native.json).

Native fullscreen surface/swapchain presentation and a port of the open-source
ARF Minesweeper Vulkan frontend are now implemented. Host rendering/input
tests pass with zero validation errors. Four consecutive Pi launches now render and exit cleanly. Moving font glyphs
into GPU buffer data reduced pipeline compilation to approximately 0.78 seconds
and resolved the startup stall. The OS-managed loading-job service and fullscreen launch artwork are implemented
in graphics/OS-LOADING-JOBS.md. See
[graphics/NATIVE-WSI.md](graphics/NATIVE-WSI.md),
[the game source](games/arfminesweeper/README.md) and
[the hardware report](reports/mines-vulkan-native.json).


A native textured 3D sample, **Vulkan Courtyard**, now exercises sampled mipmapped
textures, indexed meshes, push constants, depth testing, two-pass PCF shadow
mapping and alpha-blended text. It adapts the pinned Sascha Willems shadow sample
using original procedural assets. On the Pi it presents at approximately 60 Hz
at native 1920x1080 in the recorded samples; keyboard/controller controls, Home/resume
and repeated cleanup pass. Native providers without TFU use Mesa's graphics
transfer fallback automatically.
See [the demo](games/vulkan-courtyard/README.md),
[host evidence](reports/courtyard-host.json) and
[Pi evidence](reports/courtyard-native.json).

Direct compute/CSD is implemented on the OS worker branch using the existing
ABI 1 slot, shared graphics/compute ordering and cache-clean completion fences.
The SDK advertises a compute queue only when the installed OS supplies it.
The [compute diagnostic](games/vulkan-compute-probe/README.md) passes exact
readback on a host GPU and native Mesa admission/fence/cleanup checks. On the Pi,
three launches verified 42 compute dispatches, followed by a 710-frame Courtyard
run and another 14 verified dispatches, with clean teardown and continuous uptime.
See [hardware evidence](reports/compute-pi.json). Direct compute is now running
on the installed firmware. The native SDK also supports indirect compute:
GPU-written 3-D arguments, private uniforms/shared storage, safe command replay
and zero-sized dispatches pass on the Pi. Four launches execute 116 nonempty
CSD jobs with clean teardown, including a graphics run between compute tests.
See [indirect evidence](reports/compute-indirect-pi.json). A complete game port
and Vulkan conformance remain separate gates.

The first vkQuake platform/renderer integration pins the current upstream
source and compiles 27 baseline shader candidates as Vulkan 1.0 SPIR-V.
Its unmodified water shader runs through sampled textures, storage images,
GPU readback and native presentation. Native swapchains now permit
transfer-source screenshot access, and timestamp limits match the unsupported
query provider. See [the port audit](graphics/VKQUAKE-PORT.md) and
[the bring-up app](games/vkquake-platform/README.md). The complete engine's
SDL/system adapters and gameplay acceptance are still pending.

The complete private vkQuake engine now runs at 1920x1080 on the Pi. Native
GPU submission uses a bounded copied-descriptor FIFO, IRQ-driven progress and
cooperative completion waits. Engine v18 adds capability-gated asynchronous
FIFO presentation with support for three swapchain images: queued frames retain semaphore
payloads and scanout storage until the real display latch. Older OS builds keep
synchronous presentation. OS display callbacks defer lifecycle pumping until
they return, and swapchain destruction drains pending work before freeing BOs.
See [presentation acceptance](reports/vulkan-presentation-pi.json) for host
lifetime/failure tests, Pi graphics/compute readback and the controlled comparison.
This removes CPU blocking from QueuePresent but does not establish a material
FPS improvement; the 30 fps target and Linux timedemo comparison remain open.

A subsequent build audit found that v18 still requested two images because a
later adaptation overwrote its earlier swapchain change. V25 combines those
adaptations, checks the final source and logs the actual three images. Every
build re-extracts the pinned source archive before adaptation, preventing cached
changes from another branch from leaking into a build. The optional
`vkquake-opaque-fastpath-experiment` branch is separate application tuning; it
is not selected by this platform baseline. Shared scheduling work follows
[the dependency/ownership contract](graphics/V3D-PARALLEL-QUEUE.md).

The shared OS pipeline now overlaps an independent next BIN with RENDER while
retaining ordered rendering, cache completion and ticket-owned overflow pages.
[Pi acceptance](reports/vulkan-pipeline-pi.json) records graphics/compute readback
and the same-binary B/A/B comparison. It confirms overlap but no material FPS
gain (about 14.4–14.5 fps). Compute remains ordered; queue depth alone does not
establish concurrency or a faster frame.

PTH1 minor 6 adds nonblocking compute admission directly from workers, avoiding
main dispatch per compute job. With the same v27 renderer at 1080p,
[Pi validation](reports/vulkan-worker-compute-pi.json) measures 14.527 fps on the
previous OS and 17.006 fps on the new OS (+17.06%). Graphics and compute readback,
normal exit and legacy fallback pass. The 20 fps milestone remains open.
