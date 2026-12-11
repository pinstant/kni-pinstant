/* SPDX-License-Identifier: MIT */
#include "pinstant_v3d.h"
#include <pinstant/pin_v3d_platform.h>
#include <pinstant/pin_threads.h>
#include "drm-uapi/v3d_drm.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>

static unsigned char memory[4096];
static struct pin_bo bo;
static uint64_t last_timeout;
static int wait_error, grant_cached, live;
static unsigned overlap_cap;
static unsigned frees;
static unsigned context_index, main_calls, allow_submit;
static int dispatch_error;
static uint32_t index_get(void) { return context_index; }
static int main_call(int64_t (*callback)(void *),void *arg,int64_t *out) {
   assert(context_index == 1);
   if (dispatch_error) return dispatch_error;
   int saved=errno;
   context_index=0; errno=1234;
   *out=callback(arg);
   assert(errno==1234);
   context_index=1; errno=saved; main_calls++;
   return 0;
}
static int param(uint32_t p, uint64_t *v) {
   assert(!context_index);
   if(p==PIN_V3D_PARAM_SUPPORTS_BIN_OVERLAP){*v=overlap_cap;return overlap_cap?0:PIN_E_INVAL;}
   *v = p == PIN_V3D_PARAM_UP ? 1 : 42;
   return 0;
}
static int create(uint64_t size, uint32_t flags, struct pin_bo *out) {
   assert(!context_index);
   assert(flags == 0);
   if (size > sizeof(memory)) return PIN_E_NOMEM;
   bo = (struct pin_bo){.handle=7, .offset=0x1000, .size=4096,
                        .map=memory, .flags=grant_cached ? PIN_BO_CACHED : 0};
   *out = bo;
   live = 1;
   return 0;
}
static int info(uint32_t handle, struct pin_bo *out) {
   assert(!context_index);
   if (handle != 7 || !live) return PIN_E_BADF;
   *out = bo;
   return 0;
}
static int release(uint32_t handle) {
   assert(!context_index);
   if (handle != 7 || !live) return PIN_E_BADF;
   live = 0;
   frees++;
   return 0;
}
static int64_t submit(const struct pin_v3d_submit_cl *s) {
   (void)s;
   assert(allow_submit && !context_index);
   return INT64_C(0x123456789);
}
static int64_t submit_csd(const struct pin_v3d_submit_csd *s) {
   assert(s && !context_index);return INT64_C(0x123456789);
}
static int wait_fence(int64_t fence, uint64_t us) {
   assert(!context_index && fence==INT64_C(0x123456789));
   last_timeout=us;
   return wait_error;
}
static int wait_bo(uint32_t handle, uint64_t us) {
   assert(handle == 7);
   last_timeout = us;
   return wait_error;
}
static uint64_t fake_clock;
static unsigned submit_busy,poll_pending,worker_sleeps;
static uint64_t raw_clock(void) {return fake_clock;}
static int worker_sleep(volatile uint32_t *word,uint32_t value,uint64_t us) {
   assert(context_index==1 && *word==value && us>0 && us<=1000);
   fake_clock+=us;worker_sleeps++;return PIN_E_TIMEDOUT;
}
static int64_t direct_submit(const struct pin_v3d_submit_cl *s) {
   assert(context_index==1);
   if(s->in_sync_bcl)return PIN_E_INVAL;
   if(submit_busy){submit_busy--;return PIN_E_AGAIN;}
   return INT64_C(0x123456789);
}
static int direct_poll(int64_t fence) {
   assert(context_index==1 && fence==INT64_C(0x123456789));
   if(poll_pending){poll_pending--;return PIN_E_TIMEDOUT;}
   return wait_error;
}
static int64_t direct_csd(const struct pin_v3d_submit_csd *s) {
   assert(context_index==1 && s);
   if(s->extensions)return PIN_E_INVAL;
   if(submit_busy){submit_busy--;return PIN_E_AGAIN;}
   return INT64_C(0x123456789);
}
static unsigned event_calls;
static int event_wait(int64_t fence,uint64_t timeout) {
   assert(context_index==1 && fence==INT64_C(0x123456789) && timeout==123);
   event_calls++;return wait_error;
}
int main(void) {
   struct drm_v3d_get_param p = {.param=0};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_PARAM, &p) == -1 && errno == ENOTSUP);
   struct pin_abi api = {.abi_major=PIN_ABI_MAJOR, .size=sizeof(api),
      .gpu_get_param=param, .gpu_bo_create=create, .gpu_bo_info=info,
      .gpu_bo_free=release, .gpu_submit_cl=submit, .gpu_wait=wait_fence,
      .gpu_wait_bo=wait_bo,.gpu_submit_csd=submit_csd};
   assert(pinstant_v3d_init(&api) == 0 && !pinstant_v3d_bin_overlap());
   overlap_cap=1;assert(!pinstant_v3d_init(&api) && pinstant_v3d_bin_overlap());
   overlap_cap=0;assert(!pinstant_v3d_init(&api) && !pinstant_v3d_bin_overlap());
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_PARAM, &p) == 0 && p.value == 42);
   p.param = DRM_V3D_PARAM_SUPPORTS_MULTISYNC_EXT;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_PARAM, &p) == 0 && !p.value);
   p.param = DRM_V3D_PARAM_SUPPORTS_CPU_QUEUE;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_PARAM, &p) == 0 && !p.value);
   p.param = DRM_V3D_PARAM_SUPPORTS_TFU_CCOL;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_PARAM, &p) == -1 && errno == EINVAL);
   struct drm_v3d_create_bo c = {.size=4096};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO, &c) == 0);
   assert(c.handle == 7 && c.offset == 0x1000 && live);
   assert(pinstant_v3d_map(7, 4096) == memory);
   assert(pinstant_v3d_map(7, 4097) == NULL && errno == EINVAL);
   struct drm_v3d_get_bo_offset offset = {.handle=7};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_GET_BO_OFFSET, &offset) == 0 && offset.offset == 0x1000);
   struct drm_v3d_wait_bo w = {.handle=7, .timeout_ns=1};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_WAIT_BO, &w) == 0 && last_timeout == 1);
   w.timeout_ns = UINT64_MAX;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_WAIT_BO, &w) == 0 && last_timeout == UINT64_MAX);
   w.timeout_ns = 0;
   wait_error = PIN_E_TIMEDOUT;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_WAIT_BO, &w) == -1 && errno == ETIMEDOUT && last_timeout == 0);
   wait_error = PIN_E_GPU_HUNG;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_WAIT_BO, &w) == -1 && errno == EIO);
   struct drm_v3d_submit_cl s = {0};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_SUBMIT_CL, &s) == -1 && errno == ENOTSUP);
   struct drm_gem_close close = {.handle=7};
   assert(pinstant_v3d_ioctl(DRM_IOCTL_GEM_CLOSE, &close) == 0 && frees == 1 && !live);
   assert(pinstant_v3d_map(7, 1) == NULL && errno == ENOENT);
   grant_cached = 1;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO, &c) == -1 && errno == EIO && frees == 2 && !live);
   c.flags = 1;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO, &c) == -1 && errno == EINVAL);
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO, NULL) == -1 && errno == EINVAL);
   struct pin_threads_api threads = {.abi_major=PIN_THREADS_ABI,.abi_minor=3,
      .size=sizeof(threads),.context_index=index_get,.main_call=main_call};
   assert(pinstant_v3d_init_threaded(&api,&threads)==0);
   context_index=1; errno=77; grant_cached=0; c.flags=0;
   assert(pinstant_v3d_init_threaded(&api,&threads)==-1 && errno==EACCES);
   errno=77;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO,&c)==0 && errno==77);
   assert(pinstant_v3d_map(7,4096)==memory && errno==77);
   assert(!pinstant_v3d_map(7,4097) && errno==EINVAL);
   assert(pinstant_v3d_ioctl(DRM_IOCTL_GEM_CLOSE,&close)==0);
   struct pin_v3d_submit_cl raw={0}; allow_submit=1; wait_error=0;
   int64_t fence=pinstant_v3d_submit_cl(&raw);
   assert(fence==INT64_C(0x123456789));
   assert(pinstant_v3d_wait(fence,123)==0 && last_timeout==123);
   raw.in_sync_bcl=1;
   assert(pinstant_v3d_submit_cl(&raw)==PIN_E_NOSYS);
   assert(main_calls==7);
   dispatch_error=PIN_E_BUSY;
   assert(pinstant_v3d_ioctl(DRM_IOCTL_V3D_CREATE_BO,&c)==-1 && errno==EBUSY);
   assert(pinstant_v3d_submit_cl(&raw)==PIN_E_BUSY);
   dispatch_error=0;context_index=0;
   threads.abi_minor=4;threads.gpu_submit_cl=direct_submit;threads.gpu_poll=direct_poll;
   threads.clock_us=raw_clock;threads.wait_word=worker_sleep;
   assert(pinstant_v3d_init_threaded(&api,&threads)==0);
   context_index=1;raw.in_sync_bcl=0;submit_busy=2;poll_pending=3;
   unsigned before_calls=main_calls;
   uint64_t before_jobs=pinstant_v3d_completed_jobs();
   assert(pinstant_v3d_submit_cl(&raw)==fence && worker_sleeps==2);
   assert(pinstant_v3d_wait(fence,10000)==0 && worker_sleeps==5);
   assert(pinstant_v3d_completed_jobs()==before_jobs+1);
   poll_pending=20;
   assert(pinstant_v3d_wait(fence,123)==PIN_E_TIMEDOUT);
   assert(pinstant_v3d_wait(fence,0)==PIN_E_TIMEDOUT);
   assert(main_calls==before_calls && pinstant_v3d_completed_jobs()==before_jobs+1);
   struct pinstant_v3d_profile measured;
   pinstant_v3d_profile_read(&measured);
   assert(measured.cl_worker_us==2000 && measured.wait_worker_us==3123);
   assert(measured.cl_wait_us==3123 && measured.cl_wait_calls==1 && measured.csd_wait_us==0);
   assert(measured.csd_main_calls==0 && measured.csd_main_us==0);
   assert(pinstant_v3d_set_poll_interval(49)==PIN_E_INVAL);
   assert(pinstant_v3d_set_poll_interval(1001)==PIN_E_INVAL);
   assert(!pinstant_v3d_set_poll_interval(100));
   poll_pending=3;
   uint64_t poll_start=fake_clock;
   assert(!pinstant_v3d_wait(fence,1000) && fake_clock-poll_start==300);
   poll_pending=2;poll_start=fake_clock;
   assert(pinstant_v3d_wait(fence,75)==PIN_E_TIMEDOUT && fake_clock-poll_start==75);
   pinstant_v3d_profile_read(&measured);
   assert(measured.cl_transfer_wait_calls==0 && measured.cl_transfer_wait_us==0);
   assert(pinstant_v3d_submit_cl_tagged(&raw,1)==fence);
   poll_pending=2;assert(!pinstant_v3d_wait(fence,1000));
   pinstant_v3d_profile_read(&measured);
   assert(measured.cl_transfer_wait_calls==1 && measured.cl_transfer_wait_us==200);
   poll_pending=3;assert(!pinstant_v3d_wait_batch(fence,1000));
   pinstant_v3d_profile_read(&measured);
   assert(measured.batch_wait_calls==1 && measured.batch_wait_us==300);
   assert(measured.cl_transfer_wait_calls==1 && measured.cl_transfer_wait_us==200);
   raw.in_sync_bcl=1;assert(pinstant_v3d_submit_cl(&raw)==PIN_E_INVAL);
   context_index=0;threads.abi_minor=5;threads.gpu_wait=event_wait;
   assert(!pinstant_v3d_init_threaded(&api,&threads));context_index=1;
   unsigned before_sleeps=worker_sleeps;before_calls=main_calls;
   assert(!pinstant_v3d_wait_batch(fence,123) && event_calls==1);
   wait_error=PIN_E_TIMEDOUT;assert(pinstant_v3d_wait_batch(fence,123)==PIN_E_TIMEDOUT && event_calls==2);
   assert(worker_sleeps==before_sleeps && main_calls==before_calls);
   pinstant_v3d_profile_read(&measured);assert(measured.event_wait_calls==2);
   context_index=0;threads.size=offsetof(struct pin_threads_api,gpu_wait);
   assert(!pinstant_v3d_init_threaded(&api,&threads));context_index=1;wait_error=0;poll_pending=0;
   assert(!pinstant_v3d_wait_batch(fence,123) && event_calls==2); // short table: do not read appended pointer
   /* New CSD admission never dispatches to main, including queue backpressure. */
   context_index=0;threads.abi_minor=6;threads.size=sizeof(threads);threads.gpu_submit_csd=direct_csd;
   assert(!pinstant_v3d_init_threaded(&api,&threads));context_index=1;
   struct pin_v3d_submit_csd csd={0};before_calls=main_calls;before_sleeps=worker_sleeps;submit_busy=2;
   assert(pinstant_v3d_submit_csd(&csd)==fence && main_calls==before_calls && worker_sleeps==before_sleeps+2);
   csd.extensions=1;assert(pinstant_v3d_submit_csd(&csd)==PIN_E_INVAL && main_calls==before_calls);csd.extensions=0;
   pinstant_v3d_profile_read(&measured);assert(measured.csd_worker_calls==2 && measured.csd_worker_us==200 && !measured.csd_main_calls);
   /* Minor, size and pointer are each independent capability guards. */
   threads.abi_minor=5;assert(pinstant_v3d_submit_csd(&csd)==fence && main_calls==++before_calls);
   threads.abi_minor=6;threads.size=offsetof(struct pin_threads_api,gpu_submit_csd);
   assert(pinstant_v3d_submit_csd(&csd)==fence && main_calls==++before_calls);
   threads.size=sizeof(threads);threads.gpu_submit_csd=NULL;
   assert(pinstant_v3d_submit_csd(&csd)==fence && main_calls==++before_calls);
   context_index=UINT32_MAX;
   assert(!pinstant_v3d_map(7,1) && errno==EACCES);
   context_index=0;
   assert(pinstant_v3d_init(NULL) == -1);
   assert(pinstant_v3d_map(7, 1) == NULL && errno == ENOTSUP);
   puts("Native Mesa transport: PASS (ABI mock; no GPU execution)");
}
