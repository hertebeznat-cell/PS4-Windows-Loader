#include "pwl_efi_archive_volume.h"

static int active_file(const pwl_efi_archive_file_t *file)
{
    return file && file->volume && file->volume->archive;
}

uint64_t pwl_efi_archive_volume_init(pwl_efi_archive_volume_t *volume,
                                    const void *archive, size_t archive_size,
                                    const pwl_efi_volume_metadata_t *metadata)
{
    if (!volume || !archive || !metadata)
        return PWL_EFI_INVALID_PARAMETER;
    if (pwl_files_validate(archive, archive_size) != PWL_OK)
        return PWL_EFI_ARCHIVE_VOLUME_CORRUPTED;
    *volume = (pwl_efi_archive_volume_t){archive, archive_size, *metadata};
    return PWL_EFI_SUCCESS;
}

static int ordinary_component(const uint16_t *path, size_t units)
{
    return units != 0 && !(units == 1 && path[0] == '.') &&
           !(units == 2 && path[0] == '.' && path[1] == '.');
}

uint64_t pwl_efi_archive_open(const pwl_efi_archive_volume_t *volume,
                              const uint16_t *path, size_t path_units,
                              uint64_t open_mode, pwl_efi_archive_file_t *file)
{
    uint16_t name[PWL_FILES_PATH];
    size_t prefix, i, start;
    pwl_file_view_t view;
    uint64_t status;
    const uint64_t read_write = PWL_EFI_ARCHIVE_MODE_READ |
                                PWL_EFI_ARCHIVE_MODE_WRITE;

    if (!volume || !volume->archive || !path || !file || path_units == 0 ||
        path_units >= PWL_FILES_PATH)
        return PWL_EFI_INVALID_PARAMETER;
    if (open_mode != PWL_EFI_ARCHIVE_MODE_READ) {
        if (open_mode == read_write ||
            open_mode == (read_write | PWL_EFI_ARCHIVE_MODE_CREATE))
            return PWL_EFI_WRITE_PROTECTED;
        return PWL_EFI_INVALID_PARAMETER;
    }

    prefix = path[0] == '\\' ? 0U : 1U;
    if (path_units >= PWL_FILES_PATH - prefix)
        return PWL_EFI_INVALID_PARAMETER;
    name[0] = '\\';
    start = prefix ? 0U : 1U;
    for (i = start; i < path_units; ++i) {
        uint16_t unit = path[i];
        if (!unit || unit == '/' || unit == ':' || unit < 32U ||
            (unit >= 0xd800U && unit <= 0xdfffU))
            return PWL_EFI_INVALID_PARAMETER;
        if (unit == '\\') {
            if (!ordinary_component(path + start, i - start))
                return PWL_EFI_INVALID_PARAMETER;
            start = i + 1;
        }
        name[prefix + i] = unit;
    }
    if ((prefix || path_units != 1U) &&
        !ordinary_component(path + start, path_units - start))
        return PWL_EFI_INVALID_PARAMETER;
    name[prefix + path_units] = 0;

    status = pwl_files_open(volume->archive, volume->archive_size, name, &view);
    if (status != PWL_EFI_SUCCESS)
        return status;
    *file = (pwl_efi_archive_file_t){volume, view, 0};
    return PWL_EFI_SUCCESS;
}

uint64_t pwl_efi_archive_read(pwl_efi_archive_file_t *file,
                              size_t *buffer_size, void *buffer)
{
    if (!active_file(file) || !buffer_size || (!buffer && *buffer_size))
        return PWL_EFI_INVALID_PARAMETER;
    if (file->view.directory)
        return PWL_EFI_UNSUPPORTED;
    if (file->position > file->view.size)
        return PWL_EFI_DEVICE_ERROR;
    return pwl_files_read(file->volume->archive, file->volume->archive_size,
                          &file->view, &file->position, buffer_size, buffer);
}

uint64_t pwl_efi_archive_get_info(const pwl_efi_archive_file_t *file,
                                  const uint8_t *information_type,
                                  size_t information_type_size,
                                  size_t *buffer_size, void *buffer)
{
    if (!active_file(file))
        return PWL_EFI_INVALID_PARAMETER;
    return pwl_efi_volume_get_info(information_type, information_type_size,
                                  &file->volume->metadata, buffer_size, buffer);
}

uint64_t pwl_efi_archive_close(pwl_efi_archive_file_t *file)
{
    if (!active_file(file))
        return PWL_EFI_INVALID_PARAMETER;
    *file = (pwl_efi_archive_file_t){0};
    return PWL_EFI_SUCCESS;
}
