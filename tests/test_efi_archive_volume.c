/* A complete ordinary in-memory Open -> Read -> GetInfo flow. */
#include "pwl_efi_archive_volume.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); exit(1); \
} } while (0)
#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))
#define READ PWL_EFI_ARCHIVE_MODE_READ
#define WRITE PWL_EFI_ARCHIVE_MODE_WRITE
#define CREATE PWL_EFI_ARCHIVE_MODE_CREATE

enum {
    RECORDS = 3,
    PAYLOAD_OFFSET = PWL_FILES_HEADER + RECORDS * PWL_FILES_RECORD,
    FIXTURE_SIZE = PAYLOAD_OFFSET + 7
};

static const uint8_t system_info_guid[] = {
    0x93, 0x6e, 0x57, 0x09, 0x3f, 0x6d, 0xd2, 0x11,
    0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b
};

static const uint8_t volume_label_guid[] = {
    0xd3, 0xd7, 0x47, 0xdb, 0x81, 0xfe, 0xd3, 0x11,
    0x9a, 0x35, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d
};

static const uint16_t file_path[] = {'\\', 'B', 'O', 'O', 'T', '\\', 'F'};
static const uint16_t root_path[] = {'\\'};
static const uint16_t label[] = {'T', 'E', 'S', 'T'};
static const pwl_efi_volume_geometry_t geometry = {8192, 512, 512};
static const pwl_efi_volume_metadata_t metadata = {label, LENGTH(label), &geometry};

static void put(uint8_t *into, uint64_t value, size_t width)
{
    size_t i;
    for (i = 0; i < width; ++i) {
        into[i] = (uint8_t)value;
        value >>= 8;
    }
}

static void record(uint8_t *archive, size_t index, const char *path, uint32_t directory,
                   size_t file_size)
{
    size_t i;
    uint8_t *r = archive + PWL_FILES_HEADER + index * PWL_FILES_RECORD;
    for (i = 0; path[i]; ++i)
        put(r + i * 2, (uint8_t)path[i], 2);
    put(r + 512, PAYLOAD_OFFSET, 8);
    put(r + 520, file_size, 8);
    put(r + 528, directory, 4);
}

static void fixture(uint8_t *archive)
{
    memset(archive, 0, FIXTURE_SIZE);
    memcpy(archive, "PWLFILES", 8);
    put(archive + 8, 1, 4);
    put(archive + 12, RECORDS, 4);
    put(archive + 16, FIXTURE_SIZE, 8);
    record(archive, 0, "\\", 1, 0);
    record(archive, 1, "\\BOOT", 1, 0);
    record(archive, 2, "\\BOOT\\F", 0, 7);
    memcpy(archive + PAYLOAD_OFFSET, "CONTENT", 7);
}

static void open_read_and_get_info(void)
{
    static const uint8_t label_data[] = {'T', 0, 'E', 0, 'S', 0, 'T', 0, 0, 0};
    uint8_t archive[FIXTURE_SIZE], original[FIXTURE_SIZE], buffer[64];
    uint8_t expected_info[46] = {46};
    uint8_t unknown[16];
    pwl_efi_archive_volume_t volume = {0};
    pwl_efi_archive_file_t file = {0}, root = {0}, relative = {0};
    const uint16_t lowercase[] = {'b', 'o', 'o', 't', '\\', 'f'};
    size_t count;

    fixture(archive);
    memcpy(original, archive, sizeof(archive));
    CHECK(pwl_efi_archive_volume_init(&volume, archive, sizeof(archive), &metadata) ==
          PWL_EFI_SUCCESS);

    CHECK(pwl_efi_archive_open(&volume, file_path, LENGTH(file_path), READ, &file) ==
          PWL_EFI_SUCCESS);
    CHECK(pwl_efi_archive_open(&volume, lowercase, LENGTH(lowercase), READ, &relative) ==
          PWL_EFI_SUCCESS);
    count = 3;
    CHECK(pwl_efi_archive_read(&file, &count, buffer) == PWL_EFI_SUCCESS);
    CHECK(count == 3 && !memcmp(buffer, "CON", 3));
    count = 1;
    CHECK(pwl_efi_archive_read(&relative, &count, buffer) == PWL_EFI_SUCCESS);
    CHECK(count == 1 && buffer[0] == 'C');

    count = 0;
    CHECK(pwl_efi_archive_get_info(&file, system_info_guid, sizeof(system_info_guid),
                                  &count, NULL) == PWL_EFI_BUFFER_TOO_SMALL);
    CHECK(count == sizeof(expected_info));
    memset(buffer, 0xee, sizeof(buffer));
    --count;
    CHECK(pwl_efi_archive_get_info(&file, system_info_guid, sizeof(system_info_guid),
                                  &count, buffer) == PWL_EFI_BUFFER_TOO_SMALL);
    CHECK(count == sizeof(expected_info) && buffer[0] == 0xee);
    CHECK(pwl_efi_archive_get_info(&file, system_info_guid, sizeof(system_info_guid),
                                  &count, buffer) == PWL_EFI_SUCCESS);
    expected_info[8] = 1;    /* immutable archive volume */
    expected_info[17] = 32;  /* caller's volume size is 8192, not archive length */
    expected_info[25] = 2;   /* caller's free space is 512 */
    expected_info[33] = 2;   /* caller's nominal block size is 512 */
    memcpy(expected_info + 36, label_data, sizeof(label_data));
    CHECK(!memcmp(buffer, expected_info, sizeof(expected_info)));
    CHECK(buffer[sizeof(expected_info)] == 0xee);

    count = sizeof(buffer);
    CHECK(pwl_efi_archive_get_info(&file, volume_label_guid, sizeof(volume_label_guid),
                                  &count, buffer) == PWL_EFI_SUCCESS);
    CHECK(count == sizeof(label_data) && !memcmp(buffer, label_data, sizeof(label_data)));
    memcpy(unknown, system_info_guid, sizeof(unknown));
    unknown[0] = 0x92; /* File-specific info is outside this portable adapter. */
    CHECK(pwl_efi_archive_get_info(&file, unknown, sizeof(unknown), &count, buffer) ==
          PWL_EFI_UNSUPPORTED);
    CHECK(count == sizeof(label_data) && !memcmp(buffer, label_data, sizeof(label_data)));

    count = sizeof(buffer);
    CHECK(pwl_efi_archive_read(&file, &count, buffer) == PWL_EFI_SUCCESS);
    CHECK(count == 4 && !memcmp(buffer, "TENT", 4));
    count = 1;
    CHECK(pwl_efi_archive_read(&file, &count, buffer) == PWL_EFI_SUCCESS && count == 0);
    CHECK(pwl_efi_archive_close(&file) == PWL_EFI_SUCCESS);
    CHECK(pwl_efi_archive_read(&file, &count, buffer) == PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_get_info(&file, system_info_guid, sizeof(system_info_guid),
                                  &count, buffer) == PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_close(&file) == PWL_EFI_INVALID_PARAMETER);

    CHECK(pwl_efi_archive_open(&volume, root_path, LENGTH(root_path), READ, &root) ==
          PWL_EFI_SUCCESS);
    count = 1;
    buffer[0] = 0xff;
    CHECK(pwl_efi_archive_read(&root, &count, buffer) == PWL_EFI_UNSUPPORTED);
    CHECK(count == 1 && buffer[0] == 0xff);
    CHECK(pwl_efi_archive_get_info(&root, system_info_guid, sizeof(system_info_guid),
                                  &count, buffer) == PWL_EFI_BUFFER_TOO_SMALL);
    CHECK(count == sizeof(expected_info) && buffer[0] == 0xff);
    CHECK(pwl_efi_archive_close(&root) == PWL_EFI_SUCCESS);
    CHECK(pwl_efi_archive_close(&relative) == PWL_EFI_SUCCESS);
    CHECK(!memcmp(archive, original, sizeof(archive)));
}

static void refused_operations(void)
{
    uint8_t archive[FIXTURE_SIZE], before[FIXTURE_SIZE];
    const uint16_t absent[] = {'\\', 'X'};
    const uint16_t dotdot[] = {'\\', 'B', '\\', '.', '.'};
    const uint16_t embedded_nul[] = {'\\', 0, 'F'};
    pwl_efi_archive_volume_t volume = {0};
    pwl_efi_archive_file_t file = {0};
    const pwl_efi_volume_metadata_t unknown = {0};
    size_t count = 0;

    fixture(archive);
    archive[0] = 0;
    CHECK(pwl_efi_archive_volume_init(&volume, archive, sizeof(archive), &metadata) ==
          PWL_EFI_ARCHIVE_VOLUME_CORRUPTED);
    CHECK(volume.archive == NULL);
    fixture(archive);
    memcpy(before, archive, sizeof(archive));
    CHECK(pwl_efi_archive_volume_init(&volume, archive, sizeof(archive), &unknown) ==
          PWL_EFI_SUCCESS);
    CHECK(pwl_efi_archive_open(&volume, file_path, LENGTH(file_path), READ | WRITE,
                               &file) == PWL_EFI_WRITE_PROTECTED);
    CHECK(pwl_efi_archive_open(&volume, absent, LENGTH(absent), READ | WRITE | CREATE,
                               &file) == PWL_EFI_WRITE_PROTECTED);
    CHECK(pwl_efi_archive_open(&volume, file_path, LENGTH(file_path), WRITE, &file) ==
          PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_open(&volume, file_path, SIZE_MAX, READ, &file) ==
          PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_open(&volume, dotdot, LENGTH(dotdot), READ, &file) ==
          PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_open(&volume, embedded_nul, LENGTH(embedded_nul), READ, &file) ==
          PWL_EFI_INVALID_PARAMETER);
    CHECK(pwl_efi_archive_open(&volume, absent, LENGTH(absent), READ, &file) ==
          PWL_EFI_NOT_FOUND);
    CHECK(file.volume == NULL);

    CHECK(pwl_efi_archive_open(&volume, file_path, LENGTH(file_path), READ, &file) ==
          PWL_EFI_SUCCESS);
    CHECK(pwl_efi_archive_get_info(&file, system_info_guid, sizeof(system_info_guid),
                                  &count, NULL) == PWL_EFI_UNSUPPORTED && count == 0);
    CHECK(pwl_efi_archive_close(&file) == PWL_EFI_SUCCESS);
    CHECK(!memcmp(archive, before, sizeof(archive)));
}

int main(void)
{
    open_read_and_get_info();
    refused_operations();
    puts("EFI archive volume: Open/Read/GetInfo and refusal checks passed");
    return 0;
}
