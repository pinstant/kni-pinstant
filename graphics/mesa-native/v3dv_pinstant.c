/* SPDX-License-Identifier: MIT
 * Native-only memory/fence bridge. No Linux descriptors or WSI emulation.
 */
#include "v3dv_device.h"
#include "v3dv_image.h"
#include <pinstant/pin_abi.h>
#include "pinstant/pinstant_vk_sync.h"
#include "pinstant/pinstant_v3d.h"
#include <pinstant/pin_v3d_platform.h>
#include <string.h>

/* Called on the serialized submit worker after every preceding GPU job has
 * completed and cleaned its writes. No recorded job/uniform BO is modified. */
VkResult pinstant_vk_dispatch_indirect(struct v3dv_queue *queue, struct v3dv_job *cpu)
{
   struct v3dv_device *dev = queue->device;
   struct v3dv_csd_indirect_cpu_job_info *info = &cpu->cpu.csd_indirect;
   struct v3dv_job *job = info->csd_job;
   struct v3dv_buffer *buffer = info->buffer;
   if (!buffer || !buffer->mem || !buffer->mem->bo || !job ||
       buffer->size < 12 || info->offset > buffer->size - 12)
      return VK_ERROR_DEVICE_LOST;
   struct v3dv_bo *args = buffer->mem->bo;
   uint64_t offset = buffer->mem_offset + info->offset;
   if (offset < buffer->mem_offset || args->size < 12 || offset > args->size - 12 ||
       !v3dv_bo_map_unsynchronized(dev, args, args->size))
      return VK_ERROR_DEVICE_LOST;
   uint32_t counts[3];
   memcpy(counts, (uint8_t *)args->map + offset, sizeof(counts));
   if (!counts[0] || !counts[1] || !counts[2])
      return VK_SUCCESS;
   uint64_t groups = 1;
   for (unsigned i = 0; i < 3; i++) {
      if (counts[i] > 65535) return VK_ERROR_DEVICE_LOST;
      groups *= counts[i];
   }
   if (groups > UINT32_MAX) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   struct pin_v3d_submit_csd csd = {0};
   memcpy(csd.cfg, job->csd.submit.cfg, sizeof(csd.cfg));
   memcpy(csd.coef, job->csd.submit.coef, sizeof(csd.coef));
   for (unsigned i = 0; i < 3; i++) csd.cfg[i] = counts[i] << 16;
   unsigned wgs = (csd.cfg[3] >> 8) & 15;
   if (!wgs) wgs = 16;
   unsigned batches = ((csd.cfg[3] >> 12) & 255) + 1;
   uint64_t total = groups / wgs * batches + ((groups % wgs) * info->wg_size + 15) / 16;
   if (!total || total > UINT32_MAX) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   csd.cfg[4] = total - 1;

   struct v3dv_bo *original = job->indirect.bo, *uniforms = NULL, *shared = NULL;
   uint32_t *handles = NULL;
   VkResult result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
   if (!original || !original->map || csd.cfg[6] < original->offset ||
       csd.cfg[6] - original->offset >= original->size)
      return VK_ERROR_DEVICE_LOST;
   uniforms = v3dv_bo_alloc(dev, original->size, "native_indirect_uniforms", true,
                           VK_OBJECT_TYPE_COMMAND_BUFFER, vk_object_to_u64_handle(&job->cmd_buffer->vk.base));
   if (!uniforms || !v3dv_bo_map_unsynchronized(dev, uniforms, uniforms->size)) goto done;
   memcpy(uniforms->map, original->map, original->size);
   csd.cfg[6] = uniforms->offset + csd.cfg[6] - original->offset;
   for (unsigned i = 0; i < 3; i++) {
      uintptr_t address = (uintptr_t)info->wg_uniform_offsets[i], base = (uintptr_t)original->map;
      if (!address) continue;
      if (address < base || address - base > original->size - 4) {
         result = VK_ERROR_DEVICE_LOST; goto done;
      }
      *(uint32_t *)((uint8_t *)uniforms->map + address - base) = counts[i];
   }
   if (job->csd.native_shared_size) {
      uint64_t bytes = groups * job->csd.native_shared_size;
      if (bytes > UINT32_MAX) goto done;
      shared = v3dv_bo_alloc(dev, bytes, "native_indirect_shared", true,
                            VK_OBJECT_TYPE_COMMAND_BUFFER, vk_object_to_u64_handle(&job->cmd_buffer->vk.base));
      if (!shared) goto done;
      uintptr_t address = (uintptr_t)job->csd.native_shared_uniform, base = (uintptr_t)original->map;
      if (!address || address < base || address - base > original->size - 4) {
         result = VK_ERROR_DEVICE_LOST; goto done;
      }
      *(uint32_t *)((uint8_t *)uniforms->map + address - base) = shared->offset;
   }
   handles = malloc(((size_t)job->bo_count + 2) * sizeof(*handles));
   if (!handles) { result = VK_ERROR_OUT_OF_HOST_MEMORY; goto done; }
   unsigned n = 0;
   set_foreach(job->bos, entry) handles[n++] = ((struct v3dv_bo *)entry->key)->handle;
   assert(n == job->bo_count);
   handles[n++] = uniforms->handle;
   if (shared) handles[n++] = shared->handle;
   csd.bo_handles = (uintptr_t)handles; csd.bo_handle_count = n;
   int64_t fence = pinstant_v3d_submit_csd(&csd);
   result = fence > 0 && !pinstant_v3d_wait(fence, UINT64_MAX) ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
done:
   free(handles);
   if (shared) v3dv_bo_free(dev, shared, 0);
   if (uniforms) v3dv_bo_free(dev, uniforms, 0);
   return result;
}

VkResult pinstant_vk_submit_prepare(struct vk_queue *queue, struct vk_queue_submit *submit)
{
   struct v3dv_device *dev = container_of(queue->base.device, struct v3dv_device, vk);
   return pinstant_vk_sync_submit_prepare(dev->native_sync_domain, submit->signal_count,
                                         submit->signals, &submit->pinstant_signals);
}
void pinstant_vk_submit_finish(struct vk_queue_submit *submit)
{
   pinstant_vk_sync_submit_finish(submit->signal_count, submit->pinstant_signals);
   submit->pinstant_signals = NULL;
}
void pinstant_vk_queue_lost(struct vk_queue *queue)
{
   struct v3dv_device *dev = container_of(queue->base.device, struct v3dv_device, vk);
   pinstant_vk_sync_domain_lost(dev->native_sync_domain);
}
int pinstant_vk_scanout(VkDevice,VkFence,VkDeviceMemory,uint32_t *);
int pinstant_vk_scanout(VkDevice device,VkFence fence,VkDeviceMemory memory,uint32_t *handle)
{
   if (!device || !fence || !memory || !handle) return PIN_E_INVAL;
   V3DV_FROM_HANDLE(v3dv_device,dev,device);
   V3DV_FROM_HANDLE(v3dv_device_memory,mem,memory);
   if (mem->vk.base.device!=&dev->vk || !mem->bo) return PIN_E_ACCES;
   VkResult r=dev->vk.dispatch_table.WaitForFences(device,1,&fence,VK_TRUE,UINT64_C(5000000000));
   if (r==VK_TIMEOUT) return PIN_E_TIMEDOUT;
   if (r!=VK_SUCCESS) return PIN_E_GPU_HUNG;
   *handle=mem->bo->handle;
   return 0;
}
