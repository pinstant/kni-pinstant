/* SPDX-License-Identifier: MIT. Real host Vulkan, same renderer as the Pi. */
#include "courtyard.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
void court_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
}
int court_setup(const struct pin_loading_desc *d, int (*fn)(const struct pin_vk_setup *, void *),
                void *arg) {
    court_log("HOST setup: %s", d->title);
    return fn(NULL, arg);
}
int court_progress(const struct pin_vk_setup *s, const char *stage, int p) {
    (void)s;
    (void)p;
    court_log("HOST stage %s", stage);
    return 0;
}
int court_cancelled(const struct pin_vk_setup *s) {
    (void)s;
    return 0;
}
VkResult pin_vk_create_surface(VkInstance i, uint32_t w, uint32_t h, VkSurfaceKHR *out) {
    (void)i;
    (void)w;
    (void)h;
    (void)out;
    return VK_ERROR_FEATURE_NOT_PRESENT;
}
int main(void) {
#ifdef _WIN32
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    if (!lib)
        return 2;
    court_resolve = (PFN_vkGetInstanceProcAddr)GetProcAddress(lib, "vkGetInstanceProcAddr");
#else
    void *lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!lib)
        return 2;
    court_resolve = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
#endif
    Court s;
    int result = court_init(&s, 960, 540, 1, 1);
    if (result) {
        court_destroy(&s);
        return 3;
    }
    if (court_frame(&s, 1) || court_readback(&s, "build/courtyard/shadows.ppm"))
        return 4;
    s.hide_hud = 1;
    if (court_frame(&s, 1) || court_readback(&s, "build/courtyard/clean.ppm"))
        return 9;
    s.hide_hud = 0;
    s.shadows = 0;
    if (court_frame(&s, 1) || court_readback(&s, "build/courtyard/unshadowed.ppm"))
        return 5;
    s.shadows = 1;
    s.yaw += .8f;
    s.light_angle += .45f;
    for (unsigned i = 0; i < 17; i++)
        if (court_frame(&s, 3 + i * .03f))
            return 6;
    if (court_readback(&s, "build/courtyard/orbit.ppm"))
        return 7;
    court_destroy(&s);
    court_log("COURTYARD HOST: frames=%u validation_errors=%u", s.frames, s.errors);
    return s.errors ? 8 : 0;
}
