#ifndef PWL_EFI_ARCHIVE_VOLUME_H
#define PWL_EFI_ARCHIVE_VOLUME_H

#include "pwl_efi_volume_info.h"
#include "pwl_files.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PWL_EFI_ARCHIVE_MODE_READ UINT64_C(0x0000000000000001)
#define PWL_EFI_ARCHIVE_MODE_WRITE UINT64_C(0x0000000000000002)
#define PWL_EFI_ARCHIVE_MODE_CREATE UINT64_C(0x8000000000000000)
#define PWL_EFI_ARCHIVE_VOLUME_CORRUPTED PWL_EFI_ERROR(10)

/*
 * In-memory adapter using UEFI 2.11 File Protocol semantics for a supported
 * subset: root-relative/absolute Open, regular-file Read, volume-only
 * GetInfo, and Close. This is not an installed EFI_FILE_PROTOCOL: directory
 * reads, current/parent path modifiers, file-specific GetInfo, seek and
 * mutable operations are not provided.
 *
 * The caller owns both state objects and must zero-initialize them before
 * first use. Treat their fields as private. Keep the initialized volume,
 * archive bytes, and supplied label/geometry alive and immutable while files
 * are open. Writable arguments must not overlap those inputs or one another.
 * Calls must be serialized. No handles are allocated outside caller memory.
 */
typedef struct pwl_efi_archive_volume {
    const void *archive;
    size_t archive_size;
    pwl_efi_volume_metadata_t metadata;
} pwl_efi_archive_volume_t;

typedef struct pwl_efi_archive_file {
    const pwl_efi_archive_volume_t *volume;
    pwl_file_view_t view;
    uint64_t position;
} pwl_efi_archive_file_t;

/* Validate the whole archive once. The trusted metadata descriptor is copied;
 * its label and geometry are borrowed. Use a zeroed descriptor if unavailable.
 */
uint64_t pwl_efi_archive_volume_init(pwl_efi_archive_volume_t *volume,
                                    const void *archive, size_t archive_size,
                                    const pwl_efi_volume_metadata_t *metadata);

/* path_units is a bounded UCS-2 slice length excluding the NUL. The source
 * is always the archive root. The result is changed only on success.
 */
uint64_t pwl_efi_archive_open(const pwl_efi_archive_volume_t *volume,
                              const uint16_t *path, size_t path_units,
                              uint64_t open_mode, pwl_efi_archive_file_t *file);

uint64_t pwl_efi_archive_read(pwl_efi_archive_file_t *file,
                              size_t *buffer_size, void *buffer);

uint64_t pwl_efi_archive_get_info(const pwl_efi_archive_file_t *file,
                                  const uint8_t *information_type,
                                  size_t information_type_size,
                                  size_t *buffer_size, void *buffer);

uint64_t pwl_efi_archive_close(pwl_efi_archive_file_t *file);

#ifdef __cplusplus
}
#endif

#endif
