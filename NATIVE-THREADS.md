# Native application threading

Threading is a normal capability of the OS branch's SMP stage-2 builds
(USE_SMP>=2), without a separate USE_APP_THREADS=1 switch. Games choose when to
create contexts; existing games do not acquire worker threads automatically.
SMP=0 builds still lack the core-management prerequisite. The diagnostic boot
hook remains explicitly test-only. The OS changes are in:
<forgejo>/madninjaskillz/pinstant-console/pulls/1

The provider now schedules up to 16 cooperative worker contexts over two spare
application cores, alongside the main context. Word waits block logical contexts
until a wake, timeout or lifecycle notification. Idle schedulers sleep using the
EL2 event stream. Each context retains its own stack, explicit TLS pointer and
FPCR/FPSR. Core jobs are claimed atomically with acquire/release semantics.

The SDK adds a raw monotonic clock in PTH1 minor 1 and worker-safe mutex/condition
helpers in pin_thread_sync.h, without libc, global errno or ordinary ABI calls.
The complete minor-0 table remains a prefix; the ordinary v1 table is unchanged.
SDK and OS extension headers match. C++ header/layout checks and the SDK ABI
snapshot check pass. SDK synchronization tests use eight real host threads,
40,000 protected increments, 10,000 condition deliveries, timeout/relock and
notification-sequence saturation. ASan/UBSan pass.

Build the private diagnostic:

```
python tools/build_thread_probe.py
```

It creates build/thread-probe/game.elf and
dist/org.pinstant.native-thread-probe-4.tar.zst. The bare C program links the real
SDK allocator and pinthread provider; it makes no ordinary worker-side ABI calls.
Eight contexts share two native worker
cores, each with its own aligned heap stack and TLS pointer. It checks real core
placement, stack addresses, FPCR/FPSR, native deadline wakes, atomic and
mutex-protected work, condition wait/broadcast, joins and live-waiter teardown.
It is a private fixture, not a store publication.
Version 4 additionally tests the native Mesa CPU vk_sync backend; see
graphics/NATIVE-SYNC.md and reports/native-vulkan-sync.json.

Build the matching test kernel in S:/pinstant/console-native-threads:

```
OBJCOPY_TOOL=aarch64-linux-gnu-objcopy USE_SMP=2 QUAKE=0 \
  EXTRA_CFLAGS=-DAPP_THREADS_PROBE_BOOT=1 OUT=build-threads ./build.sh
```

Normal LLVM installations may omit OBJCOPY_TOOL. The local WSL build is under
~/.cache/pinstant-threads-libc. QUAKE=0 is a recovery-screen test
candidate, not the normal firmware. The boot hook runs the installed fixture
once after the card mounts. No threading enable flag is passed to this build.

The production common lifecycle fixture passes with all 16 contexts, exhaustion,
TLS, joins/timeouts/stale handles, stack lifetime/overlap, explicit exit,
cancellation, 10,000 wait/wake races and 1,000 pause/resume cycles. Existing
watcher/lifecycle/SMP regressions pass. The three injected SMP violations are
intentional. Local WSL ThreadSanitizer cannot start; no TSan pass is claimed.
The local CI browser needs a sign-in, so no remote CI pass is claimed either.

The prior two-context bootstrap passed on the Pi and the then-current normal
current/fallback kernels were restored and byte-for-byte verified. That history
is preserved in reports/native-threads.json. The new scheduler has a separate
record at reports/native-thread-scheduler.json. It passed on the Pi with eight
contexts over two worker cores: stack/TLS isolation, FPCR/FPSR, deadline wakes,
80,000 atomic increments, 80,000 mutex-protected increments, condition waits,
joins and teardown with a live waiter. The candidate was built without the old
threading enable flag. Both normal kernel slots were restored and compared byte
for byte against the saved baseline; the normal dashboard is back.

The recovery-screen test kernel intentionally lacks the normal dashboard's full
1224-byte ABI prefix. Its temporary dashboard warning does not indicate a failed
thread probe. The bare probe requests a smaller ordinary v1 prefix plus PTH1.
Restoring the normal kernel resolves that warning.

After hardware proof, additional integration guards make thread publication
atomic relative to the watcher and restrict main-context access to a running,
visible game. Emergency resets are latched so concurrent normal feeds cannot
undo them. Their production bodies pass host ASan/UBSan tests, including 20,000
competing core claims and reset/feed race injection. These post-proof guards
are recorded separately from the exact hardware-tested source revision.

For each hardware slot: acquire the console lock, save the current kernel and
metadata, install the fixture, test through fallback boot, collect logs, restore
the saved normal build and verify it byte for byte. Replace an experimental
fallback image with the saved normal build before release. Refresh the baseline
if another session changed it. The user's test-and-restore permission persists.

## Thread-aware allocation and errno

PTH1 minor 2 appends a context cache index without changing the ordinary ABI.
Link the SDK's pinthread library and call pin_thread_libc_init on main before
creating workers. This enables per-context errno, keyed by slot and generation,
without taking over the application's explicit TLS pointer. Reused contexts
start with errno zero. Old objects referencing the legacy errno data symbol
must be rebuilt to use the accessor.

The SDK serializes heap metadata, using native word waits after initialization.
malloc/free/calloc/realloc, aligned_alloc and posix_memalign are supported.
Overflow and allocation failure preserve the appropriate error/data contracts.
Heap initialization remains a startup operation before workers or live objects.
See pinstant-sdk/docs/thread-libc.md for the integration contract.

ASan/UBSan host validation uses the actual SDK sources for 128,000 allocation
cycles, including 32,000 before hooks are installed. It checks reuse, alignment,
errno isolation, coalescing, overflow and failed-realloc data preservation.
The existing single-threaded libc tests and managed bootstrap package check pass.

The v3 diagnostic passed on the Pi with eight contexts over two worker cores,
16,000 atomic and mutex-protected increments, real SDK allocation and errno,
generation reuse, an empty heap after joins, and live-waiter teardown. It also
rechecks stack/TLS isolation, floating-point state and deadlines. This run covers
the previously host-only publication/foreground/reset guards. Evidence and
exact source/artifact identities are in reports/native-thread-libc.json.

Remaining limits: scheduling is cooperative; create/join are main-context only;
compiler TLS and ordinary GPU/ABI calls are not worker-safe. Only allocation and
errno are covered; stdio, shared file handles, rand and strtok are not covered.
Snapshots are refused for thread sessions. A fault or missed cooperative
checkpoint still triggers emergency reset. These must be addressed for a full
.NET/Mesa PAL, independently of making the capability normally available.
