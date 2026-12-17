#include "pwl_usb_boot_keyboard.h"

#include <assert.h>
#include <stdio.h>

static void typing(void) {
    pwl_usb_boot_keyboard_t state = {0};
    pwl_usb_boot_key_t out[6];
    uint8_t report[8] = {0, 0, 4};
    size_t n;

    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 1 && out[0].unicode_char == 'a' && out[0].scan_code == 0);
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK && n == 0);
    report[2] = 0;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK && n == 0);
    report[0] = 0x20;
    report[2] = 4;
    report[3] = 0x1e;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 2 && out[0].unicode_char == 'A' && out[0].usb_modifiers == 0x20);
    assert(out[1].unicode_char == '!');
}

static void caps_lock(void) {
    pwl_usb_boot_keyboard_t state = {0};
    pwl_usb_boot_key_t out[6];
    uint8_t report[8] = {0, 0, 0x39, 4};
    size_t n;

    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 1 && out[0].unicode_char == 'A' && out[0].caps_lock == 1);
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK && n == 0);
    report[0] = 2;
    report[3] = 5;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 1 && out[0].unicode_char == 'b' && state.caps_lock == 1);
    report[2] = report[3] = 0;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK && n == 0);
    report[0] = 0;
    report[2] = 0x39;
    report[3] = 5;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 1 && out[0].unicode_char == 'b' && state.caps_lock == 0);
}

static void scans_and_symbols(void) {
    pwl_usb_boot_keyboard_t state = {0};
    pwl_usb_boot_key_t out[6];
    const uint8_t report[8] = {0, 0, 0x52, 0x29, 0x45, 0x28, 0x35, 0x35};
    size_t n;

    assert(pwl_usb_boot_decode(&state, report, 8, out, 6, &n) == PWL_OK);
    assert(n == 5 && out[0].scan_code == 1 && out[0].unicode_char == 0);
    assert(out[1].scan_code == 0x17 && out[2].scan_code == 0x16);
    assert(out[3].scan_code == 0 && out[3].unicode_char == '\r');
    assert(out[4].scan_code == 0 && out[4].unicode_char == 0x60);
}

static void fixed_keypad_operators(void) {
    static const uint16_t expected[] = {'/', '*', '-', '+'};
    uint8_t report[8] = {0, 0, 0x54, 0x55, 0x56, 0x57};
    size_t i, n, pass;

    for (pass = 0; pass < 2; ++pass) {
        pwl_usb_boot_keyboard_t state = {0};
        pwl_usb_boot_key_t out[4];
        report[0] = pass == 0 ? 0 : 0x02;  /* Left Shift in second pass. */
        assert(pwl_usb_boot_decode(&state, report, sizeof report, out, 4, &n) == PWL_OK);
        assert(n == 4);
        for (i = 0; i < n; ++i) {
            assert(out[i].scan_code == 0 && out[i].unicode_char == expected[i]);
            assert(out[i].usb_modifiers == report[0]);
        }
        assert(pwl_usb_boot_decode(&state, report, sizeof report, out, 4, &n) == PWL_OK);
        assert(n == 0); /* Holding the keypad keys must not repeat them. */
    }
}

static void malformed_or_short_output_leaves_state_unchanged(void) {
    pwl_usb_boot_keyboard_t state = {0};
    pwl_usb_boot_key_t out[2] = {{0xffff, 0xffff, 0, 0}};
    uint8_t report[8] = {0, 0, 4, 5};
    size_t n;

    assert(pwl_usb_boot_decode(&state, report, 7, out, 2, &n) == PWL_ERR_INVALID_ARGUMENT);
    assert(n == 0 && state.held[0] == 0);
    assert(pwl_usb_boot_decode(&state, report, 8, out, 1, &n) == PWL_ERR_BUFFER_TOO_SMALL);
    assert(n == 2 && out[0].scan_code == 0xffff && state.held[0] == 0);
    assert(pwl_usb_boot_decode(&state, report, 8, out, 2, &n) == PWL_OK && n == 2);
    report[3] = 1;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 2, &n) == PWL_ERR_UNSUPPORTED);
    assert(n == 0 && state.held[0] == 4 && state.held[1] == 5);
    report[3] = 5;
    assert(pwl_usb_boot_decode(&state, report, 8, out, 2, &n) == PWL_OK && n == 0);
}

int main(void) {
    typing();
    caps_lock();
    scans_and_symbols();
    fixed_keypad_operators();
    malformed_or_short_output_leaves_state_unchanged();
    puts("USB boot keyboard tests passed");
    return 0;
}
