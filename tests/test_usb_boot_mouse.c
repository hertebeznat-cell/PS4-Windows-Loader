/* Host-only report fixtures. No USB device is opened or sent input. */
#include "pwl_usb_boot_mouse.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); exit(1); \
} } while (0)

static void button_bits_and_extensions(void)
{
    uint8_t report[8] = {0, 0x7f, 0x81, 0x80, 0x80, 0x55, 0x44, 0xf8};
    pwl_usb_boot_mouse_motion_t motion;
    unsigned int bits;
    size_t size;

    for (size = 3; size <= sizeof(report); ++size) {
        for (bits = 0; bits < 256; ++bits) {
            report[0] = (uint8_t)bits;
            CHECK(pwl_usb_boot_mouse_decode(report, size, &motion) == PWL_OK);
            CHECK(motion.buttons == (bits & 7U));
            CHECK(motion.dx == 127 && motion.dy == -127);
        }
    }
}

static void all_displacement_encodings(void)
{
    uint8_t report[] = {7, 0, 0};
    pwl_usb_boot_mouse_motion_t motion;
    int value;

    for (value = -127; value <= 127; ++value) {
        report[1] = (uint8_t)value;
        report[2] = (uint8_t)-value;
        CHECK(pwl_usb_boot_mouse_decode(report, sizeof(report), &motion) == PWL_OK);
        CHECK(motion.dx == value && motion.dy == -value);
        CHECK(motion.buttons == 7U);
    }
}

static void rejected_reports_preserve_output(void)
{
    uint8_t report[9] = {7, 0, 1};
    pwl_usb_boot_mouse_motion_t motion = {0x57, 14, -31};
    size_t size;

    CHECK(pwl_usb_boot_mouse_decode(NULL, 3, &motion) == PWL_ERR_INVALID_ARGUMENT);
    CHECK(pwl_usb_boot_mouse_decode(report, 3, NULL) == PWL_ERR_INVALID_ARGUMENT);
    for (size = 0; size < 3; ++size)
        CHECK(pwl_usb_boot_mouse_decode(report, size, &motion) == PWL_ERR_INVALID_ARGUMENT);
    CHECK(pwl_usb_boot_mouse_decode(report, sizeof(report), &motion) ==
          PWL_ERR_INVALID_ARGUMENT);
    CHECK(pwl_usb_boot_mouse_decode(report, SIZE_MAX, &motion) ==
          PWL_ERR_INVALID_ARGUMENT);

    report[1] = 0x80;
    CHECK(pwl_usb_boot_mouse_decode(report, 3, &motion) == PWL_ERR_UNSUPPORTED);
    report[1] = 1;
    report[2] = 0x80;
    CHECK(pwl_usb_boot_mouse_decode(report, 3, &motion) == PWL_ERR_UNSUPPORTED);
    CHECK(motion.buttons == 0x57U && motion.dx == 14 && motion.dy == -31);
}

int main(void)
{
    button_bits_and_extensions();
    all_displacement_encodings();
    rejected_reports_preserve_output();
    puts("USB HID boot mouse: all host checks passed");
    return 0;
}
