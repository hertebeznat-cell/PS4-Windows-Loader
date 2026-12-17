#ifndef PWL_FRAMEBUFFER_H
#define PWL_FRAMEBUFFER_H

#include "pwl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Byte order in memory at increasing addresses, independent of host endianness. */
typedef enum pwl_framebuffer_format {
    PWL_FRAMEBUFFER_RGBA8888 = 0,
    PWL_FRAMEBUFFER_BGRA8888 = 1
} pwl_framebuffer_format_t;

typedef struct pwl_rgba8 {
    uint8_t red, green, blue, alpha;
} pwl_rgba8_t;

/* A caller-owned writable byte buffer. No allocation, mapping or hardware I/O. */
typedef struct pwl_framebuffer_view {
    unsigned char *pixels;
    size_t byte_length;
    size_t width, height; /* Pixels, nonzero. */
    size_t stride;       /* Bytes from one row start to the next. */
    pwl_framebuffer_format_t format;
} pwl_framebuffer_view_t;

/*
 * Minimum buffer length for a valid four-byte layout. Padding after the last
 * row is not required. Invalid/overflowing layouts return INVALID_ARGUMENT
 * and set a non-NULL byte_length to zero.
 */
pwl_status_t pwl_framebuffer_required_size(size_t width, size_t height,
                                          size_t stride, size_t *byte_length);

/*
 * Replace pixels in a rectangle, including alpha; never blend or touch row
 * padding. The origin is at the top left. The rectangle must fit entirely
 * (no clipping); a zero side length is a no-op if both extents still fit.
 * Errors leave pixels unchanged. The caller must provide byte_length bytes
 * of writable storage at pixels.
 */
pwl_status_t pwl_framebuffer_fill_rect(const pwl_framebuffer_view_t *framebuffer,
                                      size_t x, size_t y, size_t width,
                                      size_t height, pwl_rgba8_t color);

pwl_status_t pwl_framebuffer_put_pixel(const pwl_framebuffer_view_t *framebuffer,
                                      size_t x, size_t y, pwl_rgba8_t color);

#ifdef __cplusplus
}
#endif

#endif
