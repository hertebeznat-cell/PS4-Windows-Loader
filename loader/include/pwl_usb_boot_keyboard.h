#ifndef PWL_USB_BOOT_KEYBOARD_H
#define PWL_USB_BOOT_KEYBOARD_H

#include "pwl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PWL_USB_BOOT_REPORT_SIZE 8U
#define PWL_USB_BOOT_MAX_KEYS 6U

/* One zero-initialized state per keyboard. No transport or hardware access. */
typedef struct pwl_usb_boot_keyboard {
    uint8_t held[PWL_USB_BOOT_MAX_KEYS];
    uint8_t caps_lock;
} pwl_usb_boot_keyboard_t;

typedef struct pwl_usb_boot_key {
    uint16_t scan_code;      /* UEFI EFI_INPUT_KEY.ScanCode */
    uint16_t unicode_char;   /* UEFI EFI_INPUT_KEY.UnicodeChar */
    uint8_t usb_modifiers;   /* Raw USB HID bitmap, not EFI_KEY_STATE. */
    uint8_t caps_lock;
} pwl_usb_boot_key_t;

/*
 * Decode new presses from one USB HID boot-keyboard report using a US layout.
 * Holds do not repeat and modifier-only reports emit no keys. The caller owns
 * repeat timing, USB I/O, LEDs and UEFI protocol installation.
 *
 * On BUFFER_TOO_SMALL, count reports the required capacity in elements and
 * the state and output array are unchanged. Rollover/error reports return
 * UNSUPPORTED without accepting any changes to the keyboard state.
 */
pwl_status_t pwl_usb_boot_decode(pwl_usb_boot_keyboard_t *keyboard,
                                const uint8_t *report, size_t length,
                                pwl_usb_boot_key_t *events, size_t capacity,
                                size_t *count);

#ifdef __cplusplus
}
#endif

#endif
