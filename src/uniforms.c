/* uniforms.c — Uniform query and per-frame upload (Listing 7.2).
 *
 * Compile: gcc -O3 -c uniforms.c
 * Link: -lGLESv2
 */
#include "uniforms.h"

/* Query all uniform locations at init time. Call ONCE after the
 * program is linked. Cache the Uniforms struct; never re-query. */
Uniforms uniforms_query(GLuint prog) {
    Uniforms u;
    u.loc_cam_pos = glGetUniformLocation(prog, "u_cam_pos");
    u.loc_cam_dir = glGetUniformLocation(prog, "u_cam_dir");
    u.loc_cam_right = glGetUniformLocation(prog, "u_cam_right");
    u.loc_cam_up = glGetUniformLocation(prog, "u_cam_up");
    u.loc_light_pos = glGetUniformLocation(prog, "u_light_pos");
    u.loc_light_color = glGetUniformLocation(prog, "u_light_color");
    u.loc_light_intensity = glGetUniformLocation(prog, "u_light_intensity");
    u.loc_time = glGetUniformLocation(prog, "u_time");
    u.loc_frame_idx = glGetUniformLocation(prog, "u_frame_idx");
    u.loc_max_steps = glGetUniformLocation(prog, "u_max_steps");
    u.loc_fov = glGetUniformLocation(prog, "u_fov");
    u.loc_aspect = glGetUniformLocation(prog, "u_aspect");
    return u;
}

/* Per-frame uniform upload. Call after glUseProgram, before
 * glDispatchCompute. */
void uniforms_upload(GLuint prog, const Uniforms *u,
                     float cam_pos[3], float cam_dir[3],
                     float cam_right[3], float cam_up[3],
                     float light_pos[3], float light_color[3],
                     float light_intensity, float fov, float aspect,
                     float time, GLuint frame_idx, int max_steps) {
    (void)prog;
    /* glUniform3f: upload a single vec3. Note: location -1 means
     * the uniform was optimized out by the compiler; silently skip. */
    if (u->loc_cam_pos >= 0)
        glUniform3f(u->loc_cam_pos, cam_pos[0], cam_pos[1], cam_pos[2]);
    if (u->loc_cam_dir >= 0)
        glUniform3f(u->loc_cam_dir, cam_dir[0], cam_dir[1], cam_dir[2]);
    if (u->loc_cam_right >= 0)
        glUniform3f(u->loc_cam_right, cam_right[0], cam_right[1], cam_right[2]);
    if (u->loc_cam_up >= 0)
        glUniform3f(u->loc_cam_up, cam_up[0], cam_up[1], cam_up[2]);
    if (u->loc_light_pos >= 0)
        glUniform3f(u->loc_light_pos, light_pos[0], light_pos[1], light_pos[2]);
    if (u->loc_light_color >= 0)
        glUniform3f(u->loc_light_color, light_color[0], light_color[1], light_color[2]);
    if (u->loc_light_intensity >= 0)
        glUniform1f(u->loc_light_intensity, light_intensity);
    if (u->loc_fov >= 0)
        glUniform1f(u->loc_fov, fov);
    if (u->loc_aspect >= 0)
        glUniform1f(u->loc_aspect, aspect);
    if (u->loc_time >= 0)
        glUniform1f(u->loc_time, time);
    if (u->loc_frame_idx >= 0)
        glUniform1ui(u->loc_frame_idx, frame_idx);
    if (u->loc_max_steps >= 0)
        glUniform1i(u->loc_max_steps, max_steps);
}

/* Uniform Buffer Object alternative: a single std140 block holding
 * all per-frame data. Faster when the block exceeds ~256 bytes;
 * for the 64-byte camera+light+time block, plain glUniform is faster
 * due to lower per-call driver overhead. */
GLuint ubo_create(const UniformBlock *initial, GLuint binding) {
    GLuint buf = 0;
    glGenBuffers(1, &buf);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, buf);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(UniformBlock),
                 initial, GL_DYNAMIC_DRAW);
    return buf;
}
