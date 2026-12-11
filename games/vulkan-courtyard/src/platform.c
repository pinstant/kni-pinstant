/* SPDX-License-Identifier: MIT */
#include "courtyard.h"
#include <pinstant/pin.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void court_log(const char *fmt, ...) {
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    pin_log("%s", text);
}
int court_setup(const struct pin_loading_desc *d, int (*fn)(const struct pin_vk_setup *, void *),
                void *arg) {
    int r = pin_vk_run_setup(d, fn, arg);
    return r == PIN_E_NOSYS ? fn(NULL, arg) : r;
}
int court_progress(const struct pin_vk_setup *s, const char *name, int p) {
    return s ? pin_vk_setup_progress(s, name, p) : 0;
}
int court_cancelled(const struct pin_vk_setup *s) { return s ? pin_vk_setup_cancelled(s) : 0; }
int pin_main(int argc, char **argv) {
    Court scene;
    court_resolve = vkGetInstanceProcAddr;
    unsigned limit = 0;
    const char *args = argc > 1 ? argv[1] : "", *p = strstr(args, "test_frames=");
    if (p)
        limit = (unsigned)strtoul(p + 12, NULL, 10);
    pin_log("COURT starting textures, depth and shadow mapping");
    if (PIN_ABI_HAS(pin_abi(), sys_loading))
        pin_abi()->sys_loading(30000);
    struct pin_display_info display = {.size = sizeof(display)};
    unsigned width = 1920, height = 1080;
    if (!pin_abi()->display_info(&display) && display.width && display.height) {
        width = display.width;
        height = display.height;
    }
    pin_log("COURT rendering %ux%u", width, height);
    if (court_init(&scene, width, height, 0, 0)) {
        int result = scene.result;
        court_destroy(&scene);
        pin_log("COURT setup failed %d", result);
        return result ? result : 1;
    }
    int held[6] = {0}, axes[4] = {0}, quit = 0, automatic = 0, drag = 0;
    uint64_t start = pin_time_us(), last = start;
    unsigned frames = 0;
    while (!quit) {
        struct pin_event events[24];
        int count;
        while ((count = pin_abi()->event_poll(events, 24)) > 0)
            for (int i = 0; i < count; i++) {
                struct pin_event *e = &events[i];
                int down = e->type == PIN_EV_KEY_DOWN || e->type == PIN_EV_PAD_BUTTON && e->value;
                if (e->type == PIN_EV_QUIT_REQUEST)
                    quit = 1;
                if (e->type == PIN_EV_PAUSED || e->type == PIN_EV_RESUMED) {
                    memset(held, 0, sizeof(held));
                    memset(axes, 0, sizeof(axes));
                    last = pin_time_us();
                }
                if (e->type == PIN_EV_PAD_AXIS && e->code < 4)
                    axes[e->code] = e->value;
                if (e->type == PIN_EV_KEY_DOWN || e->type == PIN_EV_KEY_UP) {
                    unsigned keys[] = {80, 79, 82, 81, 26, 22};
                    for (unsigned k = 0; k < 6; k++)
                        if (e->code == keys[k])
                            held[k] = e->type == PIN_EV_KEY_DOWN;
                    if (down && !e->value) {
                        if (e->code == 41)
                            quit = 1;
                        if (e->code == 11)
                            scene.hide_hud = !scene.hide_hud;
                        if (e->code == 44)
                            automatic = !automatic;
                        if (e->code == 27)
                            scene.shadows = !scene.shadows;
                        if (e->code == 28)
                            scene.light_angle += .3f;
                        if (e->code == 21) {
                            scene.yaw = .73f;
                            scene.pitch = .55f;
                            scene.distance = 22;
                        }
                    }
                }
                if (e->type == PIN_EV_PAD_BUTTON && down) {
                    if (e->code == PIN_PAD_BACK)
                        quit = 1;
                    if (e->code == PIN_PAD_A)
                        automatic = !automatic;
                    if (e->code == PIN_PAD_X)
                        scene.shadows = !scene.shadows;
                    if (e->code == PIN_PAD_Y)
                        scene.light_angle += .3f;
                }
                if (e->type == PIN_EV_MOUSE_BUTTON && e->code == 0)
                    drag = e->value;
                if (e->type == PIN_EV_MOUSE_MOVE && drag) {
                    scene.yaw += e->value * .004f;
                    scene.pitch -= e->value2 * .004f;
                }
            }
        uint64_t now = pin_time_us();
        float dt = (float)(now - last) / 1000000;
        last = now;
        if (dt > .1f)
            dt = .1f;
        float ax = axes[0] > 4000 || axes[0] < -4000 ? axes[0] / 32768.f : 0,
              ay = axes[1] > 4000 || axes[1] < -4000 ? axes[1] / 32768.f : 0,
              zoom = axes[3] > 4000 || axes[3] < -4000 ? axes[3] / 32768.f : 0;
        scene.yaw += (held[1] - held[0] + ax + (automatic ? .2f : 0)) * dt;
        scene.pitch += (held[2] - held[3] - ay) * dt;
        scene.distance += (held[5] - held[4] + zoom) * dt * 9;
        if (scene.pitch < .15f)
            scene.pitch = .15f;
        if (scene.pitch > 1.2f)
            scene.pitch = 1.2f;
        if (scene.distance < 8)
            scene.distance = 8;
        if (scene.distance > 32)
            scene.distance = 32;
        if (quit)
            break;
        if (court_frame(&scene, (float)(now - start) / 1000000)) {
            quit = 1;
            break;
        }
        frames++;
        if (frames == 1) {
            if (PIN_ABI_HAS(pin_abi(), sys_loading))
                pin_abi()->sys_loading(0);
            pin_log("COURT frame 1: first scene displayed");
        }
        if (!(frames % 120))
            pin_log("COURT frame %u, yaw %d shadows %d", frames, (int)(scene.yaw * 100),
                    scene.shadows);
        if (limit && frames >= limit)
            quit = 1;
    }
    int result = scene.result;
    court_destroy(&scene);
    pin_log("COURT exit %d frames %u", result, frames);
    return result;
}
