/* SPDX-License-Identifier: MIT. The same Vulkan operations run on host and Pi.
 */
#include "probe.h"
#include "compute_shader.h"
#include "compute_vk.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define MAX_COUNT 65537u
#define MAX_WORDS (MAX_COUNT + 2048 + 17)
#define ARG_INPUT (MAX_WORDS - 8)
#define ARG_OUTPUT (MAX_WORDS - 4)
#define CANARY UINT32_C(0xcafebabe)
PFN_vkGetInstanceProcAddr compute_resolve;
static unsigned validation_errors;
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
      VkDebugUtilsMessageTypeFlagsEXT type,
      const VkDebugUtilsMessengerCallbackDataEXT *data, void *arg) {
  (void)type;
  (void)arg;
  if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
    validation_errors++;
    compute_log("COMPUTE validation: %s", data->pMessage);
  }
  return VK_FALSE;
}
struct pipeline_work {
  VkDevice device;
  VkComputePipelineCreateInfo info;
  VkPipeline *out;
};
static int compile(const struct pin_vk_setup *job, void *arg) {
  struct pipeline_work *w = arg;
  if (compute_cancelled(job))
    return PIN_LOADING_CANCELLED;
  int r = vkCreateComputePipelines(w->device, VK_NULL_HANDLE, 1, &w->info, NULL,
                                   w->out);
  return compute_cancelled(job) ? PIN_LOADING_CANCELLED : r;
}
static void barrier(VkCommandBuffer cmd, VkBuffer buffer, VkAccessFlags a,
                    VkAccessFlags b, VkPipelineStageFlags src,
                    VkPipelineStageFlags dst) {
  VkBufferMemoryBarrier m = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                             .srcAccessMask = a,
                             .dstAccessMask = b,
                             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .buffer = buffer,
                             .size = VK_WHOLE_SIZE};
  vkCmdPipelineBarrier(cmd, src, dst, 0, 0, NULL, 1, &m, 0, NULL);
}
static int check_data(const uint32_t *mapped, unsigned count, unsigned groups,
                      uint32_t seed, uint32_t salt, int replay,
                      uint32_t replay_salt, const uint32_t dims[3]) {
  uint32_t *sums = calloc(groups, sizeof(*sums));
  if (!sums)
    return 0;
  for (unsigned i = 0; i < count; i++) {
    uint32_t expected =
        ((i * 1664525u + seed) ^ 0xa5a55a5au ^ salt) * 3u + 7u + salt;
    if (replay)
      expected = expected * 3u + 7u + replay_salt;
    if (mapped[i] != expected) {
      compute_log("COMPUTE mismatch n=%u i=%u got=%u want=%u", count, i,
                  mapped[i], expected);
      free(sums);
      return 0;
    }
    sums[i / 64] += expected;
  }
  for (unsigned i = 0; i < groups; i++)
    if (mapped[count + i] != sums[i]) {
      compute_log("COMPUTE sum mismatch n=%u group=%u", count, i);
      free(sums);
      return 0;
    }
  free(sums);
  if (mapped[count + groups] != (unsigned)(replay ? 3 : 2) * count) {
    compute_log("COMPUTE atomic mismatch n=%u", count);
    return 0;
  }
  for (unsigned i = count + groups + 1; i < ARG_INPUT; i++)
    if (mapped[i] != CANARY) {
      compute_log("COMPUTE guard damaged n=%u i=%u", count, i);
      return 0;
    }
  for (unsigned i = 0; i < 3; i++)
    if (mapped[ARG_OUTPUT + i] != dims[i]) {
      compute_log("COMPUTE GPU args mismatch axis=%u", i);
      return 0;
    }
  if (mapped[ARG_INPUT + 3] != CANARY || mapped[ARG_OUTPUT + 3] != CANARY)
    return 0;
  return 1;
}
int compute_probe_run(int validation, int verify_data,
                      void (*pending)(VkDevice, VkFence)) {
  VkInstance instance = VK_NULL_HANDLE;
  VkPhysicalDevice gpu;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue;
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer commands[2];
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  uint32_t *mapped = NULL;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkDescriptorPool descriptors = VK_NULL_HANDLE;
  VkDescriptorSet set;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkShaderModule shader = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  VkSemaphore semaphore = VK_NULL_HANDLE;
  int result = -1;
  unsigned checked = 0, dispatches = 0;
#define CHECK(call)                                                            \
  do {                                                                         \
    VkResult r_ = (call);                                                      \
    if (r_) {                                                                  \
      compute_log("COMPUTE error %s: %d", #call, r_);                          \
      goto done;                                                               \
    }                                                                          \
  } while (0)
  validation_errors = 0;
  compute_vk_load(VK_NULL_HANDLE);
  const char *layer = "VK_LAYER_KHRONOS_validation",
             *ext = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
  VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                             .enabledLayerCount = validation ? 1 : 0,
                             .ppEnabledLayerNames = &layer,
                             .enabledExtensionCount = validation ? 1 : 0,
                             .ppEnabledExtensionNames = &ext};
  CHECK(vkCreateInstance(&ci, NULL, &instance));
  compute_vk_load(instance);
  if (validation) {
    VkDebugUtilsMessengerCreateInfoEXT di = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
        .pfnUserCallback = debug};
    PFN_vkCreateDebugUtilsMessengerEXT create =
        (PFN_vkCreateDebugUtilsMessengerEXT)compute_resolve(
            instance, "vkCreateDebugUtilsMessengerEXT");
    CHECK(create(instance, &di, NULL, &messenger));
  }
  unsigned n = 1;
  CHECK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
  if (!n)
    goto done;
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(gpu, &props);
  compute_log("COMPUTE device %s", props.deviceName);
  n = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, NULL);
  VkQueueFamilyProperties *families = calloc(n, sizeof(*families));
  if (!families)
    goto done;
  vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families);
  unsigned family = UINT32_MAX;
  for (unsigned i = 0; i < n; i++)
    if ((families[i].queueFlags &
         (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) ==
        (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) {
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
  VkDeviceCreateInfo dc = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                           .queueCreateInfoCount = 1,
                           .pQueueCreateInfos = &qi};
  CHECK(vkCreateDevice(gpu, &dc, NULL, &device));
  vkGetDeviceQueue(device, family, 0, &queue);
  VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = (VkDeviceSize)MAX_WORDS * 4,
                           .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                    VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                    VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  CHECK(vkCreateBuffer(device, &bi, NULL, &buffer));
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(device, buffer, &req);
  VkPhysicalDeviceMemoryProperties mp;
  vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
  unsigned type = UINT32_MAX;
  for (unsigned i = 0; i < mp.memoryTypeCount; i++)
    if ((req.memoryTypeBits & (1u << i)) &&
        (mp.memoryTypes[i].propertyFlags &
         (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
      type = i;
      break;
    }
  if (type == UINT32_MAX)
    goto done;
  VkMemoryAllocateInfo ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                             .allocationSize = req.size,
                             .memoryTypeIndex = type};
  CHECK(vkAllocateMemory(device, &ma, NULL, &memory));
  CHECK(vkBindBufferMemory(device, buffer, memory, 0));
  CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void **)&mapped));
  VkDescriptorSetLayoutBinding binding = {
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
  VkDescriptorSetLayoutCreateInfo li = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1,
      .pBindings = &binding};
  CHECK(vkCreateDescriptorSetLayout(device, &li, NULL, &set_layout));
  VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
  VkPipelineLayoutCreateInfo pl = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &set_layout,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pc};
  CHECK(vkCreatePipelineLayout(device, &pl, NULL, &layout));
  VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
  VkDescriptorPoolCreateInfo dp = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 1,
      .pPoolSizes = &size};
  CHECK(vkCreateDescriptorPool(device, &dp, NULL, &descriptors));
  VkDescriptorSetAllocateInfo sa = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = descriptors,
      .descriptorSetCount = 1,
      .pSetLayouts = &set_layout};
  CHECK(vkAllocateDescriptorSets(device, &sa, &set));
  VkDescriptorBufferInfo db = {buffer, 0, VK_WHOLE_SIZE};
  VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = set,
                             .dstBinding = 0,
                             .descriptorCount = 1,
                             .descriptorType =
                                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                             .pBufferInfo = &db};
  vkUpdateDescriptorSets(device, 1, &wr, 0, NULL);
  VkShaderModuleCreateInfo sm = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(compute_spv),
      .pCode = compute_spv};
  CHECK(vkCreateShaderModule(device, &sm, NULL, &shader));
  struct pipeline_work work = {
      .device = device,
      .info =
          {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
           .stage = {.sType =
                         VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                     .module = shader,
                     .pName = "main"},
           .layout = layout},
      .out = &pipeline};
  struct pin_loading_desc job = {.size = sizeof(job),
                                 .flags = PIN_LOADING_CANCELABLE,
                                 .title = "Checking Vulkan compute",
                                 .stage = "Compiling shared-memory kernel"};
  if (compute_setup(&job, compile, &work))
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
      .commandBufferCount = 2};
  CHECK(vkAllocateCommandBuffers(device, &ca, commands));
  VkFenceCreateInfo fc = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  CHECK(vkCreateFence(device, &fc, NULL, &fence));
  VkSemaphoreCreateInfo sc = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  CHECK(vkCreateSemaphore(device, &sc, NULL, &semaphore));
  const unsigned counts[] = {1, 63, 64, 65, 257, 4097, 65537};
  for (unsigned mode = 0; mode < 2; mode++)
    for (unsigned test = 0; test < 7; test++) {
      unsigned count = counts[test];
      uint32_t dims[3] = {(count + 63) / 64, 1, 1};
      if (mode && test == 4) {
        dims[0] = 2;
        dims[1] = 2;
        dims[2] = 2;
      }
      if (mode && test == 5) {
        dims[0] = 3;
        dims[1] = 5;
        dims[2] = 7;
      }
      if (mode && test == 6) {
        dims[0] = 11;
        dims[1] = 7;
        dims[2] = 15;
      }
      unsigned groups = dims[0] * dims[1] * dims[2];
      uint32_t seed = 0x12345678u + test * 977u,
               salt = dims[0] * 101 + dims[1] * 17 + dims[2] * 7;
      CHECK(vkResetFences(device, 1, &fence));
      for (unsigned phase = 0; phase < 2; phase++) {
        VkCommandBuffer cmd = commands[phase];
        CHECK(vkResetCommandBuffer(cmd, 0));
        VkCommandBufferBeginInfo cb = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(vkBeginCommandBuffer(cmd, &cb));
        if (!phase) {
          vkCmdFillBuffer(cmd, buffer, 0, VK_WHOLE_SIZE, CANARY);
          barrier(cmd, buffer, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT);
          vkCmdFillBuffer(cmd, buffer, (VkDeviceSize)(count + groups) * 4, 4,
                          0);
          vkCmdUpdateBuffer(cmd, buffer, (VkDeviceSize)ARG_INPUT * 4,
                            sizeof(dims), dims);
          barrier(cmd, buffer, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                      VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                      VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT);
        } else {
          barrier(cmd, buffer,
                  VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                  VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                      VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_HOST_BIT |
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0,
                                1, &set, 0, NULL);
        uint32_t params[] = {count, seed, phase, ARG_OUTPUT};
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(params), params);
        if (mode)
          vkCmdDispatchIndirect(
              cmd, buffer, (VkDeviceSize)(phase ? ARG_OUTPUT : ARG_INPUT) * 4);
        else
          vkCmdDispatch(cmd, dims[0], dims[1], dims[2]);
        barrier(cmd, buffer, VK_ACCESS_SHADER_WRITE_BIT,
                phase ? VK_ACCESS_HOST_READ_BIT
                      : VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                            VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                phase ? VK_PIPELINE_STAGE_HOST_BIT
                      : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT);
        CHECK(vkEndCommandBuffer(cmd));
      }
      if (!verify_data) {
        memcpy(mapped + ARG_INPUT, dims, sizeof(dims));
        memcpy(mapped + ARG_OUTPUT, dims, sizeof(dims));
      }
      VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      VkSubmitInfo submissions[2] = {{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                      .commandBufferCount = 1,
                                      .pCommandBuffers = &commands[0],
                                      .signalSemaphoreCount = 1,
                                      .pSignalSemaphores = &semaphore},
                                     {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                      .waitSemaphoreCount = 1,
                                      .pWaitSemaphores = &semaphore,
                                      .pWaitDstStageMask = &stage,
                                      .commandBufferCount = 1,
                                      .pCommandBuffers = &commands[1]}};
      CHECK(vkQueueSubmit(queue, 1, &submissions[0], VK_NULL_HANDLE));
      CHECK(vkQueueSubmit(queue, 1, &submissions[1], fence));
      dispatches += 2;
      VkResult status = vkGetFenceStatus(device, fence);
      if (status != VK_SUCCESS && status != VK_NOT_READY)
        CHECK(status);
      if (pending)
        pending(device, fence);
      CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
      if (verify_data &&
          !check_data(mapped, count, groups, seed, salt, 0, 0, dims))
        goto done;
      if (mode && test == 6) {
        /* Replay the SAME recorded command with new 3-D arguments. */
        uint32_t replay_dims[] = {15, 11, 7};
        uint32_t replay_salt = 15 * 101 + 11 * 17 + 7 * 7;
        memcpy(mapped + ARG_OUTPUT, replay_dims, sizeof(replay_dims));
        CHECK(vkResetFences(device, 1, &fence));
        VkSubmitInfo replay = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                               .commandBufferCount = 1,
                               .pCommandBuffers = &commands[1]};
        CHECK(vkQueueSubmit(queue, 1, &replay, fence));
        dispatches++;
        CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
        if (verify_data && !check_data(mapped, count, groups, seed, salt, 1,
                                       replay_salt, replay_dims))
          goto done;
        compute_log(
            "COMPUTE replay PASS: changed 3-D args, same command buffer");
      }
      checked++;
      compute_log("COMPUTE %s count=%u groups=%u PASS",
                  mode ? "indirect" : "direct", count, groups);
    }
  for (unsigned axis = 0; axis < 3; axis++) {
    uint32_t dims[] = {1, 1, 1};
    dims[axis] = 0;
    CHECK(vkResetFences(device, 1, &fence));
    CHECK(vkResetCommandBuffer(commands[0], 0));
    VkCommandBufferBeginInfo cb = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkBeginCommandBuffer(commands[0], &cb));
    vkCmdFillBuffer(commands[0], buffer, 0, VK_WHOLE_SIZE, CANARY);
    barrier(commands[0], buffer, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdUpdateBuffer(commands[0], buffer, (VkDeviceSize)ARG_INPUT * 4,
                      sizeof(dims), dims);
    barrier(commands[0], buffer, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT |
                VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    vkCmdBindPipeline(commands[0], VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(commands[0], VK_PIPELINE_BIND_POINT_COMPUTE, layout,
                            0, 1, &set, 0, NULL);
    uint32_t params[] = {MAX_COUNT, 0, 0, ARG_OUTPUT};
    vkCmdPushConstants(commands[0], layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof(params), params);
    vkCmdDispatchIndirect(commands[0], buffer, (VkDeviceSize)ARG_INPUT * 4);
    dispatches++;
    barrier(commands[0], buffer,
            VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
            VK_ACCESS_HOST_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_HOST_BIT);
    CHECK(vkEndCommandBuffer(commands[0]));
    if (!verify_data)
      memcpy(mapped + ARG_INPUT, dims, sizeof(dims));
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                           .commandBufferCount = 1,
                           .pCommandBuffers = &commands[0]};
    CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    if (verify_data)
      for (unsigned i = 0; i < MAX_WORDS; i++) {
        uint32_t expected =
            i >= ARG_INPUT && i < ARG_INPUT + 3 ? dims[i - ARG_INPUT] : CANARY;
        if (mapped[i] != expected) {
          compute_log("COMPUTE zero axis %u modified word %u", axis, i);
          goto done;
        }
      }
    checked++;
    compute_log("COMPUTE zero axis=%u PASS", axis);
  }
  result = 0;
done:
  if (device) {
    vkDeviceWaitIdle(device);
    if (fence)
      vkDestroyFence(device, fence, NULL);
    if (semaphore)
      vkDestroySemaphore(device, semaphore, NULL);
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
    if (set_layout)
      vkDestroyDescriptorSetLayout(device, set_layout, NULL);
    if (mapped)
      vkUnmapMemory(device, memory);
    if (buffer)
      vkDestroyBuffer(device, buffer, NULL);
    if (memory)
      vkFreeMemory(device, memory, NULL);
    vkDestroyDevice(device, NULL);
  }
  if (messenger) {
    PFN_vkDestroyDebugUtilsMessengerEXT destroy =
        (PFN_vkDestroyDebugUtilsMessengerEXT)compute_resolve(
            instance, "vkDestroyDebugUtilsMessengerEXT");
    destroy(instance, messenger, NULL);
  }
  if (instance)
    vkDestroyInstance(instance, NULL);
  compute_log("COMPUTE %s cases=%u dispatches=%u verified=%d errors=%u",
              !result && !validation_errors ? "PASS" : "FAIL", checked,
              dispatches, verify_data, validation_errors);
  return result || validation_errors;
}
