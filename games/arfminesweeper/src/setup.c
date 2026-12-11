/* SPDX-License-Identifier: GPL-3.0-or-later */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
extern PFN_vkCreateGraphicsPipelines mines_real_pipelines;
extern PFN_vkDestroyPipeline mines_vkDestroyPipeline;
VkPipelineCache mines_cache_open(VkDevice);
void mines_cache_close(VkDevice,VkPipelineCache,int);
struct pipeline_work {VkDevice device;VkPipelineCache cache;uint32_t count;const VkGraphicsPipelineCreateInfo *info;const VkAllocationCallbacks *alloc;VkPipeline *out;};
static int compile(const struct pin_vk_setup *ctx,void *arg) {
    struct pipeline_work *w=arg;
#ifdef PIN_LOADING_TEST
    for(unsigned unit=0;unit<10;unit++) {
        if(pin_vk_setup_cancelled(ctx))return PIN_LOADING_CANCELLED;
        pin_vk_setup_progress(ctx,"Testing loading service",(int)unit*100);
        uint64_t until=ctx->threads->clock_us()+500000;
        while(ctx->threads->clock_us()<until)ctx->threads->yield();
    }
#ifdef PIN_LOADING_TEST_FAIL
    return PIN_E_IO;
#endif
#endif
    if(pin_vk_setup_cancelled(ctx))return PIN_LOADING_CANCELLED;
    pin_vk_setup_progress(ctx,"Compiling shaders",-1);
    int result=mines_real_pipelines(w->device,w->cache,w->count,w->info,w->alloc,w->out);
    return pin_vk_setup_cancelled(ctx)?PIN_LOADING_CANCELLED:result;
}
VkResult mines_compile_pipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkGraphicsPipelineCreateInfo *i,const VkAllocationCallbacks *a,VkPipeline *out) {
    struct pipeline_work work={d,c,n,i,a,out};
    VkPipelineCache owned=VK_NULL_HANDLE;if(!c){owned=mines_cache_open(d);work.cache=owned;}
    for(uint32_t index=0;index<n;index++)out[index]=VK_NULL_HANDLE;
    struct pin_loading_desc desc={.size=sizeof(desc),.flags=PIN_LOADING_CANCELABLE,.title="Preparing Minesweeper",.stage="Compiling shaders"};
    int result=pin_vk_run_setup(&desc,compile,&work);
    if(result==PIN_E_NOSYS)result=mines_real_pipelines(d,work.cache,n,i,a,out); // bounded legacy setup on older firmware
    mines_cache_close(d,owned,result==VK_SUCCESS);
    if(result)for(uint32_t index=0;index<n;index++)if(out[index]) {
        mines_vkDestroyPipeline(d,out[index],a);out[index]=VK_NULL_HANDLE;
    }
    pin_log("MINES setup result %d",result);
    return result==PIN_LOADING_CANCELLED?VK_ERROR_INITIALIZATION_FAILED:(VkResult)result;
}
