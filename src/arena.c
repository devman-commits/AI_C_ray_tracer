/* arena.c — Bump allocator inside an aligned arena (Listing 4.3). */
#include "arena.h"
#include "portable_alloc.h" /* aligned_alloc shim for Android/bionic */

/* Create an arena of `size` bytes with 64-byte alignment.
 * Returns NULL on failure. The arena owns the memory; caller must
 * call arena_destroy() to free it. */
Arena *arena_create(size_t size) {
    /* aligned_alloc requires size to be a multiple of alignment. */
    size_t aligned_size = (size + 63) & ~(size_t)63;
    void *base = aligned_alloc(64, aligned_size);
    if (!base) return NULL;
    Arena *a = (Arena *)malloc(sizeof(Arena));
    if (!a) { free(base); return NULL; }
    a->base = (uint8_t *)base;
    a->cursor = a->base;
    a->end = a->base + aligned_size;
    a->total_size = aligned_size;
    return a;
}

/* Allocate `size` bytes with `align` alignment from the arena.
 * Bump pointer advancement; O(1); never frees individual blocks.
 * Caller is responsible for alignment being a power of two. */
void *arena_alloc(Arena *a, size_t size, size_t align) {
    /* Align the cursor up to the next multiple of `align`. */
    uintptr_t cur = (uintptr_t)a->cursor;
    uintptr_t aligned = (cur + align - 1) & ~(uintptr_t)(align - 1);
    /* Check for overflow. */
    if (aligned + size > (uintptr_t)a->end) {
        return NULL; /* Arena full — in production: log + abort */
    }
    void *p = (void *)aligned;
    a->cursor = (uint8_t *)(aligned + size);
    return p;
}

/* Reset the arena for reuse. Does not free the underlying memory;
 * just resets the bump pointer. Called once per frame. */
void arena_reset(Arena *a) {
    a->cursor = a->base;
}

/* Free the arena's underlying memory. */
void arena_destroy(Arena *a) {
    if (!a) return;
    free(a->base); /* aligned_alloc'd memory is freed with free() */
    free(a); /* The Arena struct itself was malloc'd */
}
