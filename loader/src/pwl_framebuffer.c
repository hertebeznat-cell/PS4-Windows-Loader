#include "pwl_framebuffer.h"

#define PIXEL_BYTES 4U

pwl_status_t pwl_framebuffer_required_size(size_t width, size_t height,
                                          size_t stride, size_t *byte_length) {
    size_t row_bytes;

    if (byte_length == NULL)
        return PWL_ERR_INVALID_ARGUMENT;
    *byte_length = 0;
    if (width == 0 || height == 0 || width > SIZE_MAX / PIXEL_BYTES)
        return PWL_ERR_INVALID_ARGUMENT;
    row_bytes = width * PIXEL_BYTES;
    if (stride < row_bytes || height - 1 > (SIZE_MAX - row_bytes) / stride)
        return PWL_ERR_INVALID_ARGUMENT;

    *byte_length = (height - 1) * stride + row_bytes;
    return PWL_OK;
}

static pwl_status_t validate_framebuffer(const pwl_framebuffer_view_t *fb) {
    size_t needed;
    pwl_status_t status;

    if (fb == NULL || fb->pixels == NULL)
        return PWL_ERR_INVALID_ARGUMENT;
    if (fb->format != PWL_FRAMEBUFFER_RGBA8888 && fb->format != PWL_FRAMEBUFFER_BGRA8888)
        return PWL_ERR_UNSUPPORTED;
    status = pwl_framebuffer_required_size(fb->width, fb->height, fb->stride, &needed);
    if (status != PWL_OK)
        return status;
    return fb->byte_length < needed ? PWL_ERR_BUFFER_TOO_SMALL : PWL_OK;
}

static int contains_rect(const pwl_framebuffer_view_t *fb, size_t x, size_t y,
                         size_t width, size_t height) {
    return x <= fb->width && width <= fb->width - x
        && y <= fb->height && height <= fb->height - y;
}

pwl_status_t pwl_framebuffer_fill_rect(const pwl_framebuffer_view_t *framebuffer,
                                      size_t x, size_t y, size_t width,
                                      size_t height, pwl_rgba8_t color) {
    size_t stride, row, col;
    unsigned char *pixels;
    unsigned char first, third;
    pwl_status_t status = validate_framebuffer(framebuffer);

    if (status != PWL_OK)
        return status;
    if (!contains_rect(framebuffer, x, y, width, height))
        return PWL_ERR_INVALID_ARGUMENT;
    if (width == 0 || height == 0)
        return PWL_OK;

    pixels = framebuffer->pixels;
    stride = framebuffer->stride;
    first = framebuffer->format == PWL_FRAMEBUFFER_RGBA8888 ? color.red : color.blue;
    third = framebuffer->format == PWL_FRAMEBUFFER_RGBA8888 ? color.blue : color.red;

    for (row = 0; row < height; ++row) {
        unsigned char *pixel = pixels + (y + row) * stride + x * PIXEL_BYTES;
        for (col = 0; col < width; ++col) {
            pixel[0] = first;
            pixel[1] = color.green;
            pixel[2] = third;
            pixel[3] = color.alpha;
            pixel += PIXEL_BYTES;
        }
    }
    return PWL_OK;
}

pwl_status_t pwl_framebuffer_put_pixel(const pwl_framebuffer_view_t *framebuffer,
                                      size_t x, size_t y, pwl_rgba8_t color) {
    return pwl_framebuffer_fill_rect(framebuffer, x, y, 1, 1, color);
}

pwl_status_t pwl_framebuffer_copy_rect(const pwl_framebuffer_view_t *destination,
                                      size_t dst_x, size_t dst_y,
                                      const pwl_framebuffer_view_t *source,
                                      size_t src_x, size_t src_y,
                                      size_t width, size_t height) {
    size_t row, col, src_stride, dst_stride;
    unsigned char *dst_pixels;
    const unsigned char *src_pixels;
    int reverse_rows = 0, reverse_cols = 0, swap;
    pwl_status_t status = validate_framebuffer(source);

    if (status != PWL_OK)
        return status;
    status = validate_framebuffer(destination);
    if (status != PWL_OK)
        return status;
    if (!contains_rect(source, src_x, src_y, width, height)
            || !contains_rect(destination, dst_x, dst_y, width, height))
        return PWL_ERR_INVALID_ARGUMENT;
    if (width == 0 || height == 0)
        return PWL_OK;

    src_pixels = source->pixels;
    src_stride = source->stride;
    dst_pixels = destination->pixels;
    dst_stride = destination->stride;
    swap = source->format != destination->format;
    if (src_pixels == dst_pixels) {
        if (src_stride != dst_stride)
            return PWL_ERR_UNSUPPORTED;
        reverse_rows = dst_y > src_y;
        reverse_cols = dst_y == src_y && dst_x > src_x;
    }

    for (row = 0; row < height; ++row) {
        size_t y = reverse_rows ? height - 1 - row : row;
        const unsigned char *from = src_pixels + (src_y + y) * src_stride
                                  + src_x * PIXEL_BYTES;
        unsigned char *to = dst_pixels + (dst_y + y) * dst_stride
                          + dst_x * PIXEL_BYTES;
        for (col = 0; col < width; ++col) {
            size_t x = (reverse_cols ? width - 1 - col : col) * PIXEL_BYTES;
            /* Read the entire pixel before writing, including exact aliasing. */
            unsigned char first = from[x], green = from[x + 1];
            unsigned char third = from[x + 2], alpha = from[x + 3];
            to[x] = swap ? third : first;
            to[x + 1] = green;
            to[x + 2] = swap ? first : third;
            to[x + 3] = alpha;
        }
    }
    return PWL_OK;
}
