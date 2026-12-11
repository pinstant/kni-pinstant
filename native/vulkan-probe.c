/* SPDX-License-Identifier: MIT
 * Native driver bring-up. Expanded to rendering only after discovery works.
 */
#include <pinstant/pin.h>
#include <pinstant/pin_thread_libc.h>
#include "pinstant_v3d.h"
#include "pinstant_runtime.h"
#include <vulkan/vulkan.h>
#ifdef PINSTANT_VULKAN_TRIANGLE
#include <pinstant/pin_v3d_platform.h>
extern int native_vulkan_triangle(VkInstance);
int pinstant_triangle_present(const unsigned char *pixels,unsigned width,unsigned height) {
    struct pinv3d_context ctx;
    struct pin_bo bo;
    if (pinv3d_open(&ctx,pin_abi()) ||
        pinv3d_bo_create(&ctx,(uint64_t)width*height*4,PIN_BO_SCANOUT,&bo)) return 1;
    uint32_t *screen=bo.map;
    for(unsigned i=0;i<width*height;i++)
        screen[i]=0xff000000u|((uint32_t)pixels[i*4]<<16)|((uint32_t)pixels[i*4+1]<<8)|pixels[i*4+2];
    int r=pinv3d_present(&ctx,bo.handle,width,height,width*4);
    if (!r) {
        pin_log("VK_TRIANGLE present visible");
        uint64_t start=pin_time_us();
        /* Keep scanout alive long enough for Wi-Fi and a remote screenshot. */
        while(pin_time_us()-start<90000000) pin_sleep_us(16000);
    }
    int freed=pinv3d_bo_free(&ctx,bo.handle);
    return r || freed;
}
#endif

struct note { uint32_t namesz,descsz,type; char name[12]; struct pin_elf_note_desc desc; };
__attribute__((used,section(".note.pinstant"),aligned(4)))
const struct note __pin_note = {9,sizeof(struct pin_elf_note_desc),PIN_NOTE_TYPE_ABI,
    "Pinstant",{1,offsetof(struct pin_abi,time_us)+8,1048576,0,"native-vulkan"}};
static unsigned char stack[1048576] __attribute__((aligned(16),section(".bss.pin_stack")));
unsigned char *const __pin_stack_top_ptr = stack+sizeof(stack);
extern PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance,const char *);
void __pin_platform_init(void) {
    pin_log("VULKAN platform setup");
    const struct pin_threads_api *threads = (const void *)pin_boot_info()->get_abi(PIN_THREADS_ABI,sizeof(*threads));
    if (!threads) pin_panic("VULKAN thread ABI unavailable");
    pin_log("VULKAN threads minor %u size %u context %u",threads->abi_minor,threads->size,threads->context_index());
    int r=pin_thread_libc_init(threads);
    if (r) pin_panic("VULKAN libc thread init failed: %d",r);
    r=pinstant_runtime_init(pin_abi(),threads);
    if (r) pin_panic("VULKAN pthread runtime init failed: %d",r);
    r=pinstant_v3d_init_threaded(pin_abi(),threads);
    if (r) pin_panic("VULKAN transport init failed: %d",r);
    pin_log("VULKAN platform ready");
}
int pin_main(int argc,char **argv) {
    (void)argc;(void)argv;
    pin_log("VULKAN native driver bring-up");
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)vk_icdGetInstanceProcAddr(NULL,"vkCreateInstance");
    if (!create) pin_panic("VULKAN missing vkCreateInstance");
    VkApplicationInfo app = {.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName="Pinstant native triangle",.apiVersion=VK_API_VERSION_1_0};
    VkInstanceCreateInfo info = {.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    VkInstance instance;
    VkResult r = create(&info,NULL,&instance);
    if (r) pin_panic("VULKAN instance creation failed: %d",r);
    PFN_vkEnumeratePhysicalDevices enumerate = (PFN_vkEnumeratePhysicalDevices)vk_icdGetInstanceProcAddr(instance,"vkEnumeratePhysicalDevices");
    uint32_t count = 0;
    r = enumerate(instance,&count,NULL);
    if (r || !count) pin_panic("VULKAN device discovery failed: %d / %u",r,count);
    pin_log("VULKAN instance/device discovery PASS: %u devices",count);
#ifdef PINSTANT_VULKAN_TRIANGLE
    pin_log("VK_TRIANGLE begin loading");
    if (PIN_ABI_HAS(pin_abi(),sys_loading) && pin_abi()->sys_loading) pin_abi()->sys_loading(30000);
    pin_log("VK_TRIANGLE call fixture");
    if (native_vulkan_triangle(instance)) pin_panic("VULKAN native triangle failed");
#endif
    PFN_vkDestroyInstance destroy = (PFN_vkDestroyInstance)vk_icdGetInstanceProcAddr(instance,"vkDestroyInstance");
    destroy(instance,NULL);
    return 0;
}
