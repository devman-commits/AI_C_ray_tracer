/* video_capture.c — Double-buffered PBO readback + JPEG encode
 * + FFmpeg pipe handoff (Listing 9.1).
 *
 * Compile: gcc -O3 -c video_capture.c
 * Link: -lGLESv2
 * Plus stb_image_write.h as a single-header include. The
 * STB_IMAGE_WRITE_IMPLEMENTATION definition lives in stb_impl.c so it
 * is compiled into exactly one translation unit.
 */
#include "video_capture.h"
#include "stb_image_write.h"
#include <GLES3/gl32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* Open a popen() pipe to FFmpeg for H.264 MP4 output.
 * The pipe accepts MJPEG on stdin and produces out.mp4. */
FILE *open_ffmpeg_pipe_h264(const char *out_path, int w, int h, int fps) {
    (void)w; (void)h; /* dimensions handled by FFmpeg scale filter */
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y -f image2pipe -vcodec mjpeg -r %d -i - "
        "-c:v libx264 -preset slow -crf 18 -pix_fmt yuv420p "
        "-vf \"scale=trunc(iw/2)*2:trunc(ih/2)*2\" "
        "%s",
        fps, out_path);
    FILE *p = popen(cmd, "w");
    if (!p) { perror("popen(ffmpeg)"); return NULL; }
    setvbuf(p, NULL, _IOLBF, 0);
    return p;
}

/* Alternative: open a pipe for anti-aliased GIF output. */
FILE *open_ffmpeg_pipe_gif(const char *out_path, int w, int h, int fps) {
    (void)w; (void)h;
    char cmd[1024];
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y -f image2pipe -vcodec mjpeg -r %d -i - "
        "-vf \"scale=trunc(iw/2)*2:trunc(ih/2)*2,split[s0][s1];"
        "[s0]palettegen=max_colors=256[p];"
        "[s1][p]paletteuse=dither=bayer:bayer_scale=5\" "
        "-loop 0 %s",
        fps, out_path);
    return popen(cmd, "w");
}

VideoCapture *vc_create(int w, int h, const char *out_dir,
                        const char *out_path, int fps,
                        VC_Mode mode) {
    VideoCapture *vc = calloc(1, sizeof(*vc));
    if (!vc) return NULL;
    vc->width = w;
    vc->height = h;
    vc->current = 0;
    vc->frame_idx = 0;
    strncpy(vc->out_dir, out_dir, sizeof(vc->out_dir) - 1);
    /* Allocate 2 PBOs for double-buffering. The output texture is
     * RGBA8 (4 bytes/pixel); glReadPixels must read GL_RGBA, so each
     * PBO holds one frame of RGBA data: w * h * 4 bytes. We convert
     * to RGB (w*h*3) into cpu_buffer before JPEG encode. */
    glGenBuffers(2, vc->pbos);
    for (int i = 0; i < 2; i++) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, vc->pbos[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, (size_t)w * h * 4, NULL, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    vc->cpu_buffer = malloc(w * h * 3);
    if (!vc->cpu_buffer) {
        glDeleteBuffers(2, vc->pbos);
        free(vc);
        return NULL;
    }
    if (mode == VC_H264) {
        vc->ffmpeg_pipe = open_ffmpeg_pipe_h264(out_path, w, h, fps);
    } else {
        vc->ffmpeg_pipe = open_ffmpeg_pipe_gif(out_path, w, h, fps);
    }
    if (!vc->ffmpeg_pipe) {
        free(vc->cpu_buffer);
        glDeleteBuffers(2, vc->pbos);
        free(vc);
        return NULL;
    }
    return vc;
}

/* Capture one frame. Called AFTER glDispatchCompute + glMemoryBarrier,
 * so the framebuffer is fully written. */
void vc_capture_frame(VideoCapture *vc) {
    int w = vc->width, h = vc->height;
    int cur = vc->current;
    int prev = 1 - cur;
    /* Bind the current PBO and issue the async readback. With a PBO
     * bound, glReadPixels does NOT block: it issues the DMA transfer
     * and returns immediately. The data will be available when we map
     * the PBO on the NEXT frame (giving the GPU a full frame to
     * complete the transfer). The output texture is RGBA8, so we read
     * GL_RGBA (the only format guaranteed portable for an RGBA8
     * attachment in GLES3). */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, vc->pbos[cur]);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, (void *)0);
    /* Process the PREVIOUS frame's PBO (now guaranteed complete).
     * We omit GL_MAP_UNSYNCHRONIZED_BIT so the map blocks until that
     * async readback has actually finished — otherwise we could copy
     * half-written pixels. */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, vc->pbos[prev]);
    void *mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0,
                                    (size_t)w * h * 4, GL_MAP_READ_BIT);
    if (mapped) {
        /* Convert RGBA (readback) -> RGB (JPEG encoder). */
        const unsigned char *src = (const unsigned char *)mapped;
        unsigned char *dst = vc->cpu_buffer;
        for (int p = 0; p < w * h; p++) {
            dst[p * 3 + 0] = src[p * 4 + 0];
            dst[p * 3 + 1] = src[p * 4 + 1];
            dst[p * 3 + 2] = src[p * 4 + 2];
        }
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    /* Encode the previous frame as JPEG and stream it to FFmpeg.
     * Skip frame 0 (no previous data has been read back yet). */
    if (vc->frame_idx > 0) {
        stbi_write_jpg_to_func(
            (stbi_write_func *)fwrite_jpeg_to_pipe,
            vc->ffmpeg_pipe,
            w, h, 3, vc->cpu_buffer, 90 /* quality 90 */);
        /* ALSO write a sequential JPEG to disk for debugging. */
        char fname[512];
        snprintf(fname, sizeof(fname), "%s/frame_%06u.jpg",
                 vc->out_dir, vc->frame_idx);
        stbi_write_jpg(fname, w, h, 3, vc->cpu_buffer, 90);
    }
    /* Advance the buffer index and frame counter. */
    vc->current = 1 - vc->current;
    vc->frame_idx++;
}

/* stbi_write_func callback: writes encoded JPEG bytes to FFmpeg stdin. */
void fwrite_jpeg_to_pipe(void *context, void *data, int size) {
    FILE *pipe = (FILE *)context;
    size_t written = fwrite(data, 1, (size_t)size, pipe);
    if (written != (size_t)size) {
        perror("fwrite(ffmpeg)");
    }
}

/* Cleanup: flush the pipe, close it, free all resources. */
void vc_destroy(VideoCapture *vc) {
    if (!vc) return;
    if (vc->ffmpeg_pipe) {
        fflush(vc->ffmpeg_pipe);
        int rc = pclose(vc->ffmpeg_pipe);
        if (rc != 0) {
            fprintf(stderr, "FFmpeg exited with status %d\n", rc);
        }
    }
    glDeleteBuffers(2, vc->pbos);
    free(vc->cpu_buffer);
    free(vc);
}
