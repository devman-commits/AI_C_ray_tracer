/* neon_ray_sphere.c — 1 ray vs 4 spheres, NEON-vectorized (Listing 6.1).
 *
 * Compile (ARM): gcc -O3 -march=armv8-a+simd -ffast-math -c neon_ray_sphere.c
 * The function returns a float32x4_t of intersection t-values, with
 * +INF for spheres that were missed. A scalar fallback is compiled on
 * non-NEON targets so the engine remains portable.
 */
#include "neon_math.h"
#include <math.h>
#include <float.h>

#ifdef __aarch64__

neon_vec4 ray_sphere_intersect4(
    float ro_x, float ro_y, float ro_z,
    float rd_x, float rd_y, float rd_z,
    const float *sphere_cx, /* 4 floats, 16-byte aligned */
    const float *sphere_cy,
    const float *sphere_cz,
    const float *sphere_r)
{
    /* Broadcast the ray origin and direction to all 4 lanes. */
    float32x4_t rox = vdupq_n_f32(ro_x);
    float32x4_t roy = vdupq_n_f32(ro_y);
    float32x4_t roz = vdupq_n_f32(ro_z);
    float32x4_t rdx = vdupq_n_f32(rd_x);
    float32x4_t rdy = vdupq_n_f32(rd_y);
    float32x4_t rdz = vdupq_n_f32(rd_z);
    /* Load the 4 sphere centers and radii. vld1q_f32 takes a
     * const float* and returns a float32x4_t. */
    float32x4_t cx = vld1q_f32(sphere_cx);
    float32x4_t cy = vld1q_f32(sphere_cy);
    float32x4_t cz = vld1q_f32(sphere_cz);
    float32x4_t r = vld1q_f32(sphere_r);
    /* Compute the sphere-to-ray vector: s = sphere_center - ray_origin */
    float32x4_t sx = vsubq_f32(cx, rox);
    float32x4_t sy = vsubq_f32(cy, roy);
    float32x4_t sz = vsubq_f32(cz, roz);
    /* Project s onto the ray direction: t_ca = dot(s, rd).
     * Use vmlaq_f32 (fused multiply-accumulate) to compute the dot
     * product in 3 instructions (one per component). */
    float32x4_t t_ca = vmulq_f32(sx, rdx);
    t_ca = vmlaq_f32(t_ca, sy, rdy);
    t_ca = vmlaq_f32(t_ca, sz, rdz);
    /* Compute d2 = dot(s, s) - t_ca^2 (squared perpendicular distance
     * from ray to sphere center). */
    float32x4_t s_dot_s = vmulq_f32(sx, sx);
    s_dot_s = vmlaq_f32(s_dot_s, sy, sy);
    s_dot_s = vmlaq_f32(s_dot_s, sz, sz);
    float32x4_t d2 = vsubq_f32(s_dot_s, vmulq_f32(t_ca, t_ca));
    /* r^2 - d2: if negative, the ray misses the sphere. */
    float32x4_t r2 = vmulq_f32(r, r);
    float32x4_t inside = vsubq_f32(r2, d2);
    /* Generate a lane mask: 0xFFFFFFFF if hit, 0 if miss.
     * vcgeq_f32(a, b) returns a uint32x4_t with all-1s where a>=b. */
    uint32x4_t hit_mask = vcgeq_f32(inside, vdupq_n_f32(0.0f));
    /* Compute the half-chord distance: t_hc = sqrt(r^2 - d2).
     * vrsqrteq_f32 gives a 7-bit approximation of 1/sqrt(x).
     * One Newton-Raphson iteration refines to 22 bits.
     * Then multiply by x to get sqrt(x). */
    float32x4_t approx = vrsqrteq_f32(inside);
    /* Newton-Raphson: x_{n+1} = x_n * (3 - 2 * x_n * x_n * input) / 2 */
    float32x4_t three_half = vdupq_n_f32(1.5f);
    float32x4_t half = vdupq_n_f32(0.5f);
    float32x4_t x2 = vmulq_f32(approx, approx); /* x_n^2 */
    x2 = vmulq_f32(x2, inside); /* x_n^2 * input */
    /* x_{n+1} = x_n * (1.5 - 0.5 * x_n^2 * input) */
    approx = vmulq_f32(approx,
                       vsubq_f32(three_half, vmulq_f32(half, x2)));
    /* sqrt(inside) = inside * (1/sqrt(inside)) = inside * approx */
    float32x4_t t_hc = vmulq_f32(inside, approx);
    /* Intersection t-values: t0 = t_ca - t_hc, t1 = t_ca + t_hc.
     * If t0 < 0, use t1 (ray origin is inside the sphere). */
    float32x4_t t0 = vsubq_f32(t_ca, t_hc);
    float32x4_t t1 = vaddq_f32(t_ca, t_hc);
    /* Use t0 if t0 > 0, else t1. vbslq_f32 (bitwise select) picks
     * lanes: if mask bit is 1, take first arg; else second arg. */
    uint32x4_t t0_positive = vcgtq_f32(t0, vdupq_n_f32(0.0f));
    float32x4_t t_hit = vbslq_f32(t0_positive, t0, t1);
    /* If the ray missed (hit_mask == 0), set t_hit to +INF.
     * vbslq_f32 with hit_mask: take t_hit if hit_mask is 1, else INF. */
    float32x4_t miss = vdupq_n_f32(INFINITY);
    float32x4_t result = vbslq_f32(hit_mask, t_hit, miss);
    return result;
}

float hsum_f32x4(neon_vec4 v) {
    float32x2_t lo = vget_low_f32(v);
    float32x2_t hi = vget_high_f32(v);
    float32x2_t pair = vpadd_f32(lo, hi); /* [a+b, c+d] */
    return vget_lane_f32(pair, 0) + vget_lane_f32(pair, 1);
}

neon_vec4 select_f32x4(unsigned mask[4], neon_vec4 a, neon_vec4 b) {
    /* Build a per-lane 32-bit mask from the caller's unsigned array and
     * select lanes with a single BSL instruction. */
    uint32x4_t m = { mask[0], mask[1], mask[2], mask[3] };
    return vbslq_f32(m, a, b);
}

#else /* scalar fallback */

neon_vec4 ray_sphere_intersect4(
    float ro_x, float ro_y, float ro_z,
    float rd_x, float rd_y, float rd_z,
    const float *sphere_cx,
    const float *sphere_cy,
    const float *sphere_cz,
    const float *sphere_r)
{
    neon_vec4 result;
    for (int i = 0; i < 4; i++) {
        float sx = sphere_cx[i] - ro_x;
        float sy = sphere_cy[i] - ro_y;
        float sz = sphere_cz[i] - ro_z;
        float t_ca = sx * rd_x + sy * rd_y + sz * rd_z;
        float s_dot_s = sx * sx + sy * sy + sz * sz;
        float d2 = s_dot_s - t_ca * t_ca;
        float r = sphere_r[i];
        float inside = r * r - d2;
        if (inside < 0.0f) {
            result.v[i] = INFINITY;
            continue;
        }
        float t_hc = sqrtf(inside);
        float t0 = t_ca - t_hc;
        float t1 = t_ca + t_hc;
        result.v[i] = (t0 > 0.0f) ? t0 : t1;
    }
    return result;
}

float hsum_f32x4(neon_vec4 v) {
    return v.v[0] + v.v[1] + v.v[2] + v.v[3];
}

neon_vec4 select_f32x4(unsigned mask[4], neon_vec4 a, neon_vec4 b) {
    neon_vec4 r;
    for (int i = 0; i < 4; i++)
        r.v[i] = (mask[i] & 0x80000000u) ? a.v[i] : b.v[i];
    return r;
}

#endif
