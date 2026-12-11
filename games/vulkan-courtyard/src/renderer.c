/* SPDX-License-Identifier: MIT.
 * Native C adaptation of the two-pass architecture in Sascha Willems'
 * shadowmapping sample. Original scene and platform integration; see NOTICE.
 */
#include "court_font.h"
#include "court_shaders.h"
#include "court_vk.h"
#include "courtyard.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SHADOW 512u
PFN_vkGetInstanceProcAddr court_resolve;
#define TRY(x)                                                                                     \
    do {                                                                                           \
        VkResult r_ = (x);                                                                         \
        if (r_) {                                                                                  \
            court_log("COURT error %s = %d", #x, r_);                                              \
            s->result = r_;                                                                        \
            return -1;                                                                             \
        }                                                                                          \
    } while (0)
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT type,
              const VkDebugUtilsMessengerCallbackDataEXT *data, void *arg) {
    (void)type;
    Court *s = arg;
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        s->errors++;
        court_log("VALIDATION: %s", data->pMessage);
    }
    return VK_FALSE;
}
static uint32_t memory_type(Court *s, uint32_t bits, VkMemoryPropertyFlags flags) {
    VkPhysicalDeviceMemoryProperties p;
    vkGetPhysicalDeviceMemoryProperties(s->gpu, &p);
    for (unsigned i = 0; i < p.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    return UINT32_MAX;
}
static int buffer(Court *s, Buffer *b, VkDeviceSize size, VkBufferUsageFlags usage, int mapped) {
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = size,
                             .usage = usage,
                             .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    TRY(vkCreateBuffer(s->device, &ci, NULL, &b->buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(s->device, b->buffer, &req);
    uint32_t type = memory_type(s, req.memoryTypeBits,
                                mapped ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                       : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX)
        return -1;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .allocationSize = req.size,
                               .memoryTypeIndex = type};
    TRY(vkAllocateMemory(s->device, &ai, NULL, &b->memory));
    TRY(vkBindBufferMemory(s->device, b->buffer, b->memory, 0));
    b->size = size;
    if (mapped)
        TRY(vkMapMemory(s->device, b->memory, 0, size, 0, &b->map));
    return 0;
}
static void free_buffer(Court *s, Buffer *b) {
    if (b->map)
        vkUnmapMemory(s->device, b->memory);
    if (b->buffer)
        vkDestroyBuffer(s->device, b->buffer, NULL);
    if (b->memory)
        vkFreeMemory(s->device, b->memory, NULL);
    memset(b, 0, sizeof(*b));
}
static int image(Court *s, Image *i, unsigned w, unsigned h, unsigned levels, VkFormat format,
                 VkImageUsageFlags usage, VkImageAspectFlags aspect) {
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = format,
                            .extent = {w, h, 1},
                            .mipLevels = levels,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = usage,
                            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    TRY(vkCreateImage(s->device, &ci, NULL, &i->image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(s->device, i->image, &req);
    uint32_t type = memory_type(s, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX)
        return -1;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .allocationSize = req.size,
                               .memoryTypeIndex = type};
    TRY(vkAllocateMemory(s->device, &ai, NULL, &i->memory));
    TRY(vkBindImageMemory(s->device, i->image, i->memory, 0));
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = i->image,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = format,
                                .subresourceRange = {aspect, 0, levels, 0, 1}};
    TRY(vkCreateImageView(s->device, &vi, NULL, &i->view));
    return 0;
}
static void free_image(Court *s, Image *i) {
    if (i->view)
        vkDestroyImageView(s->device, i->view, NULL);
    if (i->image)
        vkDestroyImage(s->device, i->image, NULL);
    if (i->memory)
        vkFreeMemory(s->device, i->memory, NULL);
    memset(i, 0, sizeof(*i));
}
static int begin(Court *s) {
    TRY(vkResetCommandBuffer(s->command, 0));
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                   .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    TRY(vkBeginCommandBuffer(s->command, &bi));
    return 0;
}
static int submit_wait(Court *s) {
    TRY(vkEndCommandBuffer(s->command));
    TRY(vkResetFences(s->device, 1, &s->fence));
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = 1,
                       .pCommandBuffers = &s->command};
    TRY(vkQueueSubmit(s->queue, 1, &si, s->fence));
    TRY(vkWaitForFences(s->device, 1, &s->fence, VK_TRUE, UINT64_MAX));
    return 0;
}
static void barrier(Court *s, VkImage image, unsigned levels, VkImageLayout before,
                    VkImageLayout after, VkAccessFlags src, VkAccessFlags dst,
                    VkPipelineStageFlags a, VkPipelineStageFlags b) {
    VkImageMemoryBarrier m = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                              .srcAccessMask = src,
                              .dstAccessMask = dst,
                              .oldLayout = before,
                              .newLayout = after,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = image,
                              .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    vkCmdPipelineBarrier(s->command, a, b, 0, 0, NULL, 0, NULL, 1, &m);
}
static int font_texture(Court *s) {
    Buffer staging = {0};
    const unsigned w = 1024, h = 512;
    if (buffer(s, &staging, w * h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1))
        return -1;
    unsigned char *pixels = staging.map;
    unsigned at = 0;
    for (unsigned i = 0; i < sizeof(court_font_rle); i += 2) {
        unsigned n = court_font_rle[i], a = court_font_rle[i + 1];
        if (at + n > w * h) {
            free_buffer(s, &staging);
            return -1;
        }
        while (n--) {
            pixels[at * 4] = pixels[at * 4 + 1] = pixels[at * 4 + 2] = 255;
            pixels[at * 4 + 3] = (unsigned char)a;
            at++;
        }
    }
    if (at != w * h || image(s, &s->textures[2], w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT)) {
        free_buffer(s, &staging);
        return -1;
    }
    if (begin(s)) {
        free_buffer(s, &staging);
        return -1;
    }
    barrier(s, s->textures[2].image, 1, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                .imageExtent = {w, h, 1}};
    vkCmdCopyBufferToImage(s->command, staging.buffer, s->textures[2].image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    barrier(s, s->textures[2].image, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    int r = submit_wait(s);
    free_buffer(s, &staging);
    return r;
}
static int texture(Court *s, unsigned material) {
    const unsigned levels = 8;
    size_t total = 0;
    for (unsigned w = 128; w; w /= 2)
        total += (size_t)w * w * 4;
    Buffer staging = {0};
    if (buffer(s, &staging, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1))
        return -1;
    unsigned char *data = staging.map;
    VkBufferImageCopy regions[8];
    unsigned offset = 0;
    for (unsigned level = 0, w = 128; w; level++, w /= 2) {
        for (unsigned y = 0; y < w; y++)
            for (unsigned x = 0; x < w; x++) {
                float u = (x + .5f) / w, v = (y + .5f) / w;
                unsigned noise = ((x * 1973u + y * 9277u + 89173u) ^ (x * y * 1597u)) & 15;
                int mortar = (fmodf(u * 8 + (unsigned)(v * 8) % 2 * .5f, 1) < .045f ||
                              fmodf(v * 8, 1) < .045f);
                unsigned char *p = data + offset + (y * w + x) * 4;
                float value = material ? .66f + .2f * sinf(u * 120) * sinf(v * 100)
                              : mortar ? .43f
                                       : .76f;
                unsigned c = (unsigned)(value * 255) + noise;
                if (c > 255)
                    c = 255;
                p[0] = (unsigned char)c;
                p[1] = (unsigned char)c;
                p[2] = (unsigned char)(c * (material ? .92f : .96f));
                p[3] = 255;
            }
        regions[level] =
            (VkBufferImageCopy){.bufferOffset = offset,
                                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                                .imageExtent = {w, w, 1}};
        offset += w * w * 4;
    }
    if (image(s, &s->textures[material], 128, 128, levels, VK_FORMAT_R8G8B8A8_UNORM,
              VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
              VK_IMAGE_ASPECT_COLOR_BIT)) {
        free_buffer(s, &staging);
        return -1;
    }
    if (begin(s)) {
        free_buffer(s, &staging);
        return -1;
    }
    barrier(s, s->textures[material].image, levels, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdCopyBufferToImage(s->command, staging.buffer, s->textures[material].image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, regions);
    barrier(s, s->textures[material].image, levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    int r = submit_wait(s);
    free_buffer(s, &staging);
    return r;
}
static int render_passes(Court *s) {
    VkAttachmentDescription shadow = {.format = VK_FORMAT_D16_UNORM,
                                      .samples = VK_SAMPLE_COUNT_1_BIT,
                                      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                      .finalLayout =
                                          VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkAttachmentReference depth = {0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                               .pDepthStencilAttachment = &depth};
    VkSubpassDependency deps[2] = {{.srcSubpass = VK_SUBPASS_EXTERNAL,
                                    .dstSubpass = 0,
                                    .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                    .dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                                    .srcAccessMask = VK_ACCESS_SHADER_READ_BIT,
                                    .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                    .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT},
                                   {.srcSubpass = 0,
                                    .dstSubpass = VK_SUBPASS_EXTERNAL,
                                    .srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                                    .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                    .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                    .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                                    .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT}};
    VkRenderPassCreateInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                 .attachmentCount = 1,
                                 .pAttachments = &shadow,
                                 .subpassCount = 1,
                                 .pSubpasses = &sp,
                                 .dependencyCount = 2,
                                 .pDependencies = deps};
    TRY(vkCreateRenderPass(s->device, &rp, NULL, &s->shadow_pass));
    VkAttachmentDescription at[2] = {
        {.format = s->format,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout =
             s->headless ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR},
        {.format = VK_FORMAT_D16_UNORM,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
         .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    VkAttachmentReference color = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    depth.attachment = 1;
    sp.pColorAttachments = &color;
    sp.colorAttachmentCount = 1;
    VkSubpassDependency main_deps[2] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL,
         .dstSubpass = 0,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
         .dstAccessMask =
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT},
        {.srcSubpass = 0,
         .dstSubpass = VK_SUBPASS_EXTERNAL,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstStageMask =
             s->headless ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
         .dstAccessMask = s->headless ? VK_ACCESS_TRANSFER_READ_BIT : 0}};
    rp.attachmentCount = 2;
    rp.pAttachments = at;
    rp.pDependencies = main_deps;
    TRY(vkCreateRenderPass(s->device, &rp, NULL, &s->pass));
    if (image(s, &s->shadow, SHADOW, SHADOW, 1, VK_FORMAT_D16_UNORM,
              VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
              VK_IMAGE_ASPECT_DEPTH_BIT) ||
        image(s, &s->depth, s->width, s->height, 1, VK_FORMAT_D16_UNORM,
              VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT))
        return -1;
    VkFramebufferCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                  .renderPass = s->shadow_pass,
                                  .attachmentCount = 1,
                                  .pAttachments = &s->shadow.view,
                                  .width = SHADOW,
                                  .height = SHADOW,
                                  .layers = 1};
    TRY(vkCreateFramebuffer(s->device, &fi, NULL, &s->shadow_framebuffer));
    for (unsigned i = 0; i < s->image_count; i++) {
        VkImageView views[] = {s->views[i], s->depth.view};
        fi.renderPass = s->pass;
        fi.attachmentCount = 2;
        fi.pAttachments = views;
        fi.width = s->width;
        fi.height = s->height;
        TRY(vkCreateFramebuffer(s->device, &fi, NULL, &s->framebuffers[i]));
    }
    return 0;
}
static int descriptors(Court *s) {
    VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 2,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT}};
    VkDescriptorSetLayoutCreateInfo li = {.sType =
                                              VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                          .bindingCount = 3,
                                          .pBindings = bindings};
    TRY(vkCreateDescriptorSetLayout(s->device, &li, NULL, &s->set_layout));
    VkPushConstantRange range = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                 sizeof(Draw)};
    VkPipelineLayoutCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1,
                                     .pSetLayouts = &s->set_layout,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &range};
    TRY(vkCreatePipelineLayout(s->device, &pi, NULL, &s->layout));
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6}};
    VkDescriptorPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                       .maxSets = 3,
                                       .poolSizeCount = 2,
                                       .pPoolSizes = sizes};
    TRY(vkCreateDescriptorPool(s->device, &pool, NULL, &s->descriptors));
    VkDescriptorSetLayout layouts[] = {s->set_layout, s->set_layout, s->set_layout};
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                      .descriptorPool = s->descriptors,
                                      .descriptorSetCount = 3,
                                      .pSetLayouts = layouts};
    TRY(vkAllocateDescriptorSets(s->device, &ai, s->sets));
    for (unsigned i = 0; i < 3; i++) {
        VkDescriptorBufferInfo buffer = {s->uniform.buffer, 0, sizeof(Uniform)};
        VkDescriptorImageInfo diffuse = {s->texture_sampler, s->textures[i].view,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                              shadow = {s->shadow_sampler, s->shadow.view,
                                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet = s->sets[i],
             .dstBinding = 0,
             .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
             .pBufferInfo = &buffer},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet = s->sets[i],
             .dstBinding = 1,
             .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             .pImageInfo = &diffuse},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet = s->sets[i],
             .dstBinding = 2,
             .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
             .pImageInfo = &shadow}};
        vkUpdateDescriptorSets(s->device, 3, writes, 0, NULL);
    }
    return 0;
}
static int pipeline(Court *s, int mode) {
    int shadow = mode == 1, hud = mode == 2;
    const uint32_t *code[] = {shadow ? court_shadow_vert : court_scene_vert,
                              shadow ? court_shadow_frag : court_scene_frag};
    size_t size[] = {shadow ? sizeof(court_shadow_vert) : sizeof(court_scene_vert),
                     shadow ? sizeof(court_shadow_frag) : sizeof(court_scene_frag)};
    VkShaderModule modules[2] = {0};
    VkResult result = VK_SUCCESS;
    for (unsigned i = 0; i < 2; i++) {
        VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                       .codeSize = size[i],
                                       .pCode = code[i]};
        result = vkCreateShaderModule(s->device, &mi, NULL, &modules[i]);
        if (result)
            goto done;
    }
    VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = modules[0],
         .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = modules[1],
         .pName = "main"}};
    VkVertexInputBindingDescription binding = {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                 {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
                                                 {2, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
    VkPipelineVertexInputStateCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = shadow ? 1 : 3,
        .pVertexAttributeDescriptions = attrs};
    VkPipelineInputAssemblyStateCreateInfo ia = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = hud ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1,
        .depthBiasEnable = shadow,
        .depthBiasConstantFactor = 1.25f,
        .depthBiasSlopeFactor = 1.75f};
    VkPipelineMultisampleStateCreateInfo ms = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineDepthStencilStateCreateInfo ds = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = !hud,
        .depthWriteEnable = !hud,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
    VkPipelineColorBlendAttachmentState blend = {
        .blendEnable = hud,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = 15};
    VkPipelineColorBlendStateCreateInfo bs = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = shadow ? 0 : 1,
        .pAttachments = &blend};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {.sType =
                                               VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = 2,
                                           .pDynamicStates = dyn};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .stageCount = 2,
                                       .pStages = stages,
                                       .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia,
                                       .pViewportState = &vp,
                                       .pRasterizationState = &rs,
                                       .pMultisampleState = &ms,
                                       .pDepthStencilState = &ds,
                                       .pColorBlendState = &bs,
                                       .pDynamicState = &dy,
                                       .layout = s->layout,
                                       .renderPass = shadow ? s->shadow_pass : s->pass};
    result = vkCreateGraphicsPipelines(s->device, s->cache, 1, &ci, NULL,
                                       hud      ? &s->hud_pipeline
                                       : shadow ? &s->shadow_pipeline
                                                : &s->pipeline);
done:
    for (unsigned i = 0; i < 2; i++)
        if (modules[i])
            vkDestroyShaderModule(s->device, modules[i], NULL);
    if (result) {
        s->result = result;
        court_log("COURT pipeline %d error %d", shadow, result);
        return -1;
    }
    return 0;
}
static int compile(const struct pin_vk_setup *job, void *arg) {
    Court *s = arg;
    const char *names[] = {"Shadow pipeline (1 of 3)", "Scene pipeline (2 of 3)",
                           "Interface pipeline (3 of 3)"};
    for (unsigned i = 0; i < 3; i++) {
        if (court_cancelled(job))
            return PIN_LOADING_CANCELLED;
        court_progress(job, names[i], -1);
        if (pipeline(s, i == 0 ? 1 : i == 2 ? 2 : 0))
            return s->result ? s->result : -1;
    }
    return court_cancelled(job) ? PIN_LOADING_CANCELLED : 0;
}
int court_init(Court *s, unsigned w, unsigned h, int headless, int validation) {
    memset(s, 0, sizeof(*s));
    s->width = w;
    s->height = h;
    s->headless = headless;
    s->validation = validation;
    s->yaw = .73f;
    s->pitch = .55f;
    s->distance = 22;
    s->shadows = 1;
    s->light_angle = .7f;
    court_vk_load(VK_NULL_HANDLE);
    const char *surface = VK_KHR_SURFACE_EXTENSION_NAME, *debug = VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
               *layer = "VK_LAYER_KHRONOS_validation";
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                             .pApplicationName = "Vulkan Courtyard",
                             .apiVersion = VK_API_VERSION_1_0};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                               .pApplicationInfo = &app,
                               .enabledExtensionCount = headless ? (validation ? 1 : 0) : 1,
                               .ppEnabledExtensionNames = headless ? &debug : &surface,
                               .enabledLayerCount = validation ? 1 : 0,
                               .ppEnabledLayerNames = &layer};
    TRY(vkCreateInstance(&ci, NULL, &s->instance));
    court_vk_load(s->instance);
    if (validation) {
        VkDebugUtilsMessengerCreateInfoEXT di = {
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            .pfnUserCallback = debug_message,
            .pUserData = s};
        PFN_vkCreateDebugUtilsMessengerEXT create =
            (PFN_vkCreateDebugUtilsMessengerEXT)court_resolve(s->instance,
                                                              "vkCreateDebugUtilsMessengerEXT");
        TRY(create(s->instance, &di, NULL, &s->debug));
    }
    unsigned count = 1;
    TRY(vkEnumeratePhysicalDevices(s->instance, &count, &s->gpu));
    if (!count)
        return -1;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(s->gpu, &props);
    court_log("COURT device %s", props.deviceName);
    VkFormatProperties format;
    vkGetPhysicalDeviceFormatProperties(s->gpu, VK_FORMAT_D16_UNORM, &format);
    if ((format.optimalTilingFeatures &
         (VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) !=
        (VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        court_log("COURT sampled D16 depth unsupported");
        return -1;
    }
    count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(s->gpu, &count, NULL);
    VkQueueFamilyProperties *families = calloc(count, sizeof(*families));
    if (!families)
        return -1;
    vkGetPhysicalDeviceQueueFamilyProperties(s->gpu, &count, families);
    s->family = UINT32_MAX;
    for (unsigned i = 0; i < count; i++)
        if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            s->family = i;
            break;
        }
    free(families);
    if (s->family == UINT32_MAX)
        return -1;
    float priority = 1;
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                  .queueFamilyIndex = s->family,
                                  .queueCount = 1,
                                  .pQueuePriorities = &priority};
    const char *swap = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                 .queueCreateInfoCount = 1,
                                 .pQueueCreateInfos = &qi,
                                 .enabledExtensionCount = headless ? 0 : 1,
                                 .ppEnabledExtensionNames = &swap};
    TRY(vkCreateDevice(s->gpu, &device, NULL, &s->device));
    vkGetDeviceQueue(s->device, s->family, 0, &s->queue);
    VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = s->family};
    TRY(vkCreateCommandPool(s->device, &pool, NULL, &s->pool));
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                      .commandPool = s->pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                      .commandBufferCount = 1};
    TRY(vkAllocateCommandBuffers(s->device, &ai, &s->command));
    VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
                               .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    TRY(vkCreateFence(s->device, &fence, NULL, &s->fence));
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    TRY(vkCreateSemaphore(s->device, &sem, NULL, &s->acquired));
    TRY(vkCreateSemaphore(s->device, &sem, NULL, &s->rendered));
    s->format = VK_FORMAT_B8G8R8A8_UNORM;
    if (headless) {
        s->image_count = 2;
        for (unsigned i = 0; i < s->image_count; i++) {
            if (image(s, &s->targets[i], w, h, 1, s->format,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT))
                return -1;
            s->images[i] = s->targets[i].image;
            s->views[i] = s->targets[i].view;
        }
    } else {
        TRY(pin_vk_create_surface(s->instance, w, h, &s->surface));
        VkBool32 supported = 0;
        TRY(vkGetPhysicalDeviceSurfaceSupportKHR(s->gpu, s->family, s->surface, &supported));
        if (!supported)
            return -1;
        VkSurfaceCapabilitiesKHR caps;
        TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s->gpu, s->surface, &caps));
        if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
            return -1;
        VkSwapchainCreateInfoKHR sc = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                       .surface = s->surface,
                                       .minImageCount = 2,
                                       .imageFormat = s->format,
                                       .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
                                       .imageExtent = {w, h},
                                       .imageArrayLayers = 1,
                                       .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                       .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                       .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
                                       .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                                       .presentMode = VK_PRESENT_MODE_FIFO_KHR,
                                       .clipped = VK_TRUE};
        TRY(vkCreateSwapchainKHR(s->device, &sc, NULL, &s->swapchain));
        s->image_count = COURT_IMAGES;
        TRY(vkGetSwapchainImagesKHR(s->device, s->swapchain, &s->image_count, s->images));
        for (unsigned i = 0; i < s->image_count; i++) {
            VkImageViewCreateInfo vi = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = s->images[i],
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = s->format,
                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
            TRY(vkCreateImageView(s->device, &vi, NULL, &s->views[i]));
        }
    }
    if (render_passes(s) || texture(s, 0) || texture(s, 1) || font_texture(s))
        return -1;
    VkSamplerCreateInfo sampler = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                   .magFilter = VK_FILTER_LINEAR,
                                   .minFilter = VK_FILTER_LINEAR,
                                   .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                                   .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                   .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                   .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                   .maxLod = 7};
    TRY(vkCreateSampler(s->device, &sampler, NULL, &s->texture_sampler));
    sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW =
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod = 0;
    TRY(vkCreateSampler(s->device, &sampler, NULL, &s->shadow_sampler));
    Vertex *v;
    uint32_t *ix, nv, ni;
    if (court_geometry(s, &v, &nv, &ix, &ni))
        return -1;
    int bad =
        buffer(s, &s->vertices, (VkDeviceSize)nv * sizeof(*v), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
               1) ||
        buffer(s, &s->indices, (VkDeviceSize)ni * sizeof(*ix), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 1);
    if (!bad) {
        memcpy(s->vertices.map, v, nv * sizeof(*v));
        memcpy(s->indices.map, ix, ni * sizeof(*ix));
    }
    free(v);
    free(ix);
    if (bad || buffer(s, &s->hud, 2048 * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 1) ||
        buffer(s, &s->uniform, sizeof(Uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 1) ||
        descriptors(s))
        return -1;
    VkPipelineCacheCreateInfo cache = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    TRY(vkCreatePipelineCache(s->device, &cache, NULL, &s->cache));
    struct pin_loading_desc desc = {.size = sizeof(desc),
                                    .flags = PIN_LOADING_CANCELABLE,
                                    .title = "Preparing Vulkan Courtyard",
                                    .stage = "Compiling shadow shaders"};
    int result = court_setup(&desc, compile, s);
    if (result) {
        s->result = result;
        return -1;
    }
    court_log("COURT ready: %u objects, %u vertices, %u indices, 2 passes", s->object_count, nv,
              ni);
    return 0;
}
static void draw_objects(Court *s, int shadow) {
    VkDeviceSize offset = 0;
    vkCmdBindPipeline(s->command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      shadow ? s->shadow_pipeline : s->pipeline);
    vkCmdBindVertexBuffers(s->command, 0, 1, &s->vertices.buffer, &offset);
    vkCmdBindIndexBuffer(s->command, s->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
    for (unsigned i = 0; i < s->object_count; i++) {
        Object *o = &s->objects[i];
        Draw d = o->draw;
        if (o->animated) {
            M4 tilt = court_identity();
            float c = cosf(.75f), sn = sinf(.75f);
            tilt.v[5] = c;
            tilt.v[6] = sn;
            tilt.v[9] = -sn;
            tilt.v[10] = c;
            d.model = court_mul(court_model(0, 2.3f, 0, 1.25f, 1.25f, 1.25f, s->angle), tilt);
        }
        vkCmdBindDescriptorSets(s->command, VK_PIPELINE_BIND_POINT_GRAPHICS, s->layout, 0, 1,
                                &s->sets[o->material], 0, NULL);
        vkCmdPushConstants(s->command, s->layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(d),
                           &d);
        Mesh m = s->meshes[o->mesh];
        vkCmdDrawIndexed(s->command, m.count, 1, m.first, m.base, 0);
    }
}
int court_frame(Court *s, float seconds) {
    TRY(vkWaitForFences(s->device, 1, &s->fence, VK_TRUE, UINT64_MAX));
    unsigned index = s->frames % s->image_count;
    if (!s->headless)
        TRY(vkAcquireNextImageKHR(s->device, s->swapchain, UINT64_MAX, s->acquired, VK_NULL_HANDLE,
                                  &index));
    s->angle = seconds * .35f;
    float c = cosf(s->pitch);
    V3 eye = {sinf(s->yaw) * c * s->distance, sinf(s->pitch) * s->distance + 1,
              cosf(s->yaw) * c * s->distance};
    V3 light = {cosf(s->light_angle) * 12, 16, sinf(s->light_angle) * 12};
    Uniform u = {.view = court_mul(court_perspective((float)s->width / s->height),
                                   court_view(eye, (V3){0, .4f, 0})),
                 .light = court_mul(court_ortho(), court_view(light, (V3){0, 0, 0})),
                 .light_pos = {light.x, light.y, light.z, 1},
                 .eye = {eye.x, eye.y, eye.z, 1},
                 .settings = {(float)s->shadows, 0, 0, 0}};
    memcpy(s->uniform.map, &u, sizeof(u));
    s->hud_count = court_hud(s, s->hud.map);
    if (begin(s))
        return -1;
    VkClearValue clear = {.depthStencil = {1, 0}};
    VkRenderPassBeginInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                .renderPass = s->shadow_pass,
                                .framebuffer = s->shadow_framebuffer,
                                .renderArea = {{0, 0}, {SHADOW, SHADOW}},
                                .clearValueCount = 1,
                                .pClearValues = &clear};
    vkCmdBeginRenderPass(s->command, &rp, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp = {0, 0, SHADOW, SHADOW, 0, 1};
    VkRect2D rect = {{0, 0}, {SHADOW, SHADOW}};
    vkCmdSetViewport(s->command, 0, 1, &vp);
    vkCmdSetScissor(s->command, 0, 1, &rect);
    draw_objects(s, 1);
    vkCmdEndRenderPass(s->command);
    VkClearValue clears[2] = {{{.045f, .075f, .105f, 1}}, {.depthStencil = {1, 0}}};
    rp.renderPass = s->pass;
    rp.framebuffer = s->framebuffers[index];
    rp.renderArea.extent = (VkExtent2D){s->width, s->height};
    rp.clearValueCount = 2;
    rp.pClearValues = clears;
    vkCmdBeginRenderPass(s->command, &rp, VK_SUBPASS_CONTENTS_INLINE);
    vp.width = (float)s->width;
    vp.height = (float)s->height;
    rect.extent = rp.renderArea.extent;
    vkCmdSetViewport(s->command, 0, 1, &vp);
    vkCmdSetScissor(s->command, 0, 1, &rect);
    draw_objects(s, 0);
    if (!s->hide_hud) {
        vkCmdBindPipeline(s->command, VK_PIPELINE_BIND_POINT_GRAPHICS, s->hud_pipeline);
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(s->command, 0, 1, &s->hud.buffer, &offset);
        vkCmdBindDescriptorSets(s->command, VK_PIPELINE_BIND_POINT_GRAPHICS, s->layout, 0, 1,
                                &s->sets[2], 0, NULL);
        Draw d = {.tint = {.025f, .04f, .055f, .85f}, .params = {0, 0, 2, 0}};
        vkCmdPushConstants(s->command, s->layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(d),
                           &d);
        vkCmdDraw(s->command, 12, 1, 0, 0);
        d.tint[0] = .88f;
        d.tint[1] = .94f;
        d.tint[2] = .94f;
        d.tint[3] = 1;
        d.params[2] = 1;
        vkCmdPushConstants(s->command, s->layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(d),
                           &d);
        vkCmdDraw(s->command, s->hud_count - 12, 1, 12, 0);
    }
    vkCmdEndRenderPass(s->command);
    TRY(vkEndCommandBuffer(s->command));
    TRY(vkResetFences(s->device, 1, &s->fence));
    VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .waitSemaphoreCount = s->headless ? 0 : 1,
                       .pWaitSemaphores = &s->acquired,
                       .pWaitDstStageMask = &wait,
                       .commandBufferCount = 1,
                       .pCommandBuffers = &s->command,
                       .signalSemaphoreCount = s->headless ? 0 : 1,
                       .pSignalSemaphores = &s->rendered};
    TRY(vkQueueSubmit(s->queue, 1, &si, s->fence));
    if (!s->headless) {
        VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                               .waitSemaphoreCount = 1,
                               .pWaitSemaphores = &s->rendered,
                               .swapchainCount = 1,
                               .pSwapchains = &s->swapchain,
                               .pImageIndices = &index};
        TRY(vkQueuePresentKHR(s->queue, &pi));
    }
    s->frames++;
    return 0;
}
int court_readback(Court *s, const char *path) {
    if (!s->headless || !s->frames)
        return -1;
    TRY(vkWaitForFences(s->device, 1, &s->fence, VK_TRUE, UINT64_MAX));
    Buffer read = {0};
    if (buffer(s, &read, (VkDeviceSize)s->width * s->height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
               1))
        return -1;
    if (begin(s)) {
        free_buffer(s, &read);
        return -1;
    }
    VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                .imageExtent = {s->width, s->height, 1}};
    vkCmdCopyImageToBuffer(s->command, s->images[(s->frames - 1) % s->image_count],
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, read.buffer, 1, &region);
    if (submit_wait(s)) {
        free_buffer(s, &read);
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        free_buffer(s, &read);
        return -1;
    }
    fprintf(f, "P6\n%u %u\n255\n", s->width, s->height);
    unsigned char *pixels = read.map;
    for (unsigned i = 0; i < s->width * s->height; i++) {
        unsigned char p[] = {pixels[i * 4 + 2], pixels[i * 4 + 1], pixels[i * 4]};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
    free_buffer(s, &read);
    return 0;
}
void court_destroy(Court *s) {
    if (s->device) {
        vkDeviceWaitIdle(s->device);
        if (s->pipeline)
            vkDestroyPipeline(s->device, s->pipeline, NULL);
        if (s->hud_pipeline)
            vkDestroyPipeline(s->device, s->hud_pipeline, NULL);
        if (s->shadow_pipeline)
            vkDestroyPipeline(s->device, s->shadow_pipeline, NULL);
        if (s->cache)
            vkDestroyPipelineCache(s->device, s->cache, NULL);
        if (s->layout)
            vkDestroyPipelineLayout(s->device, s->layout, NULL);
        if (s->descriptors)
            vkDestroyDescriptorPool(s->device, s->descriptors, NULL);
        if (s->set_layout)
            vkDestroyDescriptorSetLayout(s->device, s->set_layout, NULL);
        for (unsigned i = 0; i < s->image_count; i++) {
            if (s->framebuffers[i])
                vkDestroyFramebuffer(s->device, s->framebuffers[i], NULL);
            if (s->headless)
                free_image(s, &s->targets[i]);
            else if (s->views[i])
                vkDestroyImageView(s->device, s->views[i], NULL);
        }
        if (s->swapchain)
            vkDestroySwapchainKHR(s->device, s->swapchain, NULL);
        if (s->shadow_framebuffer)
            vkDestroyFramebuffer(s->device, s->shadow_framebuffer, NULL);
        if (s->pass)
            vkDestroyRenderPass(s->device, s->pass, NULL);
        if (s->shadow_pass)
            vkDestroyRenderPass(s->device, s->shadow_pass, NULL);
        free_image(s, &s->shadow);
        free_image(s, &s->depth);
        for (unsigned i = 0; i < 3; i++)
            free_image(s, &s->textures[i]);
        if (s->texture_sampler)
            vkDestroySampler(s->device, s->texture_sampler, NULL);
        if (s->shadow_sampler)
            vkDestroySampler(s->device, s->shadow_sampler, NULL);
        free_buffer(s, &s->vertices);
        free_buffer(s, &s->indices);
        free_buffer(s, &s->uniform);
        free_buffer(s, &s->hud);
        if (s->acquired)
            vkDestroySemaphore(s->device, s->acquired, NULL);
        if (s->rendered)
            vkDestroySemaphore(s->device, s->rendered, NULL);
        if (s->fence)
            vkDestroyFence(s->device, s->fence, NULL);
        if (s->pool)
            vkDestroyCommandPool(s->device, s->pool, NULL);
        vkDestroyDevice(s->device, NULL);
    }
    if (s->surface)
        vkDestroySurfaceKHR(s->instance, s->surface, NULL);
    if (s->debug) {
        PFN_vkDestroyDebugUtilsMessengerEXT destroy =
            (PFN_vkDestroyDebugUtilsMessengerEXT)court_resolve(s->instance,
                                                               "vkDestroyDebugUtilsMessengerEXT");
        destroy(s->instance, s->debug, NULL);
    }
    if (s->instance)
        vkDestroyInstance(s->instance, NULL);
}
