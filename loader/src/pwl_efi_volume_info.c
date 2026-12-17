#include "pwl_efi_volume_info.h"

/* Fixed-width UEFI data layout, not the host compiler's struct padding. */
enum {
    GUID_BYTES = 16,
    FS_READ_ONLY_OFFSET = 8,
    FS_VOLUME_SIZE_OFFSET = 16,
    FS_FREE_SPACE_OFFSET = 24,
    FS_BLOCK_SIZE_OFFSET = 32,
    FS_LABEL_OFFSET = 36,
    CHAR16_BYTES = 2
};

static const uint8_t file_system_info_guid[GUID_BYTES] = {
    0x93, 0x6e, 0x57, 0x09, 0x3f, 0x6d, 0xd2, 0x11,
    0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b
};

static const uint8_t file_system_volume_label_guid[GUID_BYTES] = {
    0xd3, 0xd7, 0x47, 0xdb, 0x81, 0xfe, 0xd3, 0x11,
    0x9a, 0x35, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d
};

static int same_guid(const uint8_t *a, const uint8_t *b)
{
    size_t i;
    for (i = 0; i < GUID_BYTES; ++i)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void put_le(uint8_t *bytes, uint64_t value, size_t width)
{
    size_t i;
    for (i = 0; i < width; ++i) {
        bytes[i] = (uint8_t)value;
        value >>= 8;
    }
}

uint64_t pwl_efi_volume_get_info(const uint8_t *information_type,
                                size_t information_type_size,
                                const pwl_efi_volume_metadata_t *metadata,
                                size_t *buffer_size, void *buffer)
{
    uint8_t *out = buffer;
    const pwl_efi_volume_geometry_t *geometry;
    size_t prefix, required, i;

    if (!information_type || information_type_size != GUID_BYTES ||
        !metadata || !buffer_size)
        return PWL_EFI_VOLUME_INVALID_PARAMETER;

    if (same_guid(information_type, file_system_info_guid))
        prefix = FS_LABEL_OFFSET;
    else if (same_guid(information_type, file_system_volume_label_guid))
        prefix = 0;
    else
        return PWL_EFI_VOLUME_UNSUPPORTED;

    if (!metadata->label)
        return metadata->label_units ? PWL_EFI_VOLUME_INVALID_PARAMETER :
                                       PWL_EFI_VOLUME_UNSUPPORTED;
    if (metadata->label_units > (SIZE_MAX - prefix - CHAR16_BYTES) / CHAR16_BYTES)
        return PWL_EFI_VOLUME_INVALID_PARAMETER;
    required = prefix + CHAR16_BYTES * (metadata->label_units + 1U);

    geometry = metadata->geometry;
    if (prefix != 0) {
        if (!geometry)
            return PWL_EFI_VOLUME_UNSUPPORTED;
        if (!geometry->block_size || geometry->free_space > geometry->volume_size)
            return PWL_EFI_VOLUME_INVALID_PARAMETER;
    }

    for (i = 0; i < metadata->label_units; ++i) {
        uint16_t unit = metadata->label[i];
        if (!unit || (unit >= 0xd800U && unit <= 0xdfffU))
            return PWL_EFI_VOLUME_INVALID_PARAMETER;
    }

    if (*buffer_size < required) {
        *buffer_size = required;
        return PWL_EFI_VOLUME_BUFFER_TOO_SMALL;
    }
    if (!out)
        return PWL_EFI_VOLUME_INVALID_PARAMETER;

    if (prefix != 0) {
        put_le(out, required, 8);
        out[FS_READ_ONLY_OFFSET] = 1;
        for (i = FS_READ_ONLY_OFFSET + 1; i < FS_VOLUME_SIZE_OFFSET; ++i)
            out[i] = 0;
        put_le(out + FS_VOLUME_SIZE_OFFSET, geometry->volume_size, 8);
        put_le(out + FS_FREE_SPACE_OFFSET, geometry->free_space, 8);
        put_le(out + FS_BLOCK_SIZE_OFFSET, geometry->block_size, 4);
    }
    for (i = 0; i < metadata->label_units; ++i)
        put_le(out + prefix + i * CHAR16_BYTES, metadata->label[i], CHAR16_BYTES);
    put_le(out + required - CHAR16_BYTES, 0, CHAR16_BYTES);

    *buffer_size = required;
    return PWL_EFI_VOLUME_SUCCESS;
}
