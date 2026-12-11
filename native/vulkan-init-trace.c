/* SPDX-License-Identifier: MIT. Private link-time startup diagnostics only. */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
struct vk_device;
struct vk_physical_device;
struct vk_device_dispatch_table;
struct vk_queue;
struct v3dv_device;
static void trace(const char *name,const char *phase) {
 struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
 fprintf(stderr,"VK_INIT %s %s %lld.%06ld\n",name,phase,(long long)t.tv_sec,t.tv_nsec/1000);
}
extern VkResult __real_vk_device_init(struct vk_device *,struct vk_physical_device *,const struct vk_device_dispatch_table *,const VkDeviceCreateInfo *,const VkAllocationCallbacks *);
VkResult __wrap_vk_device_init(struct vk_device *d,struct vk_physical_device *p,const struct vk_device_dispatch_table *t,const VkDeviceCreateInfo *c,const VkAllocationCallbacks *a) {
 trace("vk_device_init","enter");VkResult r=__real_vk_device_init(d,p,t,c,a);trace("vk_device_init","leave");return r;
}
extern VkResult __real_vk_queue_enable_submit_thread(struct vk_queue *);
VkResult __wrap_vk_queue_enable_submit_thread(struct vk_queue *q){trace("queue_thread","enter");VkResult r=__real_vk_queue_enable_submit_thread(q);trace("queue_thread","leave");return r;}
extern int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *t,const pthread_attr_t *a,void *(*e)(void *),void *p) {
 trace("pthread_create","enter");int r=__real_pthread_create(t,a,e,p);trace("pthread_create","leave");return r;
}
#define VOID_STAGE(name) \
 extern void __real_##name(struct v3dv_device *); \
 void __wrap_##name(struct v3dv_device *d){trace(#name,"enter");__real_##name(d);trace(#name,"leave");}
VOID_STAGE(v3dv_meta_clear_init)
VOID_STAGE(v3dv_meta_blit_init)
VOID_STAGE(v3dv_meta_texel_buffer_copy_init)
VOID_STAGE(v3dv_bo_cache_init)
#define RESULT_STAGE(name) \
 extern VkResult __real_##name(struct v3dv_device *); \
 VkResult __wrap_##name(struct v3dv_device *d){trace(#name,"enter");VkResult r=__real_##name(d);trace(#name,"leave");return r;}
RESULT_STAGE(v3dv_event_allocate_resources)
RESULT_STAGE(v3dv_query_allocate_resources)
