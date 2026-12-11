# Native Vulkan compute diagnostic

Private development diagnostic, using original MIT GLSL and ordinary Vulkan 1.0.
It runs the same workload on a host GPU and the native Pinstant Mesa driver.
It is not a store game; its bundled SDK placeholder art only identifies QA launches.

Seven buffer lengths (1, 63, 64, 65, 257, 4097, 65537) exercise partial groups,
shared-memory reduction barriers, storage-buffer atomics, two dependent dispatches,
CL transfer-to-compute ordering, binary semaphore dependencies and host readback.
Both direct and indirect paths run those lengths. The latter reads GPU-written
dispatch arguments, checks 3-D workgroup counts, and replays a recorded command
with changed arguments. Three additional cases check zero in each dimension.
The CPU verifies every transformed word, every group sum, the atomic count and
all trailing guard words. Each invocation releases its Vulkan resources.

Build and validate from the repository root:

```
python tools/check_compute.py
python tools/check_compute_native.py
python tools/build_compute_probe.py
```

The native contract uses actual Mesa and the OS admission checker with fake GPU
completion. It verifies 29 CSD jobs, 65 CL jobs, pending fences and complete BO
teardown, plus allocation failures for private uniforms and shared storage;
it cannot verify computed data. The host test executes the shader with
validation enabled. Hardware acceptance requires `verified=1` in the Pi log.

Pi acceptance passed on the compute-enabled OS: three consecutive launches,
then a 660-frame Courtyard graphics run and a fourth compute launch. These
execute 128 dispatch commands (116 nonempty CSD jobs and 12 zero-sized no-ops),
with exact readback and no BO/file leaks. See the
[indirect hardware report](../../reports/compute-indirect-pi.json).
The earlier [direct hardware report](../../reports/compute-pi.json) also records
full readback hashes of the compute firmware and preserved original fallback.

The Pi executable first checks `PIN_V3D_PARAM_SUPPORTS_CSD`; older firmware exits
without attempting a dispatch. The existing ABI 1 table is sufficient. The OS
serializes graphics and compute on the shared GPU, flushes TMU writes then L2T,
and only signals completion after cache maintenance finishes. Pipeline creation
uses the OS-managed loading worker.

The native queue reads indirect arguments after prior GPU completion/cache
maintenance, then creates a private uniform copy and shared-memory allocation
sized for the actual workgroup count. The recorded command buffer is unchanged;
temporary BOs are retired after the dispatch completes. No new OS ABI is needed.

Timestamp/performance queries, other CPU job types, TFU submission, external
synchronization and Vulkan conformance remain separate work. This diagnostic
does not establish support for a complete game.
