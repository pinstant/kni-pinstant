/* SPDX-License-Identifier: MIT */
#include "probe.h"
#include <pinstant/pin.h>
#include <pinstant/pin_vulkan.h>
#include <stdarg.h>
#include <stdio.h>
void blend_log(const char *fmt,...) {
 char text[512];va_list ap;va_start(ap,fmt);vsnprintf(text,sizeof(text),fmt,ap);va_end(ap);pin_log("%s",text);
}
int pin_main(int argc,char **argv) {
 (void)argc;(void)argv;blend_resolve=vkGetInstanceProcAddr;
 pin_abi()->sys_loading(30000);
 return blend_probe_run(0,"save:/blend-result.json",0);
}
