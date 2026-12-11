// SPDX-License-Identifier: MIT
// A real Vulkan 1.0 host acceptance fixture. Not a Pinstant Vulkan driver.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef PINSTANT_NATIVE_VULKAN
#include "pinstant_vk_dispatch.h"
#include "triangle_spirv.h"
#include <pinstant/pin.h>
extern int pinstant_triangle_present(const unsigned char *, unsigned, unsigned);
#else
#include <vulkan/vulkan.h>
#endif
#define WIDTH 128
#define CHECK(call)                                                            \
  do {                                                                         \
    VkResult r = (call);                                                       \
    if (r != VK_SUCCESS) {                                                     \
      fprintf(stderr, "%s: VkResult %d\n", #call, r);                          \
      exit(2);                                                                 \
    }                                                                          \
  } while (0)
static unsigned validation_errors;
#ifndef PINSTANT_NATIVE_VULKAN
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
              VkDebugUtilsMessageTypeFlagsEXT type,
              const VkDebugUtilsMessengerCallbackDataEXT *data, void *ctx) {
  (void)type;
  (void)ctx;
  if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
    ++validation_errors;
    fprintf(stderr, "Vulkan validation: %s\n", data->pMessage);
  }
  return VK_FALSE;
}
#endif
static uint32_t memory_type(VkPhysicalDevice gpu, uint32_t bits,
                            VkMemoryPropertyFlags flags) {
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(gpu, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
    if ((bits & (1u << i)) &&
        (props.memoryTypes[i].propertyFlags & flags) == flags)
      return i;
  fprintf(stderr, "No compatible memory type\n");
  exit(3);
}
static VkDeviceMemory bind_image(VkDevice dev, VkPhysicalDevice gpu,
                                 VkImage image) {
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(dev, image, &req);
  VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size,
      .memoryTypeIndex = memory_type(gpu, req.memoryTypeBits,
                                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
  VkDeviceMemory mem;
  CHECK(vkAllocateMemory(dev, &ai, NULL, &mem));
  CHECK(vkBindImageMemory(dev, image, mem, 0));
  return mem;
}
static VkShaderModule shader(VkDevice dev, const char *path) {
#ifdef PINSTANT_NATIVE_VULKAN
  const uint32_t *bytes = strstr(path,"vert") ? triangle_vert_spv : triangle_frag_spv;
  size_t size = strstr(path,"vert") ? sizeof(triangle_vert_spv) : sizeof(triangle_frag_spv);
#else
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    exit(4);
  }
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  rewind(f);
  if (size <= 0 || size % 4) {
    fprintf(stderr, "Invalid SPIR-V size\n");
    exit(4);
  }
  uint32_t *bytes = malloc(size);
  if (!bytes || fread(bytes, 1, size, f) != (size_t)size)
    exit(4);
  fclose(f);
#endif
  VkShaderModuleCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = (size_t)size,
      .pCode = bytes};
  VkShaderModule result;
  CHECK(vkCreateShaderModule(dev, &ci, NULL, &result));
#ifndef PINSTANT_NATIVE_VULKAN
  free(bytes);
#endif
  return result;
}
#ifdef PINSTANT_NATIVE_VULKAN
int native_vulkan_triangle(VkInstance instance) {
  pin_log("VK_TRIANGLE load dispatch");
  load_native_vulkan(instance);
  pin_log("VK_TRIANGLE dispatch ready");
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  PFN_vkDestroyDebugUtilsMessengerEXT destroy_debug = NULL;
#else
int main(void) {
  uint32_t count = 0;
  CHECK(vkEnumerateInstanceLayerProperties(&count, NULL));
  VkLayerProperties *layers = calloc(count, sizeof(*layers));
  CHECK(vkEnumerateInstanceLayerProperties(&count, layers));
  int validation = 0;
  for (uint32_t i = 0; i < count; ++i)
    if (!strcmp(layers[i].layerName, "VK_LAYER_KHRONOS_validation"))
      validation = 1;
  free(layers);
  const char *layer = "VK_LAYER_KHRONOS_validation",
             *extension = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
  VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                           .pApplicationName = "Pinstant Vulkan host fixture",
                           .apiVersion = VK_API_VERSION_1_0};
  VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                              .pApplicationInfo = &app,
                              .enabledLayerCount = validation ? 1 : 0,
                              .ppEnabledLayerNames = &layer,
                              .enabledExtensionCount = validation ? 1 : 0,
                              .ppEnabledExtensionNames = &extension};
  VkInstance instance;
  CHECK(vkCreateInstance(&ici, NULL, &instance));
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  PFN_vkDestroyDebugUtilsMessengerEXT destroy_debug = NULL;
  if (validation) {
    PFN_vkCreateDebugUtilsMessengerEXT create_debug =
        (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            instance, "vkCreateDebugUtilsMessengerEXT");
    destroy_debug = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
        instance, "vkDestroyDebugUtilsMessengerEXT");
    if (!create_debug || !destroy_debug)
      return 5;
    VkDebugUtilsMessengerCreateInfoEXT di = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback = debug_message};
    CHECK(create_debug(instance, &di, NULL, &messenger));
  }
#endif
#ifdef PINSTANT_NATIVE_VULKAN
  uint32_t count = 0;
#endif
  CHECK(vkEnumeratePhysicalDevices(instance, &count, NULL));
  if (!count)
    return 6;
  VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
  CHECK(vkEnumeratePhysicalDevices(instance, &count, devices));
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE device handle ready");
#endif
  VkPhysicalDevice gpu = devices[0];
  free(devices);
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(gpu, &props);
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE properties ready");
#endif
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, NULL);
  VkQueueFamilyProperties *families = calloc(count, sizeof(*families));
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families);
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE queue families ready");
#endif
  uint32_t family = 0;
  while (family < count &&
         !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
    ++family;
  free(families);
  if (family == count)
    return 7;
  float priority = 1;
  VkDeviceQueueCreateInfo qi = {.sType =
                                    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                .queueFamilyIndex = family,
                                .queueCount = 1,
                                .pQueuePriorities = &priority};
  VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                            .queueCreateInfoCount = 1,
                            .pQueueCreateInfos = &qi};
  VkDevice dev;
  CHECK(vkCreateDevice(gpu, &dci, NULL, &dev));
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE device ready");
#endif
  VkQueue queue;
  vkGetDeviceQueue(dev, family, 0, &queue);
  VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                          .imageType = VK_IMAGE_TYPE_2D,
                          .format = VK_FORMAT_R8G8B8A8_UNORM,
                          .extent = {WIDTH, WIDTH, 1},
                          .mipLevels = 1,
                          .arrayLayers = 1,
                          .samples = VK_SAMPLE_COUNT_1_BIT,
                          .tiling = VK_IMAGE_TILING_OPTIMAL,
                          .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                          .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  VkImage image;
  CHECK(vkCreateImage(dev, &ii, NULL, &image));
  VkDeviceMemory image_mem = bind_image(dev, gpu, image);
  VkImageViewCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  VkImageView view;
  CHECK(vkCreateImageView(dev, &vi, NULL, &view));
  VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = WIDTH * WIDTH * 4,
                           .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VkBuffer buffer;
  CHECK(vkCreateBuffer(dev, &bi, NULL, &buffer));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(dev, buffer, &req);
  VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size,
      .memoryTypeIndex = memory_type(gpu, req.memoryTypeBits,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
  VkDeviceMemory read_mem;
  CHECK(vkAllocateMemory(dev, &mai, NULL, &read_mem));
  CHECK(vkBindBufferMemory(dev, buffer, read_mem, 0));
  VkAttachmentDescription attachment = {
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {.pipelineBindPoint =
                                  VK_PIPELINE_BIND_POINT_GRAPHICS,
                              .colorAttachmentCount = 1,
                              .pColorAttachments = &ref};
  VkSubpassDependency dependencies[2] = {
      {.srcSubpass = VK_SUBPASS_EXTERNAL,
       .dstSubpass = 0,
       .srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
       .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
       .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
      {.srcSubpass = 0,
       .dstSubpass = VK_SUBPASS_EXTERNAL,
       .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
       .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
       .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
       .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT}};
  VkRenderPassCreateInfo ri = {.sType =
                                   VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                               .attachmentCount = 1,
                               .pAttachments = &attachment,
                               .subpassCount = 1,
                               .pSubpasses = &sub,
                               .dependencyCount = 2,
                               .pDependencies = dependencies};
  VkRenderPass render;
  CHECK(vkCreateRenderPass(dev, &ri, NULL, &render));
  VkFramebufferCreateInfo fi = {.sType =
                                    VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                .renderPass = render,
                                .attachmentCount = 1,
                                .pAttachments = &view,
                                .width = WIDTH,
                                .height = WIDTH,
                                .layers = 1};
  VkFramebuffer framebuffer;
  CHECK(vkCreateFramebuffer(dev, &fi, NULL, &framebuffer));
  VkShaderModule vert = shader(dev, "build/vulkan/triangle.vert.spv"),
                 frag = shader(dev, "build/vulkan/triangle.frag.spv");
  VkPipelineShaderStageCreateInfo stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_VERTEX_BIT,
       .module = vert,
       .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
       .module = frag,
       .pName = "main"}};
  VkPipelineVertexInputStateCreateInfo vertex = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo assembly = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
  VkViewport viewport = {0, 0, WIDTH, WIDTH, 0, 1};
  VkRect2D scissor = {{0, 0}, {WIDTH, WIDTH}};
  VkPipelineViewportStateCreateInfo vp = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &viewport,
      .scissorCount = 1,
      .pScissors = &scissor};
  VkPipelineRasterizationStateCreateInfo raster = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL,
      .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
      .lineWidth = 1};
  VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {.colorWriteMask = 15};
  VkPipelineColorBlendStateCreateInfo blend = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &ba};
  VkPipelineLayoutCreateInfo pli = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  VkPipelineLayout layout;
  CHECK(vkCreatePipelineLayout(dev, &pli, NULL, &layout));
  VkGraphicsPipelineCreateInfo pi = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vertex,
      .pInputAssemblyState = &assembly,
      .pViewportState = &vp,
      .pRasterizationState = &raster,
      .pMultisampleState = &ms,
      .pColorBlendState = &blend,
      .layout = layout,
      .renderPass = render};
  VkPipeline pipeline;
  CHECK(
      vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, NULL, &pipeline));
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE pipeline ready");
#endif
  VkCommandPoolCreateInfo pooli = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = family};
  VkCommandPool pool;
  CHECK(vkCreateCommandPool(dev, &pooli, NULL, &pool));
  VkCommandBufferAllocateInfo cai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
  VkCommandBuffer cmd;
  CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkBeginCommandBuffer(cmd, &begin));
  VkClearValue clear = {.color = {{.02f, .03f, .05f, 1}}};
  VkRenderPassBeginInfo rb = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                              .renderPass = render,
                              .framebuffer = framebuffer,
                              .renderArea = {{0, 0}, {WIDTH, WIDTH}},
                              .clearValueCount = 1,
                              .pClearValues = &clear};
  vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRenderPass(cmd);
  VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {WIDTH, WIDTH, 1}};
  vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         buffer, 1, &copy);
  VkBufferMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = buffer,
      .offset = 0,
      .size = VK_WHOLE_SIZE};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &barrier, 0,
                       NULL);
  CHECK(vkEndCommandBuffer(cmd));
  VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  CHECK(vkCreateFence(dev, &fci, NULL, &fence));
  VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                         .commandBufferCount = 1,
                         .pCommandBuffers = &cmd};
  CHECK(vkQueueSubmit(queue, 1, &submit, fence));
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE submitted");
#endif
  CHECK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ULL));
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE GPU fence complete");
#endif
  unsigned char *pixels;
  CHECK(vkMapMemory(dev, read_mem, 0, VK_WHOLE_SIZE, 0, (void **)&pixels));
  unsigned covered = 0;
  for (unsigned i = 0; i < WIDTH * WIDTH; ++i)
    if (pixels[i * 4] + pixels[i * 4 + 1] + pixels[i * 4 + 2] > 150)
      ++covered;
  unsigned center = (WIDTH / 2 * WIDTH + WIDTH / 2) * 4,
           corner = (8 * WIDTH + 8) * 4;
  int passed = covered > 4500 && covered < 6000 &&
               pixels[center] + pixels[center + 1] + pixels[center + 2] > 200 &&
               pixels[corner] + pixels[corner + 1] + pixels[corner + 2] < 60;
#ifdef PINSTANT_NATIVE_VULKAN
  FILE *out = fopen("save:/vulkan-triangle.ppm", "wb");
#else
  FILE *out = fopen("build/vulkan/offscreen.ppm", "wb");
#endif
  if (!out)
    return 8;
  fprintf(out, "P6\n%d %d\n255\n", WIDTH, WIDTH);
  for (unsigned i = 0; i < WIDTH * WIDTH; ++i)
    fwrite(pixels + i * 4, 1, 3, out);
  fclose(out);
#ifdef PINSTANT_NATIVE_VULKAN
  pin_log("VK_TRIANGLE pixels: covered=%u center=%u corner=%u",covered,
          pixels[center]+pixels[center+1]+pixels[center+2],pixels[corner]+pixels[corner+1]+pixels[corner+2]);
  if (passed && pinstant_triangle_present(pixels,WIDTH,WIDTH)) passed = 0;
#endif
  vkUnmapMemory(dev, read_mem);
  CHECK(vkDeviceWaitIdle(dev));
  vkDestroyFence(dev, fence, NULL);
  vkDestroyCommandPool(dev, pool, NULL);
  vkDestroyPipeline(dev, pipeline, NULL);
  vkDestroyPipelineLayout(dev, layout, NULL);
  vkDestroyShaderModule(dev, vert, NULL);
  vkDestroyShaderModule(dev, frag, NULL);
  vkDestroyFramebuffer(dev, framebuffer, NULL);
  vkDestroyRenderPass(dev, render, NULL);
  vkDestroyImageView(dev, view, NULL);
  vkDestroyImage(dev, image, NULL);
  vkFreeMemory(dev, image_mem, NULL);
  vkDestroyBuffer(dev, buffer, NULL);
  vkFreeMemory(dev, read_mem, NULL);
  vkDestroyDevice(dev, NULL);
  if (messenger)
    destroy_debug(instance, messenger, NULL);
#ifndef PINSTANT_NATIVE_VULKAN
  vkDestroyInstance(instance, NULL);
#endif
#ifdef PINSTANT_NATIVE_VULKAN
  printf("NATIVE VULKAN %s: %s; covered=%u; errors=%u\n",
         passed && !validation_errors ? "PASS" : "FAIL", props.deviceName,covered,validation_errors);
#else
  printf("HOST VULKAN %s: %s; covered=%u; validation=%s; errors=%u\n",
         passed && !validation_errors ? "PASS" : "FAIL", props.deviceName,
         covered, validation ? "enabled" : "unavailable", validation_errors);
#endif
  return passed && !validation_errors ? 0 : 1;
}
