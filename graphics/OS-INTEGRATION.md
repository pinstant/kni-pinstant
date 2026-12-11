# OS-backed Vulkan and the first screensaver client

The firmware branch integrates the normal system with PTH1 minor 6.
Workers are available by default with SMP; visible games, the shell and
screensavers/modal apps may initialize the provider. GPU buffer handles,
top-level command ranges, completion fences, display planes and teardown remain
OS-owned. Command validation does not provide hardware address-space isolation
or validate every embedded CL packet. GPU submission uses a bounded copied-job
FIFO with IRQ progress and cooperative fence waits. Independent BIN may overlap
RENDER; CSD, rendering and cache completion otherwise retain FIFO ordering.
Both CL and CSD support direct worker admission. The dashboard renderer remains pgl.

The optional SDK `pinvulkan` library packages pinned Mesa V3DV, shader compilation,
the native pthread/libc adapters, and startup before constructors. Applications
resolve entrypoints with `vkGetInstanceProcAddr`. `pin_vk_present` waits for the
actual Vulkan fence and displays a linear BGRA allocation through the OS HVS
API. It verifies that memory belongs to the device and checks the OS BO/range.

`apps/screensavers/pipes-vulkan` reuses the original Pipes geometry, lighting and
animation. Its renderer uses two GPU color targets, a depth image, a mapped
vertex buffer and a real completion fence. It presents GPU memory directly;
there is no per-frame CPU readback, color conversion or artificial completion.
The existing `org.pinstant.saver.pipes` pgl client remains available; the preview
uses its own `org.pinstant.saver.pipes-vulkan` ID.

## Build

```
python tools/build_v3dv.py --arch aarch64 --profile pinstant-native
python tools/link_native_mesa.py --library
python tools/build_pipes_vulkan.py
python tools/check_pipes_vulkan.py
python pinstant-sdk/tests/host/test_vulkan_platform.py
```

The Mesa source pin, patches, header hashes and generated archive hash are in
`reports/native-vulkan-sdk.json`. Regular `pin build` and `pin package` build the
client after the optional archive is installed. SDK packaging includes the
Mesa/Khronos notices automatically. Final executables undergo the normal static
PIE/import/relocation checks.

## Acceptance and limits

Local tests cover the actual SDK presentation adapter, OS ownership checks,
worker lifecycle/dispatch, visible versus hidden caller eligibility, screensaver
wake logic, and 180 host-rendered frames with zero validation errors. Host tests
use conventional optimal targets. A host linear-target attempt lost its device;
the native linear HVS path is covered separately by real Pi acceptance.

The Pi passed two 1080p idle/render/wake/teardown cycles with the normal
dashboard installed. Each run rendered at least 120 frames, including real
dashboard background slices. All 16 per-run GPU buffers were reclaimed; pool
use returned to 110,232 KiB after both exits. Every frame used a binary
semaphore producer/consumer chain. Real GPU completion occurred while main
spun without any pump/yield/wait (152,286 and 138,497 CPU iterations). Wake
restored the dashboard frame
in approximately 16.6 ms. The Vulkan-enabled normal firmware was retained with
the saved normal firmware as fallback, and the original screensaver setting
was restored. See [the native report](../reports/pipes-vulkan-native.json) and
[the actual Pi screenshot](../reports/pipes-vulkan-pi.png). The tested OS source
is `pinstant-console` commit `65f927b`; the SDK client is commit `5d58a7e`.

`tools/test_pi_vulkan_os.py` stages only the preview app, saves fresh firmware and
the user's screensaver setting, tests two real idle/render/wake cycles, checks
that GPU pool use returns to the same level after both exits, and restores the
setting. It restores firmware after failure, or retains a tested upgrade with
the saved normal firmware as fallback when `--keep-on-success` is requested.
The console lock and both firmware hashes are verified as part of each test.
After a successful retained upgrade, `python tools/report_pi_vulkan_os.py`
checks the screenshots/background slices and writes the compact tracked report.

The PTH4 synchronization upgrade adds binary semaphores and asynchronous CL
submission with independent OS/worker progress; see NATIVE-SYNC.md. Fullscreen surface/swapchain presentation is implemented; see NATIVE-WSI.md.
Compute dispatch and graphics/compute readback are implemented. Timeline
semaphores and external memory/sync remain unfinished. The thread provider currently permits one foreground worker owner
at a time, so a Vulkan dashboard nesting another Vulkan client needs additional
per-program worker-session scheduling. The dashboard migration is deferred.

The PTH6 extension appends nonblocking worker compute admission, preserving
the PTH5 event-wait and PTH4 graphics prefixes. Older kernels retain main-thread
compute dispatch. Diagnostic counters distinguish time spent in each path;
neither admission latency nor software-observed phase time is a hardware shader
timestamp. See the SDK V3D platform contract for size/capability checks.
