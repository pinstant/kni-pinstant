/* SPDX-License-Identifier: MIT */
#include "probe.h"
#include <stdarg.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
void blend_log(const char *fmt,...) {va_list ap;va_start(ap,fmt);vprintf(fmt,ap);va_end(ap);puts("");fflush(stdout);}
int main(int argc,char **argv) {
 (void)argv;int negative=argc>1;
#ifdef _WIN32
 HMODULE lib=LoadLibraryA("vulkan-1.dll");if(!lib)return 2;
 blend_resolve=(PFN_vkGetInstanceProcAddr)GetProcAddress(lib,"vkGetInstanceProcAddr");
#else
 void *lib=dlopen("libvulkan.so.1",RTLD_NOW);if(!lib)return 2;
 blend_resolve=(PFN_vkGetInstanceProcAddr)dlsym(lib,"vkGetInstanceProcAddr");
#endif
 return blend_probe_run(1,negative?"build/blend/host-negative.json":"build/blend/host-result.json",negative);
}
