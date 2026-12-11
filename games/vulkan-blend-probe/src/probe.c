/* SPDX-License-Identifier: MIT. Real MRT draws and fenced GPU readback. */
#include "probe.h"
#include "blend_vk.h"
#include "blend_shaders.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define W 64u
#define BYTES (W*W*4u)
#define CASES 4u
#define GUARD 64u
/* One more pass after the blend cases: every pixel is covered twice by its own
 * 1x1-scissored draw, 8192 draws in one render pass. That binner list cannot
 * fit one command-list BO, so the driver chains several with BRANCH. A lost or
 * misordered segment leaves pixels at the clear value or blended once. */
#define TOTAL (CASES+1u)
#define CHAIN_DRAWS (2u*W*W)
#define PAYLOAD (TOTAL*2u*BYTES)
PFN_vkGetInstanceProcAddr blend_resolve;
static unsigned validation_errors;
#define CHECK(call) do { VkResult r=(call);if(r!=VK_SUCCESS){blend_log("BLEND failure: %s result=%d",#call,r);exit(2);} }while(0)
static VKAPI_ATTR VkBool32 VKAPI_CALL debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,VkDebugUtilsMessageTypeFlagsEXT type,const VkDebugUtilsMessengerCallbackDataEXT *d,void *arg) {
 (void)type;(void)arg;if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT){validation_errors++;blend_log("BLEND validation: %s",d->pMessage);}return VK_FALSE;
}
static uint32_t memory_type(VkPhysicalDevice gpu,uint32_t bits,VkMemoryPropertyFlags flags) {
 VkPhysicalDeviceMemoryProperties p;vkGetPhysicalDeviceMemoryProperties(gpu,&p);
 for(uint32_t i=0;i<p.memoryTypeCount;i++)if((bits&(1u<<i)) && (p.memoryTypes[i].propertyFlags&flags)==flags)return i;
 blend_log("BLEND no compatible memory");exit(3);
}
static VkDeviceMemory image_memory(VkDevice d,VkPhysicalDevice g,VkImage image) {
 VkMemoryRequirements r;vkGetImageMemoryRequirements(d,image,&r);
 VkMemoryAllocateInfo a={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=r.size,.memoryTypeIndex=memory_type(g,r.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
 VkDeviceMemory m;CHECK(vkAllocateMemory(d,&a,NULL,&m));CHECK(vkBindImageMemory(d,image,m,0));return m;
}
static VkShaderModule shader(VkDevice d,const uint32_t *code,size_t bytes) {
 VkShaderModuleCreateInfo c={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=bytes,.pCode=code};VkShaderModule s;CHECK(vkCreateShaderModule(d,&c,NULL,&s));return s;
}
static VkPipelineColorBlendAttachmentState additive(void) {
 return (VkPipelineColorBlendAttachmentState){.blendEnable=VK_TRUE,.srcColorBlendFactor=VK_BLEND_FACTOR_ONE,.dstColorBlendFactor=VK_BLEND_FACTOR_ONE,.colorBlendOp=VK_BLEND_OP_ADD,.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE,.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE,.alphaBlendOp=VK_BLEND_OP_ADD,.colorWriteMask=15};
}
static VkPipelineColorBlendAttachmentState reveal(void) {
 return (VkPipelineColorBlendAttachmentState){.blendEnable=VK_TRUE,.srcColorBlendFactor=VK_BLEND_FACTOR_ZERO,.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,.colorBlendOp=VK_BLEND_OP_ADD,.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO,.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,.alphaBlendOp=VK_BLEND_OP_ADD,.colorWriteMask=15};
}
int blend_probe_run(int validation,const char *report_path,int collapse_blends) {
 blend_vk_load(VK_NULL_HANDLE);
 int active=0;const char *layer="VK_LAYER_KHRONOS_validation",*extension=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
 if(validation) {
  PFN_vkEnumerateInstanceLayerProperties enumerate=(PFN_vkEnumerateInstanceLayerProperties)blend_resolve(NULL,"vkEnumerateInstanceLayerProperties");
  uint32_t n=0;if(enumerate && enumerate(&n,NULL)==VK_SUCCESS){VkLayerProperties *p=calloc(n,sizeof(*p));CHECK(enumerate(&n,p));for(unsigned i=0;i<n;i++)if(!strcmp(p[i].layerName,layer))active=1;free(p);}
 }
 VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="Independent MRT blend readback",.apiVersion=VK_API_VERSION_1_0};
 VkInstanceCreateInfo ic={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app,.enabledLayerCount=active?1:0,.ppEnabledLayerNames=&layer,.enabledExtensionCount=active?1:0,.ppEnabledExtensionNames=&extension};
 VkInstance instance;CHECK(vkCreateInstance(&ic,NULL,&instance));blend_vk_load(instance);
 VkDebugUtilsMessengerEXT messenger=VK_NULL_HANDLE;
 PFN_vkDestroyDebugUtilsMessengerEXT destroy_debug=NULL;
 if(active) {
  PFN_vkCreateDebugUtilsMessengerEXT create=(PFN_vkCreateDebugUtilsMessengerEXT)blend_resolve(instance,"vkCreateDebugUtilsMessengerEXT");
  destroy_debug=(PFN_vkDestroyDebugUtilsMessengerEXT)blend_resolve(instance,"vkDestroyDebugUtilsMessengerEXT");
  if(!create||!destroy_debug)return 4;
  VkDebugUtilsMessengerCreateInfoEXT c={.sType=VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,.pfnUserCallback=debug};CHECK(create(instance,&c,NULL,&messenger));
 }
 uint32_t n=0;CHECK(vkEnumeratePhysicalDevices(instance,&n,NULL));if(!n)return 5;
 VkPhysicalDevice *devices=calloc(n,sizeof(*devices));if(!devices)return 5;
 CHECK(vkEnumeratePhysicalDevices(instance,&n,devices));VkPhysicalDevice gpu=devices[0];free(devices);
 VkPhysicalDeviceFeatures supported;vkGetPhysicalDeviceFeatures(gpu,&supported);
 if(!supported.independentBlend){blend_log("BLEND unavailable: independentBlend=false; no invalid pipeline created");if(messenger)destroy_debug(instance,messenger,NULL);vkDestroyInstance(instance,NULL);return 6;}
 VkPhysicalDeviceProperties props;vkGetPhysicalDeviceProperties(gpu,&props);blend_log("BLEND device=%s independentBlend=1 validation=%d",props.deviceName,active);
 uint32_t families=0;vkGetPhysicalDeviceQueueFamilyProperties(gpu,&families,NULL);VkQueueFamilyProperties *fp=calloc(families,sizeof(*fp));vkGetPhysicalDeviceQueueFamilyProperties(gpu,&families,fp);
 uint32_t family=0;while(family<families && !(fp[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))family++;free(fp);if(family==families)return 7;
 float priority=1;VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
 VkPhysicalDeviceFeatures enabled={.independentBlend=VK_TRUE};
 VkDeviceCreateInfo dc={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi,.pEnabledFeatures=&enabled};
 VkDevice d;CHECK(vkCreateDevice(gpu,&dc,NULL,&d));VkQueue queue;vkGetDeviceQueue(d,family,0,&queue);
 VkImage images[2];VkDeviceMemory memories[2];VkImageView views[2];
 for(unsigned i=0;i<2;i++) {
  VkImageCreateInfo c={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,.extent={W,W,1},.mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT};CHECK(vkCreateImage(d,&c,NULL,&images[i]));memories[i]=image_memory(d,gpu,images[i]);
  VkImageViewCreateInfo v={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=images[i],.viewType=VK_IMAGE_VIEW_TYPE_2D,.format=c.format,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};CHECK(vkCreateImageView(d,&v,NULL,&views[i]));
 }
 VkBufferCreateInfo bc={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=PAYLOAD+2*GUARD,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};VkBuffer buffer;CHECK(vkCreateBuffer(d,&bc,NULL,&buffer));VkMemoryRequirements req;vkGetBufferMemoryRequirements(d,buffer,&req);
 VkMemoryAllocateInfo ma={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=memory_type(gpu,req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};VkDeviceMemory read;CHECK(vkAllocateMemory(d,&ma,NULL,&read));CHECK(vkBindBufferMemory(d,buffer,read,0));
 unsigned char *pixels;CHECK(vkMapMemory(d,read,0,VK_WHOLE_SIZE,0,(void **)&pixels));memset(pixels,0xa5,PAYLOAD+2*GUARD);
 VkAttachmentDescription attachments[2];for(unsigned i=0;i<2;i++)attachments[i]=(VkAttachmentDescription){.format=VK_FORMAT_R8G8B8A8_UNORM,.samples=VK_SAMPLE_COUNT_1_BIT,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,.storeOp=VK_ATTACHMENT_STORE_OP_STORE,.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED,.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
 VkAttachmentReference refs[2]={{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},{1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
 VkSubpassDescription sub={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=2,.pColorAttachments=refs};
 VkSubpassDependency deps[2]={{.srcSubpass=VK_SUBPASS_EXTERNAL,.dstSubpass=0,.srcStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT,.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT,.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},{.srcSubpass=0,.dstSubpass=VK_SUBPASS_EXTERNAL,.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT,.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT}};
 VkRenderPassCreateInfo rc={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=2,.pAttachments=attachments,.subpassCount=1,.pSubpasses=&sub,.dependencyCount=2,.pDependencies=deps};VkRenderPass render;CHECK(vkCreateRenderPass(d,&rc,NULL,&render));
 VkFramebufferCreateInfo fc={.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,.renderPass=render,.attachmentCount=2,.pAttachments=views,.width=W,.height=W,.layers=1};VkFramebuffer fb;CHECK(vkCreateFramebuffer(d,&fc,NULL,&fb));
 VkShaderModule vert=shader(d,blend_vert_spv,sizeof(blend_vert_spv)),frag=shader(d,blend_frag_spv,sizeof(blend_frag_spv));
 VkPipelineShaderStageCreateInfo stages[2]={{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=vert,.pName="main"},{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.module=frag,.pName="main"}};
 VkPipelineVertexInputStateCreateInfo vertex={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};VkPipelineInputAssemblyStateCreateInfo assembly={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
 VkViewport viewport={0,0,W,W,0,1};VkRect2D scissor={{0,0},{W,W}};VkPipelineViewportStateCreateInfo vp={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.pViewports=&viewport,.scissorCount=1,.pScissors=&scissor};
 VkPipelineRasterizationStateCreateInfo raster={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,.polygonMode=VK_POLYGON_MODE_FILL,.cullMode=VK_CULL_MODE_NONE,.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE,.lineWidth=1};VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
 VkPipelineLayoutCreateInfo lc={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};VkPipelineLayout layout;CHECK(vkCreatePipelineLayout(d,&lc,NULL,&layout));
 VkPipeline pipelines[TOTAL];
 VkDynamicState dynamic_scissor=VK_DYNAMIC_STATE_SCISSOR;
 VkPipelineDynamicStateCreateInfo dynamic={.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,.dynamicStateCount=1,.pDynamicStates=&dynamic_scissor};
 for(unsigned c=0;c<TOTAL;c++) {
  VkPipelineColorBlendAttachmentState ba[2]={c&1?reveal():additive(),c&1?additive():reveal()};
  if(c>=2 && c<CASES){ba[0].colorWriteMask=VK_COLOR_COMPONENT_R_BIT;ba[1].colorWriteMask=VK_COLOR_COMPONENT_G_BIT;}
  if(collapse_blends)ba[1]=ba[0]; /* Valid GPU operation; checker must reject it. */
  VkPipelineColorBlendStateCreateInfo blend={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.attachmentCount=2,.pAttachments=ba};
  VkGraphicsPipelineCreateInfo pc={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=stages,.pVertexInputState=&vertex,.pInputAssemblyState=&assembly,.pViewportState=&vp,.pRasterizationState=&raster,.pMultisampleState=&ms,.pColorBlendState=&blend,.pDynamicState=c==CASES?&dynamic:NULL,.layout=layout,.renderPass=render};CHECK(vkCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&pc,NULL,&pipelines[c]));
 }
 VkCommandPoolCreateInfo cp={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.queueFamilyIndex=family};VkCommandPool pool;CHECK(vkCreateCommandPool(d,&cp,NULL,&pool));VkCommandBufferAllocateInfo ca={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};VkCommandBuffer cmd;CHECK(vkAllocateCommandBuffers(d,&ca,&cmd));VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};CHECK(vkBeginCommandBuffer(cmd,&begin));
 for(unsigned c=0;c<TOTAL;c++) {
  VkClearValue clears[2]={{{{0.25f,0.5f,0.75f,1}}},{{{0.25f,0.5f,0.75f,1}}}};
  VkRenderPassBeginInfo rb={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,.renderPass=render,.framebuffer=fb,.renderArea={{0,0},{W,W}},.clearValueCount=2,.pClearValues=clears};vkCmdBeginRenderPass(cmd,&rb,VK_SUBPASS_CONTENTS_INLINE);vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelines[c]);
  if(c==CASES) {
   for(unsigned draw=0;draw<CHAIN_DRAWS;draw++) {
    unsigned pixel=draw%(W*W);VkRect2D one={{(int32_t)(pixel%W),(int32_t)(pixel/W)},{1,1}};
    vkCmdSetScissor(cmd,0,1,&one);vkCmdDraw(cmd,3,1,0,0);
   }
  } else {vkCmdDraw(cmd,3,1,0,0);vkCmdDraw(cmd,3,1,0,0);}
  vkCmdEndRenderPass(cmd);
  for(unsigned i=0;i<2;i++){VkBufferImageCopy copy={.bufferOffset=GUARD+(c*2+i)*BYTES,.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={W,W,1}};vkCmdCopyImageToBuffer(cmd,images[i],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);}
 }
 VkBufferMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.buffer=buffer,.size=VK_WHOLE_SIZE};vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,1,&barrier,0,NULL);CHECK(vkEndCommandBuffer(cmd));
 VkFenceCreateInfo fci={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence;CHECK(vkCreateFence(d,&fci,NULL,&fence));VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};CHECK(vkQueueSubmit(queue,1,&submit,fence));CHECK(vkWaitForFences(d,1,&fence,VK_TRUE,10000000000ull));
 unsigned errors=0,guards=0,max_error=0;const unsigned char clear[4]={64,128,191,255},expected[2][4]={{192,192,223,255},{36,98,168,64}};
 for(unsigned c=0;c<TOTAL;c++)for(unsigned i=0;i<2;i++) {
  const unsigned char *p=pixels+GUARD+(c*2+i)*BYTES;unsigned mode=(c&1)^i;
  unsigned before=errors;
  for(unsigned pixel=0;pixel<W*W;pixel++)for(unsigned k=0;k<4;k++) {
   int want=c>=2 && c<CASES && k!=(i==0?0:1)?clear[k]:expected[mode][k];int delta=(int)p[pixel*4+k]-want;if(delta<0)delta=-delta;
   if((unsigned)delta>max_error)max_error=delta;if(delta>2)errors++;
  }
  blend_log("BLEND case=%u target=%u rgba=%u,%u,%u,%u mismatches=%u",c,i,p[0],p[1],p[2],p[3],errors-before);
 }
 for(unsigned i=0;i<GUARD;i++)if(pixels[i]!=0xa5 || pixels[GUARD+PAYLOAD+i]!=0xa5)guards++;
 vkUnmapMemory(d,read);CHECK(vkDeviceWaitIdle(d));vkDestroyFence(d,fence,NULL);vkDestroyCommandPool(d,pool,NULL);
 for(unsigned c=0;c<TOTAL;c++)vkDestroyPipeline(d,pipelines[c],NULL);vkDestroyPipelineLayout(d,layout,NULL);vkDestroyShaderModule(d,vert,NULL);vkDestroyShaderModule(d,frag,NULL);vkDestroyFramebuffer(d,fb,NULL);vkDestroyRenderPass(d,render,NULL);
 for(unsigned i=0;i<2;i++){vkDestroyImageView(d,views[i],NULL);vkDestroyImage(d,images[i],NULL);vkFreeMemory(d,memories[i],NULL);}vkDestroyBuffer(d,buffer,NULL);vkFreeMemory(d,read,NULL);vkDestroyDevice(d,NULL);
 if(messenger)destroy_debug(instance,messenger,NULL);vkDestroyInstance(instance,NULL);
 int passed=!errors&&!guards&&!validation_errors;
 FILE *out=fopen(report_path,"wb");if(!out)return 8;
 fprintf(out,"{\"result\":\"%s\",\"cases\":%u,\"targets\":2,\"pixels_checked\":%u,\"channel_mismatches\":%u,\"guard_errors\":%u,\"max_channel_error\":%u,\"validation_active\":%d,\"validation_errors\":%u}\n",passed?"PASS":"FAIL",TOTAL,TOTAL*2*W*W,errors,guards,max_error,active,validation_errors);fclose(out);
 blend_log("BLEND %s cases=%u pixels=%u mismatches=%u guards=%u max_error=%u validation_errors=%u chained_draws=%u",passed?"PASS":"FAIL",TOTAL,TOTAL*2*W*W,errors,guards,max_error,validation_errors,CHAIN_DRAWS);
 return passed?0:1;
}
