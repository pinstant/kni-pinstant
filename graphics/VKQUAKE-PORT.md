# vkQuake native platform audit

Upstream is pinned as an unmodified submodule at
`c7ed7272dd230175383b8870f9a6ef856febd903` (vkQuake 1.37). Its renderer retains
a Vulkan 1.0 path, despite the desktop build's newer header requirement. The
SDK's Vulkan headers satisfy that build-time header requirement.

`tools/audit_vkquake.py` inventories the source and compiles/validates 27
baseline shader candidates as Vulkan 1.0 SPIR-V. This is shader compilation
coverage, not full renderer compatibility. Its raw SDL/Vulkan symbol lists
also contain conditional SDL2/SDL3 and optional-feature code.

## Renderer integration

`games/vkquake-platform` executes the upstream water shader unchanged, using
original test data. It covers texture upload/sampling, storage-image compute,
readback, a GPU blit to linear presentation memory, and the native swapchain
color/depth/stencil and screenshot paths. See its README and the generated
host/native-contract/hardware reports for the tested scope.

The audit found two SDK driver issues:

- vkQuake requests transfer-source swapchain usage for screenshots. Native WSI
  now advertises and accepts COLOR_ATTACHMENT and TRANSFER_SRC, separately or
  together. Unsupported TRANSFER_DST remains rejected.
- vkQuake enables GPU timestamp profiling from the device limits. Native
  queues have no timestamp execution provider, so `timestampComputeAndGraphics`
  is now false, consistent with queue `timestampValidBits = 0`. It must not
  fall through into an unsupported CPU timestamp job.

Direct and indirect compute already have separate hardware acceptance. Other
CPU query jobs, external synchronization and Vulkan conformance remain outside
the experimental profile. Anisotropy, non-solid fill, multisample shading,
ray queries, subgroup extensions and float16 are optional paths to leave off
unless the native provider advertises and tests them.

## Engine platform boundary

| Area | Native implementation work |
| --- | --- |
| SDL window | One fullscreen Pinstant surface; route window size/focus and swapchain recreation through main. |
| Input | Translate SDK keyboard, pointer and controller events into vkQuake key/motion state. |
| Audio | SDK PCM output from the game loop; no desktop SDL audio callback thread. |
| Files | SDK game/save namespaces, directory enumeration and error mapping; marshal worker filesystem work to main. |
| Allocation | `USE_CRT_MALLOC`; replace pthread stack-size introspection with explicit SDK stack bounds. |
| Task pool | Bound engine tasks to one worker alongside Mesa's queue worker; arrange loading before starting extra engine workers, then cooperate and join at exit. |
| Desktop services | Replace/disable Steam detection, curl add-on downloads, dialogs and extra codecs in the first native build. |
| Lifecycle | Return cleanly to the dashboard; retain `suspend: none` until a real serializer exists. |
| Assets | Use locally authorized data for private tests; no commercial Quake data in this source or diagnostic package. |

`ports/vkquake` now implements these boundaries and links a native engine.
The upstream task pool starts before VID_Init, so the adaptation budgets one
engine task worker explicitly and defers worker start until host initialization.
SDL reports the OS's actual application CPU count. Save/parser threads and
loading jobs use multiplexed PTH1 contexts alongside the task and Mesa workers;
logical context count is distinct from the three application cores.

All 80 upstream shader jobs compile and validate, and the full engine passes
the SDK ELF check. Host adapter tests cover TLS, file dispatch, SDL waits/input
and audio accounting. Initial Pi runs initialize the renderer, but complete
pipeline setup still hits a Mesa worker assertion after disabling the default
four-sample MSAA to fit graphics memory. The diagnostic now logs the assertion
reason before the OS emergency path. These are bring-up results, not gameplay
acceptance. See `ports/vkquake/README.md` and the engine-specific reports.

Both vkQuake and SDK glQuake are being packaged as `quake-pak` runtime engines.
The public Quake game migration remains pending. The private data-only fixture
has no executables; a public install path must account for the original
shareware license's distribution-as-a-whole terms, using original-archive
download and recipient-side extraction unless separate permission applies.

First complete-engine acceptance must include boot to menu, loading a level,
movement/fire, sound, saves/config, Home/resume, quit, and repeated GPU/worker
teardown. The shader diagnostic does not satisfy those gameplay gates.
