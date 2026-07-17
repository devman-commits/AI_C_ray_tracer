#ifndef ARENA_H
#define ARENA_H
/* arena.h — Aligned arena with a bump allocator (Chapter 04.3).
 *
 * Memory contract (L1 per-frame arena, Chapter 02): a single one-shot
 * aligned_alloc(64, ...) owns the whole per-frame scratch; per-frame
 * allocations are O(1) bumps of a cursor. realloc is never used on
 * aligned memory (it does not preserve alignment). The arena is freed
 * once at shutdown; per-frame allocations are reset by rewinding the
 * bump pointer.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *base;    /* Start of the arena (aligned_alloc'd) */
    uint8_t *cursor;  /* Bump pointer — next free byte */
    uint8_t *end;     /* One past the last valid byte */
    size_t total_size; /* Total bytes allocated */
} Arena;

/* Create an arena of `size` bytes with 64-byte alignment.
 * Returns NULL on failure. The arena owns the memory; caller must
 * call arena_destroy() to free it. */
Arena *arena_create(size_t size);

/* Allocate `size` bytes with `align` alignment from the arena.
 * Bump pointer advancement; O(1); never frees individual blocks.
 * Caller is responsible for alignment being a power of two.
 * Returns NULL if the arena is full. */
void *arena_alloc(Arena *a, size_t size, size_t align);

/* Reset the arena for reuse. Does not free the underlying memory;
 * just resets the bump pointer. Called once per frame. */
void arena_reset(Arena *a);

/* Free the arena's underlying memory. */
void arena_destroy(Arena *a);

#endif /* ARENA_H */
