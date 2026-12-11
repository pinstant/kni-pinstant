/* SPDX-License-Identifier: MIT
 * CPU binary sync for Mesa's threaded submission path. No Linux descriptors,
 * pthreads or compiler TLS. This is not itself
 * a submission engine: GPU completion must signal the captured payload.
 */
#include "pinstant_vk_sync.h"
#include <stdlib.h>

struct pinstant_vk_sync_payload {
   struct pinstant_vk_sync_domain *domain;
   uint32_t refs;
   bool signaled;
   bool pending;
};
struct native_sync {
   struct vk_sync vk;
   struct pinstant_vk_sync_domain *domain;
   struct pinstant_vk_sync_payload *payload;
};

static VkResult lock(struct pinstant_vk_sync_domain *d)
{
   return pin_thread_mutex_lock(d->threads, &d->mutex, UINT64_MAX) ?
      VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}
static void unlock(struct pinstant_vk_sync_domain *d)
{
   pin_thread_mutex_unlock(d->threads, &d->mutex);
}
static void notify(struct pinstant_vk_sync_domain *d)
{
   pin_thread_cond_signal(d->threads, &d->changed, UINT32_MAX);
}
static void unref_locked(struct pinstant_vk_sync_payload *p)
{
   if (!--p->refs) {
      p->domain->payloads--;
      free(p);
   }
}
static void install_locked(struct pinstant_vk_sync_domain *d,
                          struct pinstant_vk_sync_payload *p, bool signaled)
{
   *p = (struct pinstant_vk_sync_payload){.domain=d, .refs=1,
                                        .signaled=signaled, .pending=signaled};
   d->payloads++;
}
static VkResult retain_locked(struct pinstant_vk_sync_payload *p)
{
   if (p->refs == UINT32_MAX) return VK_ERROR_OUT_OF_HOST_MEMORY;
   p->refs++;
   return VK_SUCCESS;
}
int pinstant_vk_sync_domain_init(struct pinstant_vk_sync_domain *d,
                               const struct pin_threads_api *threads)
{
   if (!d || !pin_thread_sync_available(threads)) return PIN_E_NOSYS;
   *d = (struct pinstant_vk_sync_domain){.threads = threads};
   return 0;
}
int pinstant_vk_sync_domain_finish(struct pinstant_vk_sync_domain *d)
{
   if (!d || !d->threads) return PIN_E_INVAL;
   if (lock(d)) return PIN_E_IO;
   int result = d->payloads ? PIN_E_BUSY : 0;
   unlock(d);
   /* Externally synchronized: no threads or new users may enter at this point. */
   if (!result) d->threads = NULL;
   return result;
}
void pinstant_vk_sync_domain_lost(struct pinstant_vk_sync_domain *d)
{
   if (lock(d)) return;
   d->lost = 1;
   notify(d);
   unlock(d);
}
VkResult pinstant_vk_sync_domain_status(struct pinstant_vk_sync_domain *d)
{
   VkResult result=lock(d);
   if (result) return result;
   result=d->lost ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
   unlock(d);
   return result;
}
static VkResult init(struct vk_device *device, struct vk_sync *vk, uint64_t value)
{
   struct native_sync *s = (void *)vk;
   const struct pinstant_vk_sync_type *type = (const void *)vk->type;
   s->payload = NULL;
   if (vk->flags || value > 1) return VK_ERROR_FEATURE_NOT_PRESENT;
   s->domain = type->domain(device);
   if (!s->domain || !s->domain->threads) return VK_ERROR_INITIALIZATION_FAILED;
   struct pinstant_vk_sync_payload *p = malloc(sizeof(*p));
   if (!p) return VK_ERROR_OUT_OF_HOST_MEMORY;
   VkResult result = lock(s->domain);
   if (result) { free(p); return result; }
   if (s->domain->lost) {
      free(p);
      result = VK_ERROR_DEVICE_LOST;
   } else {
      install_locked(s->domain, p, value != 0);
      s->payload = p;
   }
   unlock(s->domain);
   return result;
}
static void finish(struct vk_device *device, struct vk_sync *vk)
{
   (void)device;
   struct native_sync *s = (void *)vk;
   if (!s->payload || lock(s->domain)) return;
   unref_locked(s->payload);
   s->payload = NULL;
   unlock(s->domain);
}
VkResult pinstant_vk_sync_capture(struct vk_sync *vk,
                                  struct pinstant_vk_sync_payload **out)
{
   struct native_sync *s = (void *)vk;
   VkResult result = lock(s->domain);
   if (result) return result;
   result = s->domain->lost ? VK_ERROR_DEVICE_LOST : retain_locked(s->payload);
   if (!result) *out = s->payload;
   unlock(s->domain);
   return result;
}
void pinstant_vk_sync_payload_release(struct pinstant_vk_sync_payload *p)
{
   struct pinstant_vk_sync_domain *d = p->domain;
   if (lock(d)) return;
   unref_locked(p);
   unlock(d);
}
VkResult pinstant_vk_sync_payload_signal(struct pinstant_vk_sync_payload *p)
{
   struct pinstant_vk_sync_domain *d = p->domain;
   VkResult result = lock(d);
   if (result) return result;
   if (d->lost) result = VK_ERROR_DEVICE_LOST;
   else { p->signaled = true; p->pending = true; notify(d); }
   unlock(d);
   return result;
}
static VkResult signal_sync(struct vk_device *device, struct vk_sync *vk, uint64_t value)
{
   (void)device;
   if (value) return VK_ERROR_FEATURE_NOT_PRESENT;
   struct pinstant_vk_sync_payload *p;
   VkResult result = pinstant_vk_sync_capture(vk, &p);
   if (result) return result;
   result = pinstant_vk_sync_payload_signal(p);
   pinstant_vk_sync_payload_release(p);
   return result;
}
static VkResult reset(struct vk_device *device, struct vk_sync *vk)
{
   (void)device;
   struct native_sync *s = (void *)vk;
   struct pinstant_vk_sync_payload *p = malloc(sizeof(*p));
   if (!p) return VK_ERROR_OUT_OF_HOST_MEMORY;
   VkResult result = lock(s->domain);
   if (result) { free(p); return result; }
   if (s->domain->lost) { free(p); result = VK_ERROR_DEVICE_LOST; }
   else {
      install_locked(s->domain, p, false);
      unref_locked(s->payload);
      s->payload = p;
   }
   unlock(s->domain);
   return result;
}
static VkResult move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   (void)device;
   struct native_sync *a = (void *)dst, *b = (void *)src;
   if (a == b || a->domain != b->domain) return VK_ERROR_UNKNOWN;
   struct pinstant_vk_sync_payload *p = malloc(sizeof(*p));
   if (!p) return VK_ERROR_OUT_OF_HOST_MEMORY;
   VkResult result = lock(a->domain);
   if (result) { free(p); return result; }
   if (a->domain->lost) { free(p); result = VK_ERROR_DEVICE_LOST; }
   else {
      install_locked(a->domain, p, false);
      unref_locked(a->payload);
      a->payload = b->payload;
      b->payload = p;
      notify(a->domain);
   }
   unlock(a->domain);
   return result;
}
/* Called with the domain mutex held; registration/release is atomic with
 * signaling via pin_thread_cond_wait. Spurious wakes recheck state/deadline. */
static VkResult wait_locked(struct pinstant_vk_sync_domain *d, uint32_t count,
                           struct pinstant_vk_sync_payload **ps, bool any, bool pending,
                           uint64_t abs_ns)
{
   for (;;) {
      if (d->lost) return VK_ERROR_DEVICE_LOST;
      uint32_t complete = 0;
      for (uint32_t i = 0; i < count; i++)
         complete += pending ? ps[i]->pending : ps[i]->signaled;
      if (complete == count || (any && complete)) return VK_SUCCESS;
      uint64_t remaining_us = UINT64_MAX;
      if (abs_ns != UINT64_MAX) {
         uint64_t us = d->threads->clock_us();
         uint64_t now = us > UINT64_MAX / 1000 ? UINT64_MAX : us * 1000;
         if (now >= abs_ns) return VK_TIMEOUT;
         uint64_t ns = abs_ns - now;
         remaining_us = ns / 1000 + (ns % 1000 != 0);
      }
      int r = pin_thread_cond_wait(d->threads, &d->changed, &d->mutex, remaining_us);
      if (r && r != PIN_E_TIMEDOUT) {
         d->lost = 1;
         notify(d);
         return VK_ERROR_DEVICE_LOST;
      }
   }
}
VkResult pinstant_vk_sync_payload_wait(struct pinstant_vk_sync_payload *p, uint64_t abs_ns)
{
   struct pinstant_vk_sync_domain *d = p->domain;
   VkResult result = lock(d);
   if (result) return result;
   result = wait_locked(d, 1, &p, false, false, abs_ns);
   unlock(d);
   return result;
}
static VkResult wait_many(struct vk_device *device, uint32_t count,
                         const struct vk_sync_wait *waits,
                         enum vk_sync_wait_flags flags, uint64_t abs_ns)
{
   (void)device;
   if (flags & ~(VK_SYNC_WAIT_ANY | VK_SYNC_WAIT_PENDING)) return VK_ERROR_FEATURE_NOT_PRESENT;
   if (!count) return VK_SUCCESS;
   struct pinstant_vk_sync_payload **ps = calloc(count, sizeof(*ps));
   if (!ps) return VK_ERROR_OUT_OF_HOST_MEMORY;
   struct pinstant_vk_sync_domain *d = ((struct native_sync *)waits[0].sync)->domain;
   VkResult result = lock(d);
   if (result) { free(ps); return result; }
   uint32_t retained = 0;
   for (; retained < count; retained++) {
      struct native_sync *s = (void *)waits[retained].sync;
      if (s->domain != d || s->vk.type != waits[0].sync->type) {
         result = VK_ERROR_UNKNOWN;
         break;
      }
      result = retain_locked(s->payload);
      if (result) break;
      ps[retained] = s->payload;
   }
   if (!result) result = wait_locked(d, count, ps, (flags & VK_SYNC_WAIT_ANY) != 0,
                                     (flags & VK_SYNC_WAIT_PENDING) != 0, abs_ns);
   for (uint32_t i = 0; i < retained; i++) unref_locked(ps[i]);
   unlock(d);
   free(ps);
   return result;
}
void pinstant_vk_sync_type_init(struct pinstant_vk_sync_type *type,
   struct pinstant_vk_sync_domain *(*domain)(struct vk_device *))
{
   *type = (struct pinstant_vk_sync_type){
      .domain = domain,
      .vk = {
         .size = sizeof(struct native_sync),
         .features = VK_SYNC_FEATURE_BINARY | VK_SYNC_FEATURE_CPU_WAIT |
                     VK_SYNC_FEATURE_CPU_RESET | VK_SYNC_FEATURE_CPU_SIGNAL |
                     VK_SYNC_FEATURE_WAIT_ANY | VK_SYNC_FEATURE_GPU_WAIT |
                     VK_SYNC_FEATURE_WAIT_PENDING,
         .init = init, .finish = finish, .signal = signal_sync, .reset = reset,
         .move = move, .wait_many = wait_many,
      },
   };
}

VkResult pinstant_vk_sync_submit_prepare(struct pinstant_vk_sync_domain *d,
   uint32_t count, const struct vk_sync_signal *signals,
   struct pinstant_vk_sync_payload ***out)
{
   *out = NULL;
   if (!count) return pinstant_vk_sync_domain_status(d);
   struct pinstant_vk_sync_payload **ps = calloc(count, sizeof(*ps));
   if (!ps) return VK_ERROR_OUT_OF_HOST_MEMORY;
   VkResult result = lock(d);
   if (result) { free(ps); return result; }
   uint32_t retained = 0;
   if (d->lost) result = VK_ERROR_DEVICE_LOST;
   for (; !result && retained < count; retained++) {
      struct vk_sync *vk = signals[retained].sync;
      if (!vk || vk->type->init != init || signals[retained].signal_value || vk->flags) {
         result = VK_ERROR_FEATURE_NOT_PRESENT; break;
      }
      struct native_sync *s = (void *)vk;
      if (s->domain != d) { result = VK_ERROR_UNKNOWN; break; }
      result = retain_locked(s->payload);
      if (result) break;
      ps[retained] = s->payload;
   }
   if (result) {
      for (uint32_t i = 0; i < retained; i++) unref_locked(ps[i]);
      free(ps);
   } else {
      /* The caller must enqueue without further fallible operations. A later
       * binary wait may move/reset the wrapper before its producer executes. */
      for (uint32_t i = 0; i < count; i++) ps[i]->pending = true;
      *out = ps;
      notify(d);
   }
   unlock(d);
   return result;
}
void pinstant_vk_sync_submit_finish(uint32_t count, struct pinstant_vk_sync_payload **ps)
{
   if (!ps) return;
   for (uint32_t i = 0; i < count; i++) pinstant_vk_sync_payload_release(ps[i]);
   free(ps);
}

VkResult pinstant_vk_sync_present_prepare(struct pinstant_vk_sync_domain *d,
   uint32_t count, struct vk_sync *const *waits,
   struct pinstant_vk_sync_payload ***out)
{
   *out = NULL;
   if (!count) return pinstant_vk_sync_domain_status(d);
   struct pinstant_vk_sync_payload **old = calloc(count, sizeof(*old));
   struct pinstant_vk_sync_payload **fresh = calloc(count, sizeof(*fresh));
   if (!old || !fresh) {free(old);free(fresh);return VK_ERROR_OUT_OF_HOST_MEMORY;}
   VkResult result = VK_SUCCESS;
   for (uint32_t i=0;i<count;i++) {
      fresh[i]=malloc(sizeof(*fresh[i]));
      if (!fresh[i]) {result=VK_ERROR_OUT_OF_HOST_MEMORY;goto done;}
   }
   result=lock(d);if(result)goto done;
   uint32_t retained=0;
   if(d->lost)result=VK_ERROR_DEVICE_LOST;
   for(uint32_t i=0;!result && i<count;i++) {
      struct vk_sync *vk=waits[i];
      if(!vk || vk->type->init!=init || vk->flags) {result=VK_ERROR_FEATURE_NOT_PRESENT;break;}
      struct native_sync *s=(void *)vk;
      if(s->domain!=d || !s->payload->pending) {result=VK_ERROR_UNKNOWN;break;}
      for(uint32_t j=0;j<i;j++)if(waits[j]==vk)result=VK_ERROR_UNKNOWN;
      if(result)break;
      result=retain_locked(s->payload);if(result)break;
      old[i]=s->payload;retained++;
   }
   if(!result) {
      // Every fallible step is complete before any wrapper is consumed.
      for(uint32_t i=0;i<count;i++) {
         struct native_sync *s=(void *)waits[i];
         install_locked(d,fresh[i],false);
         unref_locked(s->payload);s->payload=fresh[i];fresh[i]=NULL;
      }
      *out=old;old=NULL;
   } else for(uint32_t i=0;i<retained;i++)unref_locked(old[i]);
   unlock(d);
done:
   for(uint32_t i=0;i<count;i++)free(fresh[i]);
   free(fresh);free(old);return result;
}
