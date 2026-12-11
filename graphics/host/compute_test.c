/* SPDX-License-Identifier: MIT */
#include "probe.h"
#include <stdarg.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
void compute_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stdout, fmt, ap);
  va_end(ap);
  puts("");
  fflush(stdout);
}
int compute_setup(const struct pin_loading_desc *d,
                  int (*fn)(const struct pin_vk_setup *, void *), void *arg) {
  (void)d;
  return fn(NULL, arg);
}
int compute_cancelled(const struct pin_vk_setup *s) {
  (void)s;
  return 0;
}
int main(void) {
#ifdef _WIN32
  HMODULE lib = LoadLibraryA("vulkan-1.dll");
  if (!lib)
    return 2;
  compute_resolve =
      (PFN_vkGetInstanceProcAddr)GetProcAddress(lib, "vkGetInstanceProcAddr");
#else
  void *lib = dlopen("libvulkan.so.1", RTLD_NOW);
  if (!lib)
    return 2;
  compute_resolve =
      (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
#endif
  return compute_probe_run(1, 1, NULL);
}
