/* SPDX-License-Identifier: MIT
 * Compile upstream vkQuake's first pipelines with the actual native Mesa driver.
 * The OS fixture supplies memory only: this does not execute GPU commands.
 */
#define main queue_fixture_unused_main
#include "test_queue_driver.c"
#undef main

#define PIPE_FUNCS(X) X(CreateShaderModule) X(DestroyShaderModule) X(CreateRenderPass) \
 X(DestroyRenderPass) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
 X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateGraphicsPipelines) X(CreateComputePipelines) X(DestroyPipeline)
PIPE_FUNCS(DECL)

static VkShaderModule shader(VkDevice device, const char *dir, const char *name) {
    char file[1024];
    assert(snprintf(file, sizeof file, "%s/%s.spv", dir, name) < (int)sizeof file);
    FILE *fp = fopen(file, "rb"); assert(fp);
    assert(!fseek(fp, 0, SEEK_END)); long size = ftell(fp); assert(size > 0 && !(size & 3));
    rewind(fp); uint32_t *code = malloc(size); assert(code);
    assert(fread(code, 1, size, fp) == (size_t)size); fclose(fp);
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                  .codeSize = size, .pCode = code};
    VkShaderModule module; CHECK(fCreateShaderModule(device, &ci, NULL, &module));
    free(code); return module;
}

int main(int argc, char **argv) {
    assert(argc == 2); main_thread = pthread_self();
    struct pin_abi api = {.abi_major = PIN_ABI_MAJOR, .size = sizeof(api),
        .gpu_get_param = param, .gpu_bo_create = create, .gpu_bo_free = release,
        .gpu_bo_info = info, .gpu_submit_cl = ordinary_submit, .gpu_wait = ordinary_wait,
        .gpu_wait_bo = wait_bo};
    assert(!pinstant_v3d_init_threaded(&api, &threads));
    PFN_vkGetInstanceProcAddr get = vk_icdGetInstanceProcAddr;
    fCreateInstance = (PFN_vkCreateInstance)get(NULL, "vkCreateInstance"); assert(fCreateInstance);
    VkInstance instance;
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    CHECK(fCreateInstance(&ici, NULL, &instance));
    FUNCS(LOAD) PIPE_FUNCS(LOAD)
    VkPhysicalDevice gpu; uint32_t count = 1;
    CHECK(fEnumeratePhysicalDevices(instance, &count, &gpu)); assert(count == 1);
    float priority = 1;
    VkDeviceQueueCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueCount = 1, .pQueuePriorities = &priority};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi};
    VkDevice device; CHECK(fCreateDevice(gpu, &di, NULL, &device));
    VkAttachmentDescription color = {.format = VK_FORMAT_R8G8B8A8_UNORM,
        .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1, .pColorAttachments = &ref};
    VkRenderPassCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &color, .subpassCount = 1, .pSubpasses = &sub};
    VkRenderPass pass; CHECK(fCreateRenderPass(device, &ri, NULL, &pass));
    VkAttachmentDescription attachments[] = {color, color, color};
    attachments[0].format = VK_FORMAT_R32_SFLOAT;
    attachments[1].format = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkAttachmentReference inputs[] = {{0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                     {1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkAttachmentReference output = {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    sub.inputAttachmentCount = 2; sub.pInputAttachments = inputs; sub.pColorAttachments = &output;
    ri.attachmentCount = 3; ri.pAttachments = attachments;
    VkRenderPass resolve_pass; CHECK(fCreateRenderPass(device, &ri, NULL, &resolve_pass));
    VkDescriptorSetLayout layouts[4];
    const VkDescriptorType types[] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER};
    for (unsigned i = 0; i < 3; i++) {
        VkDescriptorSetLayoutBinding binding = {.binding = 0, .descriptorType = types[i],
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1, .pBindings = &binding};
        CHECK(fCreateDescriptorSetLayout(device, &li, NULL, &layouts[i]));
    }
    VkDescriptorSetLayoutBinding input_bindings[3];
    for (unsigned i = 0; i < 3; i++) input_bindings[i] = (VkDescriptorSetLayoutBinding){
        .binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo input_li = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 3, .pBindings = input_bindings};
    CHECK(fCreateDescriptorSetLayout(device, &input_li, NULL, &layouts[3]));
    VkPipelineLayout pipeline_layouts[3];
    VkPushConstantRange push = {.stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS, .size = 88};
    for (unsigned i = 0; i < 3; i++) {
        VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = i == 1 ? 2 : 1, .pSetLayouts = &layouts[i == 2 ? 3 : i],
            .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
        CHECK(fCreatePipelineLayout(device, &li, NULL, &pipeline_layouts[i]));
    }
    const char *fragments[] = {"basic_alphatest.frag", "draw_pic_alphatest.frag", "draw_pic.frag",
        "draw_pic_xbr_alphatest.frag", "draw_pic_xbr.frag", "mboit_resolve.frag"};
    VkVertexInputAttributeDescription attributes[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 12},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 20}, {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 24}};
    for (unsigned i = 0; i < sizeof fragments / sizeof *fragments; i++) {
        printf("Compiling %s\n", fragments[i]); fflush(stdout);
        VkShaderModule modules[] = {shader(device, argv[1], i == 5 ? "postprocess.vert" : i >= 3 ? "draw_pic_xbr.vert" : "basic.vert"),
                                   shader(device, argv[1], fragments[i])};
        VkPipelineShaderStageCreateInfo stages[] = {
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = modules[0], .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = modules[1], .pName = "main"}};
        VkVertexInputBindingDescription binding = {0, i ? 40 : 24, VK_VERTEX_INPUT_RATE_VERTEX};
        VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = i == 5 ? 0 : 1, .pVertexBindingDescriptions = &binding,
            .vertexAttributeDescriptionCount = i == 5 ? 0 : i >= 3 ? 4 : 3, .pVertexAttributeDescriptions = attributes};
        VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkViewport viewport = {0, 0, 640, 360, 0, 1}; VkRect2D scissor = {{0, 0}, {640, 360}};
        VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .lineWidth = 1};
        VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState blend = {.colorWriteMask = 15};
        VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &blend};
        VkGraphicsPipelineCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
            .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
            .pColorBlendState = &cb, .layout = pipeline_layouts[i == 5 ? 2 : i ? 1 : 0],
            .renderPass = i == 5 ? resolve_pass : pass};
        VkPipeline pipeline; CHECK(fCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pi, NULL, &pipeline));
        fDestroyPipeline(device, pipeline, NULL);
        for (unsigned j = 0; j < 2; j++) fDestroyShaderModule(device, modules[j], NULL);
    }
    printf("Compiling screen_effects_8bit.comp\n"); fflush(stdout);
    VkDescriptorSetLayoutBinding compute_bindings[5];
    const VkDescriptorType compute_types[] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
    for (unsigned i = 0; i < 5; i++) compute_bindings[i] = (VkDescriptorSetLayoutBinding){
        .binding = i, .descriptorType = compute_types[i], .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    input_li.bindingCount = 5; input_li.pBindings = compute_bindings;
    VkDescriptorSetLayout compute_set; CHECK(fCreateDescriptorSetLayout(device, &input_li, NULL, &compute_set));
    VkPushConstantRange compute_push = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 48};
    VkPipelineLayoutCreateInfo compute_li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &compute_set, .pushConstantRangeCount = 1,
        .pPushConstantRanges = &compute_push};
    VkPipelineLayout compute_layout; CHECK(fCreatePipelineLayout(device, &compute_li, NULL, &compute_layout));
    VkShaderModule compute_module = shader(device, argv[1], "screen_effects_8bit.comp");
    VkComputePipelineCreateInfo compute_ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = compute_module, .pName = "main"},
        .layout = compute_layout};
    VkPipeline compute_pipeline;
    CHECK(fCreateComputePipelines(device, VK_NULL_HANDLE, 1, &compute_ci, NULL, &compute_pipeline));
    fDestroyPipeline(device, compute_pipeline, NULL); fDestroyShaderModule(device, compute_module, NULL);
    fDestroyPipelineLayout(device, compute_layout, NULL); fDestroyDescriptorSetLayout(device, compute_set, NULL);
    printf("Compiling update_lightmap_8bit.comp\n"); fflush(stdout);
    VkDescriptorSetLayoutBinding lightmap_bindings[10];
    const VkDescriptorType lightmap_types[] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    for (unsigned i = 0; i < 10; i++) lightmap_bindings[i] = (VkDescriptorSetLayoutBinding){
        .binding = i, .descriptorType = lightmap_types[i], .descriptorCount = i == 2 ? 3 : 1,
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    input_li.bindingCount = 10; input_li.pBindings = lightmap_bindings;
    CHECK(fCreateDescriptorSetLayout(device, &input_li, NULL, &compute_set));
    CHECK(fCreatePipelineLayout(device, &compute_li, NULL, &compute_layout));
    compute_module = shader(device, argv[1], "update_lightmap_8bit.comp");
    compute_ci.stage.module = compute_module; compute_ci.layout = compute_layout;
    CHECK(fCreateComputePipelines(device, VK_NULL_HANDLE, 1, &compute_ci, NULL, &compute_pipeline));
    fDestroyPipeline(device, compute_pipeline, NULL); fDestroyShaderModule(device, compute_module, NULL);
    fDestroyPipelineLayout(device, compute_layout, NULL); fDestroyDescriptorSetLayout(device, compute_set, NULL);
    for (unsigned i = 0; i < 3; i++) fDestroyPipelineLayout(device, pipeline_layouts[i], NULL);
    for (unsigned i = 0; i < 4; i++) fDestroyDescriptorSetLayout(device, layouts[i], NULL);
    fDestroyRenderPass(device, resolve_pass, NULL);
    fDestroyRenderPass(device, pass, NULL); fDestroyDevice(device, NULL); fDestroyInstance(instance, NULL);
    for (unsigned i = 1; i <= bo_count; i++) assert(!bos[i].map);
    printf("vkQuake basic pipelines PASS: 8 pipelines, %u BOs all freed; no GPU execution\n", bo_count);
    return 0;
}
