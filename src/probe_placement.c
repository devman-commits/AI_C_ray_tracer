/* probe_placement.c — CPU-side probe placement + SDF re-projection
 * defense (Chapter 09.1 / 11.5).
 *
 * Mirrors the shader's map_scene() exactly so probe validity matches
 * what the GPU cascade passes will see. Probes whose candidate position
 * is SDF-negative (inside geometry) are marched outward along the SDF
 * gradient until positive, then flagged valid; unrecoverable probes
 * are flagged invalid so the merge pass skips them (light-leak defense).
 */
#include "radiance_cascades.h"
#include "portable_alloc.h" /* aligned_alloc shim for Android/bionic */
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ── SDF primitives — must match the GLSL cascade shaders ── */
static inline float sd_sphere(float px, float py, float pz,
                              float cx, float cy, float cz, float r) {
    float dx = px - cx, dy = py - cy, dz = pz - cz;
    return sqrtf(dx*dx + dy*dy + dz*dz) - r;
}

static inline float sd_box(float px, float py, float pz,
                           float cx, float cy, float cz,
                           float hx, float hy, float hz) {
    float qx = fabsf(px - cx) - hx;
    float qy = fabsf(py - cy) - hy;
    float qz = fabsf(pz - cz) - hz;
    float ax = fmaxf(qx, 0.0f), ay = fmaxf(qy, 0.0f), az = fmaxf(qz, 0.0f);
    float outside = sqrtf(ax*ax + ay*ay + az*az);
    float inside = fminf(fmaxf(qx, fmaxf(qy, qz)), 0.0f);
    return outside + inside;
}

/* Capped cone SDF — exact translation of the GLSL sd_cone(). */
static inline float sd_cone(float px, float py, float pz,
                            float cx, float cy, float cz,
                            float h, float r1, float r2) {
    float dx = px - cx, dz = pz - cz;
    float qx = sqrtf(dx*dx + dz*dz);
    float qy = py - cy;
    float k1x = r2, k1y = h;
    float k2x = r2 - r1, k2y = 2.0f * h;
    float rsel = (qy < 0.0f) ? r1 : r2;
    float cax = qx - fminf(qx, rsel);
    float cay = fabsf(qy) - h;
    float dot_kq = (k1x - qx) * k2x + (k1y - qy) * k2y;
    float dot_kk = k2x * k2x + k2y * k2y;
    float t = fmaxf(0.0f, fminf(1.0f, dot_kq / dot_kk));
    float cbx = qx - k1x + k2x * t;
    float cby = qy - k1y + k2y * t;
    int s = (cbx < 0.0f && cay < 0.0f) ? -1 : 1;
    float da = cax*cax + cay*cay;
    float db = cbx*cbx + cby*cby;
    return (float)s * sqrtf(fminf(da, db));
}

/* Inverted Cornell Box: returns POSITIVE inside the room (empty space),
 * negative outside. Matches sd_cornell_walls() in the shaders. */
static inline float sd_cornell_walls(float px, float py, float pz) {
    float hx = 4.0f, hy = 2.5f, hz = 4.0f;
    float qx = fabsf(px) - hx;
    float qy = fabsf(py) - hy;
    float qz = fabsf(pz) - hz;
    float ax = fmaxf(qx, 0.0f), ay = fmaxf(qy, 0.0f), az = fmaxf(qz, 0.0f);
    float outside = sqrtf(ax*ax + ay*ay + az*az);
    float inside = fminf(fmaxf(qx, fmaxf(qy, qz)), 0.0f);
    return -(outside + inside);
}

static inline float smin(float a, float b, float k) {
    float h = fminf(1.0f, fmaxf(0.0f, 0.5f + 0.5f * (b - a) / k));
    return (b * (1.0f - h) + a * h) - k * h * (1.0f - h);
}

/* CPU mirror of the cascade map_scene (Listing 9.2 / 9.3). */
float rc_map_scene(float px, float py, float pz) {
    float walls = sd_cornell_walls(px, py, pz);
    float cube = sd_box(px, py, pz, -1.5f, -1.5f, 0.0f, 0.7f, 0.7f, 0.7f);
    float sphere = sd_sphere(px, py, pz, -1.5f, -1.5f, 0.0f, 0.85f);
    float blended = smin(cube, sphere, 0.15f);
    float cone = sd_cone(px, py, pz, 1.5f, -2.0f, 0.0f, 1.5f, 0.5f, 0.0f);
    float m = walls;
    m = fminf(m, blended);
    m = fminf(m, cone);
    return m;
}

/* SDF gradient via central differences — points away from the nearest
 * surface (into empty space), i.e. the probe's outward normal. */
void rc_calc_normal(float p[3], float n[3]) {
    const float e = 1e-3f;
    float dx = rc_map_scene(p[0] + e, p[1], p[2]) -
               rc_map_scene(p[0] - e, p[1], p[2]);
    float dy = rc_map_scene(p[0], p[1] + e, p[2]) -
               rc_map_scene(p[0], p[1] - e, p[2]);
    float dz = rc_map_scene(p[0], p[1], p[2] + e) -
               rc_map_scene(p[0], p[1], p[2] - e);
    float len = sqrtf(dx*dx + dy*dy + dz*dz);
    if (len < 1e-9f) { n[0] = 0.0f; n[1] = 1.0f; n[2] = 0.0f; return; }
    n[0] = dx / len; n[1] = dy / len; n[2] = dz / len;
}

ProbeMeta *rc_probe_meta_create(void) {
    ProbeMeta *m = (ProbeMeta *)aligned_alloc(64, sizeof(ProbeMeta));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m));
    return m;
}

void rc_probe_meta_destroy(ProbeMeta *m) { free(m); }

/* Populate probe grid positions/normals, applying SDF re-projection. */
uint32_t rc_place_probes(ProbeMeta *meta) {
    uint32_t valid_count = 0;
    for (int iz = 0; iz < RC_PROBE_GRID_Z; iz++) {
        for (int iy = 0; iy < RC_PROBE_GRID_Y; iy++) {
            for (int ix = 0; ix < RC_PROBE_GRID_X; ix++) {
                uint32_t pid = (uint32_t)(ix +
                               RC_PROBE_GRID_X * (iy + RC_PROBE_GRID_Y * iz));
                float px = (ix - RC_PROBE_GRID_X / 2 + 0.5f) * RC_PROBE_SPACING;
                float py = (iy - RC_PROBE_GRID_Y / 2 + 0.5f) * RC_PROBE_SPACING;
                float pz = (iz - RC_PROBE_GRID_Z / 2 + 0.5f) * RC_PROBE_SPACING;

                float d = rc_map_scene(px, py, pz);
                float valid = 1.0f;
                if (d <= 0.0f) {
                    /* Re-project outward along the gradient until the
                     * SDF is positive (small positive floor). */
                    float n[3];
                    int steps = 0;
                    while (d <= 0.01f && steps < 64) {
                        rc_calc_normal((float[3]){px, py, pz}, n);
                        px += n[0] * 0.02f;
                        py += n[1] * 0.02f;
                        pz += n[2] * 0.02f;
                        d = rc_map_scene(px, py, pz);
                        steps++;
                    }
                    if (d <= 0.01f) valid = 0.0f; /* unrecoverable */
                }
                meta->pos_x[pid] = px;
                meta->pos_y[pid] = py;
                meta->pos_z[pid] = pz;
                float n[3];
                rc_calc_normal((float[3]){px, py, pz}, n);
                meta->nrm_x[pid] = n[0];
                meta->nrm_y[pid] = n[1];
                meta->nrm_z[pid] = n[2];
                meta->valid[pid] = valid;
                if (valid > 0.5f) valid_count++;
            }
        }
    }
    return valid_count;
}
