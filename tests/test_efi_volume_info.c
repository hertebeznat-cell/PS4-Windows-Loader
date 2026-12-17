/* Host-only synthetic GetInfo buffers. No device or firmware access. */
#include "pwl_efi_volume_info.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); exit(1); \
} } while (0)

static const uint8_t fs_info[] = {
    0x93, 0x6e, 0x57, 0x09, 0x3f, 0x6d, 0xd2, 0x11,
    0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b
};

static const uint8_t fs_label[] = {
    0xd3, 0xd7, 0x47, 0xdb, 0x81, 0xfe, 0xd3, 0x11,
    0x9a, 0x35, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d
};

static const uint16_t label[] = {'R', 0x0414, 0x6c34};
static const pwl_efi_volume_geometry_t geometry = {
    UINT64_C(0x0000000201020304), UINT64_C(0x0000000105060708), 0x1000U
};
static const pwl_efi_volume_metadata_t metadata = {
    label, sizeof(label) / sizeof(label[0]), &geometry
};

static uint64_t get(const uint8_t *guid, const pwl_efi_volume_metadata_t *data,
                    size_t *size, void *out)
{
    return pwl_efi_volume_get_info(guid, sizeof(fs_info), data, size, out);
}

static void check_exact(const uint8_t *guid, const pwl_efi_volume_metadata_t *data,
                        const uint8_t *expected, size_t required)
{
    uint8_t storage[64];
    size_t i, capacity;

    memset(storage, 0xa5, sizeof(storage));
    capacity = 0;
    CHECK(get(guid, data, &capacity, NULL) == PWL_EFI_VOLUME_BUFFER_TOO_SMALL);
    CHECK(capacity == required);

    for (i = 0; i < required; ++i) {
        size_t j;
        capacity = i;
        CHECK(get(guid, data, &capacity, storage + 1) == PWL_EFI_VOLUME_BUFFER_TOO_SMALL);
        CHECK(capacity == required);
        for (j = 0; j < sizeof(storage); ++j)
            CHECK(storage[j] == 0xa5);
    }

    /* A null buffer with otherwise sufficient capacity is invalid. */
    capacity = required + 1;
    CHECK(get(guid, data, &capacity, NULL) == PWL_EFI_VOLUME_INVALID_PARAMETER);
    CHECK(capacity == required + 1);

    capacity = sizeof(storage) - 1;
    CHECK(get(guid, data, &capacity, storage + 1) == PWL_EFI_VOLUME_SUCCESS);
    CHECK(capacity == required && !memcmp(storage + 1, expected, required));
    CHECK(storage[0] == 0xa5);
    for (i = required + 1; i < sizeof(storage); ++i)
        CHECK(storage[i] == 0xa5);

    capacity = required;
    CHECK(get(guid, data, &capacity, storage + 1) == PWL_EFI_VOLUME_SUCCESS);
    CHECK(capacity == required && !memcmp(storage + 1, expected, required));
}

static void known_volume(void)
{
    const uint8_t expected_info[] = {
        0x2c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* Size = 44 */
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* ReadOnly and padding */
        0x04, 0x03, 0x02, 0x01, 0x02, 0x00, 0x00, 0x00, /* VolumeSize */
        0x08, 0x07, 0x06, 0x05, 0x01, 0x00, 0x00, 0x00, /* FreeSpace */
        0x00, 0x10, 0x00, 0x00,                         /* BlockSize */
        0x52, 0x00, 0x14, 0x04, 0x34, 0x6c, 0x00, 0x00 /* VolumeLabel */
    };
    const pwl_efi_volume_metadata_t label_only = {label, 3, NULL};
    check_exact(fs_info, &metadata, expected_info, sizeof(expected_info));
    check_exact(fs_label, &label_only, expected_info + 36, 8);
}

static void empty_label(void)
{
    uint8_t expected_info[38] = {0x26};
    const uint8_t expected_label[] = {0, 0};
    const pwl_efi_volume_geometry_t empty_geometry = {0, 0, 1};
    const pwl_efi_volume_metadata_t empty = {label, 0, &empty_geometry};
    expected_info[8] = 1;
    expected_info[32] = 1;
    check_exact(fs_info, &empty, expected_info, sizeof(expected_info));
    check_exact(fs_label, &empty, expected_label, sizeof(expected_label));
}

static void invalid_or_unavailable_metadata(void)
{
    const uint16_t embedded_nul[] = {'A', 0, 'B'};
    const uint16_t surrogate[] = {0xd800U, 0xdc00U};
    const pwl_efi_volume_geometry_t bad_block = {4096, 0, 0};
    const pwl_efi_volume_geometry_t bad_free = {4096, 8192, 512};
    const pwl_efi_volume_metadata_t cases[] = {
        {NULL, 0, &geometry}, {label, 3, NULL},
        {NULL, 1, &geometry}, {label, SIZE_MAX, &geometry},
        {embedded_nul, 3, &geometry}, {surrogate, 2, &geometry},
        {label, 3, &bad_block}, {label, 3, &bad_free}
    };
    uint8_t out[64];
    size_t i, j;
    memset(out, 0x77, sizeof(out));
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        size_t capacity = sizeof(out);
        uint64_t status = i < 2 ? PWL_EFI_VOLUME_UNSUPPORTED :
                                  PWL_EFI_VOLUME_INVALID_PARAMETER;
        CHECK(get(fs_info, &cases[i], &capacity, out) == status);
        CHECK(capacity == sizeof(out));
    }
    for (j = 0; j < sizeof(out); ++j)
        CHECK(out[j] == 0x77);
}

static void invalid_requests(void)
{
    uint8_t other[sizeof(fs_info)];
    uint8_t output = 0x77;
    size_t i, size = 1;
    memcpy(other, fs_info, sizeof(other));
    other[0] = 0x92; /* EFI_FILE_INFO is deliberately not this serializer's type. */

    CHECK(get(other, &metadata, &size, &output) == PWL_EFI_VOLUME_UNSUPPORTED);
    CHECK(get(NULL, &metadata, &size, &output) == PWL_EFI_VOLUME_INVALID_PARAMETER);
    CHECK(get(fs_info, NULL, &size, &output) == PWL_EFI_VOLUME_INVALID_PARAMETER);
    CHECK(get(fs_info, &metadata, NULL, &output) == PWL_EFI_VOLUME_INVALID_PARAMETER);
    for (i = 0; i < sizeof(fs_info); ++i)
        CHECK(pwl_efi_volume_get_info(fs_info, i, &metadata, &size, &output) ==
              PWL_EFI_VOLUME_INVALID_PARAMETER);
    CHECK(pwl_efi_volume_get_info(fs_info, sizeof(fs_info) + 1, &metadata, &size,
                                  &output) == PWL_EFI_VOLUME_INVALID_PARAMETER);
    CHECK(output == 0x77 && size == 1);
}

int main(void)
{
    known_volume();
    empty_label();
    invalid_or_unavailable_metadata();
    invalid_requests();
    puts("EFI volume info: all host checks passed");
    return 0;
}
