/* rc_dispatch.c — Host-side dispatch of the five Radiance Cascades
 * passes per frame (Listing 9.5).
 *
 * Compile: gcc -O3 -c rc_dispatch.c
 * Link: -lGLESv2
 */
#include "rc_dispatch.h"
#include "radiance_cascades.h" /* RC_PROBE_WG_X/Y/Z, RC_PROBE_COUNT */
#include <string.h>

/* Program objects for each pass. Compiled at init time via
 * compute_program_create() from Chapter 7. */

/* Uniform cache for the cascade programs (camera, light, time). */
static float g_light_pos[3];
static float g_light_color[3];
static float g_light_intensity;
static int   g_max_steps;
static float g_cam_pos[3];
static float g_cam_dir[3];
static float g_cam_right[3];
static float g_cam_up[3];
static float g_fov;
static float g_aspect;
static float g_time;
static GLuint g_frame_idx;

void rc_set_light(float pos[3], float color[3], float intensity, int max_steps) {
    memcpy(g_light_pos, pos, sizeof(g_light_pos));
    memcpy(g_light_color, color, sizeof(g_light_color));
    g_light_intensity = intensity;
    g_max_steps = max_steps;
}

void rc_set_camera(float cam_pos[3], float cam_dir[3], float cam_right[3],
                   float cam_up[3], float fov, float aspect,
                   float time, GLuint frame_idx) {
    memcpy(g_cam_pos, cam_pos, sizeof(g_cam_pos));
    memcpy(g_cam_dir, cam_dir, sizeof(g_cam_dir));
    memcpy(g_cam_right, cam_right, sizeof(g_cam_right));
    memcpy(g_cam_up, cam_up, sizeof(g_cam_up));
    g_fov = fov;
    g_aspect = aspect;
    g_time = time;
    g_frame_idx = frame_idx;
}

/* Upload whatever cascade/camera uniforms exist on `prog`. */
void rc_uniforms_upload(GLuint prog) {
    GLint l;
    l = glGetUniformLocation(prog, "u_light_pos");
    if (l >= 0) glUniform3f(l, g_light_pos[0], g_light_pos[1], g_light_pos[2]);
    l = glGetUniformLocation(prog, "u_light_color");
    if (l >= 0) glUniform3f(l, g_light_color[0], g_light_color[1], g_light_color[2]);
    l = glGetUniformLocation(prog, "u_light_intensity");
    if (l >= 0) glUniform1f(l, g_light_intensity);
    l = glGetUniformLocation(prog, "u_max_steps");
    if (l >= 0) glUniform1i(l, g_max_steps);
    l = glGetUniformLocation(prog, "u_cam_pos");
    if (l >= 0) glUniform3f(l, g_cam_pos[0], g_cam_pos[1], g_cam_pos[2]);
    l = glGetUniformLocation(prog, "u_cam_dir");
    if (l >= 0) glUniform3f(l, g_cam_dir[0], g_cam_dir[1], g_cam_dir[2]);
    l = glGetUniformLocation(prog, "u_cam_right");
    if (l >= 0) glUniform3f(l, g_cam_right[0], g_cam_right[1], g_cam_right[2]);
    l = glGetUniformLocation(prog, "u_cam_up");
    if (l >= 0) glUniform3f(l, g_cam_up[0], g_cam_up[1], g_cam_up[2]);
    l = glGetUniformLocation(prog, "u_fov");
    if (l >= 0) glUniform1f(l, g_fov);
    l = glGetUniformLocation(prog, "u_aspect");
    if (l >= 0) glUniform1f(l, g_aspect);
    l = glGetUniformLocation(prog, "u_time");
    if (l >= 0) glUniform1f(l, g_time);
    l = glGetUniformLocation(prog, "u_frame_idx");
    if (l >= 0) glUniform1ui(l, g_frame_idx);
}

void dispatch_radiance_cascades(const RCPrograms *progs, int width, int height) {
    /* Pass 1: Probe raymarch — fills C3.
     * Workgroup: 256 threads, dispatched as (1, 1, 128) = 32768
     * invocations = one per probe (2048 probes * 16x overprovisioning
     * for future expansion; only the first 2048 are used). */
    glUseProgram(progs->prog_probe_raymarch);
    rc_uniforms_upload(progs->prog_probe_raymarch);
    glDispatchCompute(RC_PROBE_WG_X, RC_PROBE_WG_Y, RC_PROBE_WG_Z);
    /* C3 SSBO was written; C2/C1/C0 SSBOs not yet read by this pass.
     * Barrier: GL_SHADER_STORAGE_BARRIER_BIT makes C3 writes visible
     * to the next pass that reads C3. */
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    /* Pass 2: Merge C3 -> C2. One invocation per probe. */
    glUseProgram(progs->prog_merge_c3_c2);
    rc_uniforms_upload(progs->prog_merge_c3_c2);
    glDispatchCompute(RC_PROBE_WG_X, RC_PROBE_WG_Y, RC_PROBE_WG_Z);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    /* Pass 3: Merge C2 -> C1. */
    glUseProgram(progs->prog_merge_c2_c1);
    rc_uniforms_upload(progs->prog_merge_c2_c1);
    glDispatchCompute(RC_PROBE_WG_X, RC_PROBE_WG_Y, RC_PROBE_WG_Z);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    /* Pass 4: Merge C1 -> C0. */
    glUseProgram(progs->prog_merge_c1_c0);
    rc_uniforms_upload(progs->prog_merge_c1_c0);
    glDispatchCompute(RC_PROBE_WG_X, RC_PROBE_WG_Y, RC_PROBE_WG_Z);
    /* C0 is now fully merged. The final gather (in main) reads C0 AND
     * writes to the output image. So we need BOTH bits. */
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT |
                    GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

    /* Pass 5: Main shading pass (final gather integrated).
     * Dispatched as (ceil(W/16), ceil(H/16), 1) to cover the framebuffer.
     * This pass reads C0 + scene SSBOs and writes u_output_img. */
    glUseProgram(progs->prog_main_shade);
    rc_uniforms_upload(progs->prog_main_shade);
    glDispatchCompute((GLuint)((width + 15) / 16),
                      (GLuint)((height + 15) / 16), 1);
    /* Final barrier before PBO readback. The main pass wrote out_tex via
     * imageStore (image unit 0) while the SAME texture is attached to the
     * FBO we read back from. We therefore need BOTH the image-access bit
     * (imageStore -> texture visibility) AND the framebuffer bit
     * (image write -> FBO readback visibility), plus the pixel-buffer bit
     * for the PBO glReadPixels. */
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
                    GL_FRAMEBUFFER_BARRIER_BIT |
                    GL_TEXTURE_FETCH_BARRIER_BIT |
                    GL_PIXEL_BUFFER_BARRIER_BIT);
}
