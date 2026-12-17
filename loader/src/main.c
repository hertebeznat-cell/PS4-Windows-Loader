#include "pwl.h"

#include <string.h>

/*
 * Stage 0 portable core.
 *
 * This file intentionally contains no PS4 register writes yet. The hardware
 * entry layer will be added only once the Baikal handoff sequence is validated
 * against public PS4 research/source. Keeping this core portable lets CI catch
 * basic interface and PE parsing regressions immediately.
 */

static uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint64_t read_u64_le(const uint8_t *p) {
    return (uint64_t)read_u32_le(p) | ((uint64_t)read_u32_le(p + 4) << 32);
}

pwl_status_t pwl_platform_probe(pwl_platform_info_t *info) {
    if (info == NULL) {
        return PWL_ERR_INVALID_ARGUMENT;
    }

    memset(info, 0, sizeof(*info));
    info->signature = PWL_SIGNATURE;
    info->version_major = PWL_VERSION_MAJOR;
    info->version_minor = PWL_VERSION_MINOR;

    /* PS4/Baikal-specific probing is not implemented in Stage 0. */
    return PWL_ERR_UNSUPPORTED;
}

static pwl_status_t inspect_pe(const void *data, size_t size,
                               pwl_pe_image_t *image, int require_efi_app) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t pe_offset;
    const uint8_t *coff;
    const uint8_t *optional;
    uint16_t machine;
    uint16_t optional_size;
    uint16_t magic;
    uint16_t section_count;
    uint32_t header_size;
    size_t section_offset;
    size_t i;
    int executable_entry = 0;

    if (data == NULL || image == NULL) {
        return PWL_ERR_INVALID_ARGUMENT;
    }

    memset(image, 0, sizeof(*image));

    if (size < 0x40 || bytes[0] != 'M' || bytes[1] != 'Z') {
        return PWL_ERR_BAD_IMAGE;
    }

    pe_offset = read_u32_le(bytes + 0x3c);
    /* A PE signature cannot overlap the DOS header, including e_lfanew. */
    if (pe_offset < 0x40U ||
        (size_t)pe_offset > size || size - (size_t)pe_offset < 24U) {
        return PWL_ERR_BAD_IMAGE;
    }

    coff = bytes + pe_offset;
    if (coff[0] != 'P' || coff[1] != 'E' || coff[2] != 0 || coff[3] != 0) {
        return PWL_ERR_BAD_IMAGE;
    }

    machine = read_u16_le(coff + 4);
    section_count = read_u16_le(coff + 6);
    optional_size = read_u16_le(coff + 20);

    /* IMAGE_FILE_MACHINE_AMD64 */
    if (machine != 0x8664U) {
        return PWL_ERR_UNSUPPORTED;
    }

    if (optional_size < 0x70U ||
        (size_t)optional_size > size - (size_t)pe_offset - 24U) {
        return PWL_ERR_BAD_IMAGE;
    }

    optional = coff + 24;
    magic = read_u16_le(optional);

    /* PE32+ */
    if (magic != 0x20bU) {
        return PWL_ERR_UNSUPPORTED;
    }

    /* Each declared data directory occupies two 32-bit fields. */
    if (require_efi_app && read_u32_le(optional + 0x6c) >
        ((size_t)optional_size - 0x70U) / 8U) {
        return PWL_ERR_BAD_IMAGE;
    }

    image->entry_rva = read_u32_le(optional + 0x10);
    image->preferred_base = read_u64_le(optional + 0x18);
    image->image_size = read_u32_le(optional + 0x38);
    header_size = read_u32_le(optional + 0x3c);
    section_offset = (size_t)pe_offset + 24U + optional_size;

    if (image->image_size == 0U || image->entry_rva >= image->image_size ||
        header_size == 0U || header_size > image->image_size ||
        header_size > size || header_size < section_offset ||
        section_count == 0 ||
        (size_t)section_count > (header_size - section_offset) / 40U ||
        (size_t)section_count > (size - section_offset) / 40U)
        goto bad_image;

    for (i = 0; i < section_count; ++i) {
        const uint8_t *section = bytes + section_offset + i * 40U;
        uint32_t virtual_size = read_u32_le(section + 8);
        uint32_t virtual_address = read_u32_le(section + 12);
        uint32_t raw_size = read_u32_le(section + 16);
        uint32_t raw_offset = read_u32_le(section + 20);
        uint32_t mapped_size = virtual_size > raw_size ? virtual_size : raw_size;
        if (virtual_address > image->image_size ||
            mapped_size > image->image_size - virtual_address ||
            (raw_size != 0 && (raw_offset > size || raw_size > size - raw_offset ||
                               (require_efi_app && raw_offset < header_size))))
            goto bad_image;
        if (image->entry_rva >= virtual_address &&
            image->entry_rva - virtual_address < mapped_size &&
            (!require_efi_app || image->entry_rva - virtual_address < raw_size) &&
            (read_u32_le(section + 36) & UINT32_C(0x20000000)) != 0)
            executable_entry = 1;
    }
    if (!executable_entry)
        goto bad_image;

    /* IMAGE_SUBSYSTEM_EFI_APPLICATION, not an EFI driver or a Windows EXE. */
    if (require_efi_app && read_u16_le(optional + 0x44) != 10U) {
        memset(image, 0, sizeof(*image));
        return PWL_ERR_UNSUPPORTED;
    }

    image->file_data = data;
    image->file_size = size;

    return PWL_OK;

bad_image:
    memset(image, 0, sizeof(*image));
    return PWL_ERR_BAD_IMAGE;
}

pwl_status_t pwl_pe_inspect(const void *data, size_t size, pwl_pe_image_t *image) {
    return inspect_pe(data, size, image, 0);
}

pwl_status_t pwl_pe_inspect_efi_application(const void *data, size_t size,
                                            pwl_pe_image_t *image) {
    return inspect_pe(data, size, image, 1);
}

pwl_status_t pwl_boot_windows(void) {
    /*
     * Future Stage 1 flow:
     *   1. PS4/Baikal hardware handoff
     *   2. enumerate/read EFI volume
     *   3. load bootmgfw.efi as PE32+
     *   4. construct EFI compatibility services/tables
     *   5. transfer control
     */
    return PWL_ERR_UNSUPPORTED;
}
