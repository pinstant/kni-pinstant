# Native Mesa bring-up

The `pinstant-native` profile builds pinned Mesa ARM64 objects in an isolated
cache. `tools/link_native_mesa.py` statically links these objects with the
Pinstant SDK and the adapters in `mesa-native`, without Linux libc, libdrm,
dynamic libraries, ELF TLS, or undefined imports in the resulting game ELF.
The Linux cross compiler supplies public ABI layouts during compilation;
the final executable uses Pinstant services.

Build and package the private triangle diagnostic:

```
python tools/build_v3dv.py --arch aarch64 --profile pinstant-native
python tools/link_native_mesa.py --build-result build/mesa-aarch64-native-result.json --triangle
python tools/package_native_mesa.py --version 12
```

The SDK startup hook initializes thread-aware libc and the pthread adapter
before Mesa constructors. PTH1 minor 4 supplies independent worker CL
admission/polling; BO allocation and other ordinary services use explicit
main-context dispatch. Native binary semaphore/fence payloads are captured at
queue acceptance and completed only after real GPU fences. Core 0 advances
binning/rendering while the application computes. See NATIVE-SYNC.md.

This remains an incomplete experimental profile. Timeline semaphores, compute
queues, external memory/synchronization and Vulkan WSI are not advertised.
Unsupported CPU query/submission jobs fail. This is not a Vulkan conformance
claim or a general game-ready release.

The earliest triangle hardware proof used a private boot diagnostic. A replay
from the recovery remote handler previously reset during device creation;
that particular nested launch path has not been revalidated. The subsequent
Pipes work exercises the actual screensaver slot and normal dashboard lifecycle
outside that handler, including background slices, wake and resource teardown.
See OS-INTEGRATION.md and reports/pipes-vulkan-native.json for that evidence.
Capture builds of the separate triangle diagnostic can still use
APP_THREADS_PROBE_BOOT=2 to run after networking outside the recovery handler.

Local checks include `check_mesa_transport.py`, `check_mesa_runtime.py`,
`check_mesa_compat.py`, `check_mesa_sync.py`, `check_mesa_queue.py`, and the host Vulkan render
acceptance test `check_vulkan.py`. Host rendering does not prove Pi rendering.

`test_pi_native.py` saves a fresh firmware baseline, runs an authorized private
diagnostic, restores normal firmware, verifies current and fallback images,
and releases the console lock. Use direct staging to avoid shared inbox jobs.
Each run writes its evidence to `build/hardware`.

## Actual Pi result (2026-12-07)

The native static PIE created the Vulkan instance and logical device, compiled
the SPIR-V graphics pipeline, submitted the triangle and readback copy, waited
for the actual SDK GPU fence, and presented the result using HVS. The 128x128
readback contains 5,202 covered pixels, center RGB sum 255 and corner sum 26,
matching the host acceptance fixture. This establishes the first native
triangle milestone; the unsupported features listed above remain incomplete.

The network-ready boot diagnostic also rendered with Wi-Fi active. Its remote
HVS display screenshot (`../reports/native-vulkan-display.png`) matches every
readback pixel exactly; it is an actual display capture rather than a mockup.

The static linker must preserve the reference driver's `--whole-archive`
regions: Mesa's common dispatch tables contain weak references that otherwise
silently resolve to zero. Required core dispatch definitions are now audited.
Native C++ objects disable exceptions, and the libc fortify adapters disable
header fortification to prevent recursive wrapper calls.
