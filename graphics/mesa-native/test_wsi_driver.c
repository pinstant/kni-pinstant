/* SPDX-License-Identifier: MIT
 * Actual native Mesa WSI + runtime, deterministic GPU fences/display latch.
 * GPU command execution/pixels are mocked; hardware proof is separate.
 */
#define main queue_contract_main
#include "test_queue_driver.c"
#undef main
#include <string.h>
extern VkResult pinstant_vk_surface_create(VkInstance,uint32_t,uint32_t,VkSurfaceKHR *);
extern VkResult pinstant_vk_surface_resize(VkInstance,VkSurfaceKHR,uint32_t,uint32_t);
#define WSI_FUNCS(X) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
 X(GetPhysicalDeviceSurfacePresentModesKHR) X(GetPhysicalDeviceSurfaceSupportKHR) X(CreateSwapchainKHR) \
 X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR) X(DestroySurfaceKHR) \
 X(CmdPipelineBarrier) X(ResetCommandBuffer)
WSI_FUNCS(DECL)
static VkDevice test_device;
static VkSwapchainKHR test_chain;
static VkFence latch_fence;
static atomic_uint scanning,display_calls,detaches;
static uint32_t latched_handles[64];
static atomic_int check_latch;
static int async_mode;
static int query_caps(struct pin_thread_caps *caps) {
    *caps=(struct pin_thread_caps){.size=sizeof(*caps),.flags=async_mode?PIN_THREAD_MAIN_CALL_DISPLAY:0};return 0;
}
// The fake OS: one commit may be queued for the next "vblank", which arrives
// only when the test grants a latch token. os_commit_flags=0 is an older OS.
static uint64_t os_commit_flags=PIN_COMMIT_WAIT|PIN_COMMIT_NOWAIT|PIN_COMMIT_POLL;
static atomic_uint queued_handle,latch_tokens,nowait_calls;
static uint32_t nowait_handles[64];
static int display_info(struct pin_display_info *info) {
    *info=(struct pin_display_info){.size=sizeof(*info),.width=1920,.height=1080,.commit_flags=os_commit_flags};return 0;
}
static void latch_queued(void) {
    scanning=atomic_load(&queued_handle);latched_handles[atomic_load(&display_calls)]=scanning;
    atomic_store(&queued_handle,0);display_calls++;
}
static int display_commit(const struct pin_plane *p,uint32_t n,uint32_t flags) {
    assert(context()==0);
    if(flags==PIN_COMMIT_POLL) {
        assert(os_commit_flags);
        if(!atomic_load(&queued_handle))return 0;
        if(!atomic_load(&latch_tokens))return PIN_E_AGAIN;
        latch_tokens--;latch_queued();return 0;
    }
    if(flags==PIN_COMMIT_NOWAIT) {
        assert(os_commit_flags && p && n==1 && p->bo_handle && bos[p->bo_handle].map);
        if(atomic_load(&queued_handle))return PIN_E_AGAIN;
        // Neither the image on screen nor one already queued is handed over again.
        assert(p->bo_handle!=scanning);
        nowait_handles[atomic_load(&nowait_calls)%64]=p->bo_handle;
        atomic_store(&queued_handle,p->bo_handle);nowait_calls++;return 0;
    }
    assert(flags==PIN_COMMIT_WAIT);
    if(atomic_load(&queued_handle))latch_queued();   // a waiting commit settles a queued one first
    if(!p){assert(!n);scanning=0;detaches++;return 0;}
    assert(n==1 && p->bo_handle && p->bo_handle<=bo_count && bos[p->bo_handle].map);
    assert((uint64_t)p->pitch*p->src_h+p->bo_offset<=bos[p->bo_handle].size);
    assert(p->format==PIN_FMT_XRGB8888 && p->src_w>=64 && p->src_h>=64);
    if(check_latch) {
        // While the display callback has NOT returned/latching has NOT
        // completed, neither the old front nor the new target may be acquired.
        uint32_t index=UINT32_MAX;
        assert(fAcquireNextImageKHR(test_device,test_chain,0,VK_NULL_HANDLE,latch_fence,&index)==VK_NOT_READY);
        assert(index==UINT32_MAX && fGetFenceStatus(test_device,latch_fence)==VK_NOT_READY);
    }
    scanning=p->bo_handle;latched_handles[atomic_load(&display_calls)]=p->bo_handle;display_calls++;return 0;
}
static int safe_release(uint32_t h) {assert(h!=scanning && h!=atomic_load(&queued_handle));return release(h);}
static void wait_for(atomic_uint *value,unsigned want) {
    uint64_t end=clock_us()+2000000;
    while(atomic_load(value)!=want && clock_us()<end)usleep(50);
    assert(atomic_load(value)==want);
}
static void *open_gpu(void *unused) {
    (void)unused;usleep(20000);assert(!display_calls);atomic_store(&gate,1);return NULL;
}
static atomic_int destroy_done;
static void *destroy_pending(void *unused) {
    (void)unused;fDestroySwapchainKHR(test_device,test_chain,NULL);
    atomic_store(&destroy_done,1);return NULL;
}
static unsigned alloc_attempt,alloc_fail,alloc_live;
struct allocation {void *base;size_t size;};
static void *allocate(void *u,size_t size,size_t alignment,VkSystemAllocationScope scope) {
    (void)u;(void)scope;
    if(++alloc_attempt==alloc_fail)return NULL;
    if(alignment<sizeof(void*))alignment=sizeof(void*);
    void *raw=malloc(size+alignment+sizeof(struct allocation));assert(raw);
    uintptr_t addr=((uintptr_t)raw+sizeof(struct allocation)+alignment-1)&~(alignment-1);
    struct allocation *a=(void *)(addr-sizeof(*a));*a=(struct allocation){raw,size};alloc_live++;return (void*)addr;
}
static void deallocate(void *u,void *p) {
    (void)u;if(!p)return;struct allocation *a=(void*)((uintptr_t)p-sizeof(*a));free(a->base);assert(alloc_live);alloc_live--;
}
static void *reallocate(void *u,void *old,size_t size,size_t alignment,VkSystemAllocationScope scope) {
    if(!size){deallocate(u,old);return NULL;}
    void *p=allocate(u,size,alignment,scope);if(!p)return NULL;
    if(old){struct allocation *a=(void*)((uintptr_t)old-sizeof(*a));memcpy(p,old,size<a->size?size:a->size);deallocate(u,old);}return p;
}
int main(void) {
    async_mode=getenv("PINSTANT_TEST_ASYNC")!=NULL;threads.query=query_caps;
    main_thread=pthread_self();atomic_store(&lose_gpu,0);atomic_store(&gate,1);
    struct pin_abi api={.abi_major=PIN_ABI_MAJOR,.size=sizeof(api),.gpu_get_param=param,.gpu_bo_create=create,
        .gpu_bo_free=safe_release,.gpu_bo_info=info,.gpu_submit_cl=ordinary_submit,.gpu_wait=ordinary_wait,
        .gpu_wait_bo=wait_bo,.display_info=display_info,.display_commit=display_commit};
    assert(!pinstant_v3d_init_threaded(&api,&threads));
    PFN_vkGetInstanceProcAddr get=vk_icdGetInstanceProcAddr;
    fCreateInstance=(PFN_vkCreateInstance)get(NULL,"vkCreateInstance");assert(fCreateInstance);
    const char *surface_ext=VK_KHR_SURFACE_EXTENSION_NAME;
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.enabledExtensionCount=1,.ppEnabledExtensionNames=&surface_ext};
    VkInstance instance;CHECK(fCreateInstance(&ci,NULL,&instance));FUNCS(LOAD) WSI_FUNCS(LOAD)
    uint32_t count=1;VkPhysicalDevice gpu;CHECK(fEnumeratePhysicalDevices(instance,&count,&gpu));
    VkSurfaceKHR surface,other;CHECK(pinstant_vk_surface_create(instance,320,240,&surface));
    assert(pinstant_vk_surface_create(instance,320,240,&other)==VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
    VkBool32 supported;CHECK(fGetPhysicalDeviceSurfaceSupportKHR(gpu,0,surface,&supported));assert(supported);
    CHECK(fGetPhysicalDeviceSurfaceSupportKHR(gpu,1,surface,&supported));assert(!supported);
    VkSurfaceCapabilitiesKHR caps;CHECK(fGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu,surface,&caps));
    assert(caps.minImageCount==2 && caps.maxImageCount==3 && caps.currentExtent.width==320);
    assert(caps.supportedUsageFlags==(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
    count=0;CHECK(fGetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,&count,NULL));assert(count==2);
    VkSurfaceFormatKHR format;count=1;assert(fGetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,&count,&format)==VK_INCOMPLETE && count==1);
    // FIFO is always first; MAILBOX only with the presenter thread and an OS that queues commits.
    VkPresentModeKHR mode,modes[3];count=0;CHECK(fGetPhysicalDeviceSurfacePresentModesKHR(gpu,surface,&count,NULL));assert(count==(async_mode?2u:1u));
    count=1;assert(fGetPhysicalDeviceSurfacePresentModesKHR(gpu,surface,&count,&mode)==(async_mode?VK_INCOMPLETE:VK_SUCCESS));assert(count==1 && mode==VK_PRESENT_MODE_FIFO_KHR);
    count=3;CHECK(fGetPhysicalDeviceSurfacePresentModesKHR(gpu,surface,&count,modes));
    assert(count==(async_mode?2u:1u) && modes[0]==VK_PRESENT_MODE_FIFO_KHR && (!async_mode || modes[1]==VK_PRESENT_MODE_MAILBOX_KHR));
    float priority=1;VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueCount=1,.pQueuePriorities=&priority};
    const char *chain_ext=VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi,.enabledExtensionCount=1,.ppEnabledExtensionNames=&chain_ext};
    VkDevice device;CHECK(fCreateDevice(gpu,&di,NULL,&device));test_device=device;VkQueue queue;fGetDeviceQueue(device,0,0,&queue);
    VkSwapchainCreateInfoKHR sc={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,.surface=surface,.minImageCount=2,
        .imageFormat=VK_FORMAT_B8G8R8A8_UNORM,.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,.imageExtent={320,240},
        .imageArrayLayers=1,.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,
        .preTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,.presentMode=VK_PRESENT_MODE_FIFO_KHR};
    VkSwapchainKHR chain;
    sc.imageUsage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;CHECK(fCreateSwapchainKHR(device,&sc,NULL,&chain));fDestroySwapchainKHR(device,chain,NULL);
    sc.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;assert(fCreateSwapchainKHR(device,&sc,NULL,&chain)==VK_ERROR_FEATURE_NOT_PRESENT);
    sc.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if(!async_mode){sc.presentMode=VK_PRESENT_MODE_MAILBOX_KHR;assert(fCreateSwapchainKHR(device,&sc,NULL,&chain)==VK_ERROR_FEATURE_NOT_PRESENT);}
    sc.presentMode=VK_PRESENT_MODE_IMMEDIATE_KHR;assert(fCreateSwapchainKHR(device,&sc,NULL,&chain)==VK_ERROR_FEATURE_NOT_PRESENT);
    sc.presentMode=VK_PRESENT_MODE_FIFO_KHR;
    CHECK(fCreateSwapchainKHR(device,&sc,NULL,&chain));test_chain=chain;
    VkSwapchainKHR duplicate;assert(fCreateSwapchainKHR(device,&sc,NULL,&duplicate)==VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
    count=0;CHECK(fGetSwapchainImagesKHR(device,chain,&count,NULL));assert(count==2);
    VkImage images[3];count=1;assert(fGetSwapchainImagesKHR(device,chain,&count,images)==VK_INCOMPLETE && count==1);
    count=3;CHECK(fGetSwapchainImagesKHR(device,chain,&count,images));assert(count==2 && images[0]!=images[1]);
    VkFence acquire,render;VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    CHECK(fCreateFence(device,&fi,NULL,&acquire));CHECK(fCreateFence(device,&fi,NULL,&render));CHECK(fCreateFence(device,&fi,NULL,&latch_fence));
    VkSemaphore ready,finished;VkSemaphoreCreateInfo si={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CHECK(fCreateSemaphore(device,&si,NULL,&ready));CHECK(fCreateSemaphore(device,&si,NULL,&finished));
    VkBuffer buffer;VkBufferCreateInfo bi={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=4096,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    CHECK(fCreateBuffer(device,&bi,NULL,&buffer));VkMemoryRequirements req;fGetBufferMemoryRequirements(device,buffer,&req);
    VkDeviceMemory memory;VkMemoryAllocateInfo mi={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size};
    CHECK(fAllocateMemory(device,&mi,NULL,&memory));CHECK(fBindBufferMemory(device,buffer,memory,0));
    VkCommandPool pool;VkCommandPoolCreateInfo pi={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    CHECK(fCreateCommandPool(device,&pi,NULL,&pool));VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.commandBufferCount=1};CHECK(fAllocateCommandBuffers(device,&ai,&cmd));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    for(unsigned frame=0;frame<20;frame++) {
        uint32_t index;CHECK(fResetFences(device,1,&acquire));CHECK(fResetFences(device,1,&render));
        CHECK(fAcquireNextImageKHR(device,chain,1000000000,ready,acquire,&index));assert(fGetFenceStatus(device,acquire)==VK_SUCCESS);
        if(frame)assert(index!=(frame-1)%2); // the currently scanning image is retained
        CHECK(fResetCommandBuffer(cmd,0));VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};CHECK(fBeginCommandBuffer(cmd,&begin));
        fCmdFillBuffer(cmd,buffer,0,4096,0x12345678);
        VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=images[index],.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        fCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,NULL,0,NULL,1,&barrier);CHECK(fEndCommandBuffer(cmd));
        VkSubmitInfo submit_info={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&ready,.pWaitDstStageMask=&stage,
            .commandBufferCount=1,.pCommandBuffers=&cmd,.signalSemaphoreCount=1,.pSignalSemaphores=&finished};
        atomic_store(&gate,frame?1:0);CHECK(fQueueSubmit(queue,1,&submit_info,render));
        pthread_t opener;if(!frame && !async_mode)assert(!pthread_create(&opener,NULL,open_gpu,NULL));
        check_latch=frame>0;
        VkResult per=VK_ERROR_UNKNOWN;VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&finished,
            .swapchainCount=1,.pSwapchains=&chain,.pImageIndices=&index,.pResults=&per};
        CHECK(fQueuePresentKHR(queue,&present));assert(per==VK_SUCCESS);
        if(!frame && async_mode) {
            // There is no producer capable of opening the GPU gate until
            // QueuePresent has returned. A synchronous implementation hangs.
            assert(!atomic_load(&gate) && !atomic_load(&display_calls));
            assert(!pthread_create(&opener,NULL,open_gpu,NULL));
        }
        if(async_mode) {
            uint64_t end=clock_us()+2000000;
            while(atomic_load(&display_calls)<frame+1 && clock_us()<end)usleep(50);
            assert(atomic_load(&display_calls)==frame+1);
        }
        check_latch=0;
        if(!frame)assert(!pthread_join(opener,NULL));
        CHECK(fWaitForFences(device,1,&render,VK_TRUE,2000000000));
    }
    assert(display_calls==20 && scanning);
    // Exhaustion/timeouts do not signal the supplied fence or alter index.
    uint32_t held,index=UINT32_MAX;CHECK(fResetFences(device,1,&acquire));CHECK(fAcquireNextImageKHR(device,chain,1000000000,VK_NULL_HANDLE,acquire,&held));
    assert(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,latch_fence,&index)==VK_NOT_READY && index==UINT32_MAX);
    uint64_t before=clock_us();assert(fAcquireNextImageKHR(device,chain,2000000,VK_NULL_HANDLE,latch_fence,&index)==VK_TIMEOUT);
    assert(clock_us()>=before+2000 && fGetFenceStatus(device,latch_fence)==VK_NOT_READY);
    // Resize retires acquisition; rebuilding can coexist with the old front.
    CHECK(pinstant_vk_surface_resize(instance,surface,384,256));
    assert(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,latch_fence,&index)==VK_ERROR_OUT_OF_DATE_KHR);
    sc.oldSwapchain=chain;sc.imageExtent=(VkExtent2D){384,256};sc.imageFormat=VK_FORMAT_B8G8R8A8_SRGB;
    VkSwapchainKHR replacement;CHECK(fCreateSwapchainKHR(device,&sc,NULL,&replacement));
    assert(scanning && !detaches);fDestroySwapchainKHR(device,chain,NULL);assert(!scanning && detaches==1);
    chain=replacement;sc.oldSwapchain=chain;
    // Fault-inject every early custom-allocation point, preserving old-chain
    // retirement even on failure and releasing every partially built object.
    VkAllocationCallbacks callbacks={.pfnAllocation=allocate,.pfnReallocation=reallocate,.pfnFree=deallocate};
    for(unsigned point=1;point<=12;point++) {
        alloc_attempt=alloc_live=0;alloc_fail=point;VkSwapchainKHR next;
        VkResult result=fCreateSwapchainKHR(device,&sc,&callbacks,&next);
        assert(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,latch_fence,&index)==VK_ERROR_OUT_OF_DATE_KHR);
        fDestroySwapchainKHR(device,chain,NULL);
        if(result==VK_SUCCESS)fDestroySwapchainKHR(device,next,&callbacks);
        else assert(result==VK_ERROR_OUT_OF_HOST_MEMORY || result==VK_ERROR_OUT_OF_DEVICE_MEMORY);
        assert(!alloc_live);sc.oldSwapchain=VK_NULL_HANDLE;CHECK(fCreateSwapchainKHR(device,&sc,NULL,&chain));sc.oldSwapchain=chain;
    }
    fDestroySwapchainKHR(device,chain,NULL);fDestroySurfaceKHR(instance,surface,NULL);
    CHECK(pinstant_vk_surface_create(instance,320,240,&surface));fDestroySurfaceKHR(instance,surface,NULL);
    if(async_mode) {
        CHECK(pinstant_vk_surface_create(instance,320,240,&surface));
        sc.surface=surface;sc.oldSwapchain=VK_NULL_HANDLE;sc.imageExtent=(VkExtent2D){320,240};sc.minImageCount=3;
        for(unsigned round=0;round<2;round++) {
        CHECK(fCreateSwapchainKHR(device,&sc,NULL,&chain));test_chain=chain;
        CHECK(fResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(fBeginCommandBuffer(cmd,&begin));fCmdFillBuffer(cmd,buffer,0,4096,0xabcdef01);CHECK(fEndCommandBuffer(cmd));
        unsigned displayed=atomic_load(&display_calls);atomic_store(&gate,0);
        VkSemaphore signals[3];
        for(unsigned n=0;n<3;n++) {
            CHECK(fCreateSemaphore(device,&si,NULL,&signals[n]));
            CHECK(fResetFences(device,1,&acquire));
            CHECK(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,acquire,&index));
            VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=n?0:1,.pCommandBuffers=&cmd,
                .signalSemaphoreCount=1,.pSignalSemaphores=&signals[n]};
            CHECK(fQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
            VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&signals[n],
                .swapchainCount=1,.pSwapchains=&chain,.pImageIndices=&index};
            CHECK(fQueuePresentKHR(queue,&present));
            // Wrapper destruction must not invalidate the captured payload.
            fDestroySemaphore(device,signals[n],NULL);
        }
        assert(atomic_load(&display_calls)==displayed);
        index=UINT32_MAX;
        assert(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,latch_fence,&index)==VK_NOT_READY && index==UINT32_MAX);
        if(!round) {
            atomic_store(&gate,1);uint64_t end=clock_us()+2000000;
            while(atomic_load(&display_calls)<displayed+3 && clock_us()<end)usleep(50);
            assert(atomic_load(&display_calls)==displayed+3);
            assert(latched_handles[displayed]!=latched_handles[displayed+1] &&
                   latched_handles[displayed+1]!=latched_handles[displayed+2] &&
                   latched_handles[displayed]!=latched_handles[displayed+2]);
            fDestroySwapchainKHR(device,chain,NULL);continue;
        }
        pthread_t destroyer;assert(!pthread_create(&destroyer,NULL,destroy_pending,NULL));
        usleep(20000);assert(!atomic_load(&destroy_done));
        atomic_store(&gate,1);assert(!pthread_join(destroyer,NULL));assert(atomic_load(&destroy_done));
        assert(atomic_load(&display_calls)==displayed); // destruction retires, never displays stale frames
        }
        fDestroySurfaceKHR(instance,surface,NULL);
        puts("Async teardown PASS: three queued images, destroyed semaphore wrappers, blocked GPU, worker destruction drains before BO free");
        // An older OS that cannot queue a commit: FIFO only, MAILBOX refused.
        os_commit_flags=0;CHECK(pinstant_vk_surface_create(instance,320,240,&surface));
        count=3;CHECK(fGetPhysicalDeviceSurfacePresentModesKHR(gpu,surface,&count,modes));assert(count==1 && modes[0]==VK_PRESENT_MODE_FIFO_KHR);
        sc.surface=surface;sc.presentMode=VK_PRESENT_MODE_MAILBOX_KHR;
        assert(fCreateSwapchainKHR(device,&sc,NULL,&chain)==VK_ERROR_FEATURE_NOT_PRESENT);
        fDestroySurfaceKHR(instance,surface,NULL);os_commit_flags=PIN_COMMIT_WAIT|PIN_COMMIT_NOWAIT|PIN_COMMIT_POLL;
        // MAILBOX. No vblank arrives unless the test grants one.
        CHECK(pinstant_vk_surface_create(instance,320,240,&surface));sc.surface=surface;sc.minImageCount=3;
        CHECK(fCreateSwapchainKHR(device,&sc,NULL,&chain));test_chain=chain;
        VkImage five[6];count=6;CHECK(fGetSwapchainImagesKHR(device,chain,&count,five));assert(count==5);
        unsigned shown=atomic_load(&display_calls),handed=atomic_load(&nowait_calls),waits_before=atomic_load(&detaches);
        atomic_store(&gate,1);atomic_store(&latch_tokens,0);
        uint32_t first=UINT32_MAX,last=UINT32_MAX;
        // Semaphores outlive their submissions: Mesa's submit thread still reads
        // a signal semaphore after the driver has admitted the batch.
        VkSemaphore kept[48];unsigned kept_count=0;
        #define MAILBOX_FRAME(commands) do { \
            VkSemaphore done;CHECK(fCreateSemaphore(device,&si,NULL,&done));assert(kept_count<48);kept[kept_count++]=done; \
            CHECK(fResetFences(device,1,&acquire)); \
            CHECK(fAcquireNextImageKHR(device,chain,0,VK_NULL_HANDLE,acquire,&index)); /* never waits for a vblank */ \
            VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=(commands),.pCommandBuffers=&cmd, \
                .signalSemaphoreCount=1,.pSignalSemaphores=&done}; \
            CHECK(fQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)); \
            VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&done, \
                .swapchainCount=1,.pSwapchains=&chain,.pImageIndices=&index}; \
            CHECK(fQueuePresentKHR(queue,&present));last=index; \
        } while(0)
        MAILBOX_FRAME(0);first=index;
        wait_for(&nowait_calls,handed+1);           // handed to the OS without waiting for the vblank
        assert(atomic_load(&display_calls)==shown && atomic_load(&queued_handle)==nowait_handles[handed%64]);
        for(unsigned frame=0;frame<30;frame++) {    // thirty more frames inside one refresh period
            MAILBOX_FRAME(0);assert(index!=first);  // the image the OS holds is never handed back
        }
        usleep(20000);
        assert(atomic_load(&display_calls)==shown && atomic_load(&nowait_calls)==handed+1);
        uint32_t newest=last;
        atomic_store(&latch_tokens,1);wait_for(&display_calls,shown+1);
        assert(scanning==nowait_handles[handed%64]);
        wait_for(&nowait_calls,handed+2);           // only the newest of the thirty follows; the rest were dropped
        assert(nowait_handles[(handed+1)%64]!=nowait_handles[handed%64]);
        for(unsigned frame=0;frame<10;frame++) {
            MAILBOX_FRAME(0);assert(index!=first && index!=newest); // neither the front nor the queued image
        }
        assert(atomic_load(&display_calls)==shown+1 && atomic_load(&nowait_calls)==handed+2);
        // An image whose rendering has not finished is not shown early: the
        // finished one presented before it goes to the next vblank instead.
        usleep(20000);atomic_store(&gate,0);MAILBOX_FRAME(1);uint32_t unfinished=index;
        atomic_store(&latch_tokens,1);wait_for(&display_calls,shown+2);
        wait_for(&nowait_calls,handed+3);
        atomic_store(&latch_tokens,1);wait_for(&display_calls,shown+3);
        usleep(20000);assert(atomic_load(&nowait_calls)==handed+3 && !atomic_load(&queued_handle));
        atomic_store(&gate,1);wait_for(&nowait_calls,handed+4);
        assert(nowait_handles[(handed+3)%64]!=nowait_handles[(handed+2)%64]);
        index=UINT32_MAX;
        // Destruction waits for the queued image to reach the screen, then detaches it.
        pthread_t closer;atomic_store(&destroy_done,0);assert(!pthread_create(&closer,NULL,destroy_pending,NULL));
        usleep(20000);assert(!atomic_load(&destroy_done) && atomic_load(&queued_handle));
        atomic_store(&latch_tokens,1);assert(!pthread_join(closer,NULL));
        assert(atomic_load(&destroy_done) && atomic_load(&display_calls)==shown+4 && !scanning && atomic_load(&detaches)==waits_before+1);
        (void)unfinished;
        CHECK(fQueueWaitIdle(queue));
        for(unsigned n=0;n<kept_count;n++)fDestroySemaphore(device,kept[n],NULL);
        fDestroySurfaceKHR(instance,surface,NULL);
        puts("Native WSI MAILBOX PASS: 5 images, 42 presents across 4 vblanks without waiting, newest finished wins, front and queued image retained, unfinished image withheld while the one before it is shown, older OS refused");
    }
    CHECK(fQueueWaitIdle(queue));
    fDestroySemaphore(device,ready,NULL);fDestroySemaphore(device,finished,NULL);
    fDestroyFence(device,acquire,NULL);fDestroyFence(device,render,NULL);fDestroyFence(device,latch_fence,NULL);
    fDestroyCommandPool(device,pool,NULL);fDestroyBuffer(device,buffer,NULL);fFreeMemory(device,memory,NULL);
    fDestroyDevice(device,NULL);fDestroyInstance(instance,NULL);
    for(uint32_t i=1;i<=bo_count;i++)assert(!bos[i].map);
    printf("Native WSI %s PASS: %s\n",async_mode?"asynchronous":"legacy",async_mode?"QueuePresent returned before GPU completion; retained waits and FIFO latch":"synchronous OS fallback");
    puts("Native WSI PASS: 20 semaphore-gated presents; front retained until latch; acquire fences/timeouts; resize/retirement; 12 allocation failures; detached/free cleanup");
}
