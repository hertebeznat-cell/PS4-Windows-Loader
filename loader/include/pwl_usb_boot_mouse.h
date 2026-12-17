#ifndef PWL_USB_BOOT_MOUSE_H
#define PWL_USB_BOOT_MOUSE_H

#include "pwl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PWL_USB_BOOT_MOUSE_MIN_REPORT_SIZE 3U
#define PWL_USB_BOOT_MOUSE_MAX_REPORT_SIZE 8U
#define PWL_USB_BOOT_MOUSE_BUTTON_1 0x01U
#define PWL_USB_BOOT_MOUSE_BUTTON_2 0x02U
#define PWL_USB_BOOT_MOUSE_BUTTON_3 0x04U

typedef struct pwl_usb_boot_mouse_motion {
    uint8_t buttons; /* Bitmap of current presses, not button transitions. */
    int8_t dx;      /* Relative X counts. */
    int8_t dy;      /* Relative Y counts. */
} pwl_usb_boot_mouse_motion_t;

/*
 * Decode an already received USB HID 1.11 boot-mouse input report (B.2).
 * The input must already be in boot protocol, not report protocol.
 * Optional device-specific bytes and bits are ignored. No wheel decoding,
 * transport, device access or application of the motion is performed.
 *
 * A null argument or a length outside 3..8 returns INVALID_ARGUMENT.
 * A displacement encoded as -128, outside the boot descriptor's logical
 * range of -127..127, returns UNSUPPORTED. Motion is unchanged on errors.
 */
pwl_status_t pwl_usb_boot_mouse_decode(const uint8_t *report, size_t length,
                                      pwl_usb_boot_mouse_motion_t *motion);

#ifdef __cplusplus
}
#endif

#endif
