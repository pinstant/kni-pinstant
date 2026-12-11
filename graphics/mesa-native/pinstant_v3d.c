/* SPDX-License-Identifier: MIT
 * Native buffer/submission transport for the pinned Mesa V3DV driver.
 */
#include "pinstant_v3d.h"
#include <pinstant/pin_v3d_platform.h>
#include <pinstant/pin_threads.h>
#include "drm-uapi/v3d_drm.h"
#include <errno.h>
#include <stddef.h>

static struct pinv3d_context context;
static const struct pin_threads_api *thread_api;
static uint64_t completed_jobs;
static struct pinstant_v3d_profile profile;
static uint32_t profile_last_job[PIN_THREAD_MAX_WORKERS+1];
static uint32_t profile_last_transfer[PIN_THREAD_MAX_WORKERS+1];
static uint32_t poll_interval_us=1000;
int pinstant_v3d_set_poll_interval(uint32_t us) {
   if(us<50 || us>1000)return PIN_E_INVAL;
   __atomic_store_n(&poll_interval_us,us,__ATOMIC_RELAXED);return 0;
}
void pinstant_v3d_profile_read(struct pinstant_v3d_profile *p) {
#define READ(field) p->field=__atomic_load_n(&profile.field,__ATOMIC_RELAXED)
   READ(csd_main_us); READ(csd_main_calls); READ(cl_worker_us); READ(wait_worker_us); READ(other_main_us);
   READ(csd_wait_us); READ(csd_wait_calls); READ(cl_wait_us); READ(cl_wait_calls);
   READ(cl_transfer_wait_us); READ(cl_transfer_wait_calls);
   READ(batch_wait_us); READ(batch_wait_calls);
   READ(event_wait_calls);
   READ(csd_worker_us); READ(csd_worker_calls);
#undef READ
}
uint64_t pinstant_v3d_completed_jobs(void) { return __atomic_load_n(&completed_jobs,__ATOMIC_ACQUIRE); }

static int result(int code)
{
   if (code >= 0) return code;
   switch (code) {
   case PIN_E_INVAL: errno = EINVAL; break;
   case PIN_E_NOMEM: errno = ENOMEM; break;
   case PIN_E_NOENT: case PIN_E_BADF: errno = ENOENT; break;
   case PIN_E_TIMEDOUT: errno = ETIMEDOUT; break;
   case PIN_E_BUSY: errno = EBUSY; break;
   case PIN_E_AGAIN: errno = EAGAIN; break;
   case PIN_E_NOSYS: case PIN_E_NOTSUP: errno = ENOTSUP; break;
   case PIN_E_ACCES: errno = EACCES; break;
   default: errno = EIO; break;
   }
   return -1;
}

int pinstant_v3d_init(const struct pin_abi *api)
{
   thread_api = NULL;
   return result(pinv3d_open(&context, api));
}
int pinstant_v3d_init_threaded(const struct pin_abi *api, const struct pin_threads_api *t)
{
   if (!t || t->abi_major != PIN_THREADS_ABI || t->abi_minor < 3 ||
       t->size < offsetof(struct pin_threads_api, main_call)+sizeof(t->main_call) ||
       !t->main_call || !t->context_index) return result(PIN_E_NOSYS);
   if (t->context_index() != 0) return result(PIN_E_ACCES);
   int r = pinstant_v3d_init(api);
   if (!r) thread_api = t;
   return r;
}

static void *native_map(uint32_t handle, uint32_t size)
{
   void *map = NULL;
   if (!context.api) { result(PIN_E_NOSYS); return NULL; }
   if (result(pinv3d_bo_map(&context, handle, 0, size, &map))) return NULL;
   return map;
}

static int native_ioctl(unsigned long request, void *arg)
{
   if (!context.api) return result(PIN_E_NOSYS);
   if (!arg) return result(PIN_E_INVAL);
   switch (request) {
   case DRM_IOCTL_V3D_GET_PARAM: {
      struct drm_v3d_get_param *p = arg;
      if (p->pad) return result(PIN_E_INVAL);
      /* Unsupported Linux execution features must never leak through the ABI. */
      if (p->param == DRM_V3D_PARAM_SUPPORTS_PERFMON ||
          p->param == DRM_V3D_PARAM_SUPPORTS_MULTISYNC_EXT ||
          p->param == DRM_V3D_PARAM_SUPPORTS_CPU_QUEUE) {
         p->value = 0;
         return 0;
      }
      if (p->param > DRM_V3D_PARAM_MAX_PERF_COUNTERS)
         return result(PIN_E_INVAL);
      uint64_t value = 0;
      int ret = context.api->gpu_get_param(p->param, &value);
      if (!ret) p->value = value;
      return result(ret);
   }
   case DRM_IOCTL_V3D_CREATE_BO: {
      struct drm_v3d_create_bo *p = arg;
      struct pin_bo bo;
      if (p->flags || !p->size) return result(PIN_E_INVAL);
      int ret = pinv3d_bo_create(&context, p->size, 0, &bo);
      if (ret) return result(ret);
      /* Mesa currently advertises coherent memory. Only uncached mappings fit. */
      if ((bo.flags & PIN_BO_CACHED) || !bo.offset || (bo.offset & 4095) ||
          !bo.handle || bo.size < p->size || !bo.map) {
         pinv3d_bo_free(&context, bo.handle);
         return result(PIN_E_IO);
      }
      p->handle = bo.handle;
      p->offset = bo.offset;
      return 0;
   }
   case DRM_IOCTL_GEM_CLOSE: {
      struct drm_gem_close *p = arg;
      if (p->pad) return result(PIN_E_INVAL);
      return result(pinv3d_bo_free(&context, p->handle));
   }
   case DRM_IOCTL_V3D_GET_BO_OFFSET: {
      struct drm_v3d_get_bo_offset *p = arg;
      struct pin_bo bo;
      int ret = context.api->gpu_bo_info(p->handle, &bo);
      if (ret) return result(ret);
      p->offset = bo.offset;
      return 0;
   }
   case DRM_IOCTL_V3D_WAIT_BO: {
      struct drm_v3d_wait_bo *p = arg;
      if (p->pad) return result(PIN_E_INVAL);
      /* Round up sub-microsecond waits, without overflowing the infinite value. */
      uint64_t us = p->timeout_ns == UINT64_MAX ? UINT64_MAX :
                    p->timeout_ns / 1000 + (p->timeout_ns % 1000 != 0);
      return result(pinv3d_wait_bo(&context, p->handle, us));
   }
   default:
      return result(PIN_E_NOSYS);
   }
}

enum operation { IOCTL, MAP, SUBMIT_CL, SUBMIT_TFU, SUBMIT_CSD, WAIT, PARAM, DISPLAY_INFO, DISPLAY_COMMIT };
struct request {
   enum operation op;
   unsigned long ioctl;
   void *arg, *map;
   uint32_t handle, size;
   int64_t fence;
   uint64_t timeout;
   int error;
   int transfer;
   int batch;
};
static int64_t execute(void *arg)
{
   struct request *r = arg;
   switch (r->op) {
   case IOCTL: return native_ioctl(r->ioctl,r->arg);
   case MAP: r->map = native_map(r->handle,r->size); return r->map ? 0 : -1;
   case SUBMIT_CL: return pinv3d_submit_cl(&context,r->arg);
   case SUBMIT_TFU: return pinv3d_submit_tfu(&context,r->arg);
   case SUBMIT_CSD: return pinv3d_submit_csd(&context,r->arg);
   case WAIT: return pinv3d_wait(&context,r->fence,r->timeout);
   case PARAM: return context.api ? context.api->gpu_get_param(r->handle,r->arg) : PIN_E_NOSYS;
   case DISPLAY_INFO: return context.api && context.api->display_info ? context.api->display_info(r->arg) : PIN_E_NOSYS;
   case DISPLAY_COMMIT: return context.api && context.api->display_commit ? context.api->display_commit(r->arg,r->arg?1:0,r->handle?r->handle:PIN_COMMIT_WAIT) : PIN_E_NOSYS;
   }
   return PIN_E_INVAL;
}
static int64_t execute_preserving_errno(void *arg)
{
   struct request *r = arg;
   int saved = errno;
   int64_t value = execute(r);
   r->error = errno;
   errno = saved;
   return value;
}
static int worker_csd_available(void) {
   return thread_api && thread_api->abi_minor>=6 &&
      thread_api->size>=offsetof(struct pin_threads_api,gpu_submit_csd)+sizeof(thread_api->gpu_submit_csd) &&
      thread_api->gpu_submit_csd;
}
static int64_t dispatch_unprofiled(struct request *r)
{
   if (!thread_api) return execute(r); // legacy main-only initialization
   uint32_t index = thread_api->context_index();
   if (index == 0) return execute(r);
   if (index > PIN_THREAD_MAX_WORKERS) {
      if (r->op == IOCTL || r->op == MAP) return result(PIN_E_ACCES);
      return PIN_E_ACCES;
   }
   if(r->op==WAIT && thread_api->abi_minor>=5 &&
      thread_api->size>=offsetof(struct pin_threads_api,gpu_wait)+sizeof(thread_api->gpu_wait) &&
      thread_api->gpu_wait) {
      __atomic_add_fetch(&profile.event_wait_calls,1,__ATOMIC_RELAXED);
      int value=thread_api->gpu_wait(r->fence,r->timeout);
      if(!value)__atomic_add_fetch(&completed_jobs,1,__ATOMIC_RELEASE);
      return value;
   }
   if (thread_api->abi_minor>=4 &&
       thread_api->size>=offsetof(struct pin_threads_api,gpu_poll)+sizeof(thread_api->gpu_poll) &&
       thread_api->gpu_submit_cl && thread_api->gpu_poll &&
       (r->op==SUBMIT_CL || r->op==WAIT || (r->op==SUBMIT_CSD && worker_csd_available()))) {
      uint64_t start=thread_api->clock_us();
      for (;;) {
         int64_t value=r->op==SUBMIT_CL ? thread_api->gpu_submit_cl(r->arg) :
            r->op==SUBMIT_CSD ? thread_api->gpu_submit_csd(r->arg) : thread_api->gpu_poll(r->fence);
         if (r->op==WAIT && value==0) __atomic_add_fetch(&completed_jobs,1,__ATOMIC_RELEASE);
         if (r->op!=WAIT ? value!=PIN_E_AGAIN : value!=PIN_E_TIMEDOUT)
            return value;
         uint64_t us=__atomic_load_n(&poll_interval_us,__ATOMIC_RELAXED);
         if (r->op==WAIT && r->timeout!=UINT64_MAX) {
            uint64_t elapsed=thread_api->clock_us()-start;
            if (elapsed>=r->timeout) return PIN_E_TIMEDOUT;
            if (us>r->timeout-elapsed) us=r->timeout-elapsed;
         }
         volatile uint32_t sleep_word=0;
         int error=thread_api->wait_word(&sleep_word,0,us);
         if (error && error!=PIN_E_TIMEDOUT && error!=PIN_E_AGAIN) return error;
      }
   }
   int64_t value;
   int error = thread_api->main_call(execute_preserving_errno,r,&value);
   if (error) {
      if (r->op == IOCTL || r->op == MAP) return result(error);
      return error;
   }
   if ((r->op == IOCTL || r->op == MAP) && value < 0) errno = r->error;
   return value;
}
static int64_t dispatch(struct request *r) {
   if (!thread_api || !thread_api->clock_us) return dispatch_unprofiled(r);
   uint64_t start=thread_api->clock_us();
   uint32_t worker=thread_api->context_index();
   int64_t value=dispatch_unprofiled(r);
   uint64_t elapsed=thread_api->clock_us()-start;
   if(worker<=PIN_THREAD_MAX_WORKERS) {
      if(value>0 && (r->op==SUBMIT_CL || r->op==SUBMIT_CSD)) {
         profile_last_job[worker]=r->op;
         profile_last_transfer[worker]=r->op==SUBMIT_CL && r->transfer;
      }
      if(r->op==WAIT && worker) {
         if(r->batch) {
            __atomic_add_fetch(&profile.batch_wait_us,elapsed,__ATOMIC_RELAXED);
            if(!value)__atomic_add_fetch(&profile.batch_wait_calls,1,__ATOMIC_RELAXED);
         } else if(profile_last_job[worker]==SUBMIT_CSD) {
            __atomic_add_fetch(&profile.csd_wait_us,elapsed,__ATOMIC_RELAXED);
            if(!value)__atomic_add_fetch(&profile.csd_wait_calls,1,__ATOMIC_RELAXED);
         } else if(profile_last_job[worker]==SUBMIT_CL) {
            __atomic_add_fetch(&profile.cl_wait_us,elapsed,__ATOMIC_RELAXED);
            if(!value)__atomic_add_fetch(&profile.cl_wait_calls,1,__ATOMIC_RELAXED);
            if(profile_last_transfer[worker]) {
               __atomic_add_fetch(&profile.cl_transfer_wait_us,elapsed,__ATOMIC_RELAXED);
               if(!value)__atomic_add_fetch(&profile.cl_transfer_wait_calls,1,__ATOMIC_RELAXED);
            }
         }
      }
   }
   if (worker && r->op==SUBMIT_CSD) {
      if(worker_csd_available()) {
         __atomic_add_fetch(&profile.csd_worker_us,elapsed,__ATOMIC_RELAXED);
         __atomic_add_fetch(&profile.csd_worker_calls,1,__ATOMIC_RELAXED);
      } else {
         __atomic_add_fetch(&profile.csd_main_us,elapsed,__ATOMIC_RELAXED);
         __atomic_add_fetch(&profile.csd_main_calls,1,__ATOMIC_RELAXED);
      }
   } else if(worker && r->op==SUBMIT_CL) __atomic_add_fetch(&profile.cl_worker_us,elapsed,__ATOMIC_RELAXED);
   else if(worker && r->op==WAIT) __atomic_add_fetch(&profile.wait_worker_us,elapsed,__ATOMIC_RELAXED);
   else if(worker) __atomic_add_fetch(&profile.other_main_us,elapsed,__ATOMIC_RELAXED);
   return value;
}
int pinstant_v3d_ioctl(unsigned long request, void *arg)
{
   struct request r = {.op=IOCTL,.ioctl=request,.arg=arg};
   return (int)dispatch(&r);
}
void *pinstant_v3d_map(uint32_t handle, uint32_t size)
{
   struct request r = {.op=MAP,.handle=handle,.size=size};
   return dispatch(&r) < 0 ? NULL : r.map;
}
int64_t pinstant_v3d_submit_cl(const struct pin_v3d_submit_cl *s)
{
   return pinstant_v3d_submit_cl_tagged(s,0);
}
int64_t pinstant_v3d_submit_cl_tagged(const struct pin_v3d_submit_cl *s,int transfer)
{
   struct request r = {.op=SUBMIT_CL,.arg=(void *)s,.transfer=transfer};
   return dispatch(&r);
}
int64_t pinstant_v3d_submit_tfu(const struct pin_v3d_submit_tfu *s)
{
   struct request r = {.op=SUBMIT_TFU,.arg=(void *)s};
   return dispatch(&r);
}
int64_t pinstant_v3d_submit_csd(const struct pin_v3d_submit_csd *s)
{
   struct request r = {.op=SUBMIT_CSD,.arg=(void *)s};
   return dispatch(&r);
}
int pinstant_v3d_wait(int64_t fence, uint64_t timeout_us)
{
   struct request r = {.op=WAIT,.fence=fence,.timeout=timeout_us};
   return (int)dispatch(&r);
}
int pinstant_v3d_wait_batch(int64_t fence, uint64_t timeout_us)
{
   struct request r = {.op=WAIT,.fence=fence,.timeout=timeout_us,.batch=1};
   return (int)dispatch(&r);
}
static uint64_t parameter(uint32_t id) {
   uint64_t value=0;
   struct request r={.op=PARAM,.handle=id,.arg=&value};
   return dispatch(&r) ? 0 : value;
}
int pinstant_v3d_bin_overlap(void) { return context.bin_overlap!=0; }
int pinstant_v3d_ready(void) { return parameter(PIN_V3D_PARAM_UP)!=0; }
uint64_t pinstant_v3d_heap_size(void) { return parameter(PIN_V3D_PARAM_POOL_SIZE); }
const struct pin_threads_api *pinstant_v3d_threads(void) { return thread_api; }
int pinstant_v3d_display_info(struct pin_display_info *info) {
   struct request r={.op=DISPLAY_INFO,.arg=info};return (int)dispatch(&r);
}
int pinstant_v3d_display_commit(const struct pin_plane *plane) {
   struct request r={.op=DISPLAY_COMMIT,.arg=(void *)plane};return (int)dispatch(&r);
}
/* PIN_COMMIT_NOWAIT / PIN_COMMIT_POLL, only where display_info reports them. */
int pinstant_v3d_display_commit_flags(const struct pin_plane *plane,uint32_t flags) {
   struct request r={.op=DISPLAY_COMMIT,.arg=(void *)plane,.handle=flags};return (int)dispatch(&r);
}
