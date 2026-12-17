#include "pwl_usb_boot_keyboard.h"

/*
 * USB HID 1.11 boot-keyboard format and UEFI Appendix B input scan codes.
 * This module consumes caller-provided bytes and never touches USB hardware.
 */
#define HID_SHIFT_MASK 0x22U
#define HID_CAPS_LOCK 0x39U

static int contains(const uint8_t *keys, size_t count, uint8_t usage) {
    size_t i;
    for (i = 0; i < count; ++i) {
        if (keys[i] == usage)
            return 1;
    }
    return 0;
}

static int translate(uint8_t usage, uint8_t modifiers, uint8_t caps,
                     pwl_usb_boot_key_t *key) {
    static const char digits[] = "1234567890";
    static const char shifted_digits[] = "!@#$%^&*()";
    /* HID 0x32 is the non-US #/~ key and is not translated in this layout. */
    static const char symbols[] = "-=[]\\\0;'`,./";
    static const char shifted_symbols[] = "_+{}|\0:\"~<>?";
    int shift = (modifiers & HID_SHIFT_MASK) != 0;

    *key = (pwl_usb_boot_key_t){0, 0, modifiers, caps};
    if (usage >= 0x04U && usage <= 0x1dU) {
        key->unicode_char = (uint16_t)(((shift != (caps != 0)) ? 'A' : 'a')
                                      + usage - 0x04);
    } else if (usage >= 0x1eU && usage <= 0x27U) {
        key->unicode_char = (uint16_t)(shift ? shifted_digits[usage - 0x1eU]
                                            : digits[usage - 0x1eU]);
    } else if (usage >= 0x2dU && usage <= 0x38U) {
        key->unicode_char = (uint16_t)(shift ? shifted_symbols[usage - 0x2dU]
                                            : symbols[usage - 0x2dU]);
    } else if (usage >= 0x3aU && usage <= 0x45U) {
        key->scan_code = (uint16_t)(0x0bU + usage - 0x3aU);
    } else {
        switch (usage) {
        case 0x28: case 0x58: key->unicode_char = '\r'; break;
        case 0x29: key->scan_code = 0x17U; break; /* Escape */
        case 0x2a: key->unicode_char = '\b'; break;
        case 0x2b: key->unicode_char = '\t'; break;
        case 0x2c: key->unicode_char = ' '; break;
        case 0x49: key->scan_code = 0x07U; break; /* Insert */
        case 0x4a: key->scan_code = 0x05U; break; /* Home */
        case 0x4b: key->scan_code = 0x09U; break; /* Page Up */
        case 0x4c: key->scan_code = 0x08U; break; /* Delete */
        case 0x4d: key->scan_code = 0x06U; break; /* End */
        case 0x4e: key->scan_code = 0x0aU; break; /* Page Down */
        case 0x4f: key->scan_code = 0x03U; break; /* Right */
        case 0x50: key->scan_code = 0x04U; break; /* Left */
        case 0x51: key->scan_code = 0x02U; break; /* Down */
        case 0x52: key->scan_code = 0x01U; break; /* Up */
        /* Fixed keypad operators do not depend on Num Lock or Shift. */
        case 0x54: key->unicode_char = '/'; break;
        case 0x55: key->unicode_char = '*'; break;
        case 0x56: key->unicode_char = '-'; break;
        case 0x57: key->unicode_char = '+'; break;
        default: break;
        }
    }
    return key->scan_code != 0 || key->unicode_char != 0;
}

pwl_status_t pwl_usb_boot_decode(pwl_usb_boot_keyboard_t *keyboard,
                                const uint8_t *report, size_t length,
                                pwl_usb_boot_key_t *events, size_t capacity,
                                size_t *count) {
    pwl_usb_boot_key_t pending[PWL_USB_BOOT_MAX_KEYS];
    const uint8_t *keys;
    size_t i, required = 0;
    uint8_t caps, modifiers;

    if (count == NULL)
        return PWL_ERR_INVALID_ARGUMENT;
    *count = 0;
    if (keyboard == NULL || report == NULL || length != PWL_USB_BOOT_REPORT_SIZE
            || (events == NULL && capacity != 0))
        return PWL_ERR_INVALID_ARGUMENT;

    modifiers = report[0];
    keys = report + 2;
    for (i = 0; i < PWL_USB_BOOT_MAX_KEYS; ++i) {
        if (keys[i] >= 1U && keys[i] <= 3U)
            return PWL_ERR_UNSUPPORTED; /* ErrorRollOver, POSTFail, ErrorUndefined. */
    }

    caps = (uint8_t)(keyboard->caps_lock != 0);
    if (contains(keys, PWL_USB_BOOT_MAX_KEYS, HID_CAPS_LOCK)
            && !contains(keyboard->held, PWL_USB_BOOT_MAX_KEYS, HID_CAPS_LOCK))
        caps ^= 1U;

    for (i = 0; i < PWL_USB_BOOT_MAX_KEYS; ++i) {
        uint8_t usage = keys[i];
        if (usage == 0 || contains(keys, i, usage)
                || contains(keyboard->held, PWL_USB_BOOT_MAX_KEYS, usage))
            continue;
        if (translate(usage, modifiers, caps, &pending[required]))
            ++required;
    }

    *count = required;
    if (required > capacity)
        return PWL_ERR_BUFFER_TOO_SMALL;
    for (i = 0; i < PWL_USB_BOOT_MAX_KEYS; ++i)
        keyboard->held[i] = keys[i];
    keyboard->caps_lock = caps;
    for (i = 0; i < required; ++i)
        events[i] = pending[i];
    return PWL_OK;
}
