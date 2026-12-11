# Building V3DV and the native SDK helper

These are reproducible build/port-preparation milestones, not a complete Vulkan
implementation for Pinstant. Mesa is pinned at
6be233ccd4e4d24ffa8db6530c67729d2027a21c in vendor/mesa.

## Linux/WSL prerequisites

The development host uses its existing Ubuntu 22.04 WSL installation, GCC 11.4
and the GNU AArch64 cross compiler. Build-only dependencies installed there:

```
sudo apt-get install pkg-config bison flex libdrm-dev glslang-tools libexpat1-dev zlib1g-dev clang lld g++-aarch64-linux-gnu python3-venv python3-pip python3-mako python3-yaml python3-packaging
```

The scripts do not install or replace a system graphics driver. They do not
modify Windows graphics components, the Pi firmware or its installed packages.
The Linux reference uses system libdrm; the ARM64 reference builds libdrm 2.4.133
from Mesa's pinned/hash-checked wrap because there is no installed ARM64 libdrm.

From the Windows project directory (or Linux directly):

```
python tools/setup_mesa.py
python tools/build_v3dv.py --arch x86_64
python tools/build_v3dv.py --arch aarch64
python tools/inspect_v3dv.py
python tools/build_v3dv.py --arch aarch64 --profile pinstant-prep
python tools/inspect_v3dv.py --profile pinstant-prep
```

Meson 1.10.1 and Ninja 1.13.0 are installed in the user's project-specific Linux
cache environment. Builds use four jobs by default (`--jobs N`). The source is
archived from the exact clean Git submodule into a Linux-native build cache to
avoid cross-filesystem metadata overhead. Logs/results stay under build/ in this
project. No generated libraries are installed globally.

The reference target uses no Gallium, desktop GL, GLES, X11 or Wayland. The ARM64
target also disables optional compression, XML config and disk shader cache to
reduce unrelated dependencies. A Linux display path still exists by default in
upstream Mesa despite platforms being empty.

The pinstant-prep profile applies the tracked patch under graphics/mesa-patches
to a separate source copy and disables that Linux display path. Its cache key
contains the patch hash. Upstream vendor/mesa remains clean. It still uses a
Linux toolchain and runtime: this profile is NOT the freestanding SDK build.

## Native SDK helper

The pinned SDK feature branch provides the experimental pinv3d library. It is
not a Vulkan driver. To run its portable host ABI contract and compile the same
source with the SDK's freestanding Cortex-A72/AArch64 headers:

```
python tools/check_platform.py
python tools/check.py --package
```

The diagnostic package links pinv3d and queries its capability gate. Run it on
the Pi only after acquiring the console lock. No helper hardware execution has
been claimed yet. The SDK changes are in:
<forgejo>/madninjaskillz/pinstant-sdk/pulls/1

## Interpreting results

The ARM64 reference and preparation driver are shared Linux ELFs with libc,
libdrm and other dynamic dependencies. The Pinstant loader must reject them.
Do not copy these .so files into a game or report them as a native driver.

reports/v3dv-build.json records the reference imports/relocations; the prep
equivalent is reports/v3dv-prep-build.json. The latter eliminates 36 imports,
but 117 remaining imports are absent from the currently linked SDK libraries.
That is a build inventory, not 117 mandatory new OS syscalls: many should be
removed or adapted through a native platform backend or static linking.

## Native buffer transport milestone

```
python tools/check_mesa_transport.py
python tools/check_mesa_sync.py
python tools/build_v3dv.py --arch aarch64 --profile pinstant-native
python tools/inspect_v3dv.py --profile pinstant-native
```

This experimental profile applies the eight tracked patches and copies the tracked
graphics/mesa-native transport plus the pinned SDK helper/headers into an isolated
Mesa source cache. Its key includes patches and overlay contents. It wires
v3d_ioctl device queries, BO allocation/release/address/waits, and v3dv_bo CPU
mapping directly to the SDK ABI. It does not open a Linux device for those paths.
Mapping views belong to the BO: Mesa unmapping clears its view; SDK BO release
ends the mapping lifetime. Cached grants are rejected because the existing Mesa
memory type promises host coherence. Nanosecond waits round up to microseconds;
the infinite sentinel remains infinite. Native errors become Linux-style errno
only at the Mesa boundary.

Initialize `pinstant_v3d_init_threaded(api, threads)` on main before Mesa
constructors. PTH1 minor 4 supplies independent worker CL admission/polling; other GPU
services still use explicit main dispatch. The standalone
transport tests use actual pinned Mesa DRM structures and an ABI mock; separate
Pi evidence verifies real execution. Generic DRM submit ioctls remain rejected:
the native queue explicitly resolves dependencies, submits supported jobs, waits
for the actual SDK GPU fence and signals the retained CPU payload afterward.
Linux perfmon, DRM multisync and CPU-queue capabilities remain masked out.

`tools/link_native_mesa.py --triangle` replaces POSIX/thread/runtime dependencies
with native adapters and links a checked static SDK PIE. Core weak dispatch
definitions are explicitly audited. `tools/package_native_mesa.py --version 12`
creates the private diagnostic; it is not a store release.

`tools/link_native_mesa.py --library` installs the optional `pinvulkan` SDK
archive and pinned Vulkan headers. `tools/build_pipes_vulkan.py` then builds the
side-by-side Pipes preview through ordinary SDK tooling. See OS-INTEGRATION.md
for OS ownership, direct scanout, lifecycle acceptance and remaining limits.

### Shipping the library in the public SDK (preview)

The public SDK carries this library as a preview in `prebuilt/pinvulkan/`
(compressed archive plus `provenance.json`). After `--library`:

```sh
python tools/export_sdk_vulkan.py --sdk <public SDK checkout> --version <new preview version>
python tools/export_sdk_vulkan.py --sdk <public SDK checkout> --check
```

The export first proves that `reports/native-vulkan-sdk.json` still describes
what is on disk: the archive's SHA-256, every adapter source, the Mesa
patch/overlay fingerprint and the `vendor/mesa` commit. It then writes the
compressed archive and its provenance, and makes the SDK's Khronos headers,
Mesa notices, `pin_vulkan.h` and `runtime/libpinvulkan/platform.c` equal to
the ones the library was built from. `--check` changes nothing and exits 1 on
any difference. `link_native_mesa.py --library` is reproducible: an unchanged
rebuild gives the same archive bytes (checked 2026-12-09). Give every
exported library a new version; the public SDK's own test is
`tests/tools/test_vulkan_prebuilt.py`.

The public SDK is `1.0.0-rc16` (the rc that carries the Vulkan preview), and
since 2026-12-09 the `pinstant-sdk` copy in this repository is too: public
`main` was merged into `vulkan-native-gpu-event-wait` (no manual resolution;
the tree equals public `main`). Its `include/pinstant/*.h` files are inputs
of the Mesa build fingerprint, so that merge made the cached Mesa objects
stale and both `pinstant-native` builds (aarch64 and x86_64) were rebuilt.
Compared object by object with the previous build, 519 of 520 Mesa objects
and all four adapter objects have identical code, data and relocations. The
one difference is the build-fingerprint string in `v3dv_device.c`
(`create_physical_device`), which the linker also re-sorts among its
neighbours. No instruction changed. That string is hashed into
`pipelineCacheUUID`, so pipeline caches saved by the previous library are
discarded once. Keep the two copies in step from here: merge, never copy
files across, and expect a Mesa rebuild and a new export whenever a header
under `include/pinstant/` changes. Programs built here now name SDK rc16 in
their ELF note.

`build_vkquake_engine.py` and `package_vkquake_engine.py` take `--out` and
`--report` (the package tool also `--package-report`, `--version`,
`--version-name`, `--sdk-min`) so that a test build goes to its own folder
and leaves the measured build, its object cache and its report untouched.

The real Pi now passes discovery, logical-device/pipeline creation, triangle
rendering, GPU-fence completion, pixel readback and HVS presentation. See
NATIVE-RUNTIME.md and NATIVE-SYNC.md. Binary semaphores and asynchronous
CL execution are implemented; timeline semaphores, general CPU query jobs,
TFU/CSD execution and broader WSI features remain gates for general games.
The first native fullscreen swapchain game is documented in NATIVE-WSI.md.

Native source cache keys use the versioned `text-lf-v1` fingerprint: CRLF and
LF text checkouts share a key, while source content and overlay destinations
remain checked. This avoids Windows Git line endings invalidating an otherwise
identical recursive clone. Existing build results without a scheme retain strict
`raw-v1` verification; historical Pi reports keep their original hashes. Run
`python tools/check_native_fingerprint.py` and the existing stale-build provenance
check when changing this path. A fresh clone still builds its optional native
Mesa archive before linking; generated archives are not committed.
