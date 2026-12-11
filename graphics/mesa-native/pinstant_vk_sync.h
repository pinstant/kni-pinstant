/* SPDX-License-Identifier: MIT */
#ifndef PINSTANT_VK_SYNC_H
#define PINSTANT_VK_SYNC_H
#include "vulkan/runtime/vk_sync.h"
#include <pinstant/pin_thread_sync.h>

/* One domain per logical device. Initialize before queues/syncs, retire only
 * after all queue threads and sync/payload references have been released. */
struct pinstant_vk_sync_domain {
   const struct pin_threads_api *threads;
   struct pin_thread_mutex mutex;
   struct pin_thread_cond changed;
   uint32_t lost, payloads;
};
struct pinstant_vk_sync_type {
   struct vk_sync_type vk;
   struct pinstant_vk_sync_domain *(*domain)(struct vk_device *);
};
struct pinstant_vk_sync_payload;
int pinstant_vk_sync_domain_init(struct pinstant_vk_sync_domain *,
                               const struct pin_threads_api *);
int pinstant_vk_sync_domain_finish(struct pinstant_vk_sync_domain *);
void pinstant_vk_sync_domain_lost(struct pinstant_vk_sync_domain *);
VkResult pinstant_vk_sync_domain_status(struct pinstant_vk_sync_domain *);
void pinstant_vk_sync_type_init(struct pinstant_vk_sync_type *,
   struct pinstant_vk_sync_domain *(*domain)(struct vk_device *));

/* Submission captures the payload, not the reusable Vulkan object. Only signal
 * this retained payload AFTER a real GPU fence has completed successfully. */
VkResult pinstant_vk_sync_capture(struct vk_sync *, struct pinstant_vk_sync_payload **);
VkResult pinstant_vk_sync_payload_signal(struct pinstant_vk_sync_payload *);
VkResult pinstant_vk_sync_payload_wait(struct pinstant_vk_sync_payload *, uint64_t abs_ns);
void pinstant_vk_sync_payload_release(struct pinstant_vk_sync_payload *);
/* Atomically retain signal payloads and mark them admitted to the native
 * software submission queue. Pending is distinct from GPU completion. */
VkResult pinstant_vk_sync_submit_prepare(struct pinstant_vk_sync_domain *, uint32_t,
   const struct vk_sync_signal *, struct pinstant_vk_sync_payload ***);
void pinstant_vk_sync_submit_finish(uint32_t, struct pinstant_vk_sync_payload **);
/* Atomically retain admitted presentation waits and replace their reusable
 * wrappers with fresh binary payloads. No wrapper changes on allocation/error. */
VkResult pinstant_vk_sync_present_prepare(struct pinstant_vk_sync_domain *, uint32_t,
   struct vk_sync *const *, struct pinstant_vk_sync_payload ***);
#endif
