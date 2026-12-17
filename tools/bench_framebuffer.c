/*
 * Host RAM benchmark for the portable framebuffer rectangle fill.
 *
 * cc -std=c11 -O3 -Wall -Wextra -Wpedantic -Werror -Iloader/include \
 *   loader/src/pwl_framebuffer.c tools/bench_framebuffer.c -o /tmp/bench_framebuffer
 * /tmp/bench_framebuffer [iterations]
 *
 * A POSIX host clock is used. This does not access display hardware,
 * measure rendered FPS or exercise any GPU/driver.
 */

#define _POSIX_C_SOURCE 200809L
#include "pwl_framebuffer.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WIDTH 1920U
#define HEIGHT 1080U
#define PIXEL_BYTES 4U
#define DEFAULT_ITERATIONS 200U
#define MAX_ITERATIONS 10000UL
#define PADDING_BYTE 0xa5U

static const pwl_rgba8_t colors[] = {
    {0x12, 0x34, 0x56, 0x78}, {0x21, 0x43, 0x65, 0x87}
};

static int parse_iterations(const char *text, unsigned int *iterations) {
    unsigned long count;
    if (*text == '\0' || text[strspn(text, "0123456789")] != '\0')
        return 0;
    errno = 0;
    count = strtoul(text, NULL, 10);
    if (errno == ERANGE || count == 0 || count > MAX_ITERATIONS)
        return 0;
    *iterations = (unsigned int)count;
    return 1;
}

static int verify_pixels(const pwl_framebuffer_view_t *view, pwl_rgba8_t color) {
    unsigned char expected[] = {color.red, color.green, color.blue, color.alpha};
    size_t row, col;
    if (view->format == PWL_FRAMEBUFFER_BGRA8888) {
        expected[0] = color.blue;
        expected[2] = color.red;
    }
    for (row = 0; row < view->height; ++row) {
        const unsigned char *data = view->pixels + row * view->stride;
        for (col = 0; col < view->width; ++col) {
            if (memcmp(data + col * PIXEL_BYTES, expected, sizeof expected) != 0)
                return 0;
        }
        for (col = view->width * PIXEL_BYTES; col < view->stride; ++col) {
            if (data[col] != PADDING_BYTE)
                return 0;
        }
    }
    return 1;
}

static int benchmark(pwl_framebuffer_format_t format, size_t padding,
                     unsigned int iterations) {
    const size_t stride = WIDTH * PIXEL_BYTES + padding;
    const size_t bytes = stride * HEIGHT;
    unsigned char *data = malloc(bytes);
    struct timespec begin, end;
    unsigned int i;
    double elapsed;
    int success = 0;
    const char *label = format == PWL_FRAMEBUFFER_RGBA8888 ? "RGBA8888" : "BGRA8888";
    pwl_framebuffer_view_t view = {data, bytes, WIDTH, HEIGHT, stride, format};

    if (data == NULL) {
        fprintf(stderr, "%s: could not allocate host buffer\n", label);
        return 0;
    }
    memset(data, PADDING_BYTE, bytes);
    /* Touch every row before measuring; only the fill loop is timed. */
    if (pwl_framebuffer_fill_rect(&view, 0, 0, WIDTH, HEIGHT, colors[1]) != PWL_OK) {
        fprintf(stderr, "%s: warm-up fill failed\n", label);
        goto finish;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &begin) != 0) {
        perror("clock_gettime");
        goto finish;
    }
    for (i = 0; i < iterations; ++i) {
        if (pwl_framebuffer_fill_rect(&view, 0, 0, WIDTH, HEIGHT,
                                      colors[i % 2U]) != PWL_OK) {
            fprintf(stderr, "%s: measured fill failed\n", label);
            goto finish;
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
        perror("clock_gettime");
        goto finish;
    }
    if (!verify_pixels(&view, colors[(iterations - 1U) % 2U])) {
        fprintf(stderr, "%s: wrong final pixels or modified row padding\n", label);
        goto finish;
    }
    elapsed = (double)(end.tv_sec - begin.tv_sec)
              + (double)(end.tv_nsec - begin.tv_nsec) / 1000000000.0;
    if (elapsed <= 0.0) {
        fprintf(stderr, "%s: nonpositive timing; no throughput reported\n", label);
        goto finish;
    }
    printf("%s %ux%u stride=%zu: %u fills, %.2f ms, %.1f MiB/s\n",
           label, WIDTH, HEIGHT, stride, iterations, elapsed * 1000.0,
           (double)WIDTH * HEIGHT * PIXEL_BYTES * iterations / (1048576.0 * elapsed));
    success = 1;

finish:
    free(data);
    return success;
}

int main(int argc, char **argv) {
    unsigned int iterations = DEFAULT_ITERATIONS;
    if (argc > 2 || (argc == 2 && !parse_iterations(argv[1], &iterations))) {
        fprintf(stderr, "Usage: %s [iterations: 1..%lu]\n", argv[0], MAX_ITERATIONS);
        return EXIT_FAILURE;
    }
    puts("Host RAM only; full-frame software fills, no GPU or FPS measurement.");
    if (!benchmark(PWL_FRAMEBUFFER_RGBA8888, 0, iterations)
        || !benchmark(PWL_FRAMEBUFFER_RGBA8888, 64, iterations)
        || !benchmark(PWL_FRAMEBUFFER_BGRA8888, 0, iterations)
        || !benchmark(PWL_FRAMEBUFFER_BGRA8888, 64, iterations))
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
