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

static void copy_convert(void) {
    unsigned char src[22], dst[23], expected[sizeof dst], saved[sizeof src];
    pwl_framebuffer_view_t from = {src + 1, 20, 2, 2, 12, PWL_FRAMEBUFFER_RGBA8888};
    pwl_framebuffer_view_t to = {dst + 1, 21, 2, 2, 13, PWL_FRAMEBUFFER_BGRA8888};
    const pwl_rgba8_t a = {0x13, 0x46, 0x98, 0xd1}, b = {0x48, 0x59, 0xea, 0x22};
    const unsigned char first[] = {0x98, 0x46, 0x13, 0xd1};
    const unsigned char second[] = {0xea, 0x59, 0x48, 0x22};

    memset(src, 0x11, sizeof src);
    memset(dst, 0x33, sizeof dst);
    memcpy(expected, dst, sizeof dst);
    assert(pwl_framebuffer_put_pixel(&from, 0, 0, a) == PWL_OK);
    assert(pwl_framebuffer_put_pixel(&from, 0, 1, b) == PWL_OK);
    memcpy(saved, src, sizeof src);
    assert(pwl_framebuffer_copy_rect(&to, 1, 0, &from, 0, 0, 1, 2) == PWL_OK);
    memcpy(expected + 5, first, sizeof first);
    memcpy(expected + 18, second, sizeof second);
    assert(memcmp(dst, expected, sizeof dst) == 0);
    assert(memcmp(src, saved, sizeof src) == 0);

    /* Reverse the conversion into the same addressed pixels. */
    from = to;
    to.format = PWL_FRAMEBUFFER_RGBA8888;
    assert(pwl_framebuffer_copy_rect(&to, 1, 0, &from, 1, 0, 1, 2) == PWL_OK);
    assert(dst[5] == a.red && dst[6] == a.green && dst[7] == a.blue && dst[8] == a.alpha);
    assert(dst[18] == b.red && dst[19] == b.green && dst[20] == b.blue && dst[21] == b.alpha);
}

static void copy_overlap(void) {
    enum { ROWS = 3, COLS = 4, STRIDE = 19 };
    unsigned char bytes[ROWS * STRIDE], saved[sizeof bytes], expected[sizeof bytes];
    const pwl_framebuffer_view_t fb = {
        bytes, sizeof bytes, COLS, ROWS, STRIDE, PWL_FRAMEBUFFER_RGBA8888
    };
    size_t width, height, src_x, src_y, dst_x, dst_y, row, i;

    for (i = 0; i < sizeof saved; ++i)
        saved[i] = (unsigned char)i;
    for (height = 1; height <= ROWS; ++height)
        for (width = 1; width <= COLS; ++width)
            for (src_y = 0; src_y <= ROWS - height; ++src_y)
                for (src_x = 0; src_x <= COLS - width; ++src_x)
                    for (dst_y = 0; dst_y <= ROWS - height; ++dst_y)
                        for (dst_x = 0; dst_x <= COLS - width; ++dst_x) {
                            memcpy(bytes, saved, sizeof bytes);
                            memcpy(expected, saved, sizeof expected);
                            for (row = 0; row < height; ++row)
                                memcpy(expected + (dst_y + row) * STRIDE + 4 * dst_x,
                                       saved + (src_y + row) * STRIDE + 4 * src_x,
                                       4 * width);
                            assert(pwl_framebuffer_copy_rect(&fb, dst_x, dst_y, &fb,
                                                            src_x, src_y, width, height)
                                   == PWL_OK);
                            assert(memcmp(bytes, expected, sizeof bytes) == 0);
                        }
}

static void copy_rejections(void) {
    unsigned char bytes[24], saved[sizeof bytes];
    const pwl_framebuffer_view_t fb = {
        bytes, sizeof bytes, 2, 2, 8, PWL_FRAMEBUFFER_RGBA8888
    };
    pwl_framebuffer_view_t other = fb;

    memset(bytes, 0xfa, sizeof bytes);
    memcpy(saved, bytes, sizeof bytes);
    other.stride = 12;
    assert(pwl_framebuffer_copy_rect(&fb, 0, 0, &other, 0, 0, 1, 1) == PWL_ERR_UNSUPPORTED);
    other = fb;
    other.byte_length = 15;
    assert(pwl_framebuffer_copy_rect(&fb, 0, 0, &other, 0, 0, 1, 1) ==
           PWL_ERR_BUFFER_TOO_SMALL);
    assert(pwl_framebuffer_copy_rect(&other, 0, 0, &fb, 0, 0, 1, 1) ==
           PWL_ERR_BUFFER_TOO_SMALL);
    assert(pwl_framebuffer_copy_rect(&fb, 0, 0, &fb, 1, 0, 2, 1) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_copy_rect(&fb, 0, 1, &fb, 0, 0, 1, 2) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_copy_rect(&fb, 0, 0, &fb, SIZE_MAX, 0, 1, 1) ==
           PWL_ERR_INVALID_ARGUMENT);
    assert(pwl_framebuffer_copy_rect(&fb, 2, 0, &fb, 1, 0, 0, 2) == PWL_OK);
    assert(memcmp(bytes, saved, sizeof bytes) == 0);
}

int main(void) {
    layout();
    format_and_stride();
    rejected_writes();
    copy_convert();
    copy_overlap();
    copy_rejections();
    puts("portable framebuffer tests passed");
    return 0;
}
