/* pointer_math.c — Pointer arithmetic, restrict, and memcpy
 * discipline for SoA float streams (Listing 4.2). */
#include "pointer_math.h"
#include <string.h>
#include <stdatomic.h>
#include <stdint.h>

/* Sum a SoA stream of 4-tuples (x,y,z,w) using pointer arithmetic.
 * The `restrict` qualifier promises that out does not alias in,
 * enabling the compiler to vectorize the accumulation. */
void sum_soa_streams(const float *restrict in_x,
                     const float *restrict in_y,
                     const float *restrict in_z,
                     const float *restrict in_w,
                     float *restrict out,
                     size_t n) {
    /* Pointer-to-pointer iteration: advance all five pointers in lockstep.
     * This is faster than array indexing on most architectures because
     * the compiler can keep all pointers in registers without
     * recomputing base+i*sizeof(float) each iteration. */
    const float *end = in_x + n;
    while (in_x < end) {
        /* Note: out[0] = in_x[0] + in_y[0] + in_z[0] + in_w[0]
         * is what we want, but written as accumulation to allow
         * the compiler to emit NEON vaddq_f32 chains. */
        float sum = *in_x++;
        sum += *in_y++;
        sum += *in_z++;
        sum += *in_w++;
        *out++ = sum;
    }
}

/* Atomic flag for cross-thread signaling. Uses C11 stdatomic, not
 * volatile. Acquire/release ordering ensures the flag write is not
 * reordered with the data writes that precede it. */
static _Atomic int g_frame_ready = 0;
static float g_shared_buffer[1024];
void producer_thread(float *data, size_t n) {
    /* memcpy is the correct tool for bulk byte copies; struct assignment
     * compiles to the same memcpy but obscures intent. Always memcpy. */
    memcpy(g_shared_buffer, data, n * sizeof(float));
    /* Release store: guarantees all writes above are visible to any
     * thread that observes the atomic flag with an acquire load. */
    atomic_store_explicit(&g_frame_ready, 1, memory_order_release);
}
void consumer_thread(float *out, size_t n) {
    /* Spin-wait on the flag. Acquire load pairs with the release store. */
    while (!atomic_load_explicit(&g_frame_ready, memory_order_acquire)) {
        /* In production: use _mm_pause() / __builtin_arm_yield() to
         * hint the CPU that this is a spin-wait, reducing power. */
    }
    /* Now safe to read g_shared_buffer; the release-acquire pair
     * establishes a happens-before relationship. */
    memcpy(out, g_shared_buffer, n * sizeof(float));
    /* Reset the flag for the next frame. */
    atomic_store_explicit(&g_frame_ready, 0, memory_order_release);
}
