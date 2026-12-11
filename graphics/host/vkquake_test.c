/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vq.h"
#include <stdarg.h>
#include <stdio.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif
void vq_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  puts("");
}
int vq_setup(const struct pin_loading_desc *d,
             int (*fn)(const struct pin_vk_setup *, void *), void *arg) {
  (void)d;
  return fn(NULL, arg);
}
int vq_present(VkDevice d, VkFence f, VkDeviceMemory m, VkDeviceSize o,
               uint32_t p) {
  (void)d;
  (void)f;
  (void)m;
  (void)o;
  (void)p;
  return 0;
}
VkResult vq_surface(VkInstance i, VkSurfaceKHR *s) {
  (void)i;
  (void)s;
  return VK_ERROR_FEATURE_NOT_PRESENT;
}
void vq_capture(const unsigned char *data, unsigned w, unsigned h) {
  FILE *f = fopen("build/vkquake/water.ppm", "wb");
  if (!f)
    return;
  fprintf(f, "P6\n%u %u\n255\n", w, h);
  for (unsigned i = 0; i < w * h; i++)
    fwrite(data + i * 4, 1, 3, f);
  fclose(f);
}
void vq_detach(void) {}
int main(void) {
#if defined(_WIN32)
  HMODULE lib = LoadLibraryA("vulkan-1.dll");
  vq_resolve =
      (PFN_vkGetInstanceProcAddr)GetProcAddress(lib, "vkGetInstanceProcAddr");
#else
  void *lib = dlopen("libvulkan.so.1", RTLD_NOW);
  vq_resolve = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
#endif
  if (!lib || !vq_resolve)
    return 2;
  return vq_probe(0, 1, 1);
}
