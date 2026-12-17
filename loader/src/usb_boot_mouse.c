#include "pwl_usb_boot_mouse.h"

static int8_t decode_displacement(uint8_t byte)
{
    /* Convert only representable values to the signed destination type. */
    return (int8_t)(byte < 0x80U ? (int)byte : (int)byte - 256);
}

pwl_status_t pwl_usb_boot_mouse_decode(const uint8_t *report, size_t length,
                                      pwl_usb_boot_mouse_motion_t *motion)
{
    pwl_usb_boot_mouse_motion_t decoded;

    if (report == NULL || motion == NULL ||
        length < PWL_USB_BOOT_MOUSE_MIN_REPORT_SIZE ||
        length > PWL_USB_BOOT_MOUSE_MAX_REPORT_SIZE)
        return PWL_ERR_INVALID_ARGUMENT;

    if (report[1] == 0x80U || report[2] == 0x80U)
        return PWL_ERR_UNSUPPORTED;

    decoded.buttons = report[0] & (PWL_USB_BOOT_MOUSE_BUTTON_1 |
                                  PWL_USB_BOOT_MOUSE_BUTTON_2 |
                                  PWL_USB_BOOT_MOUSE_BUTTON_3);
    decoded.dx = decode_displacement(report[1]);
    decoded.dy = decode_displacement(report[2]);
    *motion = decoded;
    return PWL_OK;
}
