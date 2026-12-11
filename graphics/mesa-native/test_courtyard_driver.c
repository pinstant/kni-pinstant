/* SPDX-License-Identifier: MIT. Actual native Mesa, fake OS completion only.
 * Reuse the queue fixture's checked BOs, main dispatch and async CL provider.
 * This catches unsupported submission types; it does not prove GPU pixels.
 */
#define main queue_fixture_unused_main
#include "test_queue_driver.c"
#undef main
#include "courtyard.h"
#include <stdarg.h>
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
    (void)d;
    return fn(NULL, arg);
}
int court_progress(const struct pin_vk_setup *j, const char *stage, int p) {
    (void)j;
    (void)p;
    court_log("Native stage %s", stage);
    return 0;
}
int court_cancelled(const struct pin_vk_setup *j) {
    (void)j;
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
    main_thread = pthread_self();
    struct pin_abi api = {.abi_major = PIN_ABI_MAJOR,
                          .size = sizeof(api),
                          .gpu_get_param = param,
                          .gpu_bo_create = create,
                          .gpu_bo_free = release,
                          .gpu_bo_info = info,
                          .gpu_submit_cl = ordinary_submit,
                          .gpu_wait = ordinary_wait,
                          .gpu_wait_bo = wait_bo};
    assert(!pinstant_v3d_init_threaded(&api, &threads));
    atomic_store(&gate, 1);
    court_resolve = vk_icdGetInstanceProcAddr;
    Court scene;
    int result = court_init(&scene, 640, 360, 1, 0);
    if (!result)
        for (unsigned i = 0; i < 3; i++)
            if (court_frame(&scene, i * .2f)) {
                result = -1;
                break;
            }
    court_destroy(&scene);
    for (unsigned i = 1; i <= bo_count; i++)
        assert(!bos[i].map);
    printf("Courtyard native contract: result=%d frames=%u CL_jobs=%u polls=%u BOs=%u all freed\n",
           result, scene.frames, atomic_load(&submitted), atomic_load(&polls), bo_count);
    return result ? 1 : 0;
}
