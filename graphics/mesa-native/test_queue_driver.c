/* SPDX-License-Identifier: MIT
 * Real native Mesa queue/runtime; deterministic OS BOs and delayed GPU fences.
 * This proves synchronization, not GPU pixels or hardware command execution.
 */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <pinstant/pin_abi.h>
#include <pinstant/pin_threads.h>
#include <vulkan/vulkan.h>
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
extern int pinstant_v3d_init_threaded(const struct pin_abi *,const struct pin_threads_api *);
extern PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance,const char *);
static pthread_t main_thread;
static _Thread_local int on_main;
static struct pin_bo bos[4096];
static uint32_t bo_count,next_offset=0x50000000;
static atomic_uint gate,submitted,polls,main_calls,lose_gpu;
static uint64_t clock_us(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static uint32_t context(void) {return on_main || pthread_equal(main_thread,pthread_self())?0:1;}
static int wait_word(volatile uint32_t *p,uint32_t expected,uint64_t us) {
    struct timespec t={us/1000000,(us%1000000)*1000};
    int r=syscall(SYS_futex,p,FUTEX_WAIT_PRIVATE,expected,us==UINT64_MAX?NULL:&t,0,0);
    if(!r || errno==EINTR)return 0;
    return errno==EAGAIN?PIN_E_AGAIN:errno==ETIMEDOUT?PIN_E_TIMEDOUT:PIN_E_IO;
}
static int wake_word(volatile uint32_t *p,uint32_t n) {return syscall(SYS_futex,p,FUTEX_WAKE_PRIVATE,n>INT32_MAX?INT32_MAX:n,0,0,0);}
static int main_call(int64_t (*fn)(void *),void *arg,int64_t *result) {atomic_fetch_add(&main_calls,1);on_main=1;*result=fn(arg);on_main=0;return 0;}
static int param(uint32_t p,uint64_t *v) {
    switch(p) {
    case PIN_V3D_PARAM_UP:*v=1;break;
    case PIN_V3D_PARAM_POOL_SIZE:*v=128u<<20;break;
    case PIN_V3D_PARAM_V3D_CORE0_IDENT0:*v=4u<<24;break;
    case PIN_V3D_PARAM_V3D_CORE0_IDENT1:*v=0x80000432;break;
    default:*v=0;break;
    }return 0;
}
static int create(uint64_t size,uint32_t flags,struct pin_bo *out) {
    assert(context()==0 && !flags && size<128u<<20 && bo_count<4095);
    uint32_t n=(uint32_t)((size+4095)&~4095ull),h=++bo_count;
    bos[h]=(struct pin_bo){.handle=h,.offset=next_offset,.size=n,.map=calloc(1,n)};
    assert(bos[h].map);next_offset+=n;*out=bos[h];return 0;
}
static int info(uint32_t h,struct pin_bo *out) {assert(h && h<=bo_count && bos[h].map);*out=bos[h];return 0;}
static int release(uint32_t h) {assert(context()==0);free(bos[h].map);bos[h].map=NULL;return 0;}
static int64_t submit(const struct pin_v3d_submit_cl *s) {
    assert(context()==1 && s->rcl_end>s->rcl_start && s->bo_handle_count);
    return atomic_fetch_add(&submitted,1)+1;
}
static int poll_gpu(int64_t f) {
    assert(context()==1 && f>0 && (uint64_t)f<=atomic_load(&submitted));
    atomic_fetch_add(&polls,1);return atomic_load(&gate)?(atomic_load(&lose_gpu)?PIN_E_GPU_HUNG:0):PIN_E_TIMEDOUT;
}
static int64_t ordinary_submit(const struct pin_v3d_submit_cl *s) {(void)s;abort();}
static int ordinary_wait(int64_t f,uint64_t t) {(void)f;(void)t;abort();}
static int wait_bo(uint32_t h,uint64_t t) {(void)h;(void)t;return 0;}
static struct pin_threads_api threads={.abi_major=PIN_THREADS_ABI,.abi_minor=4,.size=sizeof(threads),
    .clock_us=clock_us,.context_index=context,.main_call=main_call,.wait_word=wait_word,.wake_word=wake_word,
    .gpu_submit_cl=submit,.gpu_poll=poll_gpu};
#define FUNCS(X) X(CreateInstance) X(EnumeratePhysicalDevices) X(CreateDevice) X(GetDeviceQueue) \
 X(CreateBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(BindBufferMemory) \
 X(CreateCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(CmdFillBuffer) X(EndCommandBuffer) \
 X(CreateSemaphore) X(CreateFence) X(ResetFences) X(GetFenceStatus) X(WaitForFences) X(QueueSubmit) X(QueueWaitIdle) \
 X(DestroyFence) X(DestroySemaphore) X(DestroyCommandPool) X(DestroyBuffer) X(FreeMemory) X(DestroyDevice) X(DestroyInstance)
#define DECL(n) static PFN_vk##n f##n;
FUNCS(DECL)
#define CHECK(call) do {VkResult r=(call);if(r){fprintf(stderr,"%s: %d\n",#call,r);abort();}}while(0)
int main(void) {
    main_thread=pthread_self();
    struct pin_abi api={.abi_major=PIN_ABI_MAJOR,.size=sizeof(api),.gpu_get_param=param,.gpu_bo_create=create,
        .gpu_bo_free=release,.gpu_bo_info=info,.gpu_submit_cl=ordinary_submit,.gpu_wait=ordinary_wait,.gpu_wait_bo=wait_bo};
    assert(!pinstant_v3d_init_threaded(&api,&threads));
    PFN_vkGetInstanceProcAddr get=vk_icdGetInstanceProcAddr;
    fCreateInstance=(PFN_vkCreateInstance)get(NULL,"vkCreateInstance");assert(fCreateInstance);
    VkInstance instance;VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};CHECK(fCreateInstance(&ci,NULL,&instance));
#define LOAD(n) f##n=(PFN_vk##n)get(instance,"vk"#n);assert(f##n);
    FUNCS(LOAD)
    uint32_t count=1;VkPhysicalDevice gpu;CHECK(fEnumeratePhysicalDevices(instance,&count,&gpu));assert(count==1);
    /* Older firmware still supplies graphics, without advertising compute. */
    PFN_vkGetPhysicalDeviceQueueFamilyProperties properties=(PFN_vkGetPhysicalDeviceQueueFamilyProperties)get(instance,"vkGetPhysicalDeviceQueueFamilyProperties");
    VkQueueFamilyProperties family;count=1;properties(gpu,&count,&family);
    assert(count==1 && (family.queueFlags&VK_QUEUE_GRAPHICS_BIT) && !(family.queueFlags&VK_QUEUE_COMPUTE_BIT) && !family.timestampValidBits);
    PFN_vkGetPhysicalDeviceProperties get_props=(PFN_vkGetPhysicalDeviceProperties)get(instance,"vkGetPhysicalDeviceProperties");
    VkPhysicalDeviceProperties props;get_props(gpu,&props);assert(!props.limits.timestampComputeAndGraphics);
    float priority=1;VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi};
    VkDevice device;CHECK(fCreateDevice(gpu,&di,NULL,&device));VkQueue queue;fGetDeviceQueue(device,0,0,&queue);
    VkBuffer buffer;VkBufferCreateInfo bi={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=4096,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    CHECK(fCreateBuffer(device,&bi,NULL,&buffer));VkMemoryRequirements req;fGetBufferMemoryRequirements(device,buffer,&req);
    VkMemoryAllocateInfo mi={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=0};
    VkDeviceMemory memory;CHECK(fAllocateMemory(device,&mi,NULL,&memory));CHECK(fBindBufferMemory(device,buffer,memory,0));
    VkCommandPool pool;VkCommandPoolCreateInfo pi={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};CHECK(fCreateCommandPool(device,&pi,NULL,&pool));
    VkCommandBuffer cmd;VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.commandBufferCount=1};
    CHECK(fAllocateCommandBuffers(device,&ai,&cmd));VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT};
    CHECK(fBeginCommandBuffer(cmd,&begin));fCmdFillBuffer(cmd,buffer,0,4096,0x11223344);CHECK(fEndCommandBuffer(cmd));
    VkSemaphore semaphore;VkSemaphoreCreateInfo si={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};CHECK(fCreateSemaphore(device,&si,NULL,&semaphore));
    VkFence fences[2];VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};for(int i=0;i<2;i++)CHECK(fCreateFence(device,&fi,NULL,&fences[i]));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo producer={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd,.signalSemaphoreCount=1,.pSignalSemaphores=&semaphore};
    VkSubmitInfo consumer={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&semaphore,.pWaitDstStageMask=&stage};
    unsigned callbacks_before=atomic_load(&main_calls);
    for(unsigned run=0;run<100;run++) {
        atomic_store(&gate,0);CHECK(fResetFences(device,2,fences));unsigned before=atomic_load(&submitted);
        uint64_t start=clock_us();
        CHECK(fQueueSubmit(queue,1,&producer,VK_NULL_HANDLE));CHECK(fQueueSubmit(queue,1,&consumer,fences[0]));
        // Reuse the same binary wrapper while its OLD producer is GPU-pending.
        CHECK(fQueueSubmit(queue,1,&producer,VK_NULL_HANDLE));CHECK(fQueueSubmit(queue,1,&consumer,fences[1]));
        assert(clock_us()-start<1000000); // GPU gate is still closed throughout.
        uint64_t end=clock_us()+2000000;while(atomic_load(&submitted)==before){assert(clock_us()<end);sched_yield();}
        assert(fGetFenceStatus(device,fences[0])==VK_NOT_READY && fGetFenceStatus(device,fences[1])==VK_NOT_READY);
        assert(fWaitForFences(device,2,fences,VK_TRUE,0)==VK_TIMEOUT);
        atomic_store(&gate,1);CHECK(fWaitForFences(device,2,fences,VK_TRUE,2000000000));
        CHECK(fQueueWaitIdle(queue));assert(atomic_load(&submitted)==before+2);
    }
    assert(atomic_load(&main_calls)==callbacks_before);
    // Losing a real queued GPU wait must wake CPU fences and permit teardown.
    atomic_store(&gate,0);CHECK(fResetFences(device,2,fences));
    unsigned before=atomic_load(&submitted);
    CHECK(fQueueSubmit(queue,1,&producer,VK_NULL_HANDLE));CHECK(fQueueSubmit(queue,1,&consumer,fences[0]));
    uint64_t end=clock_us()+2000000;while(atomic_load(&submitted)==before){assert(clock_us()<end);sched_yield();}
    atomic_store(&lose_gpu,1);atomic_store(&gate,1);
    assert(fWaitForFences(device,1,fences,VK_TRUE,2000000000)==VK_ERROR_DEVICE_LOST);
    assert(fQueueWaitIdle(queue)==VK_ERROR_DEVICE_LOST);
    for(int i=0;i<2;i++)fDestroyFence(device,fences[i],NULL);
    fDestroySemaphore(device,semaphore,NULL);fDestroyCommandPool(device,pool,NULL);
    fDestroyBuffer(device,buffer,NULL);fFreeMemory(device,memory,NULL);fDestroyDevice(device,NULL);fDestroyInstance(instance,NULL);
    for(uint32_t i=1;i<=bo_count;i++)assert(!bos[i].map);
    printf("Native Mesa queue PASS: 100 delayed-GPU semaphore reuse chains; 200 CL jobs; no main callbacks; fences stay unsignaled until completion; loss wakes CPU waits; teardown clean; polls=%u\n",atomic_load(&polls));
    return 0;
}
