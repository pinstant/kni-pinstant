// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pinui.h>
#include <stdlib.h>
#include <stdio.h>

extern int managed_probe_run(int seed);
extern void probe_graphics_capabilities(void);
static int stages[5], seen;
static size_t allocated;

// These are ZeroLib's exact statically bound imports, not Linux syscalls.
void *SystemNative_Malloc(size_t size) { allocated += size; return calloc(1, size); }
void SystemNative_Free(void *p) { free(p); }
void SystemNative_Abort(void) { pin_panic("CSharp bootstrap failed"); }
void probe_record(int stage, int value) {
    if (stage >= 1 && stage <= 4) { stages[stage] = value; seen |= 1 << stage; }
    pin_log("CSHARP bootstrap stage=%d value=%d", stage, value);
}
int probe_add(int left, int right) { return left + right; }

int pin_main(int argc, char **argv) {
    (void)argc; (void)argv;
    struct pin_fb fb;
    if (pin_fb_init(&fb, 1280, 720) < 0) return 1;
    probe_graphics_capabilities();
    int result = managed_probe_run(123);
    int pass = result == 1141 && seen == 30 && stages[2] == 0 && stages[3] == 1124;
    pin_log("CSHARP BOOTSTRAP %s result=%d allocated=%u; GC=NOT_IMPLEMENTED EH=NOT_IMPLEMENTED",
            pass ? "PASS" : "FAIL", result, (unsigned)allocated);
    char detail[100];
    snprintf(detail, sizeof(detail), "Managed result: %d / 1141    Allocated: %u bytes", result, (unsigned)allocated);
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_pad_pressed(0, PIN_PAD_B)) break;
        if (pin_paused()) { pin_fb_present(&fb); continue; }
        struct pui_canvas c;
        pui_canvas_init(&c, fb.pixels, fb.width, fb.height, fb.pitch);
        pui_clear(&c, 0xff101827);
        pui_text(&c, PUI_FONT_TITLE, 70, 100, "C# / Pinstant bootstrap", 0xfff4f6fc);
        pui_text(&c, PUI_FONT_BODY, 70, 170, pass ? "PASS - native ARM64 managed-code entry and SDK calls" : "FAIL - see kernel logs", pass ? 0xff79ceae : 0xffee687e);
        pui_text(&c, PUI_FONT_BODY, 70, 225, detail, 0xffb2c2d9);
        pui_text(&c, PUI_FONT_BODY, 70, 300, "Objects, zeroed arrays and virtual dispatch exercised.", 0xffb2c2d9);
        pui_text(&c, PUI_FONT_BODY, 70, 390, "Garbage collection: NOT IMPLEMENTED", 0xfff2bf55);
        pui_text(&c, PUI_FONT_BODY, 70, 435, "Caught exceptions: NOT IMPLEMENTED", 0xfff2bf55);
        pui_text(&c, PUI_FONT_BODY, 70, 510, "This is a bootstrap, not a KNI-compatible .NET runtime.", 0xffb2c2d9);
        pui_text(&c, PUI_FONT_CAPTION, 70, 655, "B / Esc returns to the dashboard", 0xffa2b2c9);
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    return pass ? 0 : 2;
}
