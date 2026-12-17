#include "pwl_framebuffer.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void layout(void) {
    size_t needed = 99;
    assert(pwl_framebuffer_required_size(3, 2, 16, &needed) == PWL_OK);
    assert(needed == 28); /* Final row padding is not included. */
    assert(pwl_framebuffer_required_size(2, 1, SIZE_MAX, &needed) == PWL_OK);
    assert(needed == 8); /* The stride is unused for a single row. */
    assert(pwl_framebuffer_required_size(1, 2, SIZE_MAX - 4, &needed) == PWL_OK);
    assert(needed == SIZE_MAX);
    assert(pwl_framebuffer_required_size(1, 2, SIZE_MAX - 3, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(needed == 0);
    assert(pwl_framebuffer_required_size(1, SIZE_MAX, 4, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(SIZE_MAX / 4 + 1, 1, SIZE_MAX, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(3, 2, 11, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(1, 1, 0, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(0, 1, 4, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(1, 0, 4, &needed) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_required_size(1, 1, 4, NULL) ==
           PWL_ERR_INVALID_ARGUMENT);
}

static void format_and_stride(void) {
    /* Guard bytes and odd stride make unaligned and padding writes visible. */
    unsigned char bytes[31];
    unsigned char expected[sizeof bytes];
    const unsigned char rgba[] = {0x13, 0x46, 0x98, 0xd1};
    const unsigned char bgra[] = {0x98, 0x46, 0x13, 0xd1};
    const pwl_rgba8_t color = {0x13, 0x46, 0x98, 0xd1};
    pwl_framebuffer_view_t fb = {bytes + 1, 29, 3, 2, 17, PWL_FRAMEBUFFER_RGBA8888};

    memset(bytes, 0xcc, sizeof bytes);
    memset(expected, 0xcc, sizeof expected);
    assert(pwl_framebuffer_put_pixel(&fb, 2, 1, color) == PWL_OK);
    memcpy(expected + 26, rgba, sizeof rgba);
    assert(memcmp(bytes, expected, sizeof bytes) == 0);

    memset(bytes, 0xcc, sizeof bytes);
    memset(expected, 0xcc, sizeof expected);
    fb.format = PWL_FRAMEBUFFER_BGRA8888;
    assert(pwl_framebuffer_fill_rect(&fb, 1, 0, 2, 2, color) == PWL_OK);
    memcpy(expected + 5, bgra, sizeof bgra);
    memcpy(expected + 9, bgra, sizeof bgra);
    memcpy(expected + 22, bgra, sizeof bgra);
    memcpy(expected + 26, bgra, sizeof bgra);
    assert(memcmp(bytes, expected, sizeof bytes) == 0);
}

static void rejected_writes(void) {
    unsigned char bytes[8], expected[sizeof bytes];
    const pwl_rgba8_t color = {1, 2, 3, 4};
    pwl_framebuffer_view_t fb = {bytes, sizeof bytes, 2, 1, 8, PWL_FRAMEBUFFER_RGBA8888};

    memset(bytes, 0xcc, sizeof bytes);
    memset(expected, 0xcc, sizeof expected);
    assert(pwl_framebuffer_put_pixel(&fb, 2, 0, color) == PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_put_pixel(&fb, 0, 1, color) == PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_put_pixel(&fb, SIZE_MAX, 0, color) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_fill_rect(&fb, 1, 0, SIZE_MAX, 1, color) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_fill_rect(&fb, 1, 0, 2, 1, color) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_fill_rect(&fb, 0, 0, 1, SIZE_MAX, color) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_fill_rect(&fb, 2, 1, 0, 0, color) == PWL_OK);
    assert(pwl_framebuffer_fill_rect(&fb, 0, 0, 2, 0, color) == PWL_OK);
    assert(pwl_framebuffer_fill_rect(&fb, 3, 0, 0, 0, color) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_put_pixel(NULL, 0, 0, color) == PWL_ERR_INVALID_ARGUMENT);

    fb.byte_length = 7;
    assert(pwl_framebuffer_put_pixel(&fb, 0, 0, color) == PWL_ERR_BUFFER_TOO_SMALL);
    fb.byte_length = sizeof bytes;
    fb.format = (pwl_framebuffer_format_t)99;
    assert(pwl_framebuffer_put_pixel(&fb, 0, 0, color) == PWL_ERR_UNSUPPORTED);
    fb.format = PWL_FRAMEBUFFER_RGBA8888;
    fb.stride = 7;
    assert(pwl_framebuffer_put_pixel(&fb, 0, 0, color) == PWL_ERR_INVALID_ARGUMENT);
    fb.stride = 8;
    fb.pixels = NULL;
    assert(pwl_framebuffer_put_pixel(&fb, 0, 0, color) == PWL_ERR_INVALID_ARGUMENT);
    assert(memcmp(bytes, expected, sizeof bytes) == 0);
}

int main(void) {
    layout();
    format_and_stride();
    rejected_writes();
    puts("portable framebuffer tests passed");
    return 0;
}
