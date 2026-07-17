#ifndef SCENE_H
#define SCENE_H
/* scene.h — SoA primitive stream contract.
 *
 * Every primitive is a sphere; CSG blend happens in the shader.
 * Layout: parallel float streams (not struct-of-structs), 64-byte aligned,
 * length SCENE_MAX_PRIMS.
 *
 * Documented memory contract (L1 – Scene Graph, Chapter 02):
 *   - SoA float streams, 64-byte aligned, in the per-frame arena.
 *   - No Array-of-Structs on the hot path; NEON vld1q_f32 must load 4
 *     consecutive X coordinates in a single instruction.
 *   - Every byte is reachable from this documented struct (Iron Rule).
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdalign.h>
#include "portable_alloc.h" /* aligned_alloc shim for Android/bionic */

#define SCENE_MAX_PRIMS 256
#define SCENE_ALIGN 64 /* cache line on AArch64 and x86_64 */

typedef struct {
    float cx[SCENE_MAX_PRIMS];        /* X coordinate of sphere center */
    float cy[SCENE_MAX_PRIMS];        /* Y coordinate */
    float cz[SCENE_MAX_PRIMS];        /* Z coordinate */
    float radius[SCENE_MAX_PRIMS];    /* sphere radius */
    uint32_t material_id[SCENE_MAX_PRIMS]; /* index into material table */
    uint32_t count;                   /* number of active primitives */
} SceneSpheres;

/* Aligned allocation helper. C11 aligned_alloc requires size to be a
 * multiple of alignment; we round up to that boundary. */
static inline void *scene_aligned_alloc(size_t align, size_t size) {
    size_t rounded = (size + align - 1) & ~(align - 1);
    void *p = aligned_alloc(align, rounded);
    if (!p) {
        /* In production: log + abort. Never return null silently. */
        abort();
    }
    return p;
}

/* Allocate a zeroed SceneSpheres in 64-byte aligned memory. */
static inline SceneSpheres *scene_create(void) {
    SceneSpheres *s = (SceneSpheres *)scene_aligned_alloc(
        SCENE_ALIGN, sizeof(SceneSpheres));
    if (!s) return NULL;
    /* memset the whole struct (including padding) so the GPU-side SSBO
     * upload never sends uninitialized bytes (see 11.1). */
    memset(s, 0, sizeof(*s));
    return s;
}

static inline void scene_destroy(SceneSpheres *s) {
    free(s); /* aligned_alloc'd memory is freed with free() */
}

/* Pointer arithmetic over the SoA stream: returns a pointer to the
 * i-th primitive's X coordinate. Use restrict to promise no aliasing. */
static inline float *scene_sphere_x(SceneSpheres *restrict s, size_t i) {
    /* Pointer arithmetic in units of float (4 bytes). Equivalent to
     * (char*)s + offsetof(SceneSpheres, cx) + i*sizeof(float), but
     * the compiler emits better code with array indexing. */
    return &s->cx[i];
}

/* Push one sphere primitive into the SoA stream. Returns 1 on success,
 * 0 if the stream is full. */
static inline int scene_push_sphere(SceneSpheres *restrict s,
                                    float x, float y, float z,
                                    float r, uint32_t material_id) {
    if (s->count >= SCENE_MAX_PRIMS) return 0;
    size_t i = s->count++;
    s->cx[i] = x; s->cy[i] = y; s->cz[i] = z;
    s->radius[i] = r; s->material_id[i] = material_id;
    return 1;
}

#endif /* SCENE_H */
