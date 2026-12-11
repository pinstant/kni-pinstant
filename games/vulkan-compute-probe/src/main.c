/* SPDX-License-Identifier: MIT */
#include "probe.h"
#include <pinstant/pin.h>
#include <stdarg.h>
#include <stdio.h>
void compute_log(const char *fmt, ...) {
  char text[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof(text), fmt, ap);
  va_end(ap);
  pin_log("%s", text);
}
int compute_setup(const struct pin_loading_desc *d,
                  int (*fn)(const struct pin_vk_setup *, void *), void *arg) {
  int r = pin_vk_run_setup(d, fn, arg);
  return r == PIN_E_NOSYS ? fn(NULL, arg) : r;
}
int compute_cancelled(const struct pin_vk_setup *s) {
  return s ? pin_vk_setup_cancelled(s) : 0;
}
int pin_main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  uint64_t csd = 0;
  if (pin_abi()->gpu_get_param(PIN_V3D_PARAM_SUPPORTS_CSD, &csd) || !csd) {
    pin_log("COMPUTE unavailable: OS CSD provider absent");
    return 2;
  }
  compute_resolve = vkGetInstanceProcAddr;
  pin_abi()->sys_loading(30000);
  return compute_probe_run(0, 1, NULL);
}
