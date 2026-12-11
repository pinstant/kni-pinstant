# Dependency-aware V3D scheduling

Status: the first stage implements one independent BIN ahead of RENDER.
The Pi reports nonzero observed overlap and passes graphics/compute readback.
CSD and rendering remain ordered; the broader cross-engine contract below is
future work, not a claim that a full dependency scheduler is implemented.

## Reference behavior

The pinned Mesa V3DV `v3dv_queue.c:gather_in_syncs` uses `job->serialize`
(COMPUTE, GRAPHICS, TRANSFER and CPU bits) to collect earlier queue fences.
`handle_cl_job` applies those waits to binning when `needs_bcl_sync` or a
geometry-stage semaphore requires it; otherwise it can defer them to rendering.
The native batched path now applies upstream pending barrier state across
command buffers and submissions. It sets BIN_INDEPENDENT only when the OS
advertises support and Mesa's needs_bcl_sync is false. All remaining ordering
is retained. Removing that ordering without transmitting the edges is incorrect.

Linux V3D has separate BIN, RENDER, CSD and CACHE_CLEAN schedulers. It deliberately
allows only one hardware job per engine at a time; overlap comes from separate
engines, not filling the hardware FIFO. Rendering depends on its own binning
fence. Cache-clean completion is a separate dependency. References:

- Mesa commit `6be233ccd4e4d24ffa8db6530c67729d2027a21c`,
  `src/broadcom/vulkan/v3dv_queue.c`.
- Linux v6.12,
  [scheduler](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/v3d/v3d_sched.c),
  [cache handling](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/v3d/v3d_gem.c),
  [job dependencies](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/v3d/v3d_gem.c).

## OS boundary

Add a discoverable, versioned submission extension rather than changing the
151-slot v1 table or interpreting existing CL descriptors differently. Legacy
submissions retain full ordering. The new entry copies descriptors and explicit
owner-local input fences before admission and returns one owner-local output
fence. Unknown flags, future/foreign fences, cycles and exhausted capacity must
fail without partially admitting work. Capability advertisement follows working
implementation and readback; it must not be a promise bit.

For CL jobs, dependencies have distinct bin and render scopes. The render stage
also waits for its own bin and previous render lane. CSD preserves its lane order
and explicit CL/CSD dependencies. A writer's output fence is complete only after
its required TMU/L2 cleaning. CPU indirect-argument reads remain completion
barriers until a separately validated worker/kernel indirect path is available.
Vulkan signal payloads stay retained and signal only when every job in their
submission has completed, even if a later independent ticket finishes first.

## Scheduler and ownership

Replace the single `v3d_cl_engine` state with independent lane state, bounded
copied job slots and per-stage completion. Preserve the external completed-prefix
contract initially, with internal per-ticket completion so ready independent work
can progress across holes. Every dependency must remain resolvable after an
already-completed job slot is recycled; generation-tagged tickets cannot alias
new slots. All selected waits, drain and failure paths use the new scheduler.

The first hardware gate is overlapping a later independent BIN with an earlier
RENDER. CSD/RENDER overlap follows explicit dependencies and cache serialization;
it is not enabled by assuming all different job types are independent.

The existing BO-free full-queue drain is conservative but safe and can remain
for the first milestone. If replaced, pin every BO per admitted job and unpin
after all its stages and cache work retire. No BO address or submitted app stack
pointer may outlive ownership validation.

The implemented first stage uses a capability and CL flag without changing the
v1 table or existing descriptor sizes. It considers only the next FIFO job,
retains ordered rendering/cache completion, and never passes CSD. Explicit
cross-engine input fences remain a separate future extension.

Binning overflow memory is a major extra lifetime requirement. The previous
single `async_ovf_used` cursor could reset only because rendering was serial. A new
BIN must not reuse pages still read by an old RENDER. Reserve overflow pages per
CL job, service overflow against the currently running BIN, and recycle pages
after that job's RENDER completes. Resource exhaustion needs bounded backpressure
while the older renderer can release pages, not premature reuse.

Cache cleaning and invalidation share hardware registers. Match Linux's exclusion:
no new invalidation may overwrite an in-progress clean or make its completion
check succeed early. Already-running independent work and queued cache operations
need explicit scheduling rules. Interrupt handling must acknowledge old status
before starting new work, retain newly asserted overflow, and notify sleepers
outside the GPU lock. Fatal errors still quiesce DMA before any memory reuse.

## Telemetry and acceptance

Keep existing software-observed exclusive phase accounting compatible. Add active
lane masks, completed lane counts and observed overlap intervals separately;
inclusive lane utilization must not be presented as an exclusive sum or GPU
hardware timestamps.

Required checks before enabling overlap:

1. Host deterministic and randomized DAG traces: lane ordering, independent
   progress, BIN/RENDER split waits, compute-to-vertex and compute-to-fragment
   dependencies, render-to-compute, cache exclusion, completed-ticket holes,
   wrap/capacity rejection, cancellation and no lost event wakeups.
2. BO/overflow reuse stress with delayed readers and forced overflow exhaustion.
   No job may see another job's recycled page or signal before cache completion.
3. Pi pixel/readback dependencies crossing each lane; indirect producer/consumer,
   command replay, blending, ordinary exit and repeated app relaunch.
4. Telemetry must show nonzero real observed simultaneous lane activity on the Pi,
   alongside unchanged expected readback. A deeper admitted queue is insufficient.
5. Compare the same Quake binary and scene with serial fallback and the new
   capability. Retain the validated OS image, restore preferences/configs, and
   report full-frame timings without promising that overlap alone reaches 30 fps.

The native opaque-frame optimization is independent application work. It can
reduce wasted render passes, but it is not a substitute for this scheduler.
