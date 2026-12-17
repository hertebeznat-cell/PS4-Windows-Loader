/* Host-only regression suite. Build with loader/src/pwl_uefi_device_path.c
 * and -Iloader/include. No firmware or devices are accessed. */
#include "pwl_uefi_device_path.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); exit(1); \
} } while (0)
#define END 0x7f, 0xff, 4, 0
#define SEP 0x7f, 1, 4, 0

static void valid_paths(void)
{
    const uint8_t end[] = {END};
    /* Start at +1 and include an odd-sized unknown node. CHAR16 and length
     * need not be naturally aligned. The non-ASCII unit is LE U+3042. */
    const uint8_t backing[] = {
        0xee,
        0x3e, 9, 5, 0, 0xaa,
        4, 4, 8, 0, 0x42, 0x30, 0, 0,
        SEP,
        4, 4, 6, 0, 0, 0,
        END
    };
    const uint8_t *b = backing + 1;
    const size_t n = sizeof(backing) - 1;
    struct pwl_dp_node node;
    size_t i = 0, cut;

    CHECK(pwl_dp_validate(end, sizeof(end)));
    CHECK(pwl_dp_validate(b, n));
    for (cut = 0; cut < n; ++cut)
        CHECK(!pwl_dp_validate(b, cut));

    CHECK(pwl_dp_next(b, n, &i, &node) == PWL_DP_NODE);
    CHECK(i == 5 && node.type == 0x3e && node.subtype == 9);
    CHECK(node.payload_size == 1 && node.payload == b + 4 && *node.payload == 0xaa);
    CHECK(pwl_dp_next(b, n, &i, &node) == PWL_DP_NODE);
    CHECK(i == 13 && node.payload_size == 4 && node.payload[1] == 0x30);
    CHECK(pwl_dp_next(b, n, &i, &node) == PWL_DP_END_INSTANCE);
    CHECK(i == 17 && node.payload_size == 0);
    CHECK(pwl_dp_next(b, n, &i, NULL) == PWL_DP_NODE);
    CHECK(pwl_dp_next(b, n, &i, NULL) == PWL_DP_END_ENTIRE && i == n);
    CHECK(pwl_dp_next(b, n, &i, NULL) == PWL_DP_INVALID && i == n);
}

static void invalid_paths(void)
{
    static const struct {
        uint8_t b[18];
        size_t n;
    } cases[] = {
        {{0}, 0}, {{0x7f, 0xff, 4}, 3},
        {{1, 1, 0, 0, END}, 8}, {{1, 1, 3, 0, END}, 8},
        {{1, 1, 4, 1, END}, 8}, {{1, 1, 4, 0}, 4},
        {{0x7f, 2, 4, 0}, 4}, {{0x7f, 0xff, 5, 0, 0}, 5},
        {{0x7f, 1, 5, 0, 0, END}, 9}, {{SEP}, 4},
        {{END, END}, 8}, {{END, 0}, 5},
        {{4, 4, 4, 0, END}, 8}, {{4, 4, 5, 0, 0, END}, 9},
        {{4, 4, 6, 0, 'a', 0, END}, 10},
        {{4, 4, 8, 0, 0, 0, 0, 0, END}, 12}
    };
    struct pwl_dp_node node = {22, 33, NULL, 44};
    const uint8_t b[] = {0x3e, 2, 4, 0, 4, 4, 5, 0, 0};
    size_t i, offset = 4;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        CHECK(!pwl_dp_validate(cases[i].b, cases[i].n));
    CHECK(!pwl_dp_validate(NULL, 4));
    CHECK(pwl_dp_next(b, sizeof(b), NULL, NULL) == PWL_DP_INVALID);
    CHECK(pwl_dp_next(b, sizeof(b), &offset, &node) == PWL_DP_INVALID);
    CHECK(offset == 4 && node.type == 22 && node.subtype == 33 &&
          node.payload == NULL && node.payload_size == 44);
    offset = SIZE_MAX;
    CHECK(pwl_dp_next(b, sizeof(b), &offset, NULL) == PWL_DP_INVALID);
    CHECK(offset == SIZE_MAX);
}

static void large_node(void)
{
    static uint8_t b[65535 + 4] = {0x3e, 1, 0xff, 0xff};
    struct pwl_dp_node node;
    size_t i = 0;

    b[65535] = 0x7f; b[65536] = 0xff; b[65537] = 4;
    CHECK(pwl_dp_validate(b, sizeof(b)));
    CHECK(pwl_dp_next(b, sizeof(b), &i, &node) == PWL_DP_NODE);
    CHECK(i == 65535 && node.payload_size == 65531);
    CHECK(!pwl_dp_validate(b, 65534));
}

int main(void)
{
    valid_paths();
    invalid_paths();
    large_node();
    puts("UEFI device path: all host checks passed");
    return 0;
}
