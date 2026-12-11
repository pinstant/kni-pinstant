/* SPDX-License-Identifier: MIT. Host-only OS adapter; actual Vulkan loader. */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
static PFN_vkGetInstanceProcAddr loader;
static VkInstance instance;
static VkDebugUtilsMessengerEXT messenger;
static unsigned frame,errors;
static VkPhysicalDevice gpu;
static VkQueue queue;
static uint32_t family;
static struct { VkImage image;VkDeviceMemory memory;uint32_t width,height; } images[4];
static unsigned image_count;
const struct pin_abi *__pin_abi;
static int detach(const struct pin_plane *p,uint32_t n,uint32_t flags) { (void)p;(void)n;(void)flags;return 0; }
static const struct pin_abi os={.display_commit=detach};
uint64_t pin_time_us(void) { return (uint64_t)frame*16667; }
int pin_utc(int64_t *out) { *out=INT64_C(1700000000000000);return 0; }
void pin_log(const char *fmt,...) { va_list a;va_start(a,fmt);vprintf(fmt,a);va_end(a);puts(""); }
void pin_panic(const char *fmt,...) { va_list a;va_start(a,fmt);vfprintf(stderr,fmt,a);va_end(a);exit(2); }
static VKAPI_ATTR VkBool32 VKAPI_CALL debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type,const VkDebugUtilsMessengerCallbackDataEXT *data,void *arg) {
    (void)type;(void)arg;
    if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) { errors++;fprintf(stderr,"Validation error: %s\n",data->pMessage); }
    return VK_FALSE;
}
static VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkInstance *out) {
    const char *layer="VK_LAYER_KHRONOS_validation",*ext=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkDebugUtilsMessengerCreateInfoEXT dbg={.sType=VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback=debug};
    VkInstanceCreateInfo checked=*info;checked.enabledLayerCount=1;checked.ppEnabledLayerNames=&layer;
    checked.enabledExtensionCount=1;checked.ppEnabledExtensionNames=&ext;checked.pNext=&dbg;
    PFN_vkCreateInstance create=(PFN_vkCreateInstance)loader(NULL,"vkCreateInstance");
    VkResult r=create(&checked,allocator,out);
    if(r==VK_SUCCESS) {
        instance=*out;
        PFN_vkCreateDebugUtilsMessengerEXT make=(PFN_vkCreateDebugUtilsMessengerEXT)loader(instance,"vkCreateDebugUtilsMessengerEXT");
        r=make(instance,&dbg,NULL,&messenger);
    }
    return r;
}
static VKAPI_ATTR void VKAPI_CALL destroy_instance(VkInstance i,const VkAllocationCallbacks *a) {
    PFN_vkDestroyDebugUtilsMessengerEXT destroy=(PFN_vkDestroyDebugUtilsMessengerEXT)loader(i,"vkDestroyDebugUtilsMessengerEXT");
    destroy(i,messenger,NULL);((PFN_vkDestroyInstance)loader(i,"vkDestroyInstance"))(i,a);
}
static VKAPI_ATTR VkResult VKAPI_CALL create_device(VkPhysicalDevice p,const VkDeviceCreateInfo *i,const VkAllocationCallbacks *a,VkDevice *d) {
    gpu=p;return ((PFN_vkCreateDevice)loader(instance,"vkCreateDevice"))(p,i,a,d);
}
static VKAPI_ATTR void VKAPI_CALL get_queue(VkDevice d,uint32_t f,uint32_t index,VkQueue *out) {
    ((PFN_vkGetDeviceQueue)loader(instance,"vkGetDeviceQueue"))(d,f,index,out);family=f;queue=*out;
}
static VKAPI_ATTR VkResult VKAPI_CALL create_image(VkDevice d,const VkImageCreateInfo *i,const VkAllocationCallbacks *a,VkImage *out) {
    VkImageCreateInfo c=*i;
    if(i->usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)c.usage|=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkResult r=((PFN_vkCreateImage)loader(instance,"vkCreateImage"))(d,&c,a,out);
    if(!r && (i->usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && image_count<4) {
        images[image_count].image=*out;images[image_count].width=i->extent.width;images[image_count].height=i->extent.height;image_count++;
    }
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL bind_image(VkDevice d,VkImage i,VkDeviceMemory m,VkDeviceSize offset) {
    VkResult r=((PFN_vkBindImageMemory)loader(instance,"vkBindImageMemory"))(d,i,m,offset);
    if(!r)for(unsigned n=0;n<image_count;n++)if(images[n].image==i)images[n].memory=m;
    return r;
}
static void capture(VkDevice d,VkDeviceMemory m) {
    unsigned n=0;while(n<image_count && images[n].memory!=m)n++;
    if(n==image_count)pin_panic("Host capture image missing");
    uint32_t w=images[n].width,h=images[n].height;
#define FN(name) PFN_vk##name v##name=(PFN_vk##name)loader(instance,"vk" #name)
    FN(CreateBuffer);FN(GetBufferMemoryRequirements);FN(GetPhysicalDeviceMemoryProperties);
    FN(AllocateMemory);FN(BindBufferMemory);FN(MapMemory);FN(UnmapMemory);FN(FreeMemory);FN(DestroyBuffer);
    FN(CreateCommandPool);FN(AllocateCommandBuffers);FN(BeginCommandBuffer);FN(EndCommandBuffer);
    FN(CmdPipelineBarrier);FN(CmdCopyImageToBuffer);FN(QueueSubmit);FN(CreateFence);FN(WaitForFences);FN(DestroyFence);FN(DestroyCommandPool);
#undef FN
#define OK(x) do{VkResult rr=(x);if(rr)pin_panic("Host readback %s: %d",#x,rr);}while(0)
    VkBufferCreateInfo bi={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=(VkDeviceSize)w*h*4,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT,.sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    VkBuffer buffer;OK(vCreateBuffer(d,&bi,NULL,&buffer));
    VkMemoryRequirements req;vGetBufferMemoryRequirements(d,buffer,&req);
    VkPhysicalDeviceMemoryProperties props;vGetPhysicalDeviceMemoryProperties(gpu,&props);
    uint32_t type=0;
    while(type<props.memoryTypeCount && (!(req.memoryTypeBits&(1u<<type)) ||
        (props.memoryTypes[type].propertyFlags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))!=(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)))type++;
    if(type==props.memoryTypeCount)pin_panic("Host readback memory unavailable");
    VkMemoryAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
    VkDeviceMemory mem;OK(vAllocateMemory(d,&ai,NULL,&mem));OK(vBindBufferMemory(d,buffer,mem,0));
    VkCommandPoolCreateInfo pci={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.queueFamilyIndex=family};
    VkCommandPool pool;OK(vCreateCommandPool(d,&pci,NULL,&pool));
    VkCommandBufferAllocateInfo cai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer cmd;OK(vAllocateCommandBuffers(d,&cai,&cmd));
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};OK(vBeginCommandBuffer(cmd,&begin));
    VkImageMemoryBarrier ib={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT,
        .oldLayout=VK_IMAGE_LAYOUT_GENERAL,.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .image=images[n].image,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    vCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&ib);
    VkBufferImageCopy copy={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={w,h,1}};
    vCmdCopyImageToBuffer(cmd,images[n].image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);
    VkBufferMemoryBarrier bb={.sType=VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.buffer=buffer,.size=VK_WHOLE_SIZE};
    vCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,1,&bb,0,NULL);
    OK(vEndCommandBuffer(cmd));VkFenceCreateInfo fc={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence;OK(vCreateFence(d,&fc,NULL,&fence));
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};OK(vQueueSubmit(queue,1,&submit,fence));
    OK(vWaitForFences(d,1,&fence,VK_TRUE,UINT64_C(5000000000)));
    unsigned char *pixels;OK(vMapMemory(d,mem,0,VK_WHOLE_SIZE,0,(void **)&pixels));
    FILE *file=fopen("build/pipes-vulkan/host-frame.ppm","wb");if(!file)pin_panic("Host capture output");
    fprintf(file,"P6\n%u %u\n255\n",w,h);unsigned colored=0;
    for(uint32_t j=0;j<w*h;j++) {
        unsigned char rgb[3]={pixels[j*4+2],pixels[j*4+1],pixels[j*4]};
        if(rgb[0]>35 || rgb[1]>35 || rgb[2]>35)colored++;
        fwrite(rgb,1,3,file);
    }
    fclose(file);vUnmapMemory(d,mem);vDestroyFence(d,fence,NULL);vDestroyCommandPool(d,pool,NULL);vDestroyBuffer(d,buffer,NULL);vFreeMemory(d,mem,NULL);
    printf("HOST PIPES readback colored_pixels=%u\n",colored);if(colored<200)errors++;
#undef OK
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i,const char *name) {
    if(!strcmp(name,"vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if(!strcmp(name,"vkDestroyInstance")) return (PFN_vkVoidFunction)destroy_instance;
    if(!strcmp(name,"vkCreateDevice")) return (PFN_vkVoidFunction)create_device;
    if(!strcmp(name,"vkGetDeviceQueue")) return (PFN_vkVoidFunction)get_queue;
    if(!strcmp(name,"vkCreateImage")) return (PFN_vkVoidFunction)create_image;
    if(!strcmp(name,"vkBindImageMemory")) return (PFN_vkVoidFunction)bind_image;
    return loader(i,name);
}
int pin_vk_present(VkDevice d,VkFence f,VkDeviceMemory m,VkDeviceSize o,uint32_t w,uint32_t h,uint32_t pitch) {
    (void)m;(void)o;(void)w;(void)h;(void)pitch;
    PFN_vkWaitForFences wait=(PFN_vkWaitForFences)loader(instance,"vkWaitForFences");
    if(wait(d,1,&f,VK_TRUE,UINT64_C(5000000000))!=VK_SUCCESS) return -1;
    frame++;if(frame==120)capture(d,m);return 0;
}
extern int pin_main(int,char **);
int main(void) {
#ifdef _WIN32
    HMODULE lib=LoadLibraryA("vulkan-1.dll");
    loader=lib?(PFN_vkGetInstanceProcAddr)GetProcAddress(lib,"vkGetInstanceProcAddr"):NULL;
#else
    void *lib=dlopen("libvulkan.so.1",RTLD_NOW);
    loader=lib?(PFN_vkGetInstanceProcAddr)dlsym(lib,"vkGetInstanceProcAddr"):NULL;
#endif
    if(!loader) return 3;
    __pin_abi=&os;
    char *args[]={"pipes-vulkan","test_frames=180",NULL};
    int r=pin_main(2,args);
    printf("HOST PIPES VULKAN: frames=%u validation_errors=%u\n",frame,errors);
    return r || errors || frame!=180;
}
