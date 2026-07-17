#ifndef NEON_MATH_H
#define NEON_MATH_H
/* neon_math.h — ARM NEON SIMD primitives for SoA ray math (Chapter 06).
 *
 * L3 – SIMD Math layer (Chapter 02). Reads/writes aligned 16-byte float
 * tuples. On AArch64 the functions compile to vld1q/vmlaq/vrsqrteq etc.
 * On non-NEON targets a scalar fallback is compiled so the engine remains
 * portable and the CPU self-tests still run.
 */
#include <stddef.h>

#ifdef __aarch64__
#include <arm_neon.h>
typedef float32x4_t neon_vec4;
#else
/* Scalar fallback shim: a 4-float struct + helpers that mirror the NEON
 * intrinsics used by the kernel. Keeps the same function signatures. */
typedef struct { float v[4]; } neon_vec4;
#endif

/* One ray vs 4 spheres. All pointer args must be 16-byte aligned.
 * SoA layout: sphere_cx[0..3] are the X coords of 4 spheres, etc.
 * Returns a vec4 of intersection t-values, with +INF for misses. */
neon_vec4 ray_sphere_intersect4(
    float ro_x, float ro_y, float ro_z,
    float rd_x, float rd_y, float rd_z,
    const float *sphere_cx, /* 4 floats, 16-byte aligned */
    const float *sphere_cy,
    const float *sphere_cz,
    const float *sphere_r);

/* Horizontal sum of 4 lanes (NEON hsum idiom on ARM, scalar loop on
 * fallback). Bridges SIMD <-> scalar. */
float hsum_f32x4(neon_vec4 v);

/* Branchless conditional move: pick `a` where mask lane is set, else `b`.
 * mask lane is 0xFFFFFFFF for true, 0 for false. */
neon_vec4 select_f32x4(unsigned mask[4], neon_vec4 a, neon_vec4 b);

#endif /* NEON_MATH_H */
