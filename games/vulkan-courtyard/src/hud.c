/* SPDX-License-Identifier: MIT */
#include "court_font.h"
#include "courtyard.h"
#include <stdio.h>
static unsigned count;
static Vertex *vertices;
static float ui_scale;
static void quad(Court *s, float x, float y, float w, float h, float u, float v, float uw,
                 float vh) {
    if (count + 6 > 2048)
        return;
    float points[4][2] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}},
          uv[4][2] = {{u, v}, {u + uw, v}, {u + uw, v + vh}, {u, v + vh}};
    unsigned ix[] = {0, 1, 2, 0, 2, 3};
    for (unsigned i = 0; i < 6; i++) {
        unsigned j = ix[i];
        vertices[count++] = (Vertex){.p = {points[j][0] * ui_scale * 2 / s->width - 1,
                                           points[j][1] * ui_scale * 2 / s->height - 1, 0},
                                     .uv = {uv[j][0], uv[j][1]}};
    }
}
static void text(Court *s, const char *t, float x, float y, float scale) {
    for (; *t; t++) {
        unsigned c = (unsigned char)*t;
        if (c < 32 || c > 127)
            c = '?';
        c -= 32;
        quad(s, x, y, 32 * scale, 32 * scale, (c % 16) / 16.f, (c / 16) / 8.f, 1 / 16.f, 1 / 8.f);
        x += court_font_advance[c] * scale;
    }
}
unsigned court_hud(Court *s, Vertex *out) {
    ui_scale = (float)s->height / 540;
    float width = (float)s->width / ui_scale, height = 540;
    vertices = out;
    count = 0;
    quad(s, 0, 0, width, 78, 0, 0, 1, 1);
    quad(s, 0, height - 72, width, 72, 0, 0, 1, 1);
    text(s, "VULKAN COURTYARD", 28, 15, 1.12f);
    text(s, "TEXTURES  /  DEPTH  /  SHADOW MAPPING", 29, 48, .55f);
    char status[80];
    snprintf(status, sizeof(status), "%u OBJECTS  |  SHADOWS %s", s->object_count,
             s->shadows ? "ON" : "OFF");
    text(s, status, width - 270, 28, .64f);
    text(s, "ORBIT  arrows / left stick     ZOOM  W/S / right stick", 28, height - 62, .7f);
    text(s, "SPACE / A  auto orbit     X  shadows     Y  light     ESC / BACK  exit", 28,
         height - 36, .64f);
    return count;
}
