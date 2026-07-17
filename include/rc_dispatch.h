#ifndef RC_DISPATCH_H
#define RC_DISPATCH_H
/* rc_dispatch.h — Host-side dispatch of the five Radiance Cascades
 * passes per frame (Listing 9.5).
 *
 * Pass order (each followed by the MINIMUM required barrier):
 *   1. probe raymarch  -> fills C3
 *   2. merge C3 -> C2
 *   3. merge C2 -> C1
 *   4. merge C1 -> C0
 *   5. main shading    -> reads C0, writes output image
 */
#include <GLES3/gl32.h>

typedef struct {
    GLuint prog_probe_raymarch; /* rc_probe_raymarch.comp */
    GLuint prog_merge_c3_c2;    /* rc_merge_c3_to_c2.comp */
    GLuint prog_merge_c2_c1;    /* rc_merge_c2_to_c1.comp */
    GLuint prog_merge_c1_c0;    /* rc_merge_c1_to_c0.comp */
    GLuint prog_main_shade;     /* main_with_cascades.comp */
} RCPrograms;

/* Shared cascade params, set by the orchestrator before each frame. */
void rc_set_light(float pos[3], float color[3], float intensity, int max_steps);
void rc_set_camera(float cam_pos[3], float cam_dir[3], float cam_right[3],
                   float cam_up[3], float fov, float aspect,
                   float time, GLuint frame_idx);

/* Upload whatever cascade/camera uniforms exist on `prog` (skips any
 * that were optimized out). */
void rc_uniforms_upload(GLuint prog);

/* Dispatch the five passes with correct memory barriers. */
void dispatch_radiance_cascades(const RCPrograms *progs, int width, int height);

#endif /* RC_DISPATCH_H */
