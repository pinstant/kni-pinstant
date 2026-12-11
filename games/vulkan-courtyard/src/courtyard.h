/* SPDX-License-Identifier: MIT */
#ifndef COURTYARD_H
#define COURTYARD_H
#define VK_NO_PROTOTYPES
#include <pinstant/pin_vulkan.h>
#include <stdint.h>
#define COURT_IMAGES 3
#define COURT_OBJECTS 64
typedef struct {
    float x, y, z;
} V3;
typedef struct {
    float v[16];
} M4;
typedef struct {
    float p[3], n[3], uv[2];
} Vertex;
typedef struct {
    uint32_t first, count;
    int32_t base;
} Mesh;
typedef struct {
    M4 model;
    float tint[4], params[4];
} Draw;
typedef struct {
    Draw draw;
    unsigned mesh, material;
    int animated;
} Object;
typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *map;
    VkDeviceSize size;
} Buffer;
typedef struct {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
} Image;
typedef struct {
    M4 view, light;
    float light_pos[4], eye[4], settings[4];
} Uniform;
typedef struct Court {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFormat format;
    unsigned width, height, image_count;
    VkImage images[COURT_IMAGES];
    VkImageView views[COURT_IMAGES];
    VkFramebuffer framebuffers[COURT_IMAGES];
    Image targets[COURT_IMAGES], depth, shadow, textures[3];
    VkSampler texture_sampler, shadow_sampler;
    VkCommandPool pool;
    VkCommandBuffer command;
    VkFence fence;
    VkSemaphore acquired, rendered;
    VkRenderPass pass, shadow_pass;
    VkFramebuffer shadow_framebuffer;
    VkDescriptorSetLayout set_layout;
    VkDescriptorPool descriptors;
    VkDescriptorSet sets[3];
    VkPipelineLayout layout;
    VkPipeline pipeline, shadow_pipeline, hud_pipeline;
    VkPipelineCache cache;
    Buffer vertices, indices, uniform, hud;
    unsigned hud_count;
    Mesh meshes[4];
    Object objects[COURT_OBJECTS];
    unsigned object_count;
    float yaw, pitch, distance, angle, light_angle;
    int shadows, headless, validation, hide_hud;
    unsigned frames, errors;
    VkDebugUtilsMessengerEXT debug;
    int result;
} Court;
extern PFN_vkGetInstanceProcAddr court_resolve;
M4 court_identity(void);
M4 court_mul(M4 a, M4 b);
M4 court_model(float x, float y, float z, float sx, float sy, float sz, float angle);
M4 court_view(V3 eye, V3 target);
M4 court_perspective(float aspect);
M4 court_ortho(void);
unsigned court_hud(Court *, Vertex *);
int court_geometry(Court *, Vertex **, uint32_t *, uint32_t **, uint32_t *);
int court_init(Court *, unsigned, unsigned, int headless, int validation);
int court_frame(Court *, float seconds);
int court_readback(Court *, const char *path);
void court_destroy(Court *);
void court_log(const char *, ...);
int court_setup(const struct pin_loading_desc *, int (*)(const struct pin_vk_setup *, void *),
                void *);
int court_progress(const struct pin_vk_setup *, const char *, int);
int court_cancelled(const struct pin_vk_setup *);
#endif
