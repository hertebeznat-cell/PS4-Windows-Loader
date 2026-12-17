#include "pwl_uefi_device_path.h"

enum {
    DP_HEADER_SIZE = 4,
    DP_MEDIA = 0x04, DP_MEDIA_FILEPATH = 0x04,
    DP_END = 0x7f, DP_END_INSTANCE = 0x01, DP_END_ENTIRE = 0xff
};

static int filepath_framed(const uint8_t *p, size_t size)
{
    size_t i;

    if (size < 2 || size % 2 != 0 || p[size - 2] != 0 || p[size - 1] != 0)
        return 0;
    for (i = 0; i < size - 2; i += 2)
        if (p[i] == 0 && p[i + 1] == 0)
            return 0;
    return 1;
}

enum pwl_dp_result pwl_dp_next(const uint8_t *bytes, size_t size,
                               size_t *offset, struct pwl_dp_node *node)
{
    const uint8_t *p;
    size_t at, available, length;
    enum pwl_dp_result result = PWL_DP_NODE;

    if (bytes == NULL || offset == NULL)
        return PWL_DP_INVALID;
    at = *offset;
    if (at > size || size - at < DP_HEADER_SIZE)
        return PWL_DP_INVALID;
    available = size - at;
    p = bytes + at;
    length = (size_t)p[2] | ((size_t)p[3] << 8);
    if (length < DP_HEADER_SIZE || length > available)
        return PWL_DP_INVALID;

    if (p[0] == DP_END) {
        if (length != DP_HEADER_SIZE)
            return PWL_DP_INVALID;
        if (p[1] == DP_END_ENTIRE && length == available)
            result = PWL_DP_END_ENTIRE;
        else if (p[1] == DP_END_INSTANCE && available - length >= DP_HEADER_SIZE)
            result = PWL_DP_END_INSTANCE;
        else
            return PWL_DP_INVALID;
    } else if (p[0] == DP_MEDIA && p[1] == DP_MEDIA_FILEPATH &&
               !filepath_framed(p + DP_HEADER_SIZE, length - DP_HEADER_SIZE)) {
        return PWL_DP_INVALID;
    }

    if (node != NULL) {
        node->type = p[0];
        node->subtype = p[1];
        node->payload = p + DP_HEADER_SIZE;
        node->payload_size = length - DP_HEADER_SIZE;
    }
    *offset = at + length;
    return result;
}

int pwl_dp_validate(const uint8_t *bytes, size_t size)
{
    size_t offset = 0;
    enum pwl_dp_result result;

    do {
        result = pwl_dp_next(bytes, size, &offset, NULL);
    } while (result == PWL_DP_NODE || result == PWL_DP_END_INSTANCE);
    return result == PWL_DP_END_ENTIRE;
}
