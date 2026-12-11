/* SPDX-License-Identifier: MIT. Host-only OS adapter; actual Vulkan loader. */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "game.h"
#include <assert.h>
int pin_vk_run_setup(const struct pin_loading_desc *d,int (*work)(const struct pin_vk_setup *,void *),void *arg){(void)d;(void)work;(void)arg;return PIN_E_NOSYS;}
int pin_vk_setup_progress(const struct pin_vk_setup *s,const char *stage,int p){(void)s;(void)stage;(void)p;return 0;}
int pin_vk_setup_cancelled(const struct pin_vk_setup *s){(void)s;return 0;}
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
    const char *extensions[]={VK_KHR_SURFACE_EXTENSION_NAME,ext};checked.enabledExtensionCount=2;checked.ppEnabledExtensionNames=extensions;checked.pNext=&dbg;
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
    char path[160];snprintf(path,sizeof(path),"build/arfminesweeper/host-%u.ppm",frame);FILE *file=fopen(path,"wb");if(!file)pin_panic("Host capture output");
    fprintf(file,"P6\n%u %u\n255\n",w,h);unsigned colored=0;
    for(uint32_t j=0;j<w*h;j++) {
        unsigned char rgb[3]={pixels[j*4+2],pixels[j*4+1],pixels[j*4]};
        if(rgb[0]>35 || rgb[1]>35 || rgb[2]>35)colored++;
        fwrite(rgb,1,3,file);
    }
    fclose(file);vUnmapMemory(d,mem);vDestroyFence(d,fence,NULL);vDestroyCommandPool(d,pool,NULL);vDestroyBuffer(d,buffer,NULL);vFreeMemory(d,mem,NULL);
    printf("HOST MINES readback colored_pixels=%u\n",colored);if(colored<200)errors++;
#undef OK
}
static VkDevice device;
static unsigned next_image,selected,events_at=UINT32_MAX;
static int px,py;
#define REAL(n) ((PFN_vk##n)loader(instance,"vk" #n))
static VKAPI_ATTR VkResult VKAPI_CALL support(VkPhysicalDevice p,uint32_t f,VkSurfaceKHR s,VkBool32 *v) {(void)p;(void)f;(void)s;*v=VK_TRUE;return VK_SUCCESS;}
static VKAPI_ATTR VkResult VKAPI_CALL caps(VkPhysicalDevice p,VkSurfaceKHR s,VkSurfaceCapabilitiesKHR *c) {
 (void)p;(void)s;*c=(VkSurfaceCapabilitiesKHR){.minImageCount=2,.maxImageCount=3,.currentExtent={1280,720},.minImageExtent={1280,720},.maxImageExtent={1280,720},.maxImageArrayLayers=1,.supportedTransforms=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,.currentTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,.supportedCompositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,.supportedUsageFlags=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL formats(VkPhysicalDevice p,VkSurfaceKHR s,uint32_t *n,VkSurfaceFormatKHR *f) {
 (void)p;(void)s;if(f&&*n)*f=(VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_SRGB,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};*n=1;return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL modes(VkPhysicalDevice p,VkSurfaceKHR s,uint32_t *n,VkPresentModeKHR *m) {(void)p;(void)s;if(m&&*n)*m=VK_PRESENT_MODE_FIFO_KHR;*n=1;return VK_SUCCESS;}
static VKAPI_ATTR void VKAPI_CALL surface_destroy(VkInstance i,VkSurfaceKHR s,const VkAllocationCallbacks *a){(void)i;(void)s;(void)a;}
static VKAPI_ATTR VkResult VKAPI_CALL chain_create(VkDevice d,const VkSwapchainCreateInfoKHR *c,const VkAllocationCallbacks *a,VkSwapchainKHR *out) {
 (void)a;device=d;image_count=0;
 for(unsigned n=0;n<3;n++){
  VkImageCreateInfo ci={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,.format=c->imageFormat,.extent={1280,720,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,.sharingMode=VK_SHARING_MODE_EXCLUSIVE};
  VkResult r=REAL(CreateImage)(d,&ci,NULL,&images[n].image);if(r)return r;
  images[n].width=1280;images[n].height=720;VkMemoryRequirements req;REAL(GetImageMemoryRequirements)(d,images[n].image,&req);
  VkPhysicalDeviceMemoryProperties mp;REAL(GetPhysicalDeviceMemoryProperties)(gpu,&mp);uint32_t t=0;while(!(req.memoryTypeBits&(1u<<t)))t++;
  VkMemoryAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=t};
  r=REAL(AllocateMemory)(d,&ai,NULL,&images[n].memory);if(r)return r;
  r=REAL(BindImageMemory)(d,images[n].image,images[n].memory,0);if(r)return r;image_count++;
 }
 *out=(VkSwapchainKHR)(uintptr_t)1;return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL chain_images(VkDevice d,VkSwapchainKHR s,uint32_t *n,VkImage *i) {(void)d;(void)s;if(i)for(unsigned k=0;k<*n&&k<image_count;k++)i[k]=images[k].image;*n=image_count;return VK_SUCCESS;}
static VKAPI_ATTR void VKAPI_CALL chain_destroy(VkDevice d,VkSwapchainKHR s,const VkAllocationCallbacks *a) {(void)s;(void)a;for(unsigned k=0;k<image_count;k++){REAL(DestroyImage)(d,images[k].image,NULL);REAL(FreeMemory)(d,images[k].memory,NULL);}image_count=0;}
static VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice d,VkSwapchainKHR s,uint64_t t,VkSemaphore sem,VkFence f,uint32_t *i) {
 (void)d;(void)s;(void)t;*i=next_image++%image_count;
 VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.signalSemaphoreCount=sem?1:0,.pSignalSemaphores=&sem};return REAL(QueueSubmit)(queue,1,&si,f);
}
static VKAPI_ATTR VkResult VKAPI_CALL pass_create(VkDevice d,const VkRenderPassCreateInfo *p,const VkAllocationCallbacks *a,VkRenderPass *o) {
 VkRenderPassCreateInfo copy=*p;VkAttachmentDescription attachment=*p->pAttachments;attachment.finalLayout=VK_IMAGE_LAYOUT_GENERAL;copy.pAttachments=&attachment;return REAL(CreateRenderPass)(d,&copy,a,o);
}
static VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q,const VkPresentInfoKHR *p) {
 VkPipelineStageFlags stages[1]={VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
 VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=p->waitSemaphoreCount,.pWaitSemaphores=p->pWaitSemaphores,.pWaitDstStageMask=stages};
 VkResult r=REAL(QueueSubmit)(q,1,&si,VK_NULL_HANDLE);if(!r)r=REAL(QueueWaitIdle)(q);frame++;
 if(frame==1||frame==6||frame==30||frame==94||frame==98||frame==100)capture(device,images[p->pImageIndices[0]].memory);
 if(frame==94){assert(gameGetState()==STATE_WON);puts("HOST MINES win verified");}
 if(frame==98){assert(gameGetState()==STATE_LOST);puts("HOST MINES loss verified");}
 return r;
}
VkResult pin_vk_create_surface(VkInstance i,uint32_t w,uint32_t h,VkSurfaceKHR *s) {(void)i;assert(w==1280&&h==720);*s=(VkSurfaceKHR)(uintptr_t)1;return VK_SUCCESS;}
static int pointer_show(uint32_t flags){(void)flags;return 0;}
static int pointer_get(struct pin_pointer_state *s){memset(s,0,sizeof(*s));s->x=px;s->y=py;return 0;}
static int display_info(struct pin_display_info *i){i->width=1280;i->height=720;return 0;}
static int events(struct pin_event *ev,int capacity) {
 (void)capacity;if(events_at==frame)return 0;events_at=frame;unsigned key=0,index=0;int click=0;
 if(frame==1)key=79;
 if(frame==2||frame==3)key=44;
 if(frame==4)key=40;
 if(frame==5||frame==6)key=19;
 if(frame==7)key=31;
 if(frame==8)key=32;
 if(frame==9||frame==95||frame==99)key=30;
 if(frame>=12&&frame<93){index=frame-12;click=1;}
 if(frame==96){const int *b=gameGetBoard();while(CHECK_MINE(b[index]))index++;click=1;}
 if(frame==97){const int *b=gameGetBoard();while(!CHECK_MINE(b[index]))index++;click=2;}
 if(frame==100)key=32;
 if(click){int n=gameGetSize();float tile=(float)(528/n),ox=48+(904-tile*n)*.5f,oy=128+(528-tile*n)*.5f;px=(int)(ox+(index%n+.5f)*tile);py=(int)(oy+(index/n+.5f)*tile);selected=index;ev[0]=(struct pin_event){.type=PIN_EV_MOUSE_MOVE};ev[1]=(struct pin_event){.type=PIN_EV_MOUSE_BUTTON,.code=click==2?0:CHECK_MINE(gameGetBoard()[index])?1:0,.value=0};return 2;}
 if(key){ev[0]=(struct pin_event){.type=PIN_EV_KEY_DOWN,.code=key};return 1;}return 0;
}
static FILE *cache_file;
static void cache_path(char *out,size_t size,const char *name) {
 assert(!strcmp(name,"vulkan-pipeline-cache.bin")||!strcmp(name,"vulkan-pipeline-cache.tmp"));
 snprintf(out,size,"build/arfminesweeper/%s",name);
}
static int cache_stat(uint32_t root,const char *name,struct pin_stat *s){
 assert(root==PIN_ROOT_SAVE);char path[160];cache_path(path,sizeof(path),name);FILE *f=fopen(path,"rb");if(!f)return PIN_E_NOENT;
 fseek(f,0,SEEK_END);*s=(struct pin_stat){.size=(uint64_t)ftell(f),.type=PIN_FT_FILE};fclose(f);return 0;
}
static int cache_open(uint32_t root,const char *name,uint32_t flags){
 assert(root==PIN_ROOT_SAVE&&!cache_file);char path[160];cache_path(path,sizeof(path),name);
 cache_file=fopen(path,(flags&PIN_O_WRITE)?"wb":"rb");return cache_file?1:PIN_E_NOENT;
}
static int64_t cache_read(int fd,void *p,uint64_t n){assert(fd==1&&cache_file);return (int64_t)fread(p,1,(size_t)n,cache_file);}
static int64_t cache_write(int fd,const void *p,uint64_t n){assert(fd==1&&cache_file);return (int64_t)fwrite(p,1,(size_t)n,cache_file);}
static int cache_sync(int fd){assert(fd==1&&cache_file);return fflush(cache_file);}
static int cache_close(int fd){assert(fd==1&&cache_file);int r=fclose(cache_file);cache_file=NULL;return r;}
static int cache_rename(uint32_t root,const char *from,const char *to){
 assert(root==PIN_ROOT_SAVE);char a[160],b[160];cache_path(a,sizeof(a),from);cache_path(b,sizeof(b),to);
#ifdef _WIN32
 return MoveFileExA(a,b,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)?0:PIN_E_IO;
#else
 return rename(a,b)?PIN_E_IO:0;
#endif
}
static int cache_remove(uint32_t root,const char *name){assert(root==PIN_ROOT_SAVE);char p[160];cache_path(p,sizeof(p),name);return remove(p);}
static const struct pin_abi os={.size=sizeof(struct pin_abi),.event_poll=events,.pointer_show=pointer_show,.pointer_get=pointer_get,.display_info=display_info,.display_commit=detach,
 .fs_open=cache_open,.fs_stat=cache_stat,.fs_read=cache_read,.fs_write=cache_write,.fs_sync=cache_sync,.fs_close=cache_close,.fs_rename=cache_rename,.fs_remove=cache_remove};
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i,const char *name) {
#define MAP(n,f) if(!strcmp(name,"vk" #n))return (PFN_vkVoidFunction)f
 MAP(CreateInstance,create_instance);MAP(DestroyInstance,destroy_instance);MAP(CreateDevice,create_device);MAP(GetDeviceQueue,get_queue);
 MAP(GetPhysicalDeviceSurfaceSupportKHR,support);MAP(GetPhysicalDeviceSurfaceCapabilitiesKHR,caps);MAP(GetPhysicalDeviceSurfaceFormatsKHR,formats);MAP(GetPhysicalDeviceSurfacePresentModesKHR,modes);MAP(DestroySurfaceKHR,surface_destroy);
 MAP(CreateSwapchainKHR,chain_create);MAP(GetSwapchainImagesKHR,chain_images);MAP(DestroySwapchainKHR,chain_destroy);MAP(AcquireNextImageKHR,acquire);MAP(QueuePresentKHR,present);MAP(CreateRenderPass,pass_create);
#undef MAP
 return loader(i,name);
}
extern int pin_main(int,char **);
int main(void) {
#ifdef _WIN32
 HMODULE lib=LoadLibraryA("vulkan-1.dll");loader=lib?(PFN_vkGetInstanceProcAddr)GetProcAddress(lib,"vkGetInstanceProcAddr"):NULL;
#else
 void *lib=dlopen("libvulkan.so.1",RTLD_NOW);loader=lib?(PFN_vkGetInstanceProcAddr)dlsym(lib,"vkGetInstanceProcAddr"):NULL;
#endif
 if(!loader)return 3;setvbuf(stdout,NULL,_IONBF,0);__pin_abi=&os;
 char *args[]={"mines","test=1 seed=154 test_frames=105",NULL};int r=pin_main(2,args);
 printf("HOST MINES VULKAN: frames=%u validation_errors=%u\n",frame,errors);return r||errors||frame!=105;
}
