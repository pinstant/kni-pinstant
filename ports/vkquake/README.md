# Native vkQuake engine

This is the complete-engine integration, separate from the working water-shader
diagnostic in `games/vkquake-platform`. It links pinned vkQuake 1.37.1 to the
native SDK Vulkan driver. Neither vkQuake nor SDL submodule sources are edited;
the build script adapts an isolated upstream source copy under `build/`.
SDL2 headers supply the ABI types. A native adapter implements the used subset;
the desktop SDL library is not linked.

## Build and private package

From the repository root, with the native Mesa SDK archive already built:

```powershell
python pinstant-sdk/tools/pin.py sdk
python tools/build_vkquake_engine.py
python tools/package_vkquake_engine.py
```

Builds need LLVM, glslangValidator, spirv-val and WSL Ubuntu's C compiler.
All 80 upstream shader jobs, including optional variants, are compiled and
validated. Optional shaders being built does not mean their features are
enabled or supported. The SDK ELF checker gates the final executable.
`package.json` is input to the custom packager, not a standalone SDK project.
Packages and generated source stay under `build/vkquake-engine/`.

`--test-pak PATH` additionally builds a **private**, data-only acceptance game.
It accepts only the known 1.06 shareware PAK, MD5
`5906e5998fc3d896ddaf5e6a62e03abb`, 18,689,235 bytes. Its ID is
`org.pinstant.quake-shareware-test`, separate from the existing store game.
This does not authorize or perform a public PAK-only redistribution.

## Native boundary

The OS reports its application CPU count. The native task-pool adaptation
explicitly budgets one engine task worker alongside main and Mesa's queue
worker. Upstream save and map-parser threads use additional multiplexed PTH1
contexts; logical contexts are not extra physical cores. Workers are deferred
until host initialization, or started earlier if an explicit join requires it.
Normal shutdown drains rendering, terminates the save/parser threads, sends a
task-queue sentinel, joins all retained workers and retires their emulated TLS.

Clang emulated TLS is indexed by OS context and generation, independently of
Mesa's OS TLS pointer. Worker file operations marshal synchronously to main.
Each SDL worker supplies a distinct, non-null opaque OS identity so native
Mesa's `pthread_self` remains valid on engine-created threads as well.
SDL mutexes, conditions and semaphores use native wait/wake operations. Audio
callbacks run from the main input loop and retain samples across partial PCM
writes. A bounded refill queues approximately 150 ms of sound to bridge slow
render frames, preserving partial/zero-write backpressure. Keyboard, pointer
and normalized controller state use SDK input.

Pipeline compilation uses OS loading jobs with family-level progress and safe
cancellation boundaries. Setup callbacks release their game TLS before the SDK
joins them. Native defaults disable MSAA at 1080p after the first hardware run
exhausted graphics memory with upstream's four-sample default.

The native build uses growing 16 MiB texture and 4 MiB mesh heap segments,
rather than upstream's 64/16 MiB segments, to reduce unused reservations in
the Pi's BO pool. Allocation errors report the requested size and tracked
device/host totals. These defaults preserve image resolution.

The lightmap shader's texture array lookup uses three constant descriptor
indices in the isolated shader copy. Upstream's loop retained a dynamic
texture offset in NIR, but V3D does not advertise sampled-image array dynamic
indexing. The arithmetic and early loop exit are unchanged. Shader adaptation
hashes are retained in the build report; vendor sources remain unmodified.

## Acceptance status

The engine compiles, links and passes SDK ELF validation. TLS, file dispatch,
SDL synchronization, input translation and audio queue accounting have host
tests with AddressSanitizer and UndefinedBehaviorSanitizer. Those tests do not
validate physical input, audible sound or GPU pixels.

The first Pi runs recognize shareware data and initialize the native renderer.
The lightmap compiler assertion is reproduced by
`python tools/check_vkquake_pipelines.py` with the original shader. The native
adaptation passes the eight-pipeline fixture on x86 and ARM Linux under QEMU;
these tests compile actual Mesa pipelines without executing GPU commands.
Use `--arch aarch64` for the ARM fixture.

Engine v9 reaches real 1920x1080 gameplay after the OS per-program BO table
was increased from 4,096 to 16,384 handles. The kernel's free-range table also
covers worst-case fragmentation. Kernel source is in the separate
`pinstant-kernel` repository, branch `vulkan-bo-capacity`, commit
`7a072084f124a8766307fe8a27426a15bc3f7e61`, based on the deployed account-viewer
branch. Its actual allocation/admission/compute/worker sanitizer suite and full
standalone SMP build pass. The generic repository link check still finds seven
inherited broken links in the vendored mbedTLS README.

Three native gameplay launches (v9, then two v10 cycles) exited normally with
workers joined and game TLS retired. New-game movement, firing, typed console
commands, quicksave/load and Home/resume were exercised. The OS reclaimed
remaining Mesa buffers and the open PAK at process teardown; these are not
claims of zero application-owned resources before teardown. Each cleanup
returned to the 8,196 KiB baseline and dashboard v24. Temporary input diagnostics
were removed and the default Quake engine restored to glQuake.

The first 1080p demo sample measured 15.9 fps. Version 10's audio refill changes
produce zero gaps in representative steady-play windows; startup, map changes
and overlays can still introduce gaps. Audible output and physical controller/
mouse acceptance, cross-engine save round trips, performance work and public
publication remain pending. See `reports/vkquake-engine-pi.json` and the real
gameplay screenshot; these smoke tests are not complete release acceptance.

## Frame profiling and completion latency

Engine v13 adds low-overhead `VQPERF`, `VQTRANSPORT` and `VQGPUWAIT` samples
every 120 rendered frames. Simulation/input, graphics and sound measure
inclusive wall time. Acquire, present, submit and fence times are nested
within those stages; worker totals overlap main-thread time. They must not
be added together or described as hardware timestamp measurements.
`VQGPUWAIT` classifies the queue worker's completion waits by its submitted
job type, including polling and scheduling latency.

The private `vk_gpu_poll_us` setting defaults to 100 µs and is clamped to
50–1,000 µs. The transport keeps its conservative 1,000 µs default for other
clients; vkQuake applies its tuning each rendered frame. It continues using
cooperative `wait_word` sleeps and the same hardware completion/ownership
checks. No visual setting or render resolution is reduced by this tuning.

The OS also retires immediately ready GPU/cache-clean transitions in one
bounded poll, stopping at the first pending hardware phase. This preserves
the requirement to finish TMU and L2 cleanup before a fence signals.

See `reports/vkquake-perf-pi.json` for the same-scene A/B measurements and
remaining limits. These changes improve completion latency; they do not
provide a fully asynchronous multi-job scheduler or GPU timestamp queries.

Host validation:

```powershell
python tools/check_vkquake_profile.py
python tools/check_mesa_transport.py
python tools/check_mesa_compat.py
python tools/check_native_mesa_provenance.py
```

The SDK archive report now hashes all native Mesa overlay sources, SDK
headers and driver patches. Linking rejects a cached Mesa build whose profile
differs from those inputs, and engine builds reject stale SDK source hashes.

## Hardware audit

Engine v14 tags Mesa CL transfer jobs without changing GPU admission or fence
semantics. `VQTRANSFER` reports a subset of the existing graphics wait total.
The tag is Mesa's transfer-stage classification, not a count of mipmaps alone.
The host transport fixture verifies the subset accounting and timeout behavior.

The Linux/V3DV/vkQuake comparison and priorities are recorded in
`reports/vulkan-hardware-audit.json`. The native register header matches 126
compiled register/bit/field comparisons against Linux v6.12's V3D 4.2 values;
this checks encodings, not complete hardware correctness or conformance.

The private Pi test measured 12 transfer CL jobs taking about 1.6 ms/frame,
while five non-transfer CL jobs took about 37.9 ms/frame in completion waits.
Temporarily setting `r_oit 0` removed two non-transfer jobs and reduced that
non-transfer wait to about 16.6 ms/frame, reaching about 18.6 fps at 1080p.
This changes transparency behavior; original settings were restored. See
`reports/vkquake-transfer-jobs-pi.json` for samples and limitations. These v14
samples are not an A/B comparison with v13.

The audit found an API feature contract: the conservative native profile
reported `independentBlend` false, yet upstream vkQuake creates WBOIT pipelines
with differing attachment blend states. Engine v15 uses the corrected driver,
which exposes that one hardware feature after deterministic MRT blend readback
passed on the Pi. vkQuake explicitly enables it and refuses a driver without
it before creating its pipeline set. The test checks additive/revealage blend,
swapped attachment states and distinct write masks over 32,768 pixels. The
desktop run also passes Khronos validation, and a valid identical-blend
negative control is rejected by the pixel checker. Native validation layers
and full Vulkan conformance are not claimed. See `reports/vulkan-blend-pi.json`.
Public release remains gated on correctness and performance work.

Engine v16 uses the OS's bounded 32-job FIFO. Mesa submits CL/CSD jobs ahead,
waits before CPU indirect-argument reads and at Vulkan batch completion, and
keeps command buffers/BOs retained through that wait. Buffer frees still drain
the queue. GPU execution remains serial; no cross-engine overlap is claimed.
`VQBATCH` records inclusive batch wait time separately from individual-job
diagnostics. Historical `VQTRANSFER` timings must not be compared as per-job
costs with these batch waits. Host checks include `python tools/check_native_submit.py`
after building the current native Mesa profile.

The Pi passes all 32,768 MRT pixels and 17 compute cases/32 dispatches with
this path; Quake reaches the full 32-job queue and exits cleanly. Its sampled
1080p rate remains about 12 fps with no power flags, so this establishes safe
batching without a demonstrated FPS gain. See `reports/vulkan-queue-pi.json`.

Engine v17 uses PTH1 minor-5 cooperative GPU fence waits when available, with
minor-4 prefix discovery and polling fallback on older kernels. The OS routes
V3D completion IRQs to chore core 0 and retains cache/deadline polling as a
backstop. `VQEVENT` counts event-wait calls; it is not a GPU timestamp.
Readback and lifecycle tests pass with this path. The same engine's B/A/B
comparison reports steady 120-frame averages of 14.14 / 12.00 / 14.10 fps at
1080p with OIT enabled, about 18% improvement in this stationary scene. No
whole-game or 30 fps claim is made. See `reports/vulkan-irq-pi.json`.

Missing queued GPU dependencies, completion IRQ wakeups and asynchronous
presentation remain larger architectural gaps. TFU is unserved, but enabling
it alone would not accelerate scaled warp mip blits: this pinned V3DV TFU path
rejects scaling. Do not attribute the whole graphics wait to texture transfers
or assume the CPU mapping's cache mode disables the GPU's texture cache.

Read-only OS GPU diagnostics are available through `pinctl perf --json` with
the telemetry kernel/SDK pins in the superproject. Once gameplay is visible:

```sh
python tools/collect_v3d_stages.py --front org.pinstant.engine.vkquake --out reports/local-stages.json
```

The recorded 13.24-second window in `reports/v3d-stages-pi.json` observes about
45% render, 32% compute, 21% idle, 1.4% bin and less than 1% cache cleaning.
All samples report 500 MHz, AXI max-length 15 and zero throttle/MMU fault bits.
These intervals include completion-observation latency; they are not hardware
timestamps and cannot be added to application wait totals. No clock/AXI
changes or performance gain are claimed. The final formatter's recovered
gameplay collection and normal exit completed; original settings were restored
and verified. However, that recovered run has active undervoltage/throttling
flags (`0x50005`) and user-observed Quake/dashboard flashing. Logs show firmware
HVS list takeovers. See `reports/v3d-stages-recovery-pi.json`: the 8–10 fps
sample is diagnostic evidence, not an unrestricted performance baseline or a
clean visual pass. The collector now flags active limiting separately from
historical power flags. Power and display stability need resolving before
further performance comparisons.

The replacement-PSU retest is recorded in
`reports/v3d-stages-replacement-psu-pi.json`. Active undervoltage/throttling
appeared in 3 of 10 readings, and most gameplay readings remained around
8–9 fps. The new supply did not establish an unrestricted performance
baseline. Its rating/cable details and live TV stability are not yet confirmed.

The later power-clear run (`reports/v3d-stages-power-clear-pi.json`) keeps all
power flags at zero through six startup readings and a 58.3-second gameplay
window. Twelve readings span 11.8–12.1 fps (median 11.9), compared with the
previous median 8.5. No firmware display displacement was logged this boot.
Live TV stability still needs user confirmation; this is not a timedemo or
achievement of the 30 fps target. No software changed between these runs.

## Shared engine/store contract

Both this engine (`org.pinstant.engine.vkquake`) and SDK glQuake
(`org.pinstant.engine.glquake`) provide `quake-pak`, runtime API 1. The first
game content entry is `id1/pak0.pak`; the canonical `id1/` layout is required.
Kernel game/save roots belong to the selected game. Renderer configuration
names differ. Cross-engine saves need acceptance before claiming compatibility.

The requested public migration keeps one Quake shareware game and allows either
engine. Engines contain code and no game PAK; the installed game contains data
and no executables. Public installation needs an original-archive download and
recipient-side extraction, or separate permission for PAK-only redistribution:
the original shareware license permits redistribution as a whole. Its terms:
https://github.com/id-Software/Quake/blob/master/WinQuake/data/SLICNSE.TXT

Corresponding engine/SDK source and notices must be available for GPL
distribution. Private package media is temporary probe artwork. No store
publication has been performed by these tools.
