#ifndef UNIFORMS_H
#define UNIFORMS_H
/* uniforms.h — Uniform query and per-frame upload for the compute
 * shader camera/light/time block (Chapter 07.2, Listing 7.2).
 *
 * Uniforms are small per-dispatch values. Locations are queried ONCE
 * at init (cached); uploading per-frame is needlessly slow otherwise.
 */
#include <GLES3/gl32.h>

typedef struct {
    GLint loc_cam_pos;   /* vec3 u_cam_pos */
    GLint loc_cam_dir;   /* vec3 u_cam_dir */
    GLint loc_cam_right; /* vec3 u_cam_right */
    GLint loc_cam_up;    /* vec3 u_cam_up */
    GLint loc_light_pos; /* vec3 u_light_pos */
    GLint loc_light_color; /* vec3 u_light_color */
    GLint loc_light_intensity; /* float u_light_intensity */
    GLint loc_time;      /* float u_time */
    GLint loc_frame_idx; /* uint u_frame_idx */
    GLint loc_max_steps; /* int u_max_steps */
    GLint loc_fov;       /* float u_fov */
    GLint loc_aspect;    /* float u_aspect */
} Uniforms;

/* Query all uniform locations at init time. Call ONCE after the
 * program is linked. Cache the Uniforms struct; never re-query. */
Uniforms uniforms_query(GLuint prog);

/* Per-frame uniform upload. Call after glUseProgram, before
 * glDispatchCompute. Silently skips locations optimized out (-1). */
void uniforms_upload(GLuint prog, const Uniforms *u,
                     float cam_pos[3], float cam_dir[3],
                     float cam_right[3], float cam_up[3],
                     float light_pos[3], float light_color[3],
                     float light_intensity, float fov, float aspect,
                     float time, GLuint frame_idx, int max_steps);

/* Uniform Buffer Object alternative: a single std140 block holding
 * all per-frame data. Faster when the block exceeds ~256 bytes;
 * for the 64-byte camera+light+time block, plain glUniform is faster
 * due to lower per-call driver overhead. */
typedef struct {
    float cam_pos[4]; /* std140 pads vec3 to vec4 (16 bytes) */
    float cam_dir[4]; /* std140 pads vec3 to vec4 */
    float cam_right[4];
    float cam_up[4];
    float light_pos[4];
    float light_color[4];
    float time;        /* 4 bytes */
    float fov;
    float aspect;
    float light_intensity;
    float _pad0;             /* pad to 16-byte boundary */
    GLuint frame_idx;
    GLuint max_steps;
    GLuint _pad1[2];
} UniformBlock; /* Total: 112 bytes — two cache lines */

GLuint ubo_create(const UniformBlock *initial, GLuint binding);

#endif /* UNIFORMS_H */
