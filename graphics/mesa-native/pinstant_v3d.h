/* SPDX-License-Identifier: MIT */
#ifndef PINSTANT_V3D_H
#define PINSTANT_V3D_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct pin_abi;
struct pin_threads_api;
struct pin_v3d_submit_cl;
struct pin_v3d_submit_tfu;
struct pin_v3d_submit_csd;
struct pin_display_info;
struct pin_plane;
/* Initialize once before starting Mesa threads. No Linux descriptor is used. */
int pinstant_v3d_init(const struct pin_abi *api);
int pinstant_v3d_init_threaded(const struct pin_abi *, const struct pin_threads_api *);
int pinstant_v3d_ioctl(unsigned long request, void *arg);
void *pinstant_v3d_map(uint32_t handle, uint32_t size);
/* Native submission returns a real positive SDK fence or negative PIN_E_*.
 * DRM syncobj/extension fields must already have been resolved by the queue. */
int64_t pinstant_v3d_submit_cl(const struct pin_v3d_submit_cl *);
/* Diagnostic classification supplied by Mesa; never alters GPU admission. */
int64_t pinstant_v3d_submit_cl_tagged(const struct pin_v3d_submit_cl *, int transfer);
int64_t pinstant_v3d_submit_tfu(const struct pin_v3d_submit_tfu *);
int64_t pinstant_v3d_submit_csd(const struct pin_v3d_submit_csd *);
int pinstant_v3d_wait(int64_t fence, uint64_t timeout_us);
/* Wait on the final fence of an ordered batch; time includes preceding jobs. */
int pinstant_v3d_wait_batch(int64_t fence, uint64_t timeout_us);
/* Private diagnostic counter: successful worker-side hardware completion waits. */
uint64_t pinstant_v3d_completed_jobs(void);
/* Cumulative wall time, including waits. Categories can overlap across cores. */
struct pinstant_v3d_profile {
   uint64_t csd_main_us, csd_main_calls, cl_worker_us, wait_worker_us, other_main_us;
   uint64_t csd_wait_us, csd_wait_calls, cl_wait_us, cl_wait_calls;
   uint64_t cl_transfer_wait_us, cl_transfer_wait_calls;
   uint64_t batch_wait_us, batch_wait_calls;
   uint64_t event_wait_calls;
   uint64_t csd_worker_us, csd_worker_calls;
};
void pinstant_v3d_profile_read(struct pinstant_v3d_profile *);
/* Experimental latency tuning, 50..1000 us; wait_word remains cooperative. */
int pinstant_v3d_set_poll_interval(uint32_t us);
int pinstant_v3d_ready(void);
int pinstant_v3d_bin_overlap(void);
uint64_t pinstant_v3d_heap_size(void);
const struct pin_threads_api *pinstant_v3d_threads(void);
int pinstant_v3d_display_info(struct pin_display_info *);
int pinstant_v3d_display_commit(const struct pin_plane *);
int pinstant_v3d_display_commit_flags(const struct pin_plane *,uint32_t flags);
#ifdef __cplusplus
}
#endif
#endif
