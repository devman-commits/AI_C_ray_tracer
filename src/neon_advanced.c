/* neon_advanced.c — Multi-vector loads, lane extraction, and
 * branchless conditional moves via vbslq_f32 (Listing 6.2).
 *
 * These helpers are file-local (static inline) so they never collide
 * with the exported kernel in neon_ray_sphere.c. A scalar fallback is
 * provided for non-NEON targets.
 */
#include "neon_math.h"
#include <math.h>

#ifdef __aarch64__

/* Load 12 consecutive floats (3 vec4s) in a single instruction.
 * Useful for loading a 4x3 matrix or 3 SoA float streams at once. */
static inline void __attribute__((unused)) load_mat4x3(
    const float *p, /* 12 floats, 16-byte aligned */
    float32x4_t *out0, float32x4_t *out1, float32x4_t *out2)
{
    /* vld1q_f32_x3 returns a float32x4x3_t struct of 3 registers. */
    float32x4x3_t m = vld1q_f32_x3(p);
    *out0 = m.val[0];
    *out1 = m.val[1];
    *out2 = m.val[2];
}

/* NOTE: hsum_f32x4() and select_f32x4() are exported from
 * neon_ray_sphere.c (per neon_math.h) and are intentionally NOT
 * redefined here to avoid a static/non-static conflict. This file
 * demonstrates the advanced multi-vector load above and the bit-level
 * abs below. */

/* Reinterpret bits: convert between float32x4_t and uint32x4_t
 * without changing the underlying bits. Useful for manipulating
 * sign bits directly (e.g. fast absolute value via bit-mask). */
static inline float32x4_t __attribute__((unused)) abs_f32x4(float32x4_t v) {
    uint32x4_t bits = vreinterpretq_u32_f32(v);
    uint32x4_t mask = vdupq_n_u32(0x7FFFFFFF); /* clear bit 31 */
    bits = vandq_u32(bits, mask);
    return vreinterpretq_f32_u32(bits);
}

#else /* scalar fallback */

static inline void __attribute__((unused)) load_mat4x3(const float *p,
                               neon_vec4 *out0, neon_vec4 *out1, neon_vec4 *out2) {
    for (int i = 0; i < 4; i++) { out0->v[i] = p[i]; out1->v[i] = p[4+i]; out2->v[i] = p[8+i]; }
}

/* hsum_f32x4 / select_f32x4 are exported from neon_ray_sphere.c. */

static inline neon_vec4 __attribute__((unused)) abs_f32x4(neon_vec4 v) {
    neon_vec4 r;
    for (int i = 0; i < 4; i++)
        r.v[i] = fabsf(v.v[i]);
    return r;
}

#endif
