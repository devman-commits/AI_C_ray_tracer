#ifndef CONTEXT_H
#define CONTEXT_H
/* context.h — Headless EGL (pbuffer) OpenGL ES 3.2 context bootstrap.
 *
 * This REPLACES the old GLFW window-based context (Week 1) with a
 * headless EGL bootstrap so the engine runs without a window server
 * (Termux / Android / CI). The EGL entry points are resolved at runtime
 * via dlopen + dlsym (mirroring tests/egl_probe.c); the GL calls used by
 * the rest of the engine are linked normally against libGLESv3.
 *
 * The EGL handle types are declared here (not via <EGL/egl.h>) so the
 * file compiles even when the NDK EGL headers are absent — the ABI
 * matches the real driver (every handle is a 64-bit pointer).
 *
 * Blocking risk addressed: eglGetError is checked after every EGL call
 * and eglDestroyContext / eglDestroySurface / eglTerminate run on
 * teardown (the smoke test intentionally skipped cleanup).
 */
typedef void *EGLDisplay;
typedef void *EGLSurface;
typedef void *EGLContext;
typedef void *EGLConfig;
typedef void *EGLNativeDisplayType;

typedef struct {
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    EGLConfig  config;
    int width;
    int height;
    const char *title;
} GLContext;

/* Create a headless EGL + OpenGL ES 3.2 context on a 1x1 pbuffer.
 * Returns 0 on success, -1 on failure (a message is printed to stderr). */
int gl_context_create(GLContext *ctx, int width, int height, const char *title);

/* No-op for headless (there is no window to close). Returns 0 to keep
 * the frame loop running. Kept for API compatibility with main.c. */
int gl_context_frame_begin(GLContext *ctx);

/* No-op for headless (no double-buffer swap needed). */
void gl_context_frame_end(GLContext *ctx);

/* Release the context, surface, and display. */
void gl_context_destroy(GLContext *ctx);

#endif /* CONTEXT_H */
