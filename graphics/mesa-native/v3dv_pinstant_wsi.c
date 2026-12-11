/* SPDX-License-Identifier: MIT
 * One fullscreen Pinstant surface, FIFO (default) or MAILBOX presentation and
 * owned scanout images. MAILBOX never tears: the newest finished image goes on
 * screen whole at a vblank and older unshown ones are dropped.
 * Platform operations are main-context only; ordinary Vulkan queue work is not.
 */
#include "v3dv_device.h"
#include "v3dv_entrypoints.h"
#include "v3dv_image.h"
#include "vk_alloc.h"
#include "vk_fence.h"
#include "vk_semaphore.h"
#include "vk_internal_exts.h"
#include "pinstant/pinstant_v3d.h"
#include "pinstant/pinstant_vk_sync.h"
#include <pinstant/pin_abi.h>
#include <pinstant/pin_threads.h>
#include "c11/threads.h"
#include <stdlib.h>

struct pin_surface;
struct pin_swapchain;
struct pin_present {
   struct pin_present *next;
   struct pin_swapchain *chain;
   struct pinstant_vk_sync_payload **waits;
   uint32_t index,wait_count;
};
struct pin_swapchain {
   struct vk_object_base base;
   struct v3dv_device *dev;
   struct pin_surface *surface;
   VkAllocationCallbacks alloc;
   uint64_t generation;
   uint32_t count,next;
   bool retired,destroying,mailbox;
   uint32_t pending;
   VkExtent2D extent;
   struct {
      VkImage image;
      VkDeviceMemory memory;
      VkSubresourceLayout layout;
      // QUEUED: handed to the OS for the next vblank, not yet on screen.
      enum { AVAILABLE, ACQUIRED, PRESENT_PENDING, SCANNING, QUEUED } state;
      struct pin_present present;
   } images[5];
};
struct pin_surface {
   struct vk_object_base base;
   struct vk_instance *instance;
   VkAllocationCallbacks alloc;
   VkExtent2D extent;
   uint64_t generation;
   uint32_t refs,front;
   bool destroyed;
   struct pin_swapchain *active,*displayed;
   struct pin_thread_mutex mutex;
   struct pin_thread_cond changed;
   struct pin_present *head,*tail;
   // MAILBOX: the newest presented image, the one presented before it (kept
   // because it finishes rendering first), and the one the OS holds for the
   // next vblank. All guarded by the surface mutex; older is set only while
   // mailbox is.
   struct pin_present *mailbox,*older,*queued;
   thrd_t presenter;
   bool thread_started,stop,async_present,queued_commit;
   VkResult present_error;
};
VK_DEFINE_NONDISP_HANDLE_CASTS(pin_surface,base,VkSurfaceKHR,VK_OBJECT_TYPE_SURFACE_KHR);
VK_DEFINE_NONDISP_HANDLE_CASTS(pin_swapchain,base,VkSwapchainKHR,VK_OBJECT_TYPE_SWAPCHAIN_KHR);
static struct pin_surface *fullscreen;
static struct pin_surface *scanning_surface; // only the main context changes scanout
VkResult pinstant_vk_surface_create(VkInstance,uint32_t,uint32_t,VkSurfaceKHR *);
VkResult pinstant_vk_surface_resize(VkInstance,VkSurfaceKHR,uint32_t,uint32_t);
static bool main_context(void) {
   const struct pin_threads_api *t=pinstant_v3d_threads();
   return t && t->context_index && t->context_index()==0;
}
static bool extent_ok(uint32_t w,uint32_t h) {return w>=64 && h>=64 && w<=4096 && h<=4096;}
static void surface_lock(struct pin_surface *s) {
   if(pin_thread_mutex_lock(pinstant_v3d_threads(),&s->mutex,UINT64_MAX))abort();
}
static void surface_unlock(struct pin_surface *s) {
   if(pin_thread_mutex_unlock(pinstant_v3d_threads(),&s->mutex))abort();
}
static void surface_notify(struct pin_surface *s) {
   if(pin_thread_cond_signal(pinstant_v3d_threads(),&s->changed,UINT32_MAX))abort();
}
// The image of this present is on screen: the previous front, of whichever
// surface, may be rendered to again. Main context only.
static void now_scanning(struct pin_present *p) {
   struct pin_swapchain *c=p->chain;struct pin_surface *s=c->surface;
   struct pin_surface *old=scanning_surface;
   if(old) {
      surface_lock(old);
      if(old->displayed)old->displayed->images[old->front].state=AVAILABLE;
      old->displayed=NULL;surface_notify(old);surface_unlock(old);
   }
   surface_lock(s);
   s->displayed=c;s->front=p->index;c->images[p->index].state=SCANNING;
   scanning_surface=s;surface_notify(s);surface_unlock(s);
}
static int64_t present_on_main(void *arg) {
   struct pin_present *p=arg;
   struct pin_swapchain *c=p->chain;struct pin_surface *s=c->surface;
   surface_lock(s);
   VkResult stale=s->destroyed?VK_ERROR_SURFACE_LOST_KHR:
      c->destroying || c->generation!=s->generation?VK_ERROR_OUT_OF_DATE_KHR:s->present_error;
   surface_unlock(s);
   if(stale)return stale;
   struct v3dv_device_memory *memory=v3dv_device_memory_from_handle(c->images[p->index].memory);
   struct pin_plane plane={.bo_handle=memory->bo->handle,.bo_offset=(uint32_t)c->images[p->index].layout.offset,
      .format=PIN_FMT_XRGB8888,.pitch=(uint32_t)c->images[p->index].layout.rowPitch,
      .src_w=c->extent.width,.src_h=c->extent.height,.alpha=255};
   // No surface lock across the OS call: it can pump main-context requests.
   // Both the old front and this pending image stay unavailable until latch.
   if(pinstant_v3d_display_commit(&plane))return VK_ERROR_SURFACE_LOST_KHR;
   now_scanning(p);
   return VK_SUCCESS;
}
// One MAILBOX step on the main context. First learn whether the image the OS
// holds has reached the screen; only then is the old front released and may
// another image be handed over. VK_NOT_READY: still waiting for that vblank.
struct mailbox_step {struct pin_surface *s;struct pin_present *p;};
static int64_t mailbox_on_main(void *arg) {
   struct mailbox_step *m=arg;struct pin_surface *s=m->s;struct pin_present *p=m->p;
   surface_lock(s);struct pin_present *q=s->queued;surface_unlock(s);
   if(q) {
      int r=pinstant_v3d_display_commit_flags(NULL,PIN_COMMIT_POLL);
      if(r==PIN_E_AGAIN)return VK_NOT_READY;
      if(r)return VK_ERROR_SURFACE_LOST_KHR;
      now_scanning(q);
      surface_lock(s);s->queued=NULL;--q->chain->pending;surface_notify(s);surface_unlock(s);
   }
   if(!p)return VK_SUCCESS;
   struct pin_swapchain *c=p->chain;
   surface_lock(s);
   VkResult stale=s->destroyed?VK_ERROR_SURFACE_LOST_KHR:
      c->destroying || c->generation!=s->generation?VK_ERROR_OUT_OF_DATE_KHR:s->present_error;
   surface_unlock(s);
   if(stale)return stale;
   struct v3dv_device_memory *memory=v3dv_device_memory_from_handle(c->images[p->index].memory);
   struct pin_plane plane={.bo_handle=memory->bo->handle,.bo_offset=(uint32_t)c->images[p->index].layout.offset,
      .format=PIN_FMT_XRGB8888,.pitch=(uint32_t)c->images[p->index].layout.rowPitch,
      .src_w=c->extent.width,.src_h=c->extent.height,.alpha=255};
   int r=pinstant_v3d_display_commit_flags(&plane,PIN_COMMIT_NOWAIT);
   if(r==PIN_E_AGAIN)return VK_NOT_READY;
   if(r)return VK_ERROR_SURFACE_LOST_KHR;
   surface_lock(s);s->queued=p;c->images[p->index].state=QUEUED;surface_notify(s);surface_unlock(s);
   return VK_SUCCESS;
}
// Presenter thread, surface locked on entry and exit. Returns after one
// MAILBOX step; the caller loops while anything is queued or waiting.
static void mailbox_service(struct pin_surface *s) {
   const struct pin_threads_api *t=pinstant_v3d_threads();
   struct pin_present *p=NULL,*stale=NULL;
   // Take the next image only once the OS holds none: the newest if its
   // rendering has finished, otherwise the one before it, which finishes
   // first. Waiting for the newest alone can miss every other vblank.
   if(!s->queued && s->mailbox) {
      bool finished=true;
      for(uint32_t i=0;i<s->mailbox->wait_count && finished;i++)
         finished=pinstant_vk_sync_payload_wait(s->mailbox->waits[i],0)!=VK_TIMEOUT;
      if(finished || !s->older){p=s->mailbox;s->mailbox=NULL;stale=s->older;}
      else p=s->older;
      s->older=NULL;
      if(stale){stale->chain->images[stale->index].state=AVAILABLE;--stale->chain->pending;}
   }
   surface_unlock(s);
   if(stale){pinstant_vk_sync_submit_finish(stale->wait_count,stale->waits);stale->waits=NULL;}
   VkResult result=VK_SUCCESS;
   for(uint32_t i=0;p && i<p->wait_count && !result;i++)
      result=pinstant_vk_sync_payload_wait(p->waits[i],UINT64_MAX);
   bool retry=false;
   if(!result) {
      struct mailbox_step step={s,p};int64_t status=VK_ERROR_DEVICE_LOST;
      if(t->main_call(mailbox_on_main,&step,&status))result=VK_ERROR_DEVICE_LOST;
      else if(status==VK_NOT_READY)retry=true;
      else result=(VkResult)status;
   }
   surface_lock(s);
   if(retry && p) {
      // The vblank has not come yet. Keep this image unless two newer ones
      // arrived meanwhile, in which case it is the one to drop.
      if(!s->mailbox){s->mailbox=p;p=NULL;}
      else if(!s->older){s->older=p;p=NULL;}
      else result=VK_SUCCESS;
   }
   if(p && (retry || result)) {
      struct pin_swapchain *c=p->chain;
      surface_unlock(s);
      pinstant_vk_sync_submit_finish(p->wait_count,p->waits);p->waits=NULL;
      surface_lock(s);
      if(c->images[p->index].state==PRESENT_PENDING)c->images[p->index].state=AVAILABLE;
      --c->pending;
   } else if(p) {
      surface_unlock(s);
      pinstant_vk_sync_submit_finish(p->wait_count,p->waits);p->waits=NULL;
      surface_lock(s);
   }
   if(result && result!=VK_ERROR_OUT_OF_DATE_KHR)s->present_error=result;
   if(result && !p && s->queued) {
      // The OS can no longer report the latch: do not wait on it forever.
      struct pin_present *q=s->queued;s->queued=NULL;
      q->chain->images[q->index].state=AVAILABLE;--q->chain->pending;
   }
   surface_notify(s);
   // Poll the latch about twice a millisecond; a new present wakes it early.
   if(retry && pin_thread_cond_wait(t,&s->changed,&s->mutex,500)==PIN_E_INVAL)abort();
}
static int presenter_main(void *arg) {
   struct pin_surface *s=arg;const struct pin_threads_api *t=pinstant_v3d_threads();
   for(;;) {
      surface_lock(s);
      while(!s->head && !s->mailbox && !s->queued && !s->stop)
         if(pin_thread_cond_wait(t,&s->changed,&s->mutex,UINT64_MAX))abort();
      // MAILBOX work first, so a FIFO present never overtakes an image the OS
      // still holds for the next vblank.
      if(s->mailbox || s->queued){mailbox_service(s);surface_unlock(s);continue;}
      if(!s->head && s->stop){surface_unlock(s);return 0;}
      struct pin_present *p=s->head;s->head=p->next;if(!s->head)s->tail=NULL;
      surface_unlock(s);
      VkResult result=VK_SUCCESS;
      for(uint32_t i=0;i<p->wait_count && !result;i++)
         result=pinstant_vk_sync_payload_wait(p->waits[i],UINT64_MAX);
      if(!result) {
         int64_t status=VK_ERROR_DEVICE_LOST;
         if(t->main_call(present_on_main,p,&status))result=VK_ERROR_DEVICE_LOST;
         else result=(VkResult)status;
      }
      pinstant_vk_sync_submit_finish(p->wait_count,p->waits);p->waits=NULL;
      surface_lock(s);
      if(result && p->chain->images[p->index].state==PRESENT_PENDING)
         p->chain->images[p->index].state=AVAILABLE;
      if(result && result!=VK_ERROR_OUT_OF_DATE_KHR)s->present_error=result;
      --p->chain->pending;surface_notify(s);surface_unlock(s);
   }
}
static void surface_unref(struct pin_surface *s) {
   if(--s->refs)return;
   if(fullscreen==s)fullscreen=NULL;
   if(s->thread_started) {
      surface_lock(s);s->stop=true;surface_notify(s);surface_unlock(s);
      if(thrd_join(s->presenter,NULL)!=thrd_success)abort();
   }
   VkAllocationCallbacks alloc=s->alloc;
   vk_object_base_finish(&s->base);vk_free(&alloc,s);
}
VkResult pinstant_vk_surface_create(VkInstance instance,uint32_t w,uint32_t h,VkSurfaceKHR *out) {
   if(!main_context() || !out)return VK_ERROR_INITIALIZATION_FAILED;
   *out=VK_NULL_HANDLE;
   if(fullscreen)return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
   VK_FROM_HANDLE(vk_instance,inst,instance);
   struct pin_display_info display={.size=sizeof(display)};
   if(pinstant_v3d_display_info(&display))return VK_ERROR_INITIALIZATION_FAILED;
   if(!w && !h){w=display.width;h=display.height;}
   if(!extent_ok(w,h))return VK_ERROR_INITIALIZATION_FAILED;
   struct pin_surface *s=vk_zalloc(&inst->alloc,sizeof(*s),8,VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if(!s)return VK_ERROR_OUT_OF_HOST_MEMORY;
   vk_object_base_instance_init(inst,&s->base,VK_OBJECT_TYPE_SURFACE_KHR);
   s->instance=inst;s->alloc=inst->alloc;s->extent=(VkExtent2D){w,h};s->generation=1;s->refs=1;
   const struct pin_threads_api *t=pinstant_v3d_threads();
   struct pin_thread_caps caps={.size=sizeof(caps)};
   s->async_present=t->query && !t->query(&caps) &&
      (caps.flags & PIN_THREAD_MAIN_CALL_DISPLAY);
   // MAILBOX needs the presenter thread and an OS that can queue a commit
   // for the next vblank and report when it got there.
   s->queued_commit=s->async_present && display.size>=offsetof(struct pin_display_info,commit_flags)+sizeof(display.commit_flags) &&
      (display.commit_flags & (PIN_COMMIT_NOWAIT|PIN_COMMIT_POLL))==(PIN_COMMIT_NOWAIT|PIN_COMMIT_POLL);
   fullscreen=s;*out=pin_surface_to_handle(s);return VK_SUCCESS;
}
VkResult pinstant_vk_surface_resize(VkInstance instance,VkSurfaceKHR surface,uint32_t w,uint32_t h) {
   VK_FROM_HANDLE(vk_instance,inst,instance);
   struct pin_surface *s=pin_surface_from_handle(surface);
   if(!main_context() || !s || s->instance!=inst || s->destroyed || !extent_ok(w,h))return VK_ERROR_SURFACE_LOST_KHR;
   surface_lock(s);
   if(s->extent.width!=w || s->extent.height!=h) {
      if(s->generation==UINT64_MAX){surface_unlock(s);return VK_ERROR_SURFACE_LOST_KHR;}
      s->extent=(VkExtent2D){w,h};s->generation++;
   }
   surface_notify(s);surface_unlock(s);
   return VK_SUCCESS;
}
struct destroy_surface_call {VkInstance instance;VkSurfaceKHR surface;const VkAllocationCallbacks *allocator;};
static int64_t destroy_surface_on_main(void *arg) {
   struct destroy_surface_call *c=arg;
   v3dv_DestroySurfaceKHR(c->instance,c->surface,c->allocator);return 0;
}
VKAPI_ATTR void VKAPI_CALL
v3dv_DestroySurfaceKHR(VkInstance instance,VkSurfaceKHR surface,const VkAllocationCallbacks *allocator) {
   (void)instance;(void)allocator;
   struct pin_surface *s=pin_surface_from_handle(surface);
   if(!s)return;
   if(!main_context()) {
      struct destroy_surface_call call={instance,surface,allocator};int64_t result;
      if(pinstant_v3d_threads()->main_call(destroy_surface_on_main,&call,&result))abort();
      return;
   }
   surface_lock(s);s->destroyed=true;surface_notify(s);surface_unlock(s);
   if(fullscreen==s)fullscreen=NULL;
   surface_unref(s);
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_GetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice physical,uint32_t family,VkSurfaceKHR surface,VkBool32 *supported) {
   V3DV_FROM_HANDLE(v3dv_physical_device,pdev,physical);
   struct pin_surface *s=pin_surface_from_handle(surface);
   if(!s || s->destroyed || s->instance!=pdev->vk.instance)return VK_ERROR_SURFACE_LOST_KHR;
   *supported=family==0;return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_GetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,VkSurfaceCapabilitiesKHR *caps) {
   VkBool32 supported;VkResult r=v3dv_GetPhysicalDeviceSurfaceSupportKHR(physical,0,surface,&supported);
   if(r)return r;
   struct pin_surface *s=pin_surface_from_handle(surface);
   *caps=(VkSurfaceCapabilitiesKHR){.minImageCount=2,.maxImageCount=3,.currentExtent=s->extent,
      .minImageExtent=s->extent,.maxImageExtent=s->extent,.maxImageArrayLayers=1,
      .supportedTransforms=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,.currentTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
      .supportedCompositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
      .supportedUsageFlags=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,uint32_t *count,VkSurfaceFormatKHR *formats) {
   VkBool32 supported;VkResult r=v3dv_GetPhysicalDeviceSurfaceSupportKHR(physical,0,surface,&supported);
   if(r)return r;
   const VkSurfaceFormatKHR values[]={{VK_FORMAT_B8G8R8A8_UNORM,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
                                    {VK_FORMAT_B8G8R8A8_SRGB,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}};
   if(!formats){*count=2;return VK_SUCCESS;}
   uint32_t n=MIN2(*count,2);memcpy(formats,values,n*sizeof(*formats));*count=n;
   return n<2?VK_INCOMPLETE:VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_GetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,uint32_t *count,VkPresentModeKHR *modes) {
   VkBool32 supported;VkResult r=v3dv_GetPhysicalDeviceSurfaceSupportKHR(physical,0,surface,&supported);
   if(r)return r;
   struct pin_surface *s=pin_surface_from_handle(surface);
   const VkPresentModeKHR values[]={VK_PRESENT_MODE_FIFO_KHR,VK_PRESENT_MODE_MAILBOX_KHR};
   uint32_t have=s->queued_commit?2:1;
   if(!modes){*count=have;return VK_SUCCESS;}
   uint32_t n=MIN2(*count,have);memcpy(modes,values,n*sizeof(*modes));*count=n;
   return n<have?VK_INCOMPLETE:VK_SUCCESS;
}
static void release_images(struct pin_swapchain *c) {
   VkDevice device=v3dv_device_to_handle(c->dev);
   for(uint32_t i=0;i<c->count;i++) {
      if(c->images[i].image)c->dev->vk.dispatch_table.DestroyImage(device,c->images[i].image,&c->alloc);
      if(c->images[i].memory)c->dev->vk.dispatch_table.FreeMemory(device,c->images[i].memory,&c->alloc);
   }
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_CreateSwapchainKHR(VkDevice device,const VkSwapchainCreateInfoKHR *info,const VkAllocationCallbacks *allocator,VkSwapchainKHR *out) {
   V3DV_FROM_HANDLE(v3dv_device,dev,device);
   struct pin_surface *s=pin_surface_from_handle(info->surface);
   struct pin_swapchain *old=pin_swapchain_from_handle(info->oldSwapchain);
   *out=VK_NULL_HANDLE;
   if(!main_context())return VK_ERROR_INITIALIZATION_FAILED;
   if(!s || s->destroyed || s->instance!=dev->vk.physical->instance)return VK_ERROR_SURFACE_LOST_KHR;
   if(old && (old->dev!=dev || old->surface!=s || old->retired))return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
   if(!old && s->active)return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
   if(old)old->retired=true; // retirement applies even when creation fails
   VkResult r=pinstant_vk_sync_domain_status(dev->native_sync_domain);if(r)return r;
   if(info->flags || info->pNext || info->minImageCount<2 || info->minImageCount>3 ||
      info->imageArrayLayers!=1 || info->imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
      (info->imageFormat!=VK_FORMAT_B8G8R8A8_UNORM && info->imageFormat!=VK_FORMAT_B8G8R8A8_SRGB) ||
      !info->imageUsage ||
      (info->imageUsage&~(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) ||
      info->imageSharingMode!=VK_SHARING_MODE_EXCLUSIVE ||
      info->preTransform!=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR || info->compositeAlpha!=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ||
      (info->presentMode!=VK_PRESENT_MODE_FIFO_KHR &&
       !(info->presentMode==VK_PRESENT_MODE_MAILBOX_KHR && s->queued_commit)))return VK_ERROR_FEATURE_NOT_PRESENT;
   if(info->imageExtent.width!=s->extent.width || info->imageExtent.height!=s->extent.height)return VK_ERROR_OUT_OF_DATE_KHR;
   const VkAllocationCallbacks *a=allocator?allocator:&dev->vk.alloc;
   struct pin_swapchain *c=vk_zalloc(a,sizeof(*c),8,VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if(!c)return VK_ERROR_OUT_OF_HOST_MEMORY;
   vk_object_base_init(&dev->vk,&c->base,VK_OBJECT_TYPE_SWAPCHAIN_KHR);
   c->dev=dev;c->surface=s;c->alloc=*a;c->count=info->minImageCount;c->extent=info->imageExtent;c->generation=s->generation;
   // One on screen, one held by the OS for the next vblank, one waiting to
   // replace it and one to render: fewer would pace the application to vblank.
   c->mailbox=info->presentMode==VK_PRESENT_MODE_MAILBOX_KHR;
   // On screen, held by the OS, two waiting, one being rendered.
   if(c->mailbox)c->count=5;
   struct wsi_image_create_info wsi={.sType=VK_STRUCTURE_TYPE_WSI_IMAGE_CREATE_INFO_MESA,.scanout=true};
   for(uint32_t i=0;i<c->count;i++) {
      VkImageCreateInfo image={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.pNext=&wsi,.imageType=VK_IMAGE_TYPE_2D,
         .format=info->imageFormat,.extent={c->extent.width,c->extent.height,1},.mipLevels=1,.arrayLayers=1,
         .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,.usage=info->imageUsage,
         .sharingMode=VK_SHARING_MODE_EXCLUSIVE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
      r=dev->vk.dispatch_table.CreateImage(device,&image,a,&c->images[i].image);if(r)goto fail;
      VkMemoryRequirements req;dev->vk.dispatch_table.GetImageMemoryRequirements(device,c->images[i].image,&req);
      uint32_t type=0;while(type<32 && !(req.memoryTypeBits&(1u<<type)))type++;
      if(type==32){r=VK_ERROR_OUT_OF_DEVICE_MEMORY;goto fail;}
      VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
      r=dev->vk.dispatch_table.AllocateMemory(device,&alloc,a,&c->images[i].memory);if(r)goto fail;
      r=dev->vk.dispatch_table.BindImageMemory(device,c->images[i].image,c->images[i].memory,0);if(r)goto fail;
      // This is an internal query of scanout backing, not an application query
      // of an optimal image. Mesa's private WSI flag requests raster storage.
      VkImageSubresource2KHR sub={.sType=VK_STRUCTURE_TYPE_IMAGE_SUBRESOURCE_2_KHR,.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0}};
      VkSubresourceLayout2KHR layout={.sType=VK_STRUCTURE_TYPE_SUBRESOURCE_LAYOUT_2_KHR};
      v3dv_GetImageSubresourceLayout2KHR(device,c->images[i].image,&sub,&layout);
      c->images[i].layout=layout.subresourceLayout;
      struct v3dv_image *native=v3dv_image_from_handle(c->images[i].image);
      if(native->tiled || c->images[i].layout.rowPitch>UINT32_MAX || c->images[i].layout.offset>UINT32_MAX) {
         r=VK_ERROR_FORMAT_NOT_SUPPORTED;goto fail;
      }
   }
   surface_lock(s);s->refs++;s->active=c;surface_unlock(s);
   *out=pin_swapchain_to_handle(c);return VK_SUCCESS;
fail:
   release_images(c);vk_object_base_finish(&c->base);vk_free(a,c);return r;
}
static int64_t detach_chain_on_main(void *arg) {
   struct pin_swapchain *c=arg;struct pin_surface *s=c->surface;
   surface_lock(s);
   bool detach=s->displayed==c && scanning_surface==s;
   if(s->displayed==c)s->displayed=NULL;
   if(detach)scanning_surface=NULL;
   if(s->active==c)s->active=NULL;
   surface_unlock(s);
   if(detach && pinstant_v3d_display_commit(NULL))abort();
   return 0;
}
static int64_t unref_on_main(void *arg) {surface_unref(arg);return 0;}
static void call_main(int64_t (*fn)(void *),void *arg) {
   if(main_context()){fn(arg);return;}
   int64_t result;
   if(pinstant_v3d_threads()->main_call(fn,arg,&result))abort();
}
VKAPI_ATTR void VKAPI_CALL
v3dv_DestroySwapchainKHR(VkDevice device,VkSwapchainKHR chain,const VkAllocationCallbacks *allocator) {
   (void)device;(void)allocator;
   struct pin_swapchain *c=pin_swapchain_from_handle(chain);if(!c)return;
   struct pin_surface *s=c->surface;
   surface_lock(s);c->destroying=true;
   // Wait on the caller, never inside a serialized main_call callback:
   // the presenter may still need that context to retire its queued frames.
   while(c->pending)
      if(pin_thread_cond_wait(pinstant_v3d_threads(),&s->changed,&s->mutex,UINT64_MAX))abort();
   surface_unlock(s);
   call_main(detach_chain_on_main,c);
   release_images(c);VkAllocationCallbacks a=c->alloc;
   vk_object_base_finish(&c->base);vk_free(&a,c);call_main(unref_on_main,s);
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_GetSwapchainImagesKHR(VkDevice device,VkSwapchainKHR chain,uint32_t *count,VkImage *images) {
   struct pin_swapchain *c=pin_swapchain_from_handle(chain);
   if(c->dev!=v3dv_device_from_handle(device))return VK_ERROR_UNKNOWN;
   if(!images){*count=c->count;return VK_SUCCESS;}
   uint32_t n=MIN2(*count,c->count);for(uint32_t i=0;i<n;i++)images[i]=c->images[i].image;
   *count=n;return n<c->count?VK_INCOMPLETE:VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_AcquireNextImageKHR(VkDevice device,VkSwapchainKHR chain,uint64_t timeout,VkSemaphore semaphore,VkFence fence,uint32_t *index) {
   struct pin_swapchain *c=pin_swapchain_from_handle(chain);struct v3dv_device *dev=c->dev;
   if(!main_context() || dev!=v3dv_device_from_handle(device) || !index || (!semaphore && !fence))return VK_ERROR_UNKNOWN;
   const struct pin_threads_api *t=pinstant_v3d_threads();uint64_t start=t->clock_us();
   for(;;) {
      VkResult r=pinstant_vk_sync_domain_status(dev->native_sync_domain);if(r)return r;
      struct pin_surface *s=c->surface;surface_lock(s);
      if(s->destroyed){surface_unlock(s);return VK_ERROR_SURFACE_LOST_KHR;}
      if(c->retired || c->destroying || c->generation!=s->generation){surface_unlock(s);return VK_ERROR_OUT_OF_DATE_KHR;}
      if(s->present_error){r=s->present_error;surface_unlock(s);return r;}
      for(uint32_t n=0;n<c->count;n++) {
         uint32_t i=(c->next+n)%c->count;
         if(c->images[i].state!=AVAILABLE)continue;
         c->images[i].state=ACQUIRED;c->next=(i+1)%c->count;
         surface_unlock(s); // sync operations can pump OS main requests
         if(semaphore) {
            VK_FROM_HANDLE(vk_semaphore,sem,semaphore);
            r=vk_sync_signal(&dev->vk,vk_semaphore_get_active_sync(sem),0);if(r)return r;
         }
         if(fence) {
            VK_FROM_HANDLE(vk_fence,f,fence);
            r=vk_sync_signal(&dev->vk,vk_fence_get_active_sync(f),0);if(r)return r;
         }
         *index=i;return VK_SUCCESS;
      }
      if(!timeout){surface_unlock(s);return VK_NOT_READY;}
      uint64_t elapsed=t->clock_us()-start;
      uint64_t limit=timeout==UINT64_MAX?UINT64_MAX:timeout/1000+(timeout%1000!=0);
      if(limit!=UINT64_MAX && elapsed>=limit){surface_unlock(s);return VK_TIMEOUT;}
      int wait_result=pin_thread_cond_wait(t,&s->changed,&s->mutex,limit==UINT64_MAX?UINT64_MAX:limit-elapsed);
      surface_unlock(s);
      if(wait_result && wait_result!=PIN_E_AGAIN && wait_result!=PIN_E_TIMEDOUT)return VK_ERROR_DEVICE_LOST;
   }
}
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_QueuePresentKHR(VkQueue queue,const VkPresentInfoKHR *info) {
   VK_FROM_HANDLE(vk_queue,q,queue);struct v3dv_device *dev=container_of(q->base.device,struct v3dv_device,vk);
   if(!main_context() || info->swapchainCount!=1 || info->pNext)return VK_ERROR_FEATURE_NOT_PRESENT;
   struct pin_swapchain *c=pin_swapchain_from_handle(info->pSwapchains[0]);uint32_t i=info->pImageIndices[0];
   if(c->dev!=dev || i>=c->count)return VK_ERROR_UNKNOWN;
   struct pin_surface *s=c->surface;surface_lock(s);
   bool acquired=c->images[i].state==ACQUIRED && !c->destroying;
   surface_unlock(s);if(!acquired)return VK_ERROR_UNKNOWN;
   if(s->async_present && !s->thread_started) {
      if(thrd_create(&s->presenter,presenter_main,s)!=thrd_success)return VK_ERROR_OUT_OF_HOST_MEMORY;
      s->thread_started=true;
   }
   struct vk_sync **waits=calloc(info->waitSemaphoreCount,sizeof(*waits));
   if(info->waitSemaphoreCount && !waits)return VK_ERROR_OUT_OF_HOST_MEMORY;
   for(uint32_t n=0;n<info->waitSemaphoreCount;n++) {
      VK_FROM_HANDLE(vk_semaphore,sem,info->pWaitSemaphores[n]);waits[n]=vk_semaphore_get_active_sync(sem);
   }
   struct pinstant_vk_sync_payload **payloads=NULL;
   VkResult r=pinstant_vk_sync_present_prepare(dev->native_sync_domain,info->waitSemaphoreCount,waits,&payloads);
   free(waits);if(r)goto result;
   surface_lock(s);
   struct pin_present *p=&c->images[i].present;
   *p=(struct pin_present){.chain=c,.index=i,.wait_count=info->waitSemaphoreCount,.waits=payloads};
   c->images[i].state=PRESENT_PENDING;++c->pending;
   struct pin_present *dropped=NULL;
   if(c->mailbox) {
      // The newest image and the one before it wait; anything older that
      // nobody has started to display is dropped. Rendering may still be
      // running on either; ordinary queue order covers reuse.
      dropped=s->older;s->older=s->mailbox;s->mailbox=p;
      if(dropped){dropped->chain->images[dropped->index].state=AVAILABLE;--dropped->chain->pending;}
   } else if(s->async_present) {
      if(s->tail)s->tail->next=p;else s->head=p;s->tail=p;
   }
   if(s->destroyed)r=VK_ERROR_SURFACE_LOST_KHR;
   else if(c->generation!=s->generation)r=VK_ERROR_OUT_OF_DATE_KHR;
   else if(s->present_error)r=s->present_error;
   struct pinstant_vk_sync_payload **dropped_waits=dropped?dropped->waits:NULL;
   uint32_t dropped_count=dropped?dropped->wait_count:0;
   if(dropped)dropped->waits=NULL;
   surface_notify(s);surface_unlock(s);
   if(dropped)pinstant_vk_sync_submit_finish(dropped_count,dropped_waits);
   if(!s->async_present) {
      VkResult completed=VK_SUCCESS;
      for(uint32_t n=0;n<p->wait_count && !completed;n++)
         completed=pinstant_vk_sync_payload_wait(p->waits[n],UINT64_MAX);
      if(!completed)completed=(VkResult)present_on_main(p);
      pinstant_vk_sync_submit_finish(p->wait_count,p->waits);p->waits=NULL;
      surface_lock(s);
      if(completed && c->images[i].state==PRESENT_PENDING)c->images[i].state=AVAILABLE;
      --c->pending;surface_notify(s);surface_unlock(s);
      if(completed)r=completed;
   } else {
      const struct pin_threads_api *t=pinstant_v3d_threads();
      if(t->yield)t->yield(); // outer lifecycle boundary, after callbacks return
   }
result:
   if(info->pResults)info->pResults[0]=r;
   return r;
}
VkResult v3dv_wsi_init(struct v3dv_physical_device *pdev) {pdev->vk.wsi_device=NULL;return VK_SUCCESS;}
void v3dv_wsi_finish(struct v3dv_physical_device *pdev) {(void)pdev;}
