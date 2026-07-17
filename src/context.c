/* context.c — Headless EGL (pbuffer) OpenGL ES 3.2 context bootstrap.
 *
 * REPLACES the old GLFW window-based context (Week 1). The EGL entry
 * points are resolved at runtime via dlopen + dlsym (mirroring
 * tests/egl_probe.c, the validated reachability probe), so no GLFW or
 * GL dev headers are needed at build time. The GL calls made by the
 * rest of the engine (rc_dispatch.c, main.c, video_capture.c,
 * compute_init.c) are linked normally against libGLESv3.
 *
 * The context is created on a 1x1 pbuffer: the engine renders into its
 * own FBO (out_tex) via imageStore, never the default framebuffer, so
 * the pbuffer size is irrelevant. eglGetError() is checked after every
 * EGL call; eglDestroyContext / eglDestroySurface / eglTerminate run on
 * teardown (the smoke test intentionally skipped that).
 *
 * Compile: cc -c context.c
 * Link:    -ldl   (the engine links -lEGL -lGLESv3 for the GL calls)
 */
#include "context.h"
#include <GLES3/gl32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <glob.h>

/* ---- self-declared EGL ABI (matches the real driver on aarch64) ---- */
typedef int          EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;

#define EGL_DEFAULT_DISPLAY  ((EGLNativeDisplayType)0)
#define EGL_NO_DISPLAY       ((EGLDisplay)0)
#define EGL_NO_CONTEXT       ((EGLContext)0)
#define EGL_NO_SURFACE       ((EGLSurface)0)
#define EGL_TRUE   1
#define EGL_FALSE  0

#define EGL_NONE           0x3038
#define EGL_SURFACE_TYPE   0x3033
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_PBUFFER_BIT     0x0001
#define EGL_OPENGL_ES_API   0x30A0
#define EGL_OPENGL_ES3_BIT  0x00000040
#define EGL_CONTEXT_CLIENT_VERSION 0x3098   /* == EGL_CONTEXT_MAJOR_VERSION (EGL 1.5) */
#define EGL_CONTEXT_MINOR_VERSION  0x30FB  /* EGL 1.5 only */
#define EGL_WIDTH  0x3057
#define EGL_HEIGHT 0x3056
#define EGL_RED_SIZE   0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE  0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_DEPTH_SIZE 0x3025

/* GL enums used for the version/renderer string printout. The offline
 * stub header only declares GL_VERSION, so define RENDERER locally. */
#define GL_RENDERER 0x1F01
#define GL_VENDOR   0x1F00

/* ---- EGL function-pointer typedefs ---- */
typedef EGLDisplay  (*PFN_eglGetDisplay)(EGLNativeDisplayType);
typedef EGLBoolean  (*PFN_eglInitialize)(EGLDisplay, EGLint *, EGLint *);
typedef EGLBoolean  (*PFN_eglChooseConfig)(EGLDisplay, const EGLint *,
                                           EGLConfig *, EGLint, EGLint *);
typedef EGLSurface  (*PFN_eglCreatePbufferSurface)(EGLDisplay, EGLConfig,
                                                   const EGLint *);
typedef EGLContext  (*PFN_eglCreateContext)(EGLDisplay, EGLConfig,
                                            EGLContext, const EGLint *);
typedef EGLBoolean  (*PFN_eglMakeCurrent)(EGLDisplay, EGLSurface,
                                          EGLSurface, EGLContext);
typedef EGLBoolean  (*PFN_eglBindAPI)(EGLenum);
typedef EGLint      (*PFN_eglGetError)(void);
typedef EGLBoolean  (*PFN_eglDestroyContext)(EGLDisplay, EGLContext);
typedef EGLBoolean  (*PFN_eglDestroySurface)(EGLDisplay, EGLSurface);
typedef EGLBoolean  (*PFN_eglTerminate)(EGLDisplay);

/* ---- resolved EGL entry points (file-scope, used by teardown) ---- */
static void *g_egl = NULL;
static PFN_eglGetDisplay           g_eglGetDisplay         = NULL;
static PFN_eglInitialize           g_eglInitialize         = NULL;
static PFN_eglChooseConfig         g_eglChooseConfig       = NULL;
static PFN_eglCreatePbufferSurface g_eglCreatePbufferSurface = NULL;
static PFN_eglCreateContext        g_eglCreateContext      = NULL;
static PFN_eglMakeCurrent          g_eglMakeCurrent        = NULL;
static PFN_eglBindAPI              g_eglBindAPI            = NULL;
static PFN_eglGetError             g_eglGetError           = NULL;
static PFN_eglDestroyContext       g_eglDestroyContext     = NULL;
static PFN_eglDestroySurface       g_eglDestroySurface     = NULL;
static PFN_eglTerminate            g_eglTerminate          = NULL;

static void *dlopen_egl(void) {
    const char *fixed[] = { "/system/lib64/libEGL.so" };
    for (size_t i = 0; i < sizeof(fixed)/sizeof(fixed[0]); i++) {
        void *h = dlopen(fixed[i], RTLD_NOW | RTLD_GLOBAL);
        if (h) { fprintf(stderr, "dlopen OK: %s\n", fixed[i]); return h; }
        fprintf(stderr, "dlopen MISSING: %s (%s)\n", fixed[i], dlerror());
    }
    glob_t g;
    const char *globs[] = {
        "/system/lib64/egl/libEGL_*.so",
        "/vendor/lib64/egl/libEGL_*.so",
        "/system/lib64/egl/libEGL.so",
    };
    for (size_t i = 0; i < sizeof(globs)/sizeof(globs[0]); i++) {
        if (glob(globs[i], 0, NULL, &g) == 0) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                void *h = dlopen(g.gl_pathv[j], RTLD_NOW | RTLD_GLOBAL);
                if (h) { fprintf(stderr, "dlopen OK: %s\n", g.gl_pathv[j]); globfree(&g); return h; }
            }
            globfree(&g);
        }
    }
    return NULL;
}

#define RESOLVE(NAME)                                                   \
    do {                                                                \
        dlerror();                                                      \
        void *sym = dlsym(g_egl, #NAME);                                \
        const char *e = dlerror();                                      \
        if (e || !sym) {                                                \
            fprintf(stderr, "  [MISSING] %s (%s)\n", #NAME,             \
                    e ? e : "null");                                    \
            g_##NAME = NULL;                                            \
        } else {                                                        \
            fprintf(stderr, "  [OK]      %s\n", #NAME);                 \
            g_##NAME = (PFN_##NAME)sym;                                 \
        }                                                               \
    } while (0)

static int resolve_egl(void) {
    RESOLVE(eglGetDisplay);
    RESOLVE(eglInitialize);
    RESOLVE(eglChooseConfig);
    RESOLVE(eglCreatePbufferSurface);
    RESOLVE(eglCreateContext);
    RESOLVE(eglMakeCurrent);
    RESOLVE(eglBindAPI);
    RESOLVE(eglGetError);
    RESOLVE(eglDestroyContext);
    RESOLVE(eglDestroySurface);
    RESOLVE(eglTerminate);
    return g_eglGetDisplay && g_eglInitialize && g_eglChooseConfig &&
           g_eglCreatePbufferSurface && g_eglCreateContext &&
           g_eglMakeCurrent && g_eglGetError && g_eglDestroyContext &&
           g_eglDestroySurface && g_eglTerminate;
}

int gl_context_create(GLContext *ctx, int width, int height, const char *title) {
    ctx->display = EGL_NO_DISPLAY;
    ctx->surface = EGL_NO_SURFACE;
    ctx->context = EGL_NO_CONTEXT;
    ctx->config  = NULL;
    ctx->width = width;
    ctx->height = height;
    ctx->title = title;

    fprintf(stderr, "[context] loading libEGL via dlopen\n");
    g_egl = dlopen_egl();
    if (!g_egl) {
        fprintf(stderr, "gl_context_create: cannot dlopen any libEGL\n");
        return -1;
    }
    fprintf(stderr, "[context] resolving EGL entry points\n");
    if (!resolve_egl()) {
        fprintf(stderr, "gl_context_create: EGL symbol resolution failed\n");
        return -1;
    }

    ctx->display = g_eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (ctx->display == EGL_NO_DISPLAY) {
        fprintf(stderr, "gl_context_create: eglGetDisplay -> EGL_NO_DISPLAY "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
        return -1;
    }

    EGLint maj = 0, min = 0;
    if (!g_eglInitialize(ctx->display, &maj, &min)) {
        fprintf(stderr, "gl_context_create: eglInitialize failed "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
        return -1;
    }
    fprintf(stderr, "[context] EGL %d.%d initialized\n", (int)maj, (int)min);

    EGLint attr[] = {
        EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint num = 0;
    if (!g_eglChooseConfig(ctx->display, attr, &cfg, 1, &num) || num < 1) {
        fprintf(stderr, "gl_context_create: eglChooseConfig found no ES3 "
                        "pbuffer config (eglGetError=0x%X)\n",
                (unsigned)g_eglGetError());
        return -1;
    }
    ctx->config = cfg;

    /* 1x1 pbuffer: the engine renders into its own FBO, not here. */
    EGLint pb[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    ctx->surface = g_eglCreatePbufferSurface(ctx->display, cfg, pb);
    if (ctx->surface == EGL_NO_SURFACE) {
        fprintf(stderr, "gl_context_create: eglCreatePbufferSurface failed "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
        return -1;
    }

    if (g_eglBindAPI && !g_eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "[context] WARN eglBindAPI(EGL_OPENGL_ES_API) failed "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
    }

    /* Request OpenGL ES 3.2 (shaders are #version 320 es). On EGL 1.5 we
     * pin the minor version; on EGL < 1.5 that attribute is invalid, so
     * fall back to "major 3 only". */
    EGLint ctxattr_full[] = { EGL_CONTEXT_CLIENT_VERSION, 3,
                               EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
    EGLint ctxattr_maj[]  = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    ctx->context = g_eglCreateContext(ctx->display, cfg, EGL_NO_CONTEXT,
                                      ctxattr_full);
    if (ctx->context == EGL_NO_CONTEXT && (maj < 1 || (maj == 1 && min < 5))) {
        ctx->context = g_eglCreateContext(ctx->display, cfg, EGL_NO_CONTEXT,
                                          ctxattr_maj);
    }
    if (ctx->context == EGL_NO_CONTEXT) {
        fprintf(stderr, "gl_context_create: eglCreateContext(ES 3.2) failed "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
        return -1;
    }

    if (!g_eglMakeCurrent(ctx->display, ctx->surface, ctx->surface,
                          ctx->context)) {
        fprintf(stderr, "gl_context_create: eglMakeCurrent failed "
                        "(eglGetError=0x%X)\n", (unsigned)g_eglGetError());
        return -1;
    }

    const char *ver = (const char *)glGetString(GL_VERSION);
    fprintf(stderr, "GL VERSION: %s\n", ver ? ver : "(null)");
    const char *ren = (const char *)glGetString(GL_RENDERER);
    fprintf(stderr, "GL RENDERER: %s\n", ren ? ren : "(null)");
    return 0;
}

int gl_context_frame_begin(GLContext *ctx) {
    (void)ctx;
    return 0; /* headless: nothing to poll, never requests close */
}

void gl_context_frame_end(GLContext *ctx) {
    (void)ctx; /* headless: no swap buffers */
}

void gl_context_destroy(GLContext *ctx) {
    if (!ctx) return;
    if (g_egl) {
        if (ctx->context != EGL_NO_CONTEXT && g_eglDestroyContext)
            g_eglDestroyContext(ctx->display, ctx->context);
        if (ctx->surface != EGL_NO_SURFACE && g_eglDestroySurface)
            g_eglDestroySurface(ctx->display, ctx->surface);
        if (ctx->display != EGL_NO_DISPLAY && g_eglTerminate)
            g_eglTerminate(ctx->display);
    }
    ctx->display = EGL_NO_DISPLAY;
    ctx->surface = EGL_NO_SURFACE;
    ctx->context = EGL_NO_CONTEXT;
    if (g_egl) { dlclose(g_egl); g_egl = NULL; }
}
