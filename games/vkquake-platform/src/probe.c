/* SPDX-License-Identifier: GPL-2.0-or-later
 * vkQuake renderer/platform bring-up; not the complete game engine.
 */
#include "vq.h"
#include "vq_vk.h"
#include "warp_shader.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define W 512u
#define INPUT 64u
#define INPUT_BYTES (INPUT * INPUT * 4)
#define OUTPUT_BYTES (W * W * 4)
PFN_vkGetInstanceProcAddr vq_resolve;
static unsigned errors;
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
      VkDebugUtilsMessageTypeFlagsEXT type,
      const VkDebugUtilsMessengerCallbackDataEXT *data, void *user) {
  (void)type;
  (void)user;
  if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
    errors++;
    vq_log("VQ validation %s", data->pMessage);
  }
  return VK_FALSE;
}
struct image {
  VkImage image;
  VkDeviceMemory memory;
  VkImageView view;
};
static int image_create(VkDevice device,
                        const VkPhysicalDeviceMemoryProperties *mp,
                        struct image *out, unsigned width, VkFormat format,
                        VkImageUsageFlags usage, VkImageTiling tiling,
                        VkImageAspectFlags aspect) {
  VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                          .imageType = VK_IMAGE_TYPE_2D,
                          .format = format,
                          .extent = {width, width, 1},
                          .mipLevels = 1,
                          .arrayLayers = 1,
                          .samples = VK_SAMPLE_COUNT_1_BIT,
                          .tiling = tiling,
                          .usage = usage,
                          .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  if (vkCreateImage(device, &ci, NULL, &out->image))
    return -1;
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(device, out->image, &req);
  unsigned type = 0;
  while (type < mp->memoryTypeCount && !(req.memoryTypeBits & (1u << type)))
    type++;
  if (type == mp->memoryTypeCount)
    return -1;
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                             .allocationSize = req.size,
                             .memoryTypeIndex = type};
  if (vkAllocateMemory(device, &ai, NULL, &out->memory) ||
      vkBindImageMemory(device, out->image, out->memory, 0))
    return -1;
  if (aspect) {
    VkImageViewCreateInfo vi = {.sType =
                                    VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = out->image,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = format,
                                .subresourceRange = {aspect, 0, 1, 0, 1}};
    if (vkCreateImageView(device, &vi, NULL, &out->view))
      return -1;
  }
  return 0;
}
static void image_destroy(VkDevice device, struct image *i) {
  if (i->view)
    vkDestroyImageView(device, i->view, NULL);
  if (i->image)
    vkDestroyImage(device, i->image, NULL);
  if (i->memory)
    vkFreeMemory(device, i->memory, NULL);
}
static void image_barrier(VkCommandBuffer cmd, VkImage image,
                          VkImageAspectFlags aspect, VkImageLayout old,
                          VkImageLayout next, VkAccessFlags source,
                          VkAccessFlags dest, VkPipelineStageFlags a,
                          VkPipelineStageFlags b) {
  VkImageMemoryBarrier m = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                            .srcAccessMask = source,
                            .dstAccessMask = dest,
                            .oldLayout = old,
                            .newLayout = next,
                            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                            .image = image,
                            .subresourceRange = {aspect, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd, a, b, 0, 0, NULL, 0, NULL, 1, &m);
}
static void host_barrier(VkCommandBuffer cmd, VkBuffer buffer) {
  VkBufferMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                             .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                             .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
                             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .buffer = buffer,
                             .size = VK_WHOLE_SIZE};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &b, 0, NULL);
}
struct compile_work {
  VkDevice device;
  VkComputePipelineCreateInfo info;
  VkPipeline *pipeline;
};
static int compile(const struct pin_vk_setup *job, void *arg) {
  (void)job;
  struct compile_work *w = arg;
  return vkCreateComputePipelines(w->device, VK_NULL_HANDLE, 1, &w->info, NULL,
                                  w->pipeline);
}
static void color(unsigned x, unsigned y, unsigned char *p) {
  p[0] = x * 4;
  p[1] = y * 4;
  p[2] = ((x / 8 + y / 8) & 1) ? 224 : 32;
  p[3] = 255;
}
static int warp_check(const unsigned char *pixels, float time) {
  unsigned exact = 0;
  for (unsigned y = 0; y < W; y++)
    for (unsigned x = 0; x < W; x++) {
      float sx = (float)x / W * 128.0f, sy = (1.0f - (float)y / W) * 128.0f;
      float a = fmodf(sy * 2.0f + time * (128.0f / 3.14159f), 256.0f);
      float b = fmodf(sx * 2.0f + time * (128.0f / 3.14159f), 256.0f);
      float u = (sx + 8.0f * sinf(a * (3.14159f / 128.0f))) / 64.0f;
      float v = 1.0f - (sy + 8.0f * sinf(b * (3.14159f / 128.0f))) / 64.0f;
      int ix = (int)floorf((u - floorf(u)) * INPUT),
          iy = (int)floorf((v - floorf(v)) * INPUT);
      const unsigned char *got = pixels + (y * W + x) * 4;
      unsigned char expected[4];
      color(ix, iy, expected);
      if (!memcmp(got, expected, 4)) {
        exact++;
        continue;
      }
      int nearby = 0;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          color((ix + dx + INPUT) % INPUT, (iy + dy + INPUT) % INPUT, expected);
          if (!memcmp(got, expected, 4))
            nearby = 1;
        }
      if (!nearby) {
        vq_log("VQ warp mismatch x=%u y=%u rgba=%u,%u,%u,%u", x, y, got[0],
               got[1], got[2], got[3]);
        return 0;
      }
    }
  vq_log("VQ warp time=%u exact=%u/%u", (unsigned)(time * 1000), exact, W * W);
  return exact > W * W * 97 / 100;
}
int vq_probe(int native, int validation, int verify_data) {
  VkInstance instance = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkPhysicalDevice gpu;
  VkQueue queue;
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  unsigned char *mapped = NULL;
  struct image input = {0}, output = {0}, linear = {0}, depth = {0};
  VkSampler sampler = VK_NULL_HANDLE;
  VkDescriptorSetLayout layouts[2] = {0};
  VkDescriptorPool descriptors = VK_NULL_HANDLE;
  VkDescriptorSet sets[2];
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkShaderModule shader = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd;
  VkFence fence = VK_NULL_HANDLE;
  VkSurfaceKHR surface = VK_NULL_HANDLE;
  VkSwapchainKHR chain = VK_NULL_HANDLE;
  VkImageView swap_view = VK_NULL_HANDLE;
  VkRenderPass pass = VK_NULL_HANDLE;
  VkFramebuffer frame = VK_NULL_HANDLE;
  int result = -1;
  unsigned warps = 0;
  errors = 0;
#define CHECK(call)                                                            \
  do {                                                                         \
    VkResult r_ = (call);                                                      \
    if (r_) {                                                                  \
      vq_log("VQ error %s: %d", #call, r_);                                    \
      goto done;                                                               \
    }                                                                          \
  } while (0)
  vq_vk_load(VK_NULL_HANDLE);
  const char *extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME,
                              VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
  const char *layer = "VK_LAYER_KHRONOS_validation";
  VkInstanceCreateInfo ci = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .enabledExtensionCount = (native ? 1 : 0) + (validation ? 1 : 0),
      .ppEnabledExtensionNames = extensions + (native ? 0 : 1),
      .enabledLayerCount = validation ? 1 : 0,
      .ppEnabledLayerNames = &layer};
  CHECK(vkCreateInstance(&ci, NULL, &instance));
  vq_vk_load(instance);
  if (validation) {
    VkDebugUtilsMessengerCreateInfoEXT di = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT,
        .pfnUserCallback = debug};
    PFN_vkCreateDebugUtilsMessengerEXT fn =
        (PFN_vkCreateDebugUtilsMessengerEXT)vq_resolve(
            instance, "vkCreateDebugUtilsMessengerEXT");
    CHECK(fn(instance, &di, NULL, &messenger));
  }
  unsigned count = 1;
  CHECK(vkEnumeratePhysicalDevices(instance, &count, &gpu));
  if (!count)
    goto done;
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(gpu, &props);
  vq_log("VQ device %s", props.deviceName);
  VkPhysicalDeviceFeatures features;
  vkGetPhysicalDeviceFeatures(gpu, &features);
  vq_log("VQ limits push=%u storage=%u", props.limits.maxPushConstantsSize,
         props.limits.maxStorageBufferRange);
  VkFormatProperties fp;
  vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_R8G8B8A8_UNORM, &fp);
  VkFormatFeatureFlags required =
      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
      VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  if ((fp.optimalTilingFeatures & required) != required) {
    vq_log("VQ missing RGBA8 features %x", fp.optimalTilingFeatures);
    goto done;
  }
  VkFormat depth_format = VK_FORMAT_D24_UNORM_S8_UINT;
  vkGetPhysicalDeviceFormatProperties(gpu, depth_format, &fp);
  if (!(fp.optimalTilingFeatures &
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
    depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    vkGetPhysicalDeviceFormatProperties(gpu, depth_format, &fp);
    if (!(fp.optimalTilingFeatures &
          VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
      goto done;
  }
  vq_log("VQ baseline formats PASS depth=%u", depth_format);
  count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, NULL);
  VkQueueFamilyProperties *families = calloc(count, sizeof(*families));
  if (!families)
    goto done;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families);
  unsigned family = UINT32_MAX;
  for (unsigned i = 0; i < count; i++)
    if ((families[i].queueFlags & 3) == 3) {
      family = i;
      break;
    }
  free(families);
  if (family == UINT32_MAX)
    goto done;
  float priority = 1;
  VkDeviceQueueCreateInfo qi = {.sType =
                                    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                .queueFamilyIndex = family,
                                .queueCount = 1,
                                .pQueuePriorities = &priority};
  VkPhysicalDeviceFeatures enabled = {
      .shaderStorageImageExtendedFormats =
          features.shaderStorageImageExtendedFormats,
      .independentBlend = features.independentBlend,
      .samplerAnisotropy = features.samplerAnisotropy,
      .sampleRateShading = features.sampleRateShading,
      .fillModeNonSolid = features.fillModeNonSolid,
      .multiDrawIndirect = features.multiDrawIndirect};
  const char *swap_ext = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
  VkDeviceCreateInfo dc = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                           .queueCreateInfoCount = 1,
                           .pQueueCreateInfos = &qi,
                           .pEnabledFeatures = &enabled,
                           .enabledExtensionCount = native ? 1 : 0,
                           .ppEnabledExtensionNames = &swap_ext};
  CHECK(vkCreateDevice(gpu, &dc, NULL, &device));
  vkGetDeviceQueue(device, family, 0, &queue);
  VkPhysicalDeviceMemoryProperties mp;
  vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
  VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = INPUT_BYTES + OUTPUT_BYTES,
                           .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                    VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  CHECK(vkCreateBuffer(device, &bi, NULL, &buffer));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, buffer, &req);
  unsigned type = UINT32_MAX;
  for (unsigned i = 0; i < mp.memoryTypeCount; i++)
    if ((req.memoryTypeBits & (1u << i)) &&
        (mp.memoryTypes[i].propertyFlags & 6) == 6) {
      type = i;
      break;
    }
  if (type == UINT32_MAX)
    goto done;
  VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                             .allocationSize = req.size,
                             .memoryTypeIndex = type};
  CHECK(vkAllocateMemory(device, &ai, NULL, &memory));
  CHECK(vkBindBufferMemory(device, buffer, memory, 0));
  CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void **)&mapped));
  for (unsigned y = 0; y < INPUT; y++)
    for (unsigned x = 0; x < INPUT; x++)
      color(x, y, mapped + (y * INPUT + x) * 4);
  if (image_create(device, &mp, &input, INPUT, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT) ||
      image_create(device, &mp, &output, W, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT) ||
      image_create(device, &mp, &linear, W, VK_FORMAT_B8G8R8A8_UNORM,
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_TILING_LINEAR, 0))
    goto done;
  VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                            .magFilter = VK_FILTER_NEAREST,
                            .minFilter = VK_FILTER_NEAREST,
                            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                            .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                            .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                            .maxLod = 0};
  CHECK(vkCreateSampler(device, &si, NULL, &sampler));
  VkDescriptorType types[] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                              VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
  for (unsigned i = 0; i < 2; i++) {
    VkDescriptorSetLayoutBinding binding = {.binding = 0,
                                            .descriptorType = types[i],
                                            .descriptorCount = 1,
                                            .stageFlags =
                                                VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo li = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &binding};
    CHECK(vkCreateDescriptorSetLayout(device, &li, NULL, &layouts[i]));
  }
  VkDescriptorPoolSize sizes[] = {{types[0], 1}, {types[1], 1}};
  VkDescriptorPoolCreateInfo dp = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 2,
      .poolSizeCount = 2,
      .pPoolSizes = sizes};
  CHECK(vkCreateDescriptorPool(device, &dp, NULL, &descriptors));
  VkDescriptorSetAllocateInfo da = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = descriptors,
      .descriptorSetCount = 2,
      .pSetLayouts = layouts};
  CHECK(vkAllocateDescriptorSets(device, &da, sets));
  VkDescriptorImageInfo images[] = {
      {sampler, input.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
      {VK_NULL_HANDLE, output.view, VK_IMAGE_LAYOUT_GENERAL}};
  for (unsigned i = 0; i < 2; i++) {
    VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                               .dstSet = sets[i],
                               .dstBinding = 0,
                               .descriptorCount = 1,
                               .descriptorType = types[i],
                               .pImageInfo = &images[i]};
    vkUpdateDescriptorSets(device, 1, &wr, 0, NULL);
  }
  VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
  VkPipelineLayoutCreateInfo pl = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 2,
      .pSetLayouts = layouts,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pc};
  CHECK(vkCreatePipelineLayout(device, &pl, NULL, &layout));
  VkShaderModuleCreateInfo sm = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(warp_spv),
      .pCode = warp_spv};
  CHECK(vkCreateShaderModule(device, &sm, NULL, &shader));
  struct compile_work work = {
      .device = device,
      .info =
          {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
           .stage = {.sType =
                         VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                     .module = shader,
                     .pName = "main"},
           .layout = layout},
      .pipeline = &pipeline};
  struct pin_loading_desc job = {.size = sizeof(job),
                                 .flags = PIN_LOADING_CANCELABLE,
                                 .title = "vkQuake renderer bring-up",
                                 .stage = "Compiling upstream water shader"};
  if (vq_setup(&job, compile, &work))
    goto done;
  VkCommandPoolCreateInfo cp = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = family};
  CHECK(vkCreateCommandPool(device, &cp, NULL, &pool));
  VkCommandBufferAllocateInfo ca = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
  CHECK(vkAllocateCommandBuffers(device, &ca, &cmd));
  VkFenceCreateInfo fc = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  CHECK(vkCreateFence(device, &fc, NULL, &fence));
  const float times[] = {0, 1, 2.5f};
  for (unsigned run = 0; run < 3; run++) {
    CHECK(vkResetFences(device, 1, &fence));
    CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo cb = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkBeginCommandBuffer(cmd, &cb));
    if (!run) {
      image_barrier(
          cmd, input.image, 1, VK_IMAGE_LAYOUT_UNDEFINED,
          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      VkBufferImageCopy copy = {.imageSubresource = {1, 0, 0, 1},
                                .imageExtent = {INPUT, INPUT, 1}};
      vkCmdCopyBufferToImage(cmd, buffer, input.image,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
      image_barrier(cmd, input.image, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }
    image_barrier(
        cmd, output.image, 1,
        run ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_GENERAL, run ? VK_ACCESS_TRANSFER_READ_BIT : 0,
        VK_ACCESS_SHADER_WRITE_BIT,
        run ? VK_PIPELINE_STAGE_TRANSFER_BIT
            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 2,
                            sets, 0, NULL);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4,
                       &times[run]);
    vkCmdDispatch(cmd, W / 8, W / 8, 1);
    image_barrier(cmd, output.image, 1, VK_IMAGE_LAYOUT_GENERAL,
                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                  VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy read = {.bufferOffset = INPUT_BYTES,
                              .imageSubresource = {1, 0, 0, 1},
                              .imageExtent = {W, W, 1}};
    vkCmdCopyImageToBuffer(cmd, output.image,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1,
                           &read);
    image_barrier(
        cmd, linear.image, 1,
        run ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        run ? VK_ACCESS_TRANSFER_WRITE_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
        run ? VK_PIPELINE_STAGE_TRANSFER_BIT
            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit blit = {.srcSubresource = {1, 0, 0, 1},
                        .srcOffsets = {{0, 0, 0}, {W, W, 1}},
                        .dstSubresource = {1, 0, 0, 1},
                        .dstOffsets = {{0, 0, 0}, {W, W, 1}}};
    vkCmdBlitImage(cmd, output.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   linear.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   VK_FILTER_NEAREST);
    host_barrier(cmd, buffer);
    CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1,
                           .pCommandBuffers = &cmd};
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    if (verify_data && !warp_check(mapped + INPUT_BYTES, times[run]))
      goto done;
    warps++;
    if (run == 2 && verify_data)
      vq_capture(mapped + INPUT_BYTES, W, W);
    if (native) {
      VkImageSubresource sub = {1, 0, 0};
      VkSubresourceLayout sub_layout;
      vkGetImageSubresourceLayout(device, linear.image, &sub, &sub_layout);
      if (vq_present(device, fence, linear.memory, sub_layout.offset,
                     (uint32_t)sub_layout.rowPitch))
        goto done;
    }
  }
  /* vkQuake's swapchain image usage and depth/stencil clear, with GPU readback.
   */
  if (native) {
    CHECK(vq_surface(instance, &surface));
    VkSurfaceCapabilitiesKHR caps;
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
      goto done;
    VkSwapchainCreateInfoKHR sc = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = 2,
        .imageFormat = VK_FORMAT_B8G8R8A8_UNORM,
        .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = {W, W},
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR};
    CHECK(vkCreateSwapchainKHR(device, &sc, NULL, &chain));
    VkImage swap_images[3];
    count = 3;
    CHECK(vkGetSwapchainImagesKHR(device, chain, &count, swap_images));
    unsigned index;
    CHECK(vkResetFences(device, 1, &fence));
    CHECK(vkAcquireNextImageKHR(device, chain, UINT64_MAX, VK_NULL_HANDLE,
                                fence, &index));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    VkImageViewCreateInfo vi = {.sType =
                                    VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = swap_images[index],
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = sc.imageFormat,
                                .subresourceRange = {1, 0, 1, 0, 1}};
    CHECK(vkCreateImageView(device, &vi, NULL, &swap_view));
    if (image_create(device, &mp, &depth, W, depth_format,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                     VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT))
      goto done;
    VkAttachmentDescription attachments[] = {
        {.format = sc.imageFormat,
         .samples = 1,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
        {.format = depth_format,
         .samples = 1,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    VkAttachmentReference cr = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                          dr = {
                              1,
                              VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {.pipelineBindPoint =
                                   VK_PIPELINE_BIND_POINT_GRAPHICS,
                               .colorAttachmentCount = 1,
                               .pColorAttachments = &cr,
                               .pDepthStencilAttachment = &dr};
    VkSubpassDependency dep = {
        .srcSubpass = 0,
        .dstSubpass = VK_SUBPASS_EXTERNAL,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
        .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
    VkRenderPassCreateInfo rp = {.sType =
                                     VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                 .attachmentCount = 2,
                                 .pAttachments = attachments,
                                 .subpassCount = 1,
                                 .pSubpasses = &sp,
                                 .dependencyCount = 1,
                                 .pDependencies = &dep};
    CHECK(vkCreateRenderPass(device, &rp, NULL, &pass));
    VkImageView views[] = {swap_view, depth.view};
    VkFramebufferCreateInfo fi = {.sType =
                                      VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                  .renderPass = pass,
                                  .attachmentCount = 2,
                                  .pAttachments = views,
                                  .width = W,
                                  .height = W,
                                  .layers = 1};
    CHECK(vkCreateFramebuffer(device, &fi, NULL, &frame));
    CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo cb = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkBeginCommandBuffer(cmd, &cb));
    VkClearValue clear[2] = {{{.25f, .5f, .75f, 1}},
                             {.depthStencil = {.5f, 3}}};
    VkRenderPassBeginInfo begin = {.sType =
                                       VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                   .renderPass = pass,
                                   .framebuffer = frame,
                                   .renderArea = {{0, 0}, {W, W}},
                                   .clearValueCount = 2,
                                   .pClearValues = clear};
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdEndRenderPass(cmd);
    VkBufferImageCopy copy = {.bufferOffset = INPUT_BYTES,
                              .imageSubresource = {1, 0, 0, 1},
                              .imageExtent = {W, W, 1}};
    vkCmdCopyImageToBuffer(cmd, swap_images[index],
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1,
                           &copy);
    host_barrier(cmd, buffer);
    image_barrier(
        cmd, swap_images[index], 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, 0,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    CHECK(vkEndCommandBuffer(cmd));
    CHECK(vkResetFences(device, 1, &fence));
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1,
                           .pCommandBuffers = &cmd};
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    for (unsigned i = 0; verify_data && i < W * W; i++) {
      unsigned char *p = mapped + INPUT_BYTES + i * 4;
      if (abs((int)p[0] - 191) > 1 || abs((int)p[1] - 128) > 1 ||
          abs((int)p[2] - 64) > 1 || p[3] != 255) {
        vq_log("VQ swapchain readback mismatch at %u", i);
        goto done;
      }
    }
    VkPresentInfoKHR present = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                                .swapchainCount = 1,
                                .pSwapchains = &chain,
                                .pImageIndices = &index};
    CHECK(vkQueuePresentKHR(queue, &present));
    vq_log("VQ swapchain transfer-src + depth/stencil PASS");
  }
  result = 0;
done:
  vq_detach();
  if (device) {
    vkDeviceWaitIdle(device);
    if (frame)
      vkDestroyFramebuffer(device, frame, NULL);
    if (pass)
      vkDestroyRenderPass(device, pass, NULL);
    if (swap_view)
      vkDestroyImageView(device, swap_view, NULL);
    if (chain)
      vkDestroySwapchainKHR(device, chain, NULL);
    if (surface)
      vkDestroySurfaceKHR(instance, surface, NULL);
    if (fence)
      vkDestroyFence(device, fence, NULL);
    if (pool)
      vkDestroyCommandPool(device, pool, NULL);
    if (pipeline)
      vkDestroyPipeline(device, pipeline, NULL);
    if (shader)
      vkDestroyShaderModule(device, shader, NULL);
    if (layout)
      vkDestroyPipelineLayout(device, layout, NULL);
    if (descriptors)
      vkDestroyDescriptorPool(device, descriptors, NULL);
    for (unsigned i = 0; i < 2; i++)
      if (layouts[i])
        vkDestroyDescriptorSetLayout(device, layouts[i], NULL);
    if (sampler)
      vkDestroySampler(device, sampler, NULL);
    image_destroy(device, &input);
    image_destroy(device, &output);
    image_destroy(device, &linear);
    image_destroy(device, &depth);
    if (mapped)
      vkUnmapMemory(device, memory);
    if (buffer)
      vkDestroyBuffer(device, buffer, NULL);
    if (memory)
      vkFreeMemory(device, memory, NULL);
    vkDestroyDevice(device, NULL);
  }
  if (messenger) {
    PFN_vkDestroyDebugUtilsMessengerEXT fn =
        (PFN_vkDestroyDebugUtilsMessengerEXT)vq_resolve(
            instance, "vkDestroyDebugUtilsMessengerEXT");
    fn(instance, messenger, NULL);
  }
  if (instance)
    vkDestroyInstance(instance, NULL);
  vq_log("VQ RESULT %s warps=%u wsi=%d verified=%d errors=%u",
         !result && !errors ? "PASS" : "FAIL", warps, native, verify_data, errors);
  return result || errors;
}
