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

pwl_status_t pwl_framebuffer_fill_rect(const pwl_framebuffer_view_t *framebuffer,
                                      size_t x, size_t y, size_t width,
                                      size_t height, pwl_rgba8_t color) {
    size_t needed, stride, row, col;
    unsigned char *pixels;
    unsigned char first, third;
    pwl_status_t status;

    if (framebuffer == NULL || framebuffer->pixels == NULL)
        return PWL_ERR_INVALID_ARGUMENT;
    switch (framebuffer->format) {
    case PWL_FRAMEBUFFER_RGBA8888:
        first = color.red;
        third = color.blue;
        break;
    case PWL_FRAMEBUFFER_BGRA8888:
        first = color.blue;
        third = color.red;
        break;
    default:
        return PWL_ERR_UNSUPPORTED;
    }

    pixels = framebuffer->pixels;
    stride = framebuffer->stride;
    status = pwl_framebuffer_required_size(framebuffer->width,
                                           framebuffer->height, stride, &needed);
    if (status != PWL_OK)
        return status;
    if (framebuffer->byte_length < needed)
        return PWL_ERR_BUFFER_TOO_SMALL;
    if (x > framebuffer->width || width > framebuffer->width - x
            || y > framebuffer->height || height > framebuffer->height - y)
        return PWL_ERR_INVALID_ARGUMENT;
    if (width == 0 || height == 0)
        return PWL_OK;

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
