/* SPDX-License-Identifier: MIT */
#ifndef BLEND_PROBE_H
#define BLEND_PROBE_H
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
extern PFN_vkGetInstanceProcAddr blend_resolve;
void blend_log(const char *,...);
int blend_probe_run(int validation,const char *report_path,int collapse_blends);
#endif
