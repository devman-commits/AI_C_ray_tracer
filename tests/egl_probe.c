/* tests/egl_probe.c
 *
 * Standalone reachability probe for the Android EGL / OpenGL ES 3 driver.
 *
 * We deliberately do NOT link against -lEGL / -lGLESv2 at build time.
 * Instead we dlopen() the system driver libraries, resolve every entry
 * point with dlsym()/eglGetProcAddress(), then:
 *
 *   (a) perform a *headless* EGL bootstrap to prove a compute-capable
 *       OpenGL ES 3.1+ context can be made current:
 *         eglGetDisplay -> eglInitialize -> eglChooseConfig
 *         (EGL_PBUFFER_BIT, ES 3.1+) -> eglCreatePbufferSurface (1x1)
 *         -> eglCreateContext (request GLES 3.1+) -> eglMakeCurrent
 *         -> glGetString(GL_VERSION / GL_RENDERER).
 *
 *   (b) using that LIVE context, compile + link a minimal compute
 *       shader that writes buf[i] = float(i) * 2.0 into a 16-float SSBO,
 *       dispatch(1,1,1), glMemoryBarrier(SHADER_STORAGE), map the SSBO
 *       back and confirm the values match.
 *
 * No rendering. Every GL/EGL failure path prints an error code (decoded)
 * instead of failing silently, and the shader compile/link logs are
 * printed even on success (truncated to 200 chars) to surface warnings.
 *
 * Build:  make egl-probe
 * Run:    ./build/egl_probe
 *
 * Compile standalone (offline, no GL headers required):
 *   cc -O2 -std=c11 -Wall -Wextra -c tests/egl_probe.c -o build/egl_probe_check.o
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <glob.h>

/* ================================================================== *
 * Minimal EGL / GLES type + constant declarations (self-contained).
 *
 * On aarch64 every EGL/GL handle is a 64-bit pointer, EGLint / GLint /
 * GLenum / GLuint are 32-bit, and GLintptr / GLsizeiptr are 64-bit
 * (long, LP64). These match the real driver ABI exactly, so we avoid
 * <EGL/egl.h> / <GLES3/gl32.h> and the probe builds header-less.
 * ================================================================== */

/* ---- EGL types ---- */
typedef void        *EGLDisplay;
typedef void        *EGLConfig;
typedef void        *EGLSurface;
typedef void        *EGLContext;
typedef void        *EGLNativeDisplayType;
typedef int          EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;

/* ---- GLES types ---- */
typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int          GLint;
typedef int          GLsizei;
typedef char         GLchar;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef long         GLintptr;
typedef long         GLsizeiptr;

/* ---- EGL constants ---- */
#define EGL_DEFAULT_DISPLAY  ((EGLNativeDisplayType)0)
#define EGL_NO_DISPLAY       ((EGLDisplay)0)
#define EGL_NO_CONTEXT       ((EGLContext)0)
#define EGL_NO_SURFACE       ((EGLSurface)0)
#define EGL_TRUE   1
#define EGL_FALSE  0

#define EGL_SUCCESS              0x3000
#define EGL_NOT_INITIALIZED      0x3001
#define EGL_BAD_ACCESS           0x3002
#define EGL_BAD_ALLOC            0x3003
#define EGL_BAD_ATTRIBUTE        0x3004
#define EGL_BAD_CONFIG           0x3005
#define EGL_BAD_CONTEXT          0x3006
#define EGL_BAD_CURRENT_SURFACE  0x3007
#define EGL_BAD_DISPLAY          0x3008
#define EGL_BAD_MATCH            0x3009
#define EGL_BAD_NATIVE_PIXMAP    0x300A
#define EGL_BAD_NATIVE_WINDOW    0x300B
#define EGL_BAD_SURFACE          0x300D
#define EGL_CONTEXT_LOST         0x300E

#define EGL_NONE           0x3038
#define EGL_VENDOR         0x3053
#define EGL_VERSION        0x3054
#define EGL_ALPHA_SIZE     0x3021
#define EGL_BLUE_SIZE      0x3022
#define EGL_GREEN_SIZE     0x3023
#define EGL_RED_SIZE       0x3024
#define EGL_DEPTH_SIZE     0x3025
#define EGL_SURFACE_TYPE      0x3033
#define EGL_RENDERABLE_TYPE   0x3040
#define EGL_PBUFFER_BIT       0x0001
#define EGL_OPENGL_ES_API     0x30A0
#define EGL_OPENGL_ES3_BIT    0x00000040
#define EGL_CONTEXT_CLIENT_VERSION 0x3098   /* == EGL_CONTEXT_MAJOR_VERSION (EGL 1.5) */
#define EGL_CONTEXT_MINOR_VERSION  0x30FB   /* EGL 1.5 only */
#define EGL_WIDTH          0x3057
#define EGL_HEIGHT         0x3056

/* ---- GLES constants ---- */
#define GL_NO_ERROR                      0x0000
#define GL_INVALID_ENUM                  0x0500
#define GL_INVALID_VALUE                 0x0501
#define GL_INVALID_OPERATION             0x0502
#define GL_OUT_OF_MEMORY                 0x0505
#define GL_INVALID_FRAMEBUFFER_OPERATION 0x0506

#define GL_COMPUTE_SHADER                0x91B9
#define GL_COMPILE_STATUS                0x8B81
#define GL_LINK_STATUS                   0x8B82
#define GL_INFO_LOG_LENGTH               0x8B84

#define GL_SHADER_STORAGE_BUFFER         0x90D2
#define GL_DYNAMIC_COPY                  0x88EA
#define GL_MAP_READ_BIT                  0x0001
#define GL_SHADER_STORAGE_BARRIER_BIT    0x2000

/* ---- GL enums used to read back strings ---- */
#define GL_VENDOR    0x1F00
#define GL_RENDERER  0x1F01
#define GL_VERSION   0x1F02

/* ================================================================== *
 * Function-pointer typedefs
 * ================================================================== */

/* EGL */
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
typedef const char *(*PFN_eglQueryString)(EGLDisplay, EGLint);
typedef EGLint      (*PFN_eglGetError)(void);
typedef void *      (*PFN_eglGetProcAddress)(const char *);

/* GLES (compute path) */
typedef GLuint    (*PFN_glCreateShader)(GLenum);
typedef void      (*PFN_glShaderSource)(GLuint, GLsizei,
                                        const GLchar *const *, const GLint *);
typedef void      (*PFN_glCompileShader)(GLuint);
typedef void      (*PFN_glGetShaderiv)(GLuint, GLenum, GLint *);
typedef void      (*PFN_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void      (*PFN_glGetProgramiv)(GLuint, GLenum, GLint *);
typedef void      (*PFN_glGetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef GLuint    (*PFN_glCreateProgram)(void);
typedef void      (*PFN_glAttachShader)(GLuint, GLuint);
typedef void      (*PFN_glLinkProgram)(GLuint);
typedef void      (*PFN_glDeleteShader)(GLuint);
typedef void      (*PFN_glDeleteProgram)(GLuint);
typedef void      (*PFN_glGenBuffers)(GLsizei, GLuint *);
typedef void      (*PFN_glBindBuffer)(GLenum, GLuint);
typedef void      (*PFN_glBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
typedef void      (*PFN_glBindBufferBase)(GLenum, GLuint, GLuint);
typedef void      (*PFN_glUseProgram)(GLuint);
typedef void      (*PFN_glDispatchCompute)(GLuint, GLuint, GLuint);
typedef void      (*PFN_glMemoryBarrier)(GLbitfield);
typedef void *    (*PFN_glMapBufferRange)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
typedef GLboolean (*PFN_glUnmapBuffer)(GLenum);
typedef void      (*PFN_glDeleteBuffers)(GLsizei, const GLuint *);
typedef GLenum    (*PFN_glGetError)(void);
typedef const char *(*PFN_glGetString)(GLenum);

/* GLES query helpers (shared signature for shader/program iv + infolog) */
typedef void      (*PFN_getiv)(GLuint, GLenum, GLint *);
typedef void      (*PFN_getlog)(GLuint, GLsizei, GLsizei *, GLchar *);

/* ================================================================== *
 * File-scope driver handles + resolved entry points
 * ================================================================== */
static void *hEGL  = NULL;   /* libEGL.so handle   */
static void *hGLES = NULL;   /* libGLESv3.so handle */

static PFN_eglGetDisplay           pfn_eglGetDisplay         = NULL;
static PFN_eglInitialize           pfn_eglInitialize         = NULL;
static PFN_eglChooseConfig         pfn_eglChooseConfig       = NULL;
static PFN_eglCreatePbufferSurface pfn_eglCreatePbufferSurface = NULL;
static PFN_eglCreateContext        pfn_eglCreateContext      = NULL;
static PFN_eglMakeCurrent          pfn_eglMakeCurrent        = NULL;
static PFN_eglBindAPI              pfn_eglBindAPI            = NULL;
static PFN_eglQueryString          pfn_eglQueryString        = NULL;
static PFN_eglGetError             pfn_eglGetError           = NULL;
static PFN_eglGetProcAddress       pfn_eglGetProcAddress     = NULL;

static PFN_glCreateShader          gfn_glCreateShader        = NULL;
static PFN_glShaderSource          gfn_glShaderSource        = NULL;
static PFN_glCompileShader         gfn_glCompileShader       = NULL;
static PFN_glGetShaderiv           gfn_glGetShaderiv         = NULL;
static PFN_glGetShaderInfoLog      gfn_glGetShaderInfoLog    = NULL;
static PFN_glGetProgramiv          gfn_glGetProgramiv        = NULL;
static PFN_glGetProgramInfoLog     gfn_glGetProgramInfoLog   = NULL;
static PFN_glCreateProgram         gfn_glCreateProgram       = NULL;
static PFN_glAttachShader          gfn_glAttachShader        = NULL;
static PFN_glLinkProgram           gfn_glLinkProgram         = NULL;
static PFN_glDeleteShader          gfn_glDeleteShader        = NULL;
static PFN_glDeleteProgram         gfn_glDeleteProgram       = NULL;
static PFN_glGenBuffers            gfn_glGenBuffers          = NULL;
static PFN_glBindBuffer            gfn_glBindBuffer          = NULL;
static PFN_glBufferData            gfn_glBufferData          = NULL;
static PFN_glBindBufferBase        gfn_glBindBufferBase      = NULL;
static PFN_glUseProgram            gfn_glUseProgram          = NULL;
static PFN_glDispatchCompute       gfn_glDispatchCompute     = NULL;
static PFN_glMemoryBarrier         gfn_glMemoryBarrier       = NULL;
static PFN_glMapBufferRange        gfn_glMapBufferRange      = NULL;
static PFN_glUnmapBuffer           gfn_glUnmapBuffer         = NULL;
static PFN_glDeleteBuffers         gfn_glDeleteBuffers       = NULL;
static PFN_glGetError              gfn_glGetError            = NULL;

/* ================================================================== *
 * dlopen helpers with graceful fallback over the usual Android paths.
 * ================================================================== */
static void *dlopen_first_of(const char *const *paths, size_t n) {
    for (size_t i = 0; i < n; i++) {
        void *h = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
        if (h) { printf("  dlopen OK : %s\n", paths[i]); return h; }
        printf("  dlopen MISSING: %s  (%s)\n", paths[i], dlerror());
    }
    return NULL;
}

static void *dlopen_egl(void) {
    const char *fixed[] = { "/system/lib64/libEGL.so" };
    void *h = dlopen_first_of(fixed, 1);
    if (h) return h;
    glob_t g;
    const char *globs[] = {
        "/system/lib64/egl/libEGL_*.so",
        "/vendor/lib64/egl/libEGL_*.so",
        "/system/lib64/egl/libEGL.so",
    };
    for (size_t i = 0; i < sizeof(globs)/sizeof(globs[0]); i++) {
        if (glob(globs[i], 0, NULL, &g) == 0) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                h = dlopen(g.gl_pathv[j], RTLD_NOW | RTLD_GLOBAL);
                if (h) { printf("  dlopen OK : %s\n", g.gl_pathv[j]); globfree(&g); return h; }
            }
            globfree(&g);
        }
    }
    return NULL;
}

static void *dlopen_glesv3(void) {
    const char *fixed[] = { "/system/lib64/libGLESv3.so" };
    void *h = dlopen_first_of(fixed, 1);
    if (h) return h;
    glob_t g;
    const char *globs[] = {
        "/system/lib64/egl/libGLESv3_*.so",
        "/vendor/lib64/egl/libGLESv3_*.so",
    };
    for (size_t i = 0; i < sizeof(globs)/sizeof(globs[0]); i++) {
        if (glob(globs[i], 0, NULL, &g) == 0) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                h = dlopen(g.gl_pathv[j], RTLD_NOW | RTLD_GLOBAL);
                if (h) { printf("  dlopen OK : %s\n", g.gl_pathv[j]); globfree(&g); return h; }
            }
            globfree(&g);
        }
    }
    return NULL;
}

/* Resolve a GL entry point: prefer eglGetProcAddress (the EGL-correct
 * way once a context is current), then fall back to dlsym on the
 * GLESv3 library (some core functions are exported directly). */
static void *resolve_gl(const char *name) {
    void *p = pfn_eglGetProcAddress ? pfn_eglGetProcAddress(name) : NULL;
    if (!p && hGLES) {
        dlerror();
        p = dlsym(hGLES, name);
        if (dlerror()) p = NULL;
    }
    return p;
}

#define RESOLVE(H, NAME)                                                 \
    do {                                                                 \
        dlerror();                                                       \
        void *sym = dlsym((H), #NAME);                                   \
        const char *e = dlerror();                                       \
        if (e || !sym) {                                                 \
            printf("  [MISSING] %-24s (%s)\n", #NAME, e ? e : "null");   \
            pfn_##NAME = NULL;                                           \
        } else {                                                         \
            printf("  [OK]      %-24s @ %p\n", #NAME, sym);              \
            pfn_##NAME = (PFN_##NAME)sym;                                \
        }                                                                \
    } while (0)

#define RESOLVE_GL(NAME)                                                 \
    do {                                                                 \
        gfn_##NAME = (PFN_##NAME)resolve_gl(#NAME);                      \
        if (gfn_##NAME) printf("  [OK GL]   %-22s\n", #NAME);           \
        else              printf("  [MISSING] %-22s\n", #NAME);          \
    } while (0)

/* ================================================================== *
 * Error reporting
 * ================================================================== */
static void report_egl_err(PFN_eglGetError geterr, const char *where) {
    EGLint code = geterr ? geterr() : (EGLint)0;
    const char *name = "EGL_UNKNOWN";
    switch (code) {
        case EGL_SUCCESS:             name = "EGL_SUCCESS"; break;
        case EGL_NOT_INITIALIZED:     name = "EGL_NOT_INITIALIZED"; break;
        case EGL_BAD_ACCESS:          name = "EGL_BAD_ACCESS"; break;
        case EGL_BAD_ALLOC:           name = "EGL_BAD_ALLOC"; break;
        case EGL_BAD_ATTRIBUTE:       name = "EGL_BAD_ATTRIBUTE"; break;
        case EGL_BAD_CONFIG:          name = "EGL_BAD_CONFIG"; break;
        case EGL_BAD_CONTEXT:         name = "EGL_BAD_CONTEXT"; break;
        case EGL_BAD_CURRENT_SURFACE: name = "EGL_BAD_CURRENT_SURFACE"; break;
        case EGL_BAD_DISPLAY:         name = "EGL_BAD_DISPLAY"; break;
        case EGL_BAD_MATCH:           name = "EGL_BAD_MATCH"; break;
        case EGL_BAD_NATIVE_PIXMAP:   name = "EGL_BAD_NATIVE_PIXMAP"; break;
        case EGL_BAD_NATIVE_WINDOW:   name = "EGL_BAD_NATIVE_WINDOW"; break;
        case EGL_BAD_SURFACE:         name = "EGL_BAD_SURFACE"; break;
        case EGL_CONTEXT_LOST:        name = "EGL_CONTEXT_LOST"; break;
    }
    printf("    eglGetError=0x%X (%s) at %s\n", (unsigned)code, name, where);
}

/* Print glGetError() after a GL call. Always printed (even NO_ERROR) so
 * no call in the compute path is left unchecked. */
static void check_gl(const char *where) {
    if (!gfn_glGetError) return;
    GLenum e = gfn_glGetError();
    const char *n = "GL_UNKNOWN";
    switch (e) {
        case GL_NO_ERROR:                     n = "GL_NO_ERROR"; break;
        case GL_INVALID_ENUM:                 n = "GL_INVALID_ENUM"; break;
        case GL_INVALID_VALUE:                n = "GL_INVALID_VALUE"; break;
        case GL_INVALID_OPERATION:            n = "GL_INVALID_OPERATION"; break;
        case GL_OUT_OF_MEMORY:                n = "GL_OUT_OF_MEMORY"; break;
        case GL_INVALID_FRAMEBUFFER_OPERATION: n = "GL_INVALID_FRAMEBUFFER_OPERATION"; break;
    }
    printf("    glGetError=0x%X (%s) after %s\n", (unsigned)e, n, where);
}

/* Print a shader/program info log, truncated to the first 200 chars,
 * even when compilation/linking succeeded (warnings live here). */
static void print_info_log(const char *label, PFN_getlog getlog,
                           PFN_getiv getiv, GLuint obj) {
    GLint len = 0;
    getiv(obj, GL_INFO_LOG_LENGTH, &len);
    if (len <= 0) { printf("  %s log: (empty)\n", label); return; }
    char buf[512];
    GLsizei out = 0;
    getlog(obj, (GLsizei)sizeof(buf), &out, buf);
    int n = (len < 200) ? len : 200;
    printf("  %s log (%d chars, showing first %d):\n", label, (int)len, n);
    printf("    |%.*s%s\n", n, buf, (len > 200 ? "..." : ""));
}

/* ================================================================== *
 * [B] Minimal compute shader SSBO test, on the LIVE EGL context.
 * ================================================================== */
static int run_compute_ssbo_test(void) {
    printf("[8] Compute shader SSBO round-trip (buf[i] = float(i)*2.0)\n");

    /* Resolve every GL entry point the test needs. */
    RESOLVE_GL(glCreateShader);
    RESOLVE_GL(glShaderSource);
    RESOLVE_GL(glCompileShader);
    RESOLVE_GL(glGetShaderiv);
    RESOLVE_GL(glGetShaderInfoLog);
    RESOLVE_GL(glGetProgramiv);
    RESOLVE_GL(glGetProgramInfoLog);
    RESOLVE_GL(glCreateProgram);
    RESOLVE_GL(glAttachShader);
    RESOLVE_GL(glLinkProgram);
    RESOLVE_GL(glDeleteShader);
    RESOLVE_GL(glDeleteProgram);
    RESOLVE_GL(glGenBuffers);
    RESOLVE_GL(glBindBuffer);
    RESOLVE_GL(glBufferData);
    RESOLVE_GL(glBindBufferBase);
    RESOLVE_GL(glUseProgram);
    RESOLVE_GL(glDispatchCompute);
    RESOLVE_GL(glMemoryBarrier);
    RESOLVE_GL(glMapBufferRange);
    RESOLVE_GL(glUnmapBuffer);
    RESOLVE_GL(glDeleteBuffers);
    RESOLVE_GL(glGetError);

    if (!gfn_glCreateShader || !gfn_glShaderSource || !gfn_glCompileShader ||
        !gfn_glGetShaderiv || !gfn_glGetShaderInfoLog ||
        !gfn_glCreateProgram || !gfn_glAttachShader || !gfn_glLinkProgram ||
        !gfn_glGetProgramiv || !gfn_glGetProgramInfoLog ||
        !gfn_glGenBuffers || !gfn_glBindBuffer || !gfn_glBufferData ||
        !gfn_glBindBufferBase || !gfn_glUseProgram || !gfn_glDispatchCompute ||
        !gfn_glMemoryBarrier || !gfn_glMapBufferRange || !gfn_glUnmapBuffer ||
        !gfn_glDeleteBuffers || !gfn_glGetError) {
        printf("  SKIP: one or more GL entry points unresolved\n");
        return 0;
    }

    const char *src =
        "#version 310 es\n"
        "precision highp float;\n"
        "layout(std430, binding = 0) buffer Buf {\n"
        "    float data[16];\n"
        "};\n"
        "layout(local_size_x = 16) in;\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    if (i < 16u) {\n"
        "        data[i] = float(i) * 2.0;\n"
        "    }\n"
        "}\n";

    /* ---- Compile ---- */
    GLuint shader = gfn_glCreateShader(GL_COMPUTE_SHADER);
    check_gl("glCreateShader");
    const GLchar *srcs[1] = { (const GLchar *)src };
    gfn_glShaderSource(shader, 1, (const GLchar *const *)srcs, NULL);
    check_gl("glShaderSource");
    gfn_glCompileShader(shader);
    check_gl("glCompileShader");

    GLint compiled = 0;
    gfn_glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    check_gl("glGetShaderiv(COMPILE_STATUS)");
    print_info_log("compile", (PFN_getlog)gfn_glGetShaderInfoLog,
                   (PFN_getiv)gfn_glGetShaderiv, shader);
    if (!compiled) {
        printf("  FAIL: compute shader did not compile\n");
        gfn_glDeleteShader(shader);
        return 0;
    }

    /* ---- Link ---- */
    GLuint prog = gfn_glCreateProgram();
    check_gl("glCreateProgram");
    gfn_glAttachShader(prog, shader);
    check_gl("glAttachShader");
    gfn_glLinkProgram(prog);
    check_gl("glLinkProgram");

    GLint linked = 0;
    gfn_glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    check_gl("glGetProgramiv(LINK_STATUS)");
    print_info_log("link", (PFN_getlog)gfn_glGetProgramInfoLog,
                   (PFN_getiv)gfn_glGetProgramiv, prog);
    if (!linked) {
        printf("  FAIL: compute program did not link\n");
        gfn_glDeleteProgram(prog);
        gfn_glDeleteShader(shader);
        return 0;
    }

    /* ---- SSBO: 16 floats ---- */
    GLuint buf = 0;
    gfn_glGenBuffers(1, &buf);
    check_gl("glGenBuffers");
    gfn_glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    check_gl("glBindBuffer(SSBO)");
    const GLsizeiptr SSBO_BYTES = (GLsizeiptr)(16 * (long)sizeof(float));
    gfn_glBufferData(GL_SHADER_STORAGE_BUFFER, SSBO_BYTES, NULL, GL_DYNAMIC_COPY);
    check_gl("glBufferData(SSBO)");
    gfn_glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, buf);
    check_gl("glBindBufferBase(0)");

    /* ---- Dispatch ---- */
    gfn_glUseProgram(prog);
    check_gl("glUseProgram");
    gfn_glDispatchCompute(1, 1, 1);
    check_gl("glDispatchCompute(1,1,1)");
    gfn_glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    check_gl("glMemoryBarrier(SHADER_STORAGE)");

    /* ---- Map back and verify ---- */
    void *m = gfn_glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0,
                                   SSBO_BYTES, GL_MAP_READ_BIT);
    check_gl("glMapBufferRange");
    int pass = 0;
    if (!m) {
        printf("  FAIL: glMapBufferRange returned NULL\n");
        gfn_glDeleteProgram(prog);
        gfn_glDeleteShader(shader);
        gfn_glDeleteBuffers(1, &buf);
        return 0;
    } else {
        const float *f = (const float *)m;
        printf("  SSBO contents after dispatch:\n");
        int all_ok = 1;
        for (int i = 0; i < 16; i++) {
            float expect = (float)i * 2.0f;
            int ok = (f[i] == expect);
            if (!ok) all_ok = 0;
            printf("    data[%2d] = %7.2f  (expected %7.2f) %s\n",
                   i, f[i], expect, ok ? "ok" : "MISMATCH");
        }
        if (!gfn_glUnmapBuffer(GL_SHADER_STORAGE_BUFFER)) {
            printf("  WARN: glUnmapBuffer returned GL_FALSE\n");
        }
        check_gl("glUnmapBuffer");
        if (all_ok) {
            printf("  PASS: all 16 values match buf[i] = float(i)*2.0\n");
            pass = 1;
        } else {
            printf("  FAIL: one or more values mismatch\n");
        }
    }

    /* ---- Cleanup ---- */
    gfn_glDeleteProgram(prog);
    gfn_glDeleteShader(shader);
    gfn_glDeleteBuffers(1, &buf);
    check_gl("cleanup");
    printf("\n");
    return pass ? 1 : 0;
}

/* ================================================================== *
 * main: bootstrap (a) then run the live compute test (b).
 * ================================================================== */
int main(void) {
    int ok = 0, missing = 0;

    printf("=== EGL / GLESv3 (compute-capable) driver reachability probe ===\n\n");

    /* ---- 1. dlopen the driver libraries. ---- */
    printf("[1] Loading driver libraries\n");
    hEGL  = dlopen_egl();
    hGLES = dlopen_glesv3();
    if (!hEGL) {
        printf("\nFATAL: cannot dlopen any libEGL — driver unreachable.\n");
        return 2;
    }
    printf("\n");

    /* ---- 2. Resolve each required EGL symbol. ---- */
    printf("[2] Resolving EGL entry points via dlsym\n");
    RESOLVE(hEGL, eglGetDisplay);
    RESOLVE(hEGL, eglInitialize);
    RESOLVE(hEGL, eglChooseConfig);
    RESOLVE(hEGL, eglCreatePbufferSurface);
    RESOLVE(hEGL, eglCreateContext);
    RESOLVE(hEGL, eglMakeCurrent);
    RESOLVE(hEGL, eglBindAPI);
    RESOLVE(hEGL, eglQueryString);
    RESOLVE(hEGL, eglGetError);
    RESOLVE(hEGL, eglGetProcAddress);
    printf("\n");

    /* ---- 3. Get an EGL display and initialize it. ---- */
    printf("[3] eglGetDisplay + eglInitialize\n");
    EGLDisplay dpy = EGL_NO_DISPLAY;
    if (!pfn_eglGetDisplay) {
        printf("  FAIL: eglGetDisplay unresolved\n"); missing++;
    } else {
        dpy = pfn_eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (dpy == EGL_NO_DISPLAY) {
            printf("  FAIL: eglGetDisplay -> EGL_NO_DISPLAY\n");
            report_egl_err(pfn_eglGetError, "eglGetDisplay");
            missing++;
        } else {
            printf("  eglGetDisplay OK (display=%p)\n", dpy);
            ok++;
        }
    }

    int emaj = 0, emin = 0;
    if (dpy != EGL_NO_DISPLAY) {
        if (!pfn_eglInitialize) {
            printf("  FAIL: eglInitialize unresolved\n"); missing++;
        } else {
            EGLint m = 0, n = 0;
            if (!pfn_eglInitialize(dpy, &m, &n)) {
                printf("  FAIL: eglInitialize\n");
                report_egl_err(pfn_eglGetError, "eglInitialize");
                missing++;
            } else {
                emaj = (int)m; emin = (int)n;
                printf("  eglInitialize OK (EGL %d.%d)\n", emaj, emin);
                ok++;
            }
        }
        if (pfn_eglQueryString) {
            const char *v = pfn_eglQueryString(dpy, EGL_VERSION);
            const char *vd = pfn_eglQueryString(dpy, EGL_VENDOR);
            printf("  EGL_VERSION : %s\n", v ? v : "(null)");
            printf("  EGL_VENDOR  : %s\n", vd ? vd : "(null)");
        }
    }
    printf("\n");

    /* ---- 4. Choose an EGL_PBUFFER_BIT / ES3.1+ config. ---- */
    printf("[4] eglChooseConfig (EGL_PBUFFER_BIT, OpenGL ES 3.1+)\n");
    EGLConfig cfg = NULL;
    if (dpy == EGL_NO_DISPLAY || !pfn_eglChooseConfig) {
        printf("  SKIP: no display / eglChooseConfig unresolved\n"); missing++;
    } else {
        EGLint attr[] = {
            EGL_SURFACE_TYPE,    EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 16,
            EGL_NONE
        };
        EGLint num = 0;
        if (!pfn_eglChooseConfig(dpy, attr, &cfg, 1, &num) || num < 1) {
            printf("  FAIL: eglChooseConfig found no suitable config\n");
            report_egl_err(pfn_eglGetError, "eglChooseConfig");
            missing++;
        } else {
            printf("  eglChooseConfig OK (%d config(s))\n", (int)num);
            ok++;
        }
    }
    printf("\n");

    /* ---- 5. Create a 1x1 pbuffer surface. ---- */
    printf("[5] eglCreatePbufferSurface (1x1)\n");
    EGLSurface surf = EGL_NO_SURFACE;
    if (!pfn_eglCreatePbufferSurface || cfg == NULL) {
        printf("  SKIP: no config / eglCreatePbufferSurface unresolved\n"); missing++;
    } else {
        EGLint pb_attr[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
        surf = pfn_eglCreatePbufferSurface(dpy, cfg, pb_attr);
        if (surf == EGL_NO_SURFACE) {
            printf("  FAIL: eglCreatePbufferSurface\n");
            report_egl_err(pfn_eglGetError, "eglCreatePbufferSurface");
            missing++;
        } else {
            printf("  eglCreatePbufferSurface OK (1x1)\n");
            ok++;
        }
    }
    printf("\n");

    /* ---- 6. Create a GLES 3.1+ context and make it current. ---- */
    printf("[6] eglCreateContext (request GLES >= 3.1) + eglMakeCurrent\n");
    EGLContext ctx = EGL_NO_CONTEXT;
    if (!pfn_eglCreateContext || !pfn_eglMakeCurrent || surf == EGL_NO_SURFACE) {
        printf("  SKIP: missing symbols / surface\n"); missing++;
    } else {
        if (pfn_eglBindAPI && !pfn_eglBindAPI(EGL_OPENGL_ES_API)) {
            printf("  WARN: eglBindAPI(EGL_OPENGL_ES_API) failed\n");
            report_egl_err(pfn_eglGetError, "eglBindAPI");
        }
        EGLint ctx_attr[5];
        int ai = 0;
        ctx_attr[ai++] = EGL_CONTEXT_CLIENT_VERSION;
        ctx_attr[ai++] = 3;
        if (emaj > 1 || (emaj == 1 && emin >= 5)) {  /* EGL 1.5: pin minor */
            ctx_attr[ai++] = EGL_CONTEXT_MINOR_VERSION;
            ctx_attr[ai++] = 1;
        }
        ctx_attr[ai++] = EGL_NONE;

        ctx = pfn_eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
        if (ctx == EGL_NO_CONTEXT) {
            printf("  FAIL: eglCreateContext (GLES 3.1 request)\n");
            report_egl_err(pfn_eglGetError, "eglCreateContext");
            missing++;
        } else {
            printf("  eglCreateContext OK (GLES 3.1+ requested)\n");
            ok++;
            if (!pfn_eglMakeCurrent(dpy, surf, surf, ctx)) {
                printf("  FAIL: eglMakeCurrent\n");
                report_egl_err(pfn_eglGetError, "eglMakeCurrent");
                missing++;
            } else {
                printf("  eglMakeCurrent OK (context is current)\n");
                ok++;
            }
        }
    }
    printf("\n");

    /* ---- 7. Read back GL_VERSION / GL_RENDERER; check compute. ---- */
    printf("[7] glGetString(GL_VERSION) / glGetString(GL_RENDERER)\n");
    int compute_ok = 0;
    if (ctx == EGL_NO_CONTEXT) {
        printf("  SKIP: no current context\n"); missing++;
    } else if (!pfn_eglGetProcAddress) {
        printf("  SKIP: eglGetProcAddress unresolved\n"); missing++;
    } else {
        PFN_glGetString ggs = (PFN_glGetString)pfn_eglGetProcAddress("glGetString");
        if (!ggs) {
            printf("  FAIL: eglGetProcAddress(\"glGetString\") -> NULL\n"); missing++;
        } else {
            const char *glver = ggs(GL_VERSION);
            const char *glren = ggs(GL_RENDERER);
            const char *glven = ggs(GL_VENDOR);
            printf("  GL_VERSION  : %s\n", glver ? glver : "(null)");
            printf("  GL_RENDERER : %s\n", glren ? glren : "(null)");
            printf("  GL_VENDOR   : %s\n", glven ? glven : "(null)");
            int vmaj = 0, vmin = 0;
            if (glver && sscanf(glver, "OpenGL ES %d.%d", &vmaj, &vmin) == 2) {
                compute_ok = (vmaj > 3) || (vmaj == 3 && vmin >= 1);
                printf("  Parsed GLES %d.%d -> compute shaders (>= 3.1): %s\n",
                       vmaj, vmin, compute_ok ? "YES" : "NO");
            } else {
                printf("  WARN: could not parse GL_VERSION string\n");
            }
            if (compute_ok) ok++; else missing++;
        }
    }
    printf("\n");

    /* ---- 8. Live compute shader SSBO round-trip. ---- */
    int ssbo_pass = 0;   /* 1 = PASS, 0 = FAIL */
    if (ctx == EGL_NO_CONTEXT) {
        printf("[8] Compute SSBO test SKIPPED (no current context) -> FAIL\n\n");
        ssbo_pass = 0;
    } else {
        ssbo_pass = run_compute_ssbo_test();
    }

    /* ---- 9. Summary. ---- */
    printf("[9] Summary\n");
    printf("  libEGL    loaded : %s\n", hEGL  ? "yes" : "no");
    printf("  libGLESv3 loaded : %s\n", hGLES ? "yes" : "no");
    printf("  bootstrap stages passed : %d\n", ok);
    printf("  bootstrap stages failed : %d\n", missing);
    printf("  compute SSBO round-trip : %s\n", ssbo_pass ? "PASS" : "FAIL");

    if (missing == 0 && hEGL && compute_ok && ssbo_pass) {
        printf("  RESULT: compute-capable GLES context + SSBO compute reachable from Termux  ✓\n");
        return 0;
    }
    if (hEGL && compute_ok && ssbo_pass) {
        printf("  RESULT: context + compute reachable, but some stages reported errors (see above)\n");
        return 1;
    }
    printf("  RESULT: driver/context/compute unreachable from Termux (see errors above)\n");
    return 1;
}
