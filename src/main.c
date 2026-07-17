/* main.c — Layer L0: clean-C orchestrator for the Hybrid SDF Engine.
 *
 * Ties together every layer defined in Chapter 02:
 *   L1 Scene SoA + arena      (scene.h / arena.h)
 *   L2 pthread worker pool    (threadpool.h / affinity.h)
 *   L3 ARM NEON math          (neon_math.h)            [CPU pre-pass]
 *   L4 GL context             (context.h)
 *   L5 compute dispatch       (compute_gl.h)
 *   L6 GLSL compute shaders   (shaders/rc_*.comp)
 *   L7 PBO video handoff      (video_capture.h)
 *   Ch.09 Radiance Cascades   (radiance_cascades.h / rc_dispatch.h)
 *
 * Frame loop:
 *   1. CPU fork-join pre-pass (thread pool) computes per-frame data.
 *   2. Upload camera/light state to the cascade dispatch cache.
 *   3. dispatch_radiance_cascades() runs the 5-pass GI pipeline.
 *   4. PBO readback + JPEG encode + FFmpeg pipe (video handoff).
 *
 * Compile (target desktop): gcc -O3 -std=c11 main.c <layers> -lGLESv2 -lGL -lGLFW -lEGL -lpthread -lm
 */
#include "context.h"
#include "scene.h"
#include "arena.h"
#include "threadpool.h"
#include "affinity.h"
#include "radiance_cascades.h"
#include "rc_dispatch.h"
#include "video_capture.h"
#include "compute_gl.h"
#include "portable_alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <GLES3/gl32.h>

/* ── Load-time sizing of unsized SSBO arrays ──
 * The on-disk .comp sources declare every SSBO member as an unsized
 * array (e.g. `float c3_r[];`). GLSL ES 3.10+ only permits the LAST
 * member of a storage block to be unsized, so a real driver rejects
 * multiple unsized arrays in one block. We size them at load time using
 * the SAME constants the C-side mirror structs use, WITHOUT modifying
 * the shader files on disk — preserving the "shader source unchanged"
 * contract. The transformed source is handed to compute_program_create. */

/* Replace every occurrence of `needle` in `in` with `repl`, returning a
 * freshly malloc'd string (the input is freed on change). Returns the
 * original pointer unchanged when `needle` is absent. */
static char *str_replace_all(char *in, const char *needle, const char *repl) {
    size_t n_len = strlen(needle);
    size_t r_len = strlen(repl);
    if (n_len == 0) return in;
    size_t count = 0;
    const char *p = in;
    while ((p = strstr(p, needle)) != NULL) { count++; p += n_len; }
    if (count == 0) return in;
    char *out = malloc(strlen(in) + count * (r_len - n_len) + 1);
    if (!out) return in;
    char *dst = out;
    const char *cur = in;
    while ((p = strstr(cur, needle)) != NULL) {
        size_t pre = (size_t)(p - cur);
        memcpy(dst, cur, pre);
        dst += pre;
        memcpy(dst, repl, r_len);
        dst += r_len;
        cur = p + n_len;
    }
    strcpy(dst, cur);
    free(in);
    return out;
}

/* Size every unsized SSBO member in `src` per the cascade/probe/scene
 * constants. Returns a malloc'd string (caller frees); NULL on OOM. */
static char *preprocess_shader(const char *path, const char *src) {
    char *s = strdup(src);
    if (!s) return NULL;
    int fine_rays = 0, coarse_rays = 0;
    if (strstr(path, "merge_c3_to_c2"))      { fine_rays = RC_RAYS_C3; coarse_rays = RC_RAYS_C2; }
    else if (strstr(path, "merge_c2_to_c1")) { fine_rays = RC_RAYS_C2; coarse_rays = RC_RAYS_C1; }
    else if (strstr(path, "merge_c1_to_c0")) { fine_rays = RC_RAYS_C1; coarse_rays = RC_RAYS_C0; }

    char num[32];
    #define SZ(arr, n) do { \
        snprintf(num, sizeof num, "%s[%d]", (arr), (int)(n)); \
        s = str_replace_all(s, arr "[]", num); \
    } while (0)

    /* Per-probe metadata (7 arrays). */
    SZ("probe_pos_x", RC_PROBE_COUNT);
    SZ("probe_pos_y", RC_PROBE_COUNT);
    SZ("probe_pos_z", RC_PROBE_COUNT);
    SZ("probe_nrm_x", RC_PROBE_COUNT);
    SZ("probe_nrm_y", RC_PROBE_COUNT);
    SZ("probe_nrm_z", RC_PROBE_COUNT);
    SZ("probe_valid", RC_PROBE_COUNT);

    /* Scene SoA (5 float/uint arrays of SCENE_MAX_PRIMS). */
    SZ("sphere_cx", SCENE_MAX_PRIMS);
    SZ("sphere_cy", SCENE_MAX_PRIMS);
    SZ("sphere_cz", SCENE_MAX_PRIMS);
    SZ("sphere_r",  SCENE_MAX_PRIMS);
    SZ("sphere_material", SCENE_MAX_PRIMS);

    /* Cascade radiance streams (4 arrays each: r, g, b, hit_t). */
    SZ("c0_r", RC_PROBE_COUNT * RC_RAYS_C0);
    SZ("c0_g", RC_PROBE_COUNT * RC_RAYS_C0);
    SZ("c0_b", RC_PROBE_COUNT * RC_RAYS_C0);
    SZ("c0_hit_t", RC_PROBE_COUNT * RC_RAYS_C0);
    SZ("c1_r", RC_PROBE_COUNT * RC_RAYS_C1);
    SZ("c1_g", RC_PROBE_COUNT * RC_RAYS_C1);
    SZ("c1_b", RC_PROBE_COUNT * RC_RAYS_C1);
    SZ("c1_hit_t", RC_PROBE_COUNT * RC_RAYS_C1);
    SZ("c2_r", RC_PROBE_COUNT * RC_RAYS_C2);
    SZ("c2_g", RC_PROBE_COUNT * RC_RAYS_C2);
    SZ("c2_b", RC_PROBE_COUNT * RC_RAYS_C2);
    SZ("c2_hit_t", RC_PROBE_COUNT * RC_RAYS_C2);
    SZ("c3_r", RC_PROBE_COUNT * RC_RAYS_C3);
    SZ("c3_g", RC_PROBE_COUNT * RC_RAYS_C3);
    SZ("c3_b", RC_PROBE_COUNT * RC_RAYS_C3);
    SZ("c3_hit_t", RC_PROBE_COUNT * RC_RAYS_C3);

    /* Merge-shader fine/coarse streams (only present in merge files). */
    if (fine_rays) {
        SZ("fine_r", RC_PROBE_COUNT * fine_rays);
        SZ("fine_g", RC_PROBE_COUNT * fine_rays);
        SZ("fine_b", RC_PROBE_COUNT * fine_rays);
        SZ("fine_hit_t", RC_PROBE_COUNT * fine_rays);
    }
    if (coarse_rays) {
        SZ("coarse_r", RC_PROBE_COUNT * coarse_rays);
        SZ("coarse_g", RC_PROBE_COUNT * coarse_rays);
        SZ("coarse_b", RC_PROBE_COUNT * coarse_rays);
        SZ("coarse_hit_t", RC_PROBE_COUNT * coarse_rays);
    }
    #undef SZ
    return s;
}

/* ── Shader sources live in shaders/ as .comp files ── */
#define SHADER_DIR "shaders"
static const char *k_probe_shader       = SHADER_DIR "/rc_probe_raymarch.comp";
static const char *k_merge_c3_c2_shader = SHADER_DIR "/rc_merge_c3_to_c2.comp";
static const char *k_merge_c2_c1_shader = SHADER_DIR "/rc_merge_c2_to_c1.comp";
static const char *k_merge_c1_c0_shader = SHADER_DIR "/rc_merge_c1_to_c0.comp";
static const char *k_main_shader        = SHADER_DIR "/main_with_cascades.comp";

/* Read an entire file into a NUL-terminated heap buffer. Caller frees. */
static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "read_file: cannot open %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);
    return buf;
}

/* Compile + link one compute shader from a file path. The on-disk .comp
 * sources declare unsized SSBO arrays; size them at load time (see
 * preprocess_shader) so a real GLES 3.10+ driver accepts the blocks. */
static GLuint load_program(const char *path) {
    char *raw = read_file(path);
    if (!raw) return 0;
    char *src = preprocess_shader(path, raw);
    free(raw);
    if (!src) return 0;
    GLuint prog = compute_program_create(src);
    free(src);
    return prog;
}

/* Sanity-check the engine's output: read a 16x16 block of the shaded
 * framebuffer (out_tex) and a chunk of the C0 radiance SSBO, and report
 * whether they are all-zero or contain NaNs. Called for the first and
 * last frame from the loop in main(). */
static void debug_dump(GLuint fbo, GLuint ssbo_c0, int width, int height) {
    (void)width; (void)height;

    /* ---- Framebuffer (out_tex) RGBA readback ---- */
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    GLenum fbstat = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    fprintf(stderr, "  [debug] FBO status: 0x%X (%s)\n", (unsigned)fbstat,
            fbstat == GL_FRAMEBUFFER_COMPLETE ? "COMPLETE" : "INCOMPLETE");
    /* Full-frame non-black count (catches the "all black" case). */
    unsigned char *full = malloc((size_t)width * height * 4);
    int full_nonzero = 0, full_maxlum = 0;
    if (full) {
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, full);
        for (int i = 0; i < width * height; i++) {
            int r = full[i*4], g = full[i*4+1], b = full[i*4+2];
            if (r || g || b) full_nonzero++;
            int lum = r + g + b;
            if (lum > full_maxlum) full_maxlum = lum;
        }
        free(full);
    }
    fprintf(stderr, "  [debug] out_tex FULL %dx%d: %d/%d pixels non-black, "
                    "max channel-sum=%d\n", width, height, full_nonzero,
                    width * height, full_maxlum);
    /* 16x16 corner block @ origin. */
    enum { BW = 16, BH = 16 };
    unsigned char pix[BW * BH * 4];
    glReadPixels(0, 0, BW, BH, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    int nonzero = 0, maxlum = 0;
    for (int i = 0; i < BW * BH; i++) {
        int r = pix[i*4], g = pix[i*4+1], b = pix[i*4+2];
        if (r || g || b) nonzero++;
        int lum = r + g + b;
        if (lum > maxlum) maxlum = lum;
    }
    fprintf(stderr, "  [debug] out_tex 16x16 @ origin: %d/%d pixels non-black, "
                    "max channel-sum=%d\n", nonzero, BW*BH, maxlum);
    fprintf(stderr, "  [debug] sample pixels (rgba): ");
    for (int i = 0; i < 4; i++) {
        int p = i*4;
        fprintf(stderr, "(%d,%d,%d,%d) ", pix[p], pix[p+1], pix[p+2], pix[p+3]);
    }
    fprintf(stderr, "\n");

    /* ---- C0 SSBO radiance readback (first 64 floats) ---- */
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo_c0);
    float *c0 = (float *)glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0,
                                          64 * (long)sizeof(float),
                                          GL_MAP_READ_BIT);
    if (!c0) {
        fprintf(stderr, "  [debug] C0 SSBO map failed (glGetError=0x%X)\n",
                (unsigned)glGetError());
    } else {
        int nz = 0, nan = 0;
        float mn = c0[0], mx = c0[0];
        for (int i = 0; i < 64; i++) {
            if (isnan(c0[i])) nan++;
            else {
                if (c0[i] != 0.0f) nz++;
                if (c0[i] < mn) mn = c0[i];
                if (c0[i] > mx) mx = c0[i];
            }
        }
        fprintf(stderr, "  [debug] C0 SSBO[0..63]: non-zero=%d, NaN=%d, "
                        "min=%g max=%g\n", nz, nan, (double)mn, (double)mx);
        fprintf(stderr, "  [debug] C0 first 16 (probe0: r0..3, g0..3, b0..3, "
                        "hit0..3):\n");
        for (int i = 0; i < 16; i++)
            fprintf(stderr, "    [%2d] = %g%s\n", i, (double)c0[i],
                    isnan(c0[i]) ? "  <NaN>" : "");
        glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
    }
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}

/* ── Per-frame CPU pre-pass state (L2 fork-join) ──
 * The worker pool fills `prep` with a cheap per-frame signal that a real
 * engine would feed into light/transform uploads. It exists to exercise
 * the L2 synchronization boundary every frame. */
#define PREP_N 64
typedef struct { float *out; size_t n; float t; } PrepCtx;

static void prep_item(WorkItem *item, void *ctx) {
    PrepCtx *p = (PrepCtx *)ctx;
    size_t i = item->idx;
    if (i < p->n) p->out[i] = sinf(p->t + (float)i * 0.1f);
}

/* Build the Cornell-box scene SoA (L1). The shader's SDF is hardcoded to
 * match, but the SSBO is still uploaded at binding 1 so the GPU-side
 * SceneSpheres stream is populated per the documented contract. */
static SceneSpheres *build_scene(void) {
    SceneSpheres *s = scene_create();
    if (!s) return NULL;
    /* The smin-blended sphere at (-1.5,-1.5,0), r=0.85 (glass material). */
    scene_push_sphere(s, -1.5f, -1.5f, 0.0f, 0.85f, 2u);
    /* A second sphere to exercise the SoA stream (chrome). */
    scene_push_sphere(s,  1.5f, -1.5f, 0.5f, 0.60f, 1u);
    return s;
}

int main(int argc, char **argv) {
    setvbuf(stderr, NULL, _IONBF, 0); /* unbuffered: crash diagnostics survive */
    int width = 1280, height = 720, frames = 120, fps = 30;
    const char *out_path = "render.mp4";
    const char *out_dir  = "frames";

    /* ── Argument parsing ── */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-w") && i + 1 < argc) width = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-h") && i + 1 < argc) height = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) out_dir = argv[++i];
        else if (!strcmp(argv[i], "--help")) {
            printf("Usage: %s [-w W] [-h H] [-f FRAMES] [-r FPS] "
                   "[-o OUT.mp4] [-d FRAME_DIR]\n", argv[0]);
            return 0;
        }
    }
    if (width <= 0 || height <= 0 || frames <= 0) {
        fprintf(stderr, "Invalid dimensions/frame count\n");
        return 1;
    }

    /* ── L4: GL context ── */
    GLContext ctx;
    if (gl_context_create(&ctx, width, height, "Hybrid SDF Engine") != 0) {
        fprintf(stderr, "FATAL: GL context creation failed\n");
        return 1;
    }

    /* ── L1: scene + per-frame arena ── */
    SceneSpheres *scene = build_scene();
    if (!scene) { fprintf(stderr, "FATAL: scene alloc failed\n"); goto fail_ctx; }
    Arena *arena = arena_create(1 << 20); /* 1 MiB per-frame scratch */
    if (!arena) { fprintf(stderr, "FATAL: arena alloc failed\n"); goto fail_scene; }

    /* ── Ch.09: probe placement (CPU mirror of the SDF) ── */
    ProbeMeta *meta = rc_probe_meta_create();
    if (!meta) { fprintf(stderr, "FATAL: probe meta alloc failed\n"); goto fail_arena; }
    uint32_t valid = rc_place_probes(meta);
    fprintf(stderr, "Probes placed: %u valid / %u total\n", valid, RC_PROBE_COUNT);

    /* ── L5: upload static SSBOs (bindings 1,2,3,4,5,6) ── */
    GLuint ssbo_scene = ssbo_create(scene, sizeof(*scene), 1);
    GLuint ssbo_c0 = ssbo_create(NULL, RC_C0_BYTES, 2);
    GLuint ssbo_c1 = ssbo_create(NULL, RC_C1_BYTES, 3);
    GLuint ssbo_c2 = ssbo_create(NULL, RC_C2_BYTES, 4);
    GLuint ssbo_c3 = ssbo_create(NULL, RC_C3_BYTES, 5);
    GLuint ssbo_probe = ssbo_create(meta, sizeof(*meta), 6);
    if (!ssbo_scene || !ssbo_c0 || !ssbo_c1 || !ssbo_c2 || !ssbo_c3 || !ssbo_probe) {
        fprintf(stderr, "FATAL: SSBO allocation failed\n");
        goto fail_meta;
    }

    /* ── L6/L0: output image (binding 0) via texture + FBO ── */
    GLuint out_tex = 0, fbo = 0;
    glGenTextures(1, &out_tex);
    glBindTexture(GL_TEXTURE_2D, out_tex);
    /* Immutable storage: Adreno requires glTexStorage2D (not mutable
     * glTexImage2D) for a texture to be bindable as a shader image. */
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
    { GLenum e = glGetError();
      fprintf(stderr, "[init] glTexStorage2D -> glGetError=0x%X\n", (unsigned)e); }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    /* Bind the image view BEFORE attaching out_tex to the FBO: binding a
     * texture as a shader image while it is attached to the active
     * framebuffer is a GL_INVALID_OPERATION (Adreno / ES spec). */
    glGetError(); /* clear any pending error from earlier SSBO init */
    glBindTexture(GL_TEXTURE_2D, 0); /* detach from sampler unit */
    glBindImageTexture(0, out_tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
    {
        GLenum e = glGetError();
        fprintf(stderr, "[init] glBindImageTexture(GL_RGBA8) -> glGetError=0x%X (%s)\n",
                (unsigned)e, e == GL_NO_ERROR ? "GL_NO_ERROR" : "GL_ERROR");
    }
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, out_tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "FATAL: output framebuffer incomplete\n");
        goto fail_ssbo;
    }
    glViewport(0, 0, width, height);

    /* ── Compile the five cascade programs ── */
    RCPrograms progs;
    progs.prog_probe_raymarch = load_program(k_probe_shader);
    progs.prog_merge_c3_c2    = load_program(k_merge_c3_c2_shader);
    progs.prog_merge_c2_c1    = load_program(k_merge_c2_c1_shader);
    progs.prog_merge_c1_c0    = load_program(k_merge_c1_c0_shader);
    progs.prog_main_shade     = load_program(k_main_shader);
    if (!progs.prog_probe_raymarch || !progs.prog_merge_c3_c2 ||
        !progs.prog_merge_c2_c1 || !progs.prog_merge_c1_c0 ||
        !progs.prog_main_shade) {
        fprintf(stderr, "FATAL: shader program compile/link failed\n");
        goto fail_fbo;
    }

    /* ── L7: video capture handoff ── */
    VideoCapture *vc = vc_create(width, height, out_dir, out_path, fps, VC_H264);
    if (!vc) { fprintf(stderr, "FATAL: video capture init failed\n"); goto fail_progs; }

    /* ── L2: worker pool for the per-frame CPU pre-pass ── */
    long nprocs = sysconf(_SC_NPROCESSORS_ONLN);
    size_t n_workers = (nprocs > 0) ? (size_t)nprocs : 4;
    ThreadPool *tp = tp_create(n_workers);
    if (!tp) { fprintf(stderr, "FATAL: thread pool creation failed\n"); goto fail_vc; }
    float *prep = arena_alloc(arena, PREP_N * sizeof(float), 64);
    if (!prep) { fprintf(stderr, "FATAL: arena alloc for prep failed\n"); goto fail_tp; }
    PrepCtx prep_ctx = { .out = prep, .n = PREP_N, .t = 0.0f };
    WorkItem items[PREP_N];
    for (size_t i = 0; i < PREP_N; i++) {
        items[i].idx = (uint32_t)i;
        items[i].fn = prep_item;   /* worker entry point (was unset -> SIGSEGV) */
        items[i].arg = &prep_ctx;  /* per-frame pre-pass context */
    }

    /* ── Camera / light constants ── */
    float cam_target[3] = { 0.0f, -0.5f, 0.0f };
    float light_pos[3]  = { 3.0f, 4.0f, 2.0f };
    float light_color[3] = { 1.0f, 0.95f, 0.9f };
    float light_intensity = 1.6f;
    int max_steps = 128;
    float fov = 1.0472f; /* ~60 degrees */
    float aspect = (float)width / (float)height;

    fprintf(stderr, "Rendering %d frames at %dx%d...\n", frames, width, height);

    /* ── Frame loop ── */
    for (int frame = 0; frame < frames; frame++) {
        fprintf(stderr, "[dbg] frame %d: loop top\n", frame);
        float t = (float)frame / (float)fps;
        /* Orbit camera around the scene center. */
        float radius = 7.0f;
        float cam_pos[3] = { sinf(t * 0.6f) * radius, 1.5f, cosf(t * 0.6f) * radius };
        float fwd[3] = { cam_target[0]-cam_pos[0], cam_target[1]-cam_pos[1], cam_target[2]-cam_pos[2] };
        float flen = sqrtf(fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2]);
        fwd[0]/=flen; fwd[1]/=flen; fwd[2]/=flen;
        float world_up[3] = { 0.0f, 1.0f, 0.0f };
        float right[3] = { fwd[1]*world_up[2]-fwd[2]*world_up[1],
                           fwd[2]*world_up[0]-fwd[0]*world_up[2],
                           fwd[0]*world_up[1]-fwd[1]*world_up[0] };
        float rlen = sqrtf(right[0]*right[0]+right[1]*right[1]+right[2]*right[2]);
        right[0]/=rlen; right[1]/=rlen; right[2]/=rlen;
        float up[3] = { right[1]*fwd[2]-right[2]*fwd[1],
                        right[2]*fwd[0]-right[0]*fwd[2],
                        right[0]*fwd[1]-right[1]*fwd[0] };

        /* L2: CPU fork-join pre-pass for this frame. */
        prep_ctx.t = t;
        tp_dispatch_batch(tp, items, PREP_N);
        fprintf(stderr, "[dbg] frame %d: after tp_dispatch_batch\n", frame);

        /* L0: publish camera/light state to the cascade dispatch. */
        rc_set_camera(cam_pos, fwd, right, up, fov, aspect, t, (GLuint)frame);
        rc_set_light(light_pos, light_color, light_intensity, max_steps);
        fprintf(stderr, "[dbg] frame %d: after rc_set\n", frame);

        /* L6: run the full Radiance Cascades + shading pipeline. */
        fprintf(stderr, "[dbg] frame %d: bind fbo\n", frame);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glGetError(); /* clear any stale error before the 5-pass dispatch */
        fprintf(stderr, "[dbg] frame %d: dispatch begin\n", frame);
        dispatch_radiance_cascades(&progs, width, height);
        fprintf(stderr, "[dbg] frame %d: dispatch end\n", frame);
        {
            GLenum e = glGetError();
            fprintf(stderr, "[frame %d] glGetError after 5-pass dispatch: "
                            "0x%X (%s)\n", frame, (unsigned)e,
                            e == GL_NO_ERROR ? "GL_NO_ERROR" : "GL_ERROR");
        }
        /* Dump output for the first and last frame so we can confirm the
         * GI/shading produced real (non-zero, non-NaN) values. Per-pass
         * glGetError granularity would require editing rc_dispatch.c,
         * which is intentionally left unchanged. */
        if (frame == 0 || frame == frames - 1) {
            fprintf(stderr, "[dbg] frame %d: debug_dump begin\n", frame);
            debug_dump(fbo, ssbo_c0, width, height);
            fprintf(stderr, "[dbg] frame %d: debug_dump end\n", frame);
        }

        /* L7: read back + encode. The FBO is bound so glReadPixels
         * reads the shaded output texture. */
        fprintf(stderr, "[dbg] frame %d: vc_capture begin\n", frame);
        vc_capture_frame(vc);
        fprintf(stderr, "[dbg] frame %d: vc_capture end\n", frame);

        if (gl_context_frame_begin(&ctx)) break; /* window close requested */
    }

    fprintf(stderr, "Done. Output: %s (frames in %s/)\n", out_path, out_dir);

    /* ── Cleanup (reverse of init) ── */
    tp_destroy(tp);
    vc_destroy(vc);
    glDeleteProgram(progs.prog_probe_raymarch);
    glDeleteProgram(progs.prog_merge_c3_c2);
    glDeleteProgram(progs.prog_merge_c2_c1);
    glDeleteProgram(progs.prog_merge_c1_c0);
    glDeleteProgram(progs.prog_main_shade);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &out_tex);
    glDeleteBuffers(1, &ssbo_scene);
    glDeleteBuffers(1, &ssbo_c0);
    glDeleteBuffers(1, &ssbo_c1);
    glDeleteBuffers(1, &ssbo_c2);
    glDeleteBuffers(1, &ssbo_c3);
    glDeleteBuffers(1, &ssbo_probe);
    rc_probe_meta_destroy(meta);
    arena_destroy(arena);
    scene_destroy(scene);
    gl_context_destroy(&ctx);
    return 0;

fail_tp:    tp_destroy(tp);
fail_vc:    vc_destroy(vc);
fail_progs: /* programs cleaned up below if any linked */
    if (progs.prog_probe_raymarch) glDeleteProgram(progs.prog_probe_raymarch);
    if (progs.prog_merge_c3_c2)    glDeleteProgram(progs.prog_merge_c3_c2);
    if (progs.prog_merge_c2_c1)    glDeleteProgram(progs.prog_merge_c2_c1);
    if (progs.prog_merge_c1_c0)    glDeleteProgram(progs.prog_merge_c1_c0);
    if (progs.prog_main_shade)     glDeleteProgram(progs.prog_main_shade);
fail_fbo:   if (fbo) glDeleteFramebuffers(1, &fbo);
            if (out_tex) glDeleteTextures(1, &out_tex);
fail_ssbo:  if (ssbo_scene) glDeleteBuffers(1, &ssbo_scene);
            if (ssbo_c0) glDeleteBuffers(1, &ssbo_c0);
            if (ssbo_c1) glDeleteBuffers(1, &ssbo_c1);
            if (ssbo_c2) glDeleteBuffers(1, &ssbo_c2);
            if (ssbo_c3) glDeleteBuffers(1, &ssbo_c3);
            if (ssbo_probe) glDeleteBuffers(1, &ssbo_probe);
fail_meta:  rc_probe_meta_destroy(meta);
fail_arena: arena_destroy(arena);
fail_scene: scene_destroy(scene);
fail_ctx:   gl_context_destroy(&ctx);
    return 1;
}
