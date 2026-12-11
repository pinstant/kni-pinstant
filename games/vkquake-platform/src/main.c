/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vq.h"
#include <pinstant/pin.h>
#include <stdarg.h>
#include <stdio.h>
void vq_log(const char *fmt, ...) {
  char text[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof(text), fmt, ap);
  va_end(ap);
  pin_log("%s", text);
}
int vq_setup(const struct pin_loading_desc *desc,
             int (*fn)(const struct pin_vk_setup *, void *), void *arg) {
  int r = pin_vk_run_setup(desc, fn, arg);
  return r == PIN_E_NOSYS ? fn(NULL, arg) : r;
}
int vq_present(VkDevice device, VkFence fence, VkDeviceMemory memory,
               VkDeviceSize offset, uint32_t pitch) {
  int r = pin_vk_present(device, fence, memory, offset, 512, 512, pitch);
  if (r)
    return r;
  vq_log("VQ upstream water visible");
  uint64_t until = pin_time_us() + 2500000;
  while (pin_time_us() < until)
    pin_yield();
  /* This bring-up uses still frames; detach before reusing its linear BO. */
  return pin_abi()->display_commit(NULL, 0, PIN_COMMIT_WAIT);
}
VkResult vq_surface(VkInstance instance, VkSurfaceKHR *out) {
  return pin_vk_create_surface(instance, 512, 512, out);
}
void vq_capture(const unsigned char *data, unsigned w, unsigned h) {
  (void)data;
  (void)w;
  (void)h;
}
void vq_detach(void) { pin_abi()->display_commit(NULL, 0, PIN_COMMIT_WAIT); }
int pin_main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  vq_resolve = vkGetInstanceProcAddr;
  pin_abi()->sys_loading(30000);
  return vq_probe(1, 0, 1);
}
