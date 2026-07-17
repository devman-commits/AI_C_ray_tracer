/* compute_init.c — Compile, link, and dispatch a GLSL compute
 * shader under OpenGL ES 3.2 (or Desktop Core 4.3) (Listing 7.1).
 *
 * Compile: gcc -O3 -c compute_init.c
 * Link: -lGLESv2 -lglfw
 */
#include "compute_gl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Compile a single compute shader from source. Returns a linked
 * program object, or 0 on failure. The caller is responsible for
 * calling glDeleteProgram when done. */
GLuint compute_program_create(const char *src) {
    GLint ok = 0;
    char log[2048];
    /* Stage 1: Create the shader object. GL_COMPUTE_SHADER is the
     * shader type for compute in both ES 3.2 and Desktop Core 4.3. */
    GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    /* Check compile status. glGetShaderiv with GL_COMPILE_STATUS
     * returns GL_TRUE if compilation succeeded. Always check this;
     * a silently failed compile produces a 0-program that is then
     * used as if it were valid, generating confusing runtime errors. */
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "Compute shader compile failed:\n%s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    /* Stage 2: Create and link the program object. A program is a
     * collection of shaders that will be executed together. For
     * compute, you typically have only one shader per program. */
    GLuint prog = glCreateProgram();
    glAttachShader(prog, shader);
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        fprintf(stderr, "Program link failed:\n%s\n", log);
        glDeleteProgram(prog);
        glDeleteShader(shader);
        return 0;
    }
    /* The shader object can be detached and deleted after linking;
     * the program retains the linked code. */
    glDetachShader(prog, shader);
    glDeleteShader(shader);
    return prog;
}

/* Allocate and initialize a Shader Storage Buffer Object (SSBO).
 * Returns a buffer name (non-zero). The buffer is bound to the
 * specified binding index for the duration of the dispatch. */
GLuint ssbo_create(const void *data, size_t size, GLuint binding) {
    GLuint buf = 0;
    glGenBuffers(1, &buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buf);
    /* GL_DYNAMIC_DRAW: buffer contents will be modified repeatedly
     * and used many times per modification. For per-frame uploads,
     * this is the correct usage hint. GL_STATIC_DRAW is for buffers
     * that are uploaded once and never modified. */
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)size, data, GL_DYNAMIC_DRAW);
    return buf;
}

/* Update an existing SSBO with new data. Re-allocates if the new
 * size is larger than the original. */
void ssbo_update(GLuint buf, GLuint binding, const void *data, size_t size) {
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, buf);
    /* glBufferSubData: update a sub-range of the buffer. Faster than
     * glBufferData when the size has not changed (no reallocation).
     * Synchronous: returns only after the data is in VRAM (or after
     * the driver has copied it to a staging area). */
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, (GLsizeiptr)size, data);
}

/* Dispatch the compute shader with N global workgroups in X, M in Y,
 * 1 in Z. The local workgroup size is declared in the shader source
 * (layout(local_size_x=16, local_size_y=16) in;). Total invocations
 * = (N*16, M*16, 1) = (N*16*M*16) shader threads. */
void compute_dispatch(GLuint prog, GLuint ng_x, GLuint ng_y) {
    glUseProgram(prog);
    /* glDispatchCompute signature:
     * void glDispatchCompute(GLuint num_groups_x,
     * GLuint num_groups_y,
     * GLuint num_groups_z);
     * Each num_groups_* must be <= GL_MAX_COMPUTE_WORK_GROUP_COUNT
     * (typically 65535 on desktop, 65535 on ES 3.2). */
    glDispatchCompute(ng_x, ng_y, 1);
    /* Memory barrier: ensures that all writes made by the compute
     * shader are visible to subsequent operations of the specified
     * kinds. THIS IS MANDATORY — omitting it produces undefined
     * behavior (typically: stale reads in the next pass).
     *
     * GL_SHADER_STORAGE_BARRIER_BIT: SSBO writes are visible to
     * subsequent shader reads.
     * GL_SHADER_IMAGE_ACCESS_BARRIER_BIT: imageStore writes are
     * visible to subsequent imageLoad / texture fetches.
     * GL_TEXTURE_FETCH_BARRIER_BIT: texture writes are visible to
     * subsequent texture() calls.
     * GL_FRAMEBUFFER_BARRIER_BIT: framebuffer writes are visible.
     *
     * Use the MINIMUM set of bits required. GL_ALL_BARRIER_BITS is
     * valid but slower — it forces a full pipeline flush. */
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT |
                    GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
                    GL_TEXTURE_FETCH_BARRIER_BIT);
}
