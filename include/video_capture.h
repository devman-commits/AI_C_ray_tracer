#ifndef VIDEO_CAPTURE_H
#define VIDEO_CAPTURE_H
/* video_capture.h — Double-buffered PBO readback + JPEG encode +
 * FFmpeg pipe handoff (Chapter 10, Listing 9.1).
 *
 * L7 – Readback & Encode layer (Chapter 02). Pinned host buffer;
 * zero-copy handoff to FFmpeg stdin. NEVER call glReadPixels without a
 * PBO bound — the synchronous stall costs 8–12 ms/frame (11.3).
 */
#include <stdio.h>
#include <stdint.h>

typedef enum { VC_H264, VC_GIF } VC_Mode;

typedef struct {
    unsigned int pbos[2]; /* Double-buffered PBOs */
    int current;          /* 0 or 1: which PBO to read into */
    int width;
    int height;
    uint8_t *cpu_buffer;  /* Persistent CPU buffer for prev frame */
    FILE *ffmpeg_pipe;    /* popen() handle to FFmpeg stdin */
    uint32_t frame_idx;   /* Frame counter */
    char out_dir[256];    /* Directory for sequential JPEGs */
} VideoCapture;

/* Open a popen() pipe to FFmpeg for H.264 MP4 output (MJPEG stdin). */
FILE *open_ffmpeg_pipe_h264(const char *out_path, int w, int h, int fps);
/* Open a pipe for anti-aliased GIF output (palettegen/paletteuse). */
FILE *open_ffmpeg_pipe_gif(const char *out_path, int w, int h, int fps);

VideoCapture *vc_create(int w, int h, const char *out_dir,
                        const char *out_path, int fps, VC_Mode mode);

/* Capture one frame. Called AFTER dispatch + barrier, so the
 * framebuffer is fully written. Double-buffered: reads current PBO
 * (async), processes the PREVIOUS frame's PBO (now complete). */
void vc_capture_frame(VideoCapture *vc);

/* stbi_write_func callback: writes encoded JPEG bytes to FFmpeg stdin. */
void fwrite_jpeg_to_pipe(void *context, void *data, int size);

/* Cleanup: flush the pipe, close it, free all resources. */
void vc_destroy(VideoCapture *vc);

#endif /* VIDEO_CAPTURE_H */
