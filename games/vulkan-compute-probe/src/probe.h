/* SPDX-License-Identifier: MIT */
#ifndef COMPUTE_PROBE_H
#define COMPUTE_PROBE_H
#define VK_NO_PROTOTYPES
#include <pinstant/pin_vulkan.h>
extern PFN_vkGetInstanceProcAddr compute_resolve;
void compute_log(const char *, ...);
int compute_setup(const struct pin_loading_desc *,
                  int (*)(const struct pin_vk_setup *, void *), void *);
int compute_cancelled(const struct pin_vk_setup *);
int compute_probe_run(int validation, int verify_data,
                      void (*pending)(VkDevice, VkFence));
#endif
