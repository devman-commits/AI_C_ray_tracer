#ifndef POINTER_MATH_H
#define POINTER_MATH_H
/* pointer_math.h — Pointer arithmetic, restrict, and memcpy discipline
 * for SoA float streams (Chapter 04.2, Listing 4.2).
 *
 * The restrict qualifier promises the compiler that no other pointer in
 * scope aliases the same memory, enabling vectorization that would
 * otherwise be impossible. Omitting restrict on a hot loop typically
 * costs 3–4x (see 11.1).
 */
#include <stddef.h>

/* Sum a SoA stream of 4-tuples (x,y,z,w) using pointer arithmetic.
 * The `restrict` qualifier promises that out does not alias in,
 * enabling the compiler to vectorize the accumulation. */
void sum_soa_streams(const float *restrict in_x,
                     const float *restrict in_y,
                     const float *restrict in_z,
                     const float *restrict in_w,
                     float *restrict out,
                     size_t n);

#endif /* POINTER_MATH_H */
