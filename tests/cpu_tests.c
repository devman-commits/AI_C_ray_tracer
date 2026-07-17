/* cpu_tests.c — End-to-end CPU self-tests for the non-GPU layers.
 *
 * Runs on the host (aarch64/NEON or scalar fallback) and verifies:
 *   L1  arena bump allocator + scene SoA
 *   L2  pthread worker pool (fork-join) + barrier demo
 *   L3  ARM NEON ray/sphere intersection + helpers
 *   Ch09 CPU-side probe placement (SDF mirror)
 *
 * Build: gcc -O2 -std=c11 cpu_tests.c <layers> -Iinclude -lpthread -lm
 * Exit 0 = all pass.
 */
#include "arena.h"
#include "scene.h"
#include "threadpool.h"
#include "affinity.h"
#include "neon_math.h"
#include "pointer_math.h"
#include "radiance_cascades.h"
#include "barrier_demo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#ifdef __aarch64__
#include <arm_neon.h>
/* vgetq_lane_f32 requires a compile-time index; for a runtime index we
 * spill the vector to memory and index the array instead. */
static float lane(neon_vec4 v, int i) {
    float buf[4];
    vst1q_f32(buf, v);
    return buf[i];
}
#else
static float lane(neon_vec4 v, int i) { return v.v[i]; }
#endif

static neon_vec4 mk_vec(float a, float b, float c, float d) {
    neon_vec4 v;
#ifdef __aarch64__
    float32x4_t t = { a, b, c, d };
    v = t;
#else
    v.v[0] = a; v.v[1] = b; v.v[2] = c; v.v[3] = d;
#endif
    return v;
}

static int g_fail = 0;
#define CHECK(cond, msg) do {                                            \
    if (!(cond)) { fprintf(stderr, "  FAIL: %s\n", msg); g_fail++; }    \
    else { fprintf(stderr, "  ok:   %s\n", msg); }                      \
} while (0)

static void test_arena(void) {
    fprintf(stderr, "[arena]\n");
    Arena *a = arena_create(1 << 16);
    CHECK(a != NULL, "arena_create");
    uintptr_t base = (uintptr_t)a->base;
    CHECK((base & 63) == 0, "arena base 64-byte aligned");
    void *p1 = arena_alloc(a, 100, 64);
    void *p2 = arena_alloc(a, 100, 16);
    CHECK(p1 != NULL && p2 != NULL, "two allocations succeed");
    CHECK(((uintptr_t)p1 & 63) == 0, "p1 64-byte aligned");
    CHECK(((uintptr_t)p2 & 15) == 0, "p2 16-byte aligned");
    CHECK((uint8_t *)p2 >= (uint8_t *)p1 + 100, "bump ordering");
    arena_reset(a);
    void *p3 = arena_alloc(a, 10, 8);
    CHECK(p3 == p1, "arena_reset rewinds cursor");
    arena_destroy(a);
}

static void test_scene(void) {
    fprintf(stderr, "[scene SoA]\n");
    SceneSpheres *s = scene_create();
    CHECK(s != NULL, "scene_create");
    CHECK(((uintptr_t)s & 63) == 0, "scene 64-byte aligned");
    int ok1 = scene_push_sphere(s, 1, 2, 3, 0.5f, 0u);
    int ok2 = scene_push_sphere(s, 4, 5, 6, 0.7f, 1u);
    CHECK(ok1 && ok2, "push two spheres");
    CHECK(s->count == 2, "count == 2");
    CHECK(s->cx[1] == 4.0f && s->radius[0] == 0.5f, "SoA fields correct");
    CHECK(s->material_id[1] == 1u, "material id correct");
    scene_destroy(s);
}

/* ── L2 thread pool ── */
static int g_tp_done[64];
static void tp_item(WorkItem *item, void *ctx) {
    (void)ctx;
    g_tp_done[item->idx]++;
}
static void test_threadpool(void) {
    fprintf(stderr, "[threadpool]\n");
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    size_t nw = n > 0 ? (size_t)n : 4;
    ThreadPool *tp = tp_create(nw);
    CHECK(tp != NULL, "tp_create");
    memset(g_tp_done, 0, sizeof(g_tp_done));
    WorkItem items[64];
    for (size_t i = 0; i < 64; i++) { items[i].fn = tp_item; items[i].arg = NULL; items[i].idx = (uint32_t)i; }
    tp_dispatch_batch(tp, items, 64);
    int all_once = 1;
    for (int i = 0; i < 64; i++) if (g_tp_done[i] != 1) all_once = 0;
    CHECK(all_once, "all 64 items processed exactly once");
    tp_destroy(tp);
}

/* ── L2 barrier demo ── */
static void test_barrier(void) {
    fprintf(stderr, "[barrier_demo]\n");
    size_t n = 16;
    float *tx = calloc(n, sizeof(float));
    float *ty = calloc(n, sizeof(float));
    float *tz = calloc(n, sizeof(float));
    parallel_preprocess(tx, ty, tz, n, 0.7f, 4);
    int ok = 1;
    for (size_t i = 0; i < n; i++) {
        float ang = 0.7f + (float)i * 0.1f;
        if (fabsf(tx[i] - cosf(ang) * 2.0f) > 1e-3f) ok = 0;
        if (fabsf(ty[i] - 0.0f) > 1e-6f) ok = 0;
    }
    CHECK(ok, "fork-join transform computed correctly");
    free(tx); free(ty); free(tz);
}

/* ── L3 NEON ── */
static void test_neon(void) {
    fprintf(stderr, "[neon ray/sphere]\n");
    /* Ray from (0,0,-5) toward +z. Sphere0 is on-axis at the origin (hit
     * at t=4). Spheres 1..3 are far off the z-axis (miss -> INF). */
    float cx[4] __attribute__((aligned(16))) = { 0.0f, 100.0f, 0.0f, 100.0f };
    float cy[4] __attribute__((aligned(16))) = { 0.0f, 0.0f, 100.0f, 100.0f };
    float cz[4] __attribute__((aligned(16))) = { 0.0f, 0.0f, 0.0f, 100.0f };
    float r[4]  __attribute__((aligned(16))) = { 1.0f, 1.0f, 1.0f, 1.0f };
    neon_vec4 t = ray_sphere_intersect4(0.0f, 0.0f, -5.0f,   /* ray origin */
                                        0.0f, 0.0f, 1.0f,    /* ray dir (z+) */
                                        cx, cy, cz, r);
    CHECK(fabsf(lane(t, 0) - 4.0f) < 1e-3f, "sphere0 hit t=4.0");
    CHECK(isinf(lane(t, 1)) && isinf(lane(t, 2)) && isinf(lane(t, 3)),
           "spheres 1..3 missed (INF)");

    neon_vec4 a = mk_vec(1, 2, 3, 4);
    neon_vec4 b = mk_vec(10, 20, 30, 40);
    unsigned mask[4] = { 0xFFFFFFFFu, 0u, 0u, 0u };
    neon_vec4 s = select_f32x4(mask, a, b);
    CHECK(lane(s, 0) == 1.0f && lane(s, 1) == 20.0f &&
          lane(s, 2) == 30.0f && lane(s, 3) == 40.0f,
          "select_f32x4 picks lanes by mask");

    neon_vec4 h = mk_vec(1, 2, 3, 4);
    CHECK(fabsf(hsum_f32x4(h) - 10.0f) < 1e-5f, "hsum_f32x4 = 10");
}

/* ── pointer math ── */
static void test_pointer_math(void) {
    fprintf(stderr, "[pointer_math]\n");
    float x[4] = {1,2,3,4}, y[4] = {1,1,1,1}, z[4] = {0,0,0,0}, w[4] = {0,0,0,0};
    float out[4];
    sum_soa_streams(x, y, z, w, out, 4);
    int ok = 1;
    for (int i = 0; i < 4; i++) if (out[i] != (float)(i+1)+1.0f) ok = 0;
    CHECK(ok, "sum_soa_streams = x+y+z+w");
}

/* ── Ch.09 probe placement ── */
/* rc_map_scene is defined in probe_placement.c (non-static) and mirrors
 * the GLSL SDF; declared here to validate post-reprojection positions. */
float rc_map_scene(float x, float y, float z);

static void test_probes(void) {
    fprintf(stderr, "[probe placement]\n");
    ProbeMeta *m = rc_probe_meta_create();
    CHECK(m != NULL, "rc_probe_meta_create");
    uint32_t valid = rc_place_probes(m);
    CHECK(valid > 0 && valid <= RC_PROBE_COUNT, "placed valid probes");
    /* The probe grid sits inside the (inverted) Cornell box. Probes whose
     * candidate position fell inside geometry are recovered by the SDF
     * re-projection defense (11.5) rather than discarded, so every probe
     * should end up valid AND in empty space (positive SDF). */
    uint32_t recovered = 0;
    for (uint32_t i = 0; i < RC_PROBE_COUNT; i++) {
        if (m->valid[i] > 0.5f) {
            float d = rc_map_scene(m->pos_x[i], m->pos_y[i], m->pos_z[i]);
            if (d > 0.0f) recovered++;
        }
    }
    CHECK(recovered == valid, "every valid probe reprojected into empty space (SDF>0)");
    CHECK(valid == RC_PROBE_COUNT, "all probes recovered (none unrecoverable)");
    rc_probe_meta_destroy(m);
}

int main(void) {
    fprintf(stderr, "=== Hybrid SDF Engine — CPU self-tests ===\n");
    test_arena();
    test_scene();
    test_threadpool();
    test_barrier();
    test_neon();
    test_pointer_math();
    test_probes();
    fprintf(stderr, "=== %s ===\n", g_fail == 0 ? "ALL PASS" : "FAILURES PRESENT");
    return g_fail == 0 ? 0 : 1;
}
