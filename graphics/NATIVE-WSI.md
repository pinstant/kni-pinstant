# Native fullscreen Vulkan presentation

`pin_vk_create_surface` supplies the platform surface; ordinary
VK_KHR_surface queries and VK_KHR_swapchain commands handle presentation.
Enable the surface instance extension and swapchain device extension.
The current profile exposes one fullscreen surface, FIFO (default) and, where
the OS supports it, MAILBOX, two or three BGRA8 UNORM/SRGB images, identity transform, opaque composition and color-attachment
or transfer-source usage (including both together for vkQuake screenshots).
A logical extent is scaled by HVS to the physical display.

The SDK driver owns the swapchain's images and allocations. Logical Vulkan
images are OPTIMAL, with Mesa's private WSI scanout flag selecting V3DV raster
backing compatible with PRESENT_SRC_KHR. Applications must not request LINEAR
swapchain images. Present waits for and consumes all render-finished binary
semaphores before calling the OS display service. The prior front allocation
becomes available only after the new display latch returns. This prevents
rendering over a displayed buffer. Destruction detaches a displayed chain
before freeing its buffers; destroying an old chain does not detach its successor.

## Present modes

FIFO is always offered, is listed first and paces the application to the
display: each present waits for its vblank.

MAILBOX is offered when the OS reports queued commits
(`pin_display_info.commit_flags` has `PIN_COMMIT_NOWAIT` and
`PIN_COMMIT_POLL`) and the presenter thread exists. Present returns without
waiting for a vblank. At each vblank the newest image whose rendering has
finished goes on screen whole; if the newest is still rendering, the one
presented before it is used. Older images nobody started to display are
dropped. Nothing tears, so IMMEDIATE is not offered: the HVS latches a whole
display list at a vblank and cannot switch mid-frame. A MAILBOX chain holds
five images whatever `minImageCount` asked for (on screen, held by the OS for
the next vblank, two waiting, one being rendered); read the count back with
`vkGetSwapchainImagesKHR`. The image on screen and the one the OS holds are
never handed back by acquire until the OS reports the latch.

Acquire signals its fence/semaphore only after reserving an available image.
Zero timeout returns NOT_READY, a finite expired timeout returns TIMEOUT,
and errors leave outputs and synchronization unsignaled. Resizing increments
the surface generation and makes its chains OUT_OF_DATE. Creating a replacement
retires oldSwapchain even if allocation subsequently fails. Wait semaphores
are consumed before present reports an out-of-date surface.

Surface, acquire and present platform operations run on the main context.
Asynchronous queue work uses PTH4 workers and real OS GPU fences. Other Vulkan
WSI extensions, multi-window presentation, timeline semaphores, external memory
and synchronization, timestamp/query CPU jobs and hardware TFU execution are
outside this profile. Direct and indirect CSD have separate hardware acceptance.
Native providers without TFU automatically select Mesa's existing TLB/blit
transfer paths. Ordinary sampled textures and mip-chain uploads therefore
work through graphics command lists; this does not enable the hardware TFU.
The driver remains an incomplete experimental implementation.

## Verification

`python tools/check_mesa_queue.py --wsi` links actual native Mesa objects.
Its fake display service withholds the latch and proves that the front image
cannot be acquired early. It covers 20 semaphore-gated presents, fence/timeout
semantics, resize, retired chains, twelve allocation-failure positions and
complete allocation cleanup. For MAILBOX it covers mode enumeration, refusal
on an OS without queued commits, 42 presents across 4 vblanks with no vblank
wait, the newest finished image winning, retention of the front and queued
images, an unfinished image withheld while the one before it is shown, and
destruction with a queued image. `tools/check_mesa_queue.py` separately gates
200 CL jobs behind retained binary semaphore payloads.

`tools/check_mines_vulkan.py` exercises a real host GPU and the port's Vulkan
pipeline with zero validation errors, readback and input-driven win/loss tests.
Its headless WSI fixture uses GENERAL images, so native PRESENT layout,
HVS scanout, launch and cleanup require the separate Pi acceptance report.
See the [game source](../games/arfminesweeper/README.md).
