#ifndef PORTABLE_ALLOC_H
#define PORTABLE_ALLOC_H
/* portable_alloc.h — Guarantee aligned_alloc() is available.
 *
 * On desktop glibc, <stdlib.h> declares aligned_alloc() under C11.
 * On Android's bionic libc the symbol exists in the library but is NOT
 * declared from <stdlib.h> under -std=c11. Provide a portable shim
 * backed by posix_memalign() so the engine builds on both targets.
 */
#include <stdlib.h>
#include <stddef.h>

#if defined(__ANDROID__) || defined(__BIONIC__)
static inline void *aligned_alloc(size_t alignment, size_t size) {
    void *p = NULL;
    return (posix_memalign(&p, alignment, size) == 0) ? p : NULL;
}
#endif

#endif /* PORTABLE_ALLOC_H */
