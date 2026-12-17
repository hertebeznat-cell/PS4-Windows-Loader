#ifndef PWL_EFI_VOLUME_INFO_H
#define PWL_EFI_VOLUME_INFO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 64-bit EFI_STATUS values. No dependency on a firmware/hand-off ABI. */
#define PWL_EFI_VOLUME_SUCCESS UINT64_C(0)
#define PWL_EFI_VOLUME_INVALID_PARAMETER UINT64_C(0x8000000000000002)
#define PWL_EFI_VOLUME_UNSUPPORTED UINT64_C(0x8000000000000003)
#define PWL_EFI_VOLUME_BUFFER_TOO_SMALL UINT64_C(0x8000000000000005)

typedef struct pwl_efi_volume_geometry {
    uint64_t volume_size;
    uint64_t free_space;
    uint32_t block_size; /* Nominal file-allocation block size. */
} pwl_efi_volume_geometry_t;

typedef struct pwl_efi_volume_metadata {
    const uint16_t *label; /* UCS-2 code units, not including a terminator. */
    size_t label_units;   /* Zero with a non-null label means explicitly empty. */
    const pwl_efi_volume_geometry_t *geometry; /* Null means unavailable. */
} pwl_efi_volume_metadata_t;

/*
 * Serialize read-only EFI_FILE_SYSTEM_INFO or EFI_FILE_SYSTEM_VOLUME_LABEL
 * (UEFI 2.11 §§13.5.13, 13.5.17, 13.5.18) from trusted caller-supplied metadata.
 * information_type is exactly 16 EFI_GUID memory bytes in little-endian layout.
 * A null label with zero units means metadata is unavailable, not an empty
 * label. Full filesystem info also requires known geometry. The serializer
 * does not discover, cache, predict or modify any medium or install a protocol.
 *
 * With inadequate capacity, set *buffer_size to the exact bytes required and
 * return BUFFER_TOO_SMALL without writing buffer. A zero-capacity/null buffer
 * is a size query. With adequate capacity buffer must be non-null; on success
 * set *buffer_size to bytes written, including the UCS-2 NUL. Unsupported
 * types, missing requested metadata, and invalid input leave outputs unchanged.
 * The size argument, output buffer and borrowed inputs must not overlap.
 */
uint64_t pwl_efi_volume_get_info(const uint8_t *information_type,
                                size_t information_type_size,
                                const pwl_efi_volume_metadata_t *metadata,
                                size_t *buffer_size, void *buffer);

#ifdef __cplusplus
}
#endif

#endif
