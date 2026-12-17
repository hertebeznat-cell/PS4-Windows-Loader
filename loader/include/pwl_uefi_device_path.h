#ifndef PWL_UEFI_DEVICE_PATH_H
#define PWL_UEFI_DEVICE_PATH_H

#include <stddef.h>
#include <stdint.h>

/* Bounded, read-only decoding of a packed EFI_DEVICE_PATH_PROTOCOL byte
 * stream (UEFI 2.11, sections 10.2, 10.3.5.4 and 10.4.1).
 * No firmware services, native structs, allocations or aligned reads.
 */
enum pwl_dp_result {
    PWL_DP_INVALID = 0,
    PWL_DP_NODE,
    PWL_DP_END_INSTANCE,
    PWL_DP_END_ENTIRE
};

struct pwl_dp_node {
    uint8_t type;
    uint8_t subtype;
    const uint8_t *payload; /* borrowed from bytes; may be unaligned */
    size_t payload_size;
};

/* Start *offset at zero. On success, advance it and fill *node (if non-null).
 * On INVALID neither output is changed. Stop at END_ENTIRE; calling at EOF
 * returns INVALID, so a missing terminator cannot look like success.
 * bytes/size must describe one exact, immutable device-path field, not the
 * rest of an enclosing buffer. Ordinary unknown nodes are returned opaque.
 * A FilePath node carries a single little-endian CHAR16 string including
 * its final NUL; multiple FilePath nodes are returned separately.
 */
enum pwl_dp_result pwl_dp_next(const uint8_t *bytes, size_t size,
                               size_t *offset, struct pwl_dp_node *node);

/* Return 1 only if the entire span is well framed and ends with End Entire.
 * Checks end nodes and FilePath string framing, not the payload semantics of
 * other node types, string normalization, device existence or bootability.
 */
int pwl_dp_validate(const uint8_t *bytes, size_t size);

#endif
