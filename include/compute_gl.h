#ifndef COMPUTE_GL_H
#define COMPUTE_GL_H
/* compute_gl.h — Compute shader compilation, SSBO management, and
 * dispatch (Chapter 07, Listing 7.1).
 *
 * L5 – Compute Dispatch layer (Chapter 02). CPU→GPU via glBufferSubData
 * on persistent-mapped buffers. Every dispatch is followed by the
 * MINIMUM required glMemoryBarrier bits (never GL_ALL_BARRIER_BITS).
 */
#include <GLES3/gl32.h>
#include <stddef.h>

/* Compile a single compute shader from source. Returns a linked
 * program object, or 0 on failure. Caller must glDeleteProgram. */
GLuint compute_program_create(const char *src);

/* Allocate and initialize a Shader Storage Buffer Object (SSBO).
 * Returns a buffer name (non-zero). Bound to `binding` for the dispatch. */
GLuint ssbo_create(const void *data, size_t size, GLuint binding);

/* Update an existing SSBO with new data. Re-allocates if larger. */
void ssbo_update(GLuint buf, GLuint binding, const void *data, size_t size);

/* Dispatch the compute shader with N global workgroups in X, M in Y,
 * 1 in Z. Emits GL_SHADER_STORAGE / IMAGE / TEXTURE barriers. */
void compute_dispatch(GLuint prog, GLuint ng_x, GLuint ng_y);

#endif /* COMPUTE_GL_H */
