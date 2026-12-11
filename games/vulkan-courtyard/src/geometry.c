/* SPDX-License-Identifier: MIT. Original procedural courtyard assets. */
#include "courtyard.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define PI 3.14159265358979323846f
M4 court_identity(void) {
    M4 m = {{0}};
    m.v[0] = m.v[5] = m.v[10] = m.v[15] = 1;
    return m;
}
M4 court_mul(M4 a, M4 b) {
    M4 r = {{0}};
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++)
            for (int k = 0; k < 4; k++)
                r.v[c * 4 + row] += a.v[k * 4 + row] * b.v[c * 4 + k];
    return r;
}
M4 court_model(float x, float y, float z, float sx, float sy, float sz, float a) {
    M4 m = court_identity();
    float c = cosf(a), s = sinf(a);
    m.v[0] = c * sx;
    m.v[2] = -s * sx;
    m.v[5] = sy;
    m.v[8] = s * sz;
    m.v[10] = c * sz;
    m.v[12] = x;
    m.v[13] = y;
    m.v[14] = z;
    return m;
}
static V3 sub(V3 a, V3 b) { return (V3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 norm(V3 a) {
    float d = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
    return (V3){a.x / d, a.y / d, a.z / d};
}
static V3 cross(V3 a, V3 b) {
    return (V3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
M4 court_view(V3 e, V3 t) {
    V3 f = norm(sub(t, e)), s = norm(cross(f, (V3){0, 1, 0})), u = cross(s, f);
    M4 m = court_identity();
    m.v[0] = s.x;
    m.v[4] = s.y;
    m.v[8] = s.z;
    m.v[1] = u.x;
    m.v[5] = u.y;
    m.v[9] = u.z;
    m.v[2] = -f.x;
    m.v[6] = -f.y;
    m.v[10] = -f.z;
    m.v[12] = -dot(s, e);
    m.v[13] = -dot(u, e);
    m.v[14] = dot(f, e);
    return m;
}
M4 court_perspective(float aspect) {
    float f = 1 / tanf(PI / 7);
    M4 m = {{0}};
    m.v[0] = f / aspect;
    m.v[5] = -f;
    m.v[10] = 60.f / (.1f - 60.f);
    m.v[11] = -1;
    m.v[14] = .1f * 60.f / (.1f - 60.f);
    return m;
}
M4 court_ortho(void) {
    M4 m = court_identity();
    m.v[0] = 1 / 11.f;
    m.v[5] = -1 / 11.f;
    m.v[10] = 1 / (1.f - 45.f);
    m.v[14] = 1 / (1.f - 45.f);
    return m;
}
static void object(Court *s, unsigned mesh, unsigned material, float x, float y, float z, float sx,
                   float sy, float sz, float angle, float r, float g, float b, int animated) {
    if (s->object_count >= COURT_OBJECTS)
        return;
    Object *o = &s->objects[s->object_count++];
    *o = (Object){.mesh = mesh, .material = material, .animated = animated};
    o->draw.model = court_model(x, y, z, sx, sy, sz, angle);
    o->draw.tint[0] = r;
    o->draw.tint[1] = g;
    o->draw.tint[2] = b;
    o->draw.tint[3] = 1;
    o->draw.params[0] = mesh == 0 ? 2.f : 1.f;
    o->draw.params[1] = material ? .7f : .12f;
}
int court_geometry(Court *s, Vertex **out, uint32_t *nv, uint32_t **indices, uint32_t *ni) {
    Vertex *v = calloc(12000, sizeof(*v));
    uint32_t *ix = calloc(48000, sizeof(*ix));
    if (!v || !ix) {
        free(v);
        free(ix);
        return -1;
    }
    unsigned n = 0, k = 0;
    const float normals[6][3] = {{0, 0, 1},  {0, 0, -1}, {1, 0, 0},
                                 {-1, 0, 0}, {0, 1, 0},  {0, -1, 0}};
    const float corners[6][4][3] = {{{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},
                                    {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},
                                    {{1, -1, 1}, {1, -1, -1}, {1, 1, -1}, {1, 1, 1}},
                                    {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},
                                    {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}},
                                    {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}}};
    for (unsigned f = 0; f < 6; f++) {
        for (unsigned j = 0; j < 4; j++) {
            memcpy(v[n].p, corners[f][j], 12);
            memcpy(v[n].n, normals[f], 12);
            v[n].uv[0] = (j == 1 || j == 2);
            v[n].uv[1] = (j >= 2);
            n++;
        }
        unsigned base = f * 4;
        uint32_t tri[] = {base, base + 1, base + 2, base, base + 2, base + 3};
        memcpy(ix + k, tri, sizeof(tri));
        k += 6;
    }
    s->meshes[0] = (Mesh){0, k, 0};
    for (unsigned shape = 1; shape < 4; shape++) {
        unsigned base = n, first = k, rows = shape == 1 ? 1 : 16, cols = 48;
        for (unsigned y = 0; y <= rows; y++)
            for (unsigned x = 0; x <= cols; x++) {
                float a = (float)x / cols * 2 * PI, b = (float)y / rows * PI;
                Vertex *p = &v[n++];
                if (shape == 1) {
                    p->p[0] = cosf(a);
                    p->p[1] = (float)y * 2 - 1;
                    p->p[2] = sinf(a);
                    p->n[0] = cosf(a);
                    p->n[2] = sinf(a);
                } else if (shape == 2) {
                    b *= 2;
                    float radius = 1 + .26f * cosf(b);
                    p->p[0] = radius * cosf(a);
                    p->p[1] = .26f * sinf(b);
                    p->p[2] = radius * sinf(a);
                    p->n[0] = cosf(b) * cosf(a);
                    p->n[1] = sinf(b);
                    p->n[2] = cosf(b) * sinf(a);
                } else {
                    p->p[0] = sinf(b) * cosf(a);
                    p->p[1] = cosf(b);
                    p->p[2] = sinf(b) * sinf(a);
                    memcpy(p->n, p->p, 12);
                }
                p->uv[0] = (float)x / cols;
                p->uv[1] = (float)y / rows;
            }
        for (unsigned y = 0; y < rows; y++)
            for (unsigned x = 0; x < cols; x++) {
                unsigned a = y * (cols + 1) + x, b = a + cols + 1;
                uint32_t tri[] = {a, b, a + 1, a + 1, b, b + 1};
                if (shape == 3) {
                    unsigned t = tri[1];
                    tri[1] = tri[2];
                    tri[2] = t;
                    t = tri[4];
                    tri[4] = tri[5];
                    tri[5] = t;
                }
                memcpy(ix + k, tri, sizeof(tri));
                k += 6;
            }
        s->meshes[shape] = (Mesh){first, k - first, (int32_t)base};
    }
    object(s, 0, 0, 0, -.45f, 0, 8, .45f, 8, 0, .68f, .75f, .76f, 0);
    object(s, 0, 0, 0, .12f, 0, 3.1f, .12f, 3.1f, 0, .83f, .79f, .65f, 0);
    object(s, 0, 0, 0, .4f, 0, 2.5f, .16f, 2.5f, 0, .9f, .85f, .71f, 0);
    object(s, 0, 0, 0, .68f, 0, 1.9f, .12f, 1.9f, 0, .83f, .79f, .65f, 0);
    object(s, 1, 1, 0, 1.35f, 0, .65f, .55f, .65f, 0, .22f, .58f, .58f, 0);
    object(s, 3, 1, 0, 2.3f, 0, .68f, .68f, .68f, 0, .97f, .62f, .22f, 0);
    object(s, 2, 1, 0, 2.3f, 0, 1.25f, 1.25f, 1.25f, 0, .24f, .8f, .74f, 1);
    for (unsigned i = 0; i < 8; i++) {
        float a = (i + .5f) * PI / 4, x = 5.6f * cosf(a), z = 5.6f * sinf(a);
        object(s, 0, 0, x, .18f, z, .8f, .18f, .8f, 0, .77f, .78f, .7f, 0);
        object(s, 1, 0, x, 1.8f, z, .45f, 1.45f, .45f, 0, .9f, .87f, .73f, 0);
        object(s, 0, 0, x, 3.38f, z, .7f, .14f, .7f, a, .84f, .81f, .67f, 0);
        object(s, 0, 1, x, 3.65f, z, .38f, .12f, .38f, a, .19f, .66f, .61f, 0);
    }
    for (unsigned i = 0; i < 4; i++) {
        float x = (i & 1) ? 6.4f : -6.4f, z = (i & 2) ? 6.4f : -6.4f;
        object(s, 0, 0, x, .4f, z, .65f, .4f, .65f, 0, .7f, .72f, .64f, 0);
        object(s, 3, 1, x, 1.1f, z, .38f, .38f, .38f, 0, .94f, .6f, .24f, 0);
    }
    *out = v;
    *indices = ix;
    *nv = n;
    *ni = k;
    return 0;
}
