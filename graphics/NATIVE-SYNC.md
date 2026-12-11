# Native Vulkan synchronization

The native queue now admits binary semaphore operations asynchronously. Mesa's
submission worker owns accepted batches; the OS owns CL admission, hardware
progress, completion and buffer lifetime. This remains an incomplete Vulkan
profile with one serial CL engine and one exposed graphics queue.

## Payload lifetime and ordering

`pinstant_vk_sync.c` implements binary CPU waits/signals, reset, move,
reference-counted payload capture, pending waits and device-loss wakeup. Queue
acceptance retains every signal payload before publishing pending state. A
later binary wait can immediately move the old payload and reset its wrapper;
the earlier producer still signals the retained old payload, never the reused
wrapper. Pending means admitted to the native software queue; it does not mean
the GPU has completed or that a fence may succeed.

The native Mesa queue waits for semaphore dependencies to COMPLETE before
starting dependent GPU jobs. Each CL returns an actual OS fence. The worker
polls that fence and signals its captured semaphore/fence payloads only after
real GPU completion. Empty submissions also honor their dependencies. Cleanup
releases every retained token, including batches left queued after device loss.
Allocation failures before signal admission preserve pending state and refs.

`GPU_WAIT` and `WAIT_PENDING` are provided through this native queue path.
There are no timeline, external-handle or wait-before-signal promises. A binary
wait's matching producer must already have been submitted, as Vulkan requires;
future-value waits need a separate timeline implementation.

## Independent OS progress

PTH1 minor 4 adds worker-safe `gpu_submit_cl` and nonblocking `gpu_poll`.
These are cooperative lifecycle checkpoints bound to the actual worker owner,
not the foreground global `cur`. A GPU resource lock serializes ownership and
fence metadata; a separate short-held engine lock serializes registers and CL
state. Busy admission returns AGAIN, permitting a worker to sleep and retry.
BO allocation and ordinary ABI calls still use explicit main dispatch.

CL admission kicks binning and returns. Core 0 advances the bin/render state
machine between chores, handles tile-list overflow, and observes the real BFC
and RFC counters. Rendering starts after binning completes. Only observed
render completion publishes a successful hardware ticket. Foreground polling
also drives the same locked state machine in blocking compatibility calls.

The ordinary GPU ABI keeps per-program fence numbers and now honors real
nonblocking/time-limited waits. The existing pgl client already waits explicitly
and keeps its renderer. BO release, snapshots and teardown drain GPU work
before memory can be reused. Hard GPU faults currently reboot the SoC before
freeing any GPU-visible memory; in-place GPU reset remains unvalidated.

## Validation

- `python tools/check_mesa_sync.py`: genuine Mesa structs, PTH synchronization
  helpers, real host threads and ASan/UBSan. Covers 1,000 asynchronous payload
  moves plus 1,000 admitted binary reuses, pending/completed separation,
  deadlines, all/any waits, OOM rollback, device loss and zero retained refs.
  The same source also compiles against the freestanding ARM64 SDK headers.
- `python tools/check_mesa_transport.py`: actual DRM layouts and the native
  adapter. PTH4 submit/poll progress without main callbacks, busy retry,
  deadlines and successful-completion accounting are checked against an OS mock.
- OS `test/gpu_submit/run.sh`: actual CL engine with delayed counters,
  bin/render ordering, render-only work, busy admission, counter wrap, timeout,
  faults, quiesce-before-free, and actual ABI bodies with two resource owners.
- OS `test/appthreads_host/run.sh`: a worker completes direct GPU calls while
  main deliberately does not pump, alongside lifecycle/TLS/dispatch regressions.
- `python tools/check_mesa_queue.py`: links the actual native Mesa queue/runtime
  and driver objects with a deterministic BO/fence mock. Holds GPU completion
  while submitting/reusing a binary semaphore and checks that CPU submit returns
  but Vulkan fences do not signal early. It also injects device loss and checks
  CPU wakeup and queued-payload teardown. This is not a GPU pixel test.
- `python tools/check_pipes_vulkan.py`: the real Pipes renderer on the host GPU,
  including a render-to-binary-semaphore-to-empty-consumer/fence chain every
  frame, 180 frames, actual readback and Khronos validation.

The PTH4 Pi acceptance additionally requires a real job to complete while the
Pipes main thread spins using only a raw clock and an atomic diagnostic counter:
no main pump, yield, condition wait, or ordinary SDK call can assist submission.
Two idle/render/background-slice/wake cycles must then return GPU pool use to
the same level and restore the dashboard. Firmware/config/rollback verification
is performed by `tools/test_pi_vulkan_os.py --require-independent-progress`.

Timeline semaphores, Vulkan WSI, general CPU query jobs, TFU/CSD execution and
external synchronization remain unfinished. Hardware CL execution is serial;
asynchronous submission provides CPU/GPU overlap, not multiple GPU queues.

## Pi result

The retained PTH4 upgrade passed on the Pi with SDK client `5d58a7e` and OS
source `65f927b`. Both starts completed real GPU work while main performed a
pure CPU spin (152,286 and 138,497 iterations), then rendered at least 120 frames
using the binary semaphore chain. There were 9 and 5 real dashboard background
slices. All 16 GPU BOs were reclaimed on each wake; pool usage returned to
110,232 KiB after both exits. The pgl dashboard resumed, the original screensaver
setting was restored, and current/fallback firmware were byte-verified before
releasing the console lock. Evidence: `reports/pipes-vulkan-native.json` and
`reports/pipes-vulkan-pi.png`. The previous working Vulkan OS is the fallback.
