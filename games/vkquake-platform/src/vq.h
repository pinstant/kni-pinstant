/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VQ_PLATFORM_H
#define VQ_PLATFORM_H
#define VK_NO_PROTOTYPES
#include <pinstant/pin_vulkan.h>
extern PFN_vkGetInstanceProcAddr vq_resolve;
void vq_log(const char *, ...);
int vq_setup(const struct pin_loading_desc *,
             int (*)(const struct pin_vk_setup *, void *), void *);
int vq_present(VkDevice, VkFence, VkDeviceMemory, VkDeviceSize, uint32_t);
VkResult vq_surface(VkInstance, VkSurfaceKHR *);
void vq_capture(const unsigned char *, unsigned, unsigned);
void vq_detach(void);
int vq_probe(int native, int validation, int verify_data);
#endif
