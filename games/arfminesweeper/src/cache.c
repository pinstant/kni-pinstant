/* SPDX-License-Identifier: GPL-3.0-or-later. Bounded, disposable Vulkan cache. */
#define VK_NO_PROTOTYPES
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdlib.h>
#include <string.h>
#define CACHE_LIMIT (2u*1024u*1024u)
static PFN_vkCreatePipelineCache create_cache;
static PFN_vkGetPipelineCacheData cache_data;
static PFN_vkDestroyPipelineCache destroy_cache;
static PFN_vkGetPhysicalDeviceProperties properties;
static VkPhysicalDeviceProperties device_properties;
static const char path[]="vulkan-pipeline-cache.bin",temp[]="vulkan-pipeline-cache.tmp";
struct cache_file {char magic[8];uint32_t size,checksum;};
static uint32_t checksum(const void *data,size_t size) {
    const unsigned char *p=data;uint32_t hash=2166136261u;
    for(size_t i=0;i<size;i++){hash^=p[i];hash*=16777619u;}return hash;
}
void mines_cache_bind(VkInstance i) {
    create_cache=(PFN_vkCreatePipelineCache)vkGetInstanceProcAddr(i,"vkCreatePipelineCache");
    cache_data=(PFN_vkGetPipelineCacheData)vkGetInstanceProcAddr(i,"vkGetPipelineCacheData");
    destroy_cache=(PFN_vkDestroyPipelineCache)vkGetInstanceProcAddr(i,"vkDestroyPipelineCache");
    properties=(PFN_vkGetPhysicalDeviceProperties)vkGetInstanceProcAddr(i,"vkGetPhysicalDeviceProperties");
}
void mines_cache_device(VkPhysicalDevice p) {properties(p,&device_properties);}
static int valid_header(const void *data,size_t size) {
    if(size<sizeof(VkPipelineCacheHeaderVersionOne))return 0;
    VkPipelineCacheHeaderVersionOne header;memcpy(&header,data,sizeof(header));
    return header.headerVersion==VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
        header.headerSize>=sizeof(header) && header.headerSize<=size &&
        header.vendorID==device_properties.vendorID && header.deviceID==device_properties.deviceID &&
        !memcmp(header.pipelineCacheUUID,device_properties.pipelineCacheUUID,VK_UUID_SIZE);
}
VkPipelineCache mines_cache_open(VkDevice device) {
    const struct pin_abi *api=pin_abi();void *data=NULL;size_t size=0;
    struct pin_stat stat;
    if(api->fs_stat && !api->fs_stat(PIN_ROOT_SAVE,path,&stat) && stat.size>=sizeof(struct cache_file) && stat.size<=CACHE_LIMIT+sizeof(struct cache_file)) {
        int fd=api->fs_open(PIN_ROOT_SAVE,path,PIN_O_READ);
        if(fd>=0){
            data=malloc((size_t)stat.size);
            if(data && api->fs_read(fd,data,stat.size)==(int64_t)stat.size) {
                struct cache_file header;memcpy(&header,data,sizeof(header));
                const void *payload=(char *)data+sizeof(header);
                if(!memcmp(header.magic,"PINVK01",8) && header.size==stat.size-sizeof(header) &&
                   header.checksum==checksum(payload,header.size) && valid_header(payload,header.size))size=header.size;
            }
            api->fs_close(fd);
        }
    }
    VkPipelineCacheCreateInfo info={.sType=VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,.initialDataSize=size,.pInitialData=size?(char *)data+sizeof(struct cache_file):NULL};
    VkPipelineCache cache=VK_NULL_HANDLE;
    if(create_cache(device,&info,NULL,&cache)!=VK_SUCCESS)cache=VK_NULL_HANDLE;
    pin_log("MINES cache %s bytes %u",size?"loaded":"empty",(unsigned)size);
    free(data);return cache;
}
void mines_cache_close(VkDevice device,VkPipelineCache cache,int save) {
    if(!cache)return;
    const struct pin_abi *api=pin_abi();size_t size=0;
    if(save && api->fs_open && cache_data(device,cache,&size,NULL)==VK_SUCCESS && size && size<=CACHE_LIMIT) {
        void *data=malloc(size+sizeof(struct cache_file));void *payload=data?(char *)data+sizeof(struct cache_file):NULL;
        if(data && cache_data(device,cache,&size,payload)==VK_SUCCESS && valid_header(payload,size)) {
            struct cache_file header={.magic="PINVK01",.size=(uint32_t)size,.checksum=checksum(payload,size)};
            memcpy(data,&header,sizeof(header));size+=sizeof(header);
            int fd=api->fs_open(PIN_ROOT_SAVE,temp,PIN_O_WRITE|PIN_O_CREATE|PIN_O_TRUNC);
            if(fd>=0) {
                size_t written=0;
                while(written<size){int64_t n=api->fs_write(fd,(char *)data+written,size-written);if(n<=0)break;written+=(size_t)n;}
                int synced=written==size && !api->fs_sync(fd);api->fs_close(fd);
                if(synced && !api->fs_rename(PIN_ROOT_SAVE,temp,path))pin_log("MINES cache saved bytes %u",(unsigned)size);
                else api->fs_remove(PIN_ROOT_SAVE,temp);
            }
        }
        free(data);
    }
    destroy_cache(device,cache,NULL);
}
