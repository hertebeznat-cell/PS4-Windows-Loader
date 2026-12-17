#include "pwl.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *p, uint32_t value)
{
    put16(p, (uint16_t)value);
    put16(p + 2, (uint16_t)(value >> 16));
}

int main(void)
{
    uint8_t file[0x400] = {0};
    pwl_pe_image_t image;
    const size_t pe = 0x80, optional = pe + 24, section = optional + 0x70;

    file[0] = 'M'; file[1] = 'Z';
    put32(file + 0x3c, (uint32_t)pe);
    file[pe] = 'P'; file[pe + 1] = 'E';
    put16(file + pe + 4, 0x8664);
    put16(file + pe + 6, 1);
    put16(file + pe + 20, 0x70);
    put16(file + optional, 0x20b);
    put32(file + optional + 0x10, 0x1000);
    put32(file + optional + 0x38, 0x2000);
    put32(file + optional + 0x3c, 0x200);
    put32(file + section + 8, 0x200);
    put32(file + section + 12, 0x1000);
    put32(file + section + 16, 0x200);
    put32(file + section + 20, 0x200);
    put32(file + section + 36, 0x20000000);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_OK);
    assert(image.entry_rva == 0x1000 && image.image_size == 0x2000);

    assert(pwl_pe_inspect(file, optional + 0x6f, &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x10, 0x2000);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    assert(image.file_data == NULL);
    put32(file + optional + 0x10, 0x1000);
    put32(file + optional + 0x3c, 0x3000);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x3c, 0x200);
    put16(file + pe + 20, 0xffff);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put16(file + pe + 20, 0x70);
    put16(file + pe + 6, 7); /* Section table does not fit headers. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put16(file + pe + 6, 1);
    put32(file + optional + 0x3c, 0x120); /* Truncated section table. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x3c, 0x200);
    put32(file + section + 20, 0x300); /* Raw data extends beyond file. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + section + 20, 0x200);
    put32(file + section + 12, 0x1f00); /* Mapped section exceeds image. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + section + 12, 0x1000);
    put32(file + section + 36, 0); /* Entry is not in executable section. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + section + 36, 0x20000000);
    put32(file + optional + 0x10, 0x1800); /* Entry is outside sections. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x10, 0x1000);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_OK);
    put16(file + optional + 0x44, 10); /* EFI application. */
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_OK);
    assert(image.file_data == file && image.entry_rva == 0x1000);

    put16(file + optional + 0x44, 11); /* EFI boot-service driver. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_OK);
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_ERR_UNSUPPORTED);
    assert(image.file_data == NULL && image.image_size == 0);
    put16(file + optional + 0x44, 3); /* Windows console application. */
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_ERR_UNSUPPORTED);
    put16(file + optional + 0x44, 10);

    assert(pwl_pe_inspect_efi_application(file, optional + 0x6f, &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x6c, 1); /* Count exceeds optional header. */
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_OK);
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x6c, 0);

    put32(file + section + 20, 0x1ff); /* Section points into headers. */
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + section + 20, 0x200);
    put32(file + section + 8, 0x201); /* One zero-filled byte follows raw data. */
    put32(file + optional + 0x10, 0x11ff);
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_OK);
    put32(file + optional + 0x10, 0x1200);
    assert(pwl_pe_inspect(file, sizeof(file), &image) == PWL_OK);
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_ERR_BAD_IMAGE);
    put32(file + optional + 0x10, 0x1000);

    memmove(file + section + 8, file + section, 40);
    memset(file + section, 0, 8);
    put16(file + pe + 20, 0x78); /* A directory slot fits in the header. */
    put32(file + optional + 0x6c, 1);
    assert(pwl_pe_inspect_efi_application(file, sizeof(file), &image) == PWL_OK);
    /* The earliest PE header follows the 64-byte DOS header. */
    {
        uint8_t moved[sizeof(file)];
        const size_t header_bytes = 24U + 0x78U + 40U;
        memcpy(moved, file, sizeof(moved));
        memcpy(moved + 0x40, file + pe, header_bytes);
        put32(moved + 0x3c, 0x40);
        assert(pwl_pe_inspect(moved, sizeof(moved), &image) == PWL_OK);
        assert(pwl_pe_inspect_efi_application(moved, sizeof(moved), &image) == PWL_OK);

        /* The 0x08 fixture otherwise contains a complete PE header. */
        memcpy(moved, file, sizeof(moved));
        memcpy(moved + 0x08, file + pe, header_bytes);
        put32(moved + 0x3c, 0x08);
        assert(pwl_pe_inspect(moved, sizeof(moved), &image) == PWL_ERR_BAD_IMAGE);
        assert(image.file_data == NULL && image.image_size == 0);
        assert(pwl_pe_inspect_efi_application(moved, sizeof(moved), &image) ==
               PWL_ERR_BAD_IMAGE);
    }
    puts("portable PE and EFI application checks passed");
    return 0;
}
