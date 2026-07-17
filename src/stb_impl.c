/* stb_impl.c — Provides the single translation unit that defines the
 * stb_image_write implementation (Chapter 10, 11.4: "Define
 * STB_IMAGE_WRITE_IMPLEMENTATION in EXACTLY ONE .c file").
 *
 * This is compiled unconditionally (it has no GL dependency) so that
 * both the GPU video-capture path and the CPU self-tests can link the
 * PNG/JPEG writer.
 */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
