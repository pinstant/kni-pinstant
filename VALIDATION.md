# Validation — 6 December 2026

## Native Vulkan hardware — 7 December 2026

The Pi's native static SDK ELF now creates a Vulkan instance and V3D 4.2
logical device, compiles the triangle SPIR-V pipeline, submits actual GPU work,
waits for the SDK fence, copies and checks the pixels, and presents through HVS.
The readback contains 5,202 triangle pixels, center RGB sum 255 and corner sum
26. Against the NVIDIA host reference, the largest channel difference is 1/255
and the mean is 0.010498/255. This is hardware evidence for the restricted
triangle prototype, not Vulkan conformance or general game compatibility.

The `vulkan-full-dispatch` hardware slot passed and restored both normal firmware
images with byte verification, restored metadata, checked the dashboard and
released the lock. See graphics/NATIVE-RUNTIME.md for reproduction and limits.
Runtime pthread, libc compatibility and DRM wire/transport checks pass with
sanitizers where applicable. The final native link has no undefined imports and
only AArch64 RELATIVE relocations.

## Passed on Windows x64

- Host C -> native C# -> C bootstrap returns 1141 with all four expected stage
  callbacks, zero-initialized array elements and inherited virtual dispatch.
- Full managed contract passes under the installed .NET 10.0.9 runtime and
  NativeAOT .NET 10.0.15: collectible cyclic graph, surviving live roots, typed
  cross-method catch/filter, finally, generics and zero-filled arrays.
- Three-thread contract passes under both host modes: main plus two workers,
  separate ThreadStatic values, live graphs across 16 explicit collections,
  barriers, joins and atomic completion updates. Additional automatic collections
  are runtime-dependent. This is an acceptance baseline, not a soak test.
- ARM64 bootstrap object has precisely five unresolved imports, all supplied by
  the native bootstrap bridge. No TLS, dynamic loader or Linux syscalls required.
- SDK package validates as AArch64 static PIE with only 82 RELATIVE dynamic
  relocations, ABI v1 and SDK 1.0.0-rc12. Diagnostic placeholder media validate.

## Runtime audit

Forgejo CI run 1 also passed both contracts on Linux, including its NativeAOT
host build. This is additional host evidence, not Pi execution.

Full GC and threaded contracts compile to an ARM64 object using the bflat 8.0.2
MIT binary distribution. The stock runtime archive has ARM64 TLSDESC relocations;
the SDK loader currently disallows TLS. The combined native archive inventory has
255 external symbols; this is a conservative whole-archive scan, not a minimal
final-link requirement list. It includes actual pthread synchronization/stack,
memory-protection, signal and loader dependencies. The inspected older runtime
archive is not the selected production runtime or a completed Pinstant port.

Reproduce with tools/check.py and tools/audit.py. A snapshot of the dependency
report is in reports/runtime-audit.json. Reference source pins are Git submodules.

## Vulkan host fixture and source audit

tools/check_vulkan.py passes on the development PC's NVIDIA GeForce RTX 3070 Ti.
Both shaders compile to Vulkan 1.0-compatible SPIR-V and pass spirv-val. The real
Vulkan fixture creates an RGBA8 render target, draws a triangle, transitions it
for transfer, copies to host-visible memory, waits a fence and verifies coverage,
center and background pixels. It covers 5,202 pixels; Khronos validation was
enabled with zero errors. GPU resources are explicitly destroyed. This provides
a reusable acceptance fixture, not V3DV/Pinstant driver validation or conformance.

tools/audit_v3dv.py records the inspected Mesa source files at a pinned mirror
commit, their SHA-256 values, DRM operation tokens and synchronization helpers.
The SDK already declares BO/CL/TFU/CSD/wait/display services, but their runtime
capabilities have not been queried on the Pi by this project. No Vulkan driver,
GL upgrade or firmware change has been installed. See SDK-REQUEST-vulkan.md.

## V3DV build and SDK helper milestone

- Pinned upstream Mesa 27.0.0-devel revision builds V3DV and its shader compiler
  as an x86_64 Linux reference and a cross-compiled AArch64 Linux driver.
- The ARM64 port-preparation profile disables Linux display WSI and links
  successfully. External imports fall from 218 to 182, removing 36. Of the
  remaining imports, 117 are not in the SDK libraries checked by the audit.
  This is not a count of required new OS APIs: adaptation/static linking can
  remove many. Both reference and prep ELFs still have Linux dependencies and
  unsupported dynamic relocations, so they are not Pinstant-loadable.
- The new experimental pinv3d SDK helper passes portable host tests with
  warnings as errors, including ABI truncation/capability checks, range/overflow
  rejection, cache operations, BO waits, unsupported sync rejection, 64-bit
  fences, zero-fence protocol errors, timeout/GPU-hung propagation and display
  forwarding. It independently compiles to a freestanding Cortex-A72 object.
- The diagnostic package links the helper and passes the SDK ELF/package check.
  The current ABI snapshot check passes. The table and struct layouts are
  unchanged; submit-CL cache-flush bit 0 gets a correctly named macro while its
  old misnamed constant keeps the same value. Older draft snapshot warnings are
  pre-existing. The helper is not yet integrated into Mesa's actual driver paths.
- The SDK changes are on kni-v3dv-platform, PR #1. The Pi remained reserved by
  other sessions; no helper/GPU execution, new firmware or new driver deployment
  occurred. See graphics/BUILDING.md for exact build scope and reproduction.
- SDK revision 4e57aa0 passed both push and pull-request CI: tool/manifests tests,
  the native platform contract, ABI checks, all configured project cross-builds
  and golden-binary checks. These are host/build checks, not GPU execution.

## Native thread and buffer follow-up

Scheduled threading follow-up:

- SMP stage-2 builds expose PTH1 without a separate thread-enable flag. The
  cooperative scheduler supports 16 logical worker contexts over two worker
  cores, skips blocked contexts until wake/deadline/lifecycle notification, and
  preserves each context's stack, explicit TLS and FPCR/FPSR.
- Eight contexts passed on the Pi: real core/stack checks, isolated TLS/FP state,
  deadline wakes, 80,000 atomic increments, 80,000 mutex-protected increments,
  condition wait/broadcast, joins, and exit with live-waiter teardown.
- SDK synchronization helpers pass ASan/UBSan with eight host threads, 40,000
  protected increments, 10,000 condition deliveries, timeout/relock and sequence
  saturation. C++ headers/layout and the ordinary ABI snapshot check pass.
- The OS host fixture passes with all 16 contexts and slot exhaustion. Existing
  watcher/lifecycle/SMP regressions pass. Post-hardware lifecycle guards add
  production-body tests for 20,000 racing core claims and terminal-reset/feed
  races; their native build is recorded separately from the tested kernel.
- The normal dashboard and saved normal current/fallback kernels were restored;
  both images were verified byte for byte. See reports/native-thread-scheduler.json.
- No instruction-level preemption, compiler TLS, worker-safe ordinary ABI/libc,
  managed GC/EH, or Vulkan driver execution is claimed.

Original worker bootstrap follow-up (6 December 2026):

- The opt-in OS branch implements two real fixed-core worker contexts, owned
  stacks, explicit TLS pointers, joins, word waits/wakes and cooperative
  lifecycle checkpoints. It leaves the default kernel and v1 ABI layout intact.
- Host ASan/UBSan contracts pass, including 10,000 wait/wake handshakes and 1,000
  rapid pause/resume cycles. Existing watcher, lifecycle and SMP regressions pass.
- A private native diagnostic passed on the Pi: main plus two workers, isolated
  explicit TLS, 20,000 atomic increments, join results and exit with a live
  waiter followed by completed teardown. The card-ready boot hook returned 0.
- The normal kernel saved immediately before the successful slot was restored.
  Hardware pause stress, fault reset, snapshot rejection, compiler TLS, GC,
  caught managed exceptions and Mesa worker integration remain unvalidated.
- See NATIVE-THREADS.md and reports/native-threads.json. This is a cooperative
  fixed-core bootstrap, not the production .NET thread PAL.

Native buffer-transport follow-up:

- The tracked native Mesa profile patches the real v3d_ioctl and v3dv_bo paths;
  upstream vendor/mesa remains clean. SDK BOs supply CPU mappings directly and
  keep ownership until BO release. Cached grants are rejected while coherent
  memory is advertised. Submission ioctls remain explicitly unsupported.
- tools/check_mesa_transport.py compiles against the pinned Mesa DRM headers
  and real SDK helper with warnings as errors. ABI mock checks pass for mapping
  lifetime/range, BO address/release, timeout rounding/infinity/poll, GPU faults,
  rejected cached grants, invalid arguments and unsupported capabilities/jobs.
- The ARM64 native-profile driver builds and links. Binary inspection verifies
  Mesa's BO object calls the native ioctl/map symbols and the transport is linked.
  This remains a Linux ELF, not a freestanding game or working Vulkan device.
- The SDK helper host and freestanding ARM64 checks pass again. Hardware remained
  reserved by Codex SNES verification; no GPU command or firmware was deployed.
- Native discovery, queue submission, vk_sync integration, thread/TLS PAL and
  presentation remain. graphics/NATIVE-SYNC.md records the actual Mesa submit
  mode requirements and semaphore/payload/device-loss validation gates.

## Remaining managed runtime gates

Native Vulkan sync follow-up (2026-12-07): a genuine Mesa vk_sync_type using
PTH1 and SDK allocation passes 1,000 asynchronous host payload moves under
ASan/UBSan, freestanding ARM64 compilation and the ARM64 Mesa port build.
The private v4 Pi diagnostic passes 1,000 payload moves without early signaling,
monotonic deadline, device loss and empty-heap cleanup. Queue integration and
GPU execution are not covered. See reports/native-vulkan-sync.json.

Native thread libc follow-up (2026-12-07): the real SDK allocator and per-context
errno provider pass ASan/UBSan across 128,000 host allocation cycles and the
existing single-threaded libc suite. The v3 Pi diagnostic passes with eight
contexts sharing two cores, 16,000 atomic/protected increments, allocation,
alignment, errno isolation and generation reuse, followed by clean teardown.
See reports/native-thread-libc.json for exact identities and restoration evidence.
This does not validate managed GC/EH, compiler TLS or worker-side ordinary ABI.

Other sessions held the console lock (including SMP checks). A one-minute lock
wait expired; no install, game launch or firmware change was attempted. The
bootstrap has not been executed on hardware. Garbage collection, caught
exceptions, managed threading and KNI remain unported on Pinstant. No hardware
performance, audio or lifecycle success is claimed.

The user's authorization includes necessary SDK/OS modifications. The design
targets three application cores with real threads/TLS/safe-point coordination.
SDK native GPU helper code is now added on a feature branch; kernel/managed
runtime/Fissure changes and the collecting runtime remain subsequent phases.
