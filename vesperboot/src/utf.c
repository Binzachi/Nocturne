#include "boot_manager.h"

static EFI_STATUS decode_utf8(const UINT8 *source, UINTN source_size,
                              UINTN *offset, UINT32 *codepoint) {
    UINT8 first;
    UINTN continuation_count;
    UINT32 value, minimum;
    if (source == 0 || offset == 0 || codepoint == 0 || *offset >= source_size)
        return EFI_INVALID_PARAMETER;
    first = source[(*offset)++];
    if (first == 0) return EFI_COMPROMISED_DATA;
    if (first <= 0x7F) {
        *codepoint = first;
        return EFI_SUCCESS;
    }
    if (first >= 0xC2 && first <= 0xDF) {
        value = first & 0x1F;
        continuation_count = 1;
        minimum = 0x80;
    } else if (first >= 0xE0 && first <= 0xEF) {
        value = first & 0x0F;
        continuation_count = 2;
        minimum = 0x800;
    } else if (first >= 0xF0 && first <= 0xF4) {
        value = first & 0x07;
        continuation_count = 3;
        minimum = 0x10000;
    } else {
        return EFI_COMPROMISED_DATA;
    }
    if (continuation_count > source_size - *offset)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < continuation_count; i++) {
        UINT8 next = source[(*offset)++];
        if ((next & 0xC0) != 0x80) return EFI_COMPROMISED_DATA;
        value = (value << 6) | (next & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF ||
        (value >= 0xD800 && value <= 0xDFFF))
        return EFI_COMPROMISED_DATA;
    *codepoint = value;
    return EFI_SUCCESS;
}

EFI_STATUS boot_utf8_to_utf16(const char *source, UINTN source_size,
                              UINT8 *destination_bytes, UINTN destination_capacity,
                              UINTN *destination_units) {
    UINTN offset = 0, written = 0;
    if (destination_units != 0) *destination_units = 0;
    if (destination_units == 0 || (source_size != 0 && source == 0) ||
        ((destination_bytes == 0) != (destination_capacity == 0)) ||
        (destination_bytes != 0 && destination_capacity > UINTPTR_MAX / sizeof(CHAR16)))
        return EFI_INVALID_PARAMETER;
    while (offset < source_size) {
        UINT32 codepoint;
        EFI_STATUS status = decode_utf8((const UINT8 *)source, source_size,
                                        &offset, &codepoint);
        if (EFI_ERROR(status)) return status;
        UINTN needed = codepoint <= 0xFFFF ? 1 : 2;
        if (written > UINTPTR_MAX - needed) return EFI_BAD_BUFFER_SIZE;
        if (destination_bytes != 0 &&
            (written + needed >= destination_capacity ||
             written + needed > UINTPTR_MAX / sizeof(CHAR16)))
            return EFI_BAD_BUFFER_SIZE;
        if (destination_bytes != 0) {
            if (needed == 1) {
                destination_bytes[written * sizeof(CHAR16)] = (UINT8)codepoint;
                destination_bytes[written * sizeof(CHAR16) + 1] = (UINT8)(codepoint >> 8);
            } else {
                UINT32 adjusted = codepoint - 0x10000;
                UINT16 high = (UINT16)(0xD800 + (adjusted >> 10));
                UINT16 low = (UINT16)(0xDC00 + (adjusted & 0x3FF));
                destination_bytes[written * sizeof(CHAR16)] = (UINT8)high;
                destination_bytes[written * sizeof(CHAR16) + 1] = (UINT8)(high >> 8);
                destination_bytes[(written + 1) * sizeof(CHAR16)] = (UINT8)low;
                destination_bytes[(written + 1) * sizeof(CHAR16) + 1] = (UINT8)(low >> 8);
            }
        }
        written += needed;
    }
    if (destination_bytes != 0) {
        destination_bytes[written * sizeof(CHAR16)] = 0;
        destination_bytes[written * sizeof(CHAR16) + 1] = 0;
    }
    *destination_units = written;
    return EFI_SUCCESS;
}

EFI_STATUS boot_utf16le_to_utf8(const UINT8 *source_bytes, UINTN source_size,
                                UINT8 *destination_bytes,
                                UINTN destination_capacity,
                                UINTN *destination_size) {
    UINTN offset = 0, written = 0;
    if (destination_size != 0) *destination_size = 0;
    if (destination_size == 0 || (source_size != 0 && source_bytes == 0) ||
        ((destination_bytes == 0) != (destination_capacity == 0)))
        return EFI_INVALID_PARAMETER;
    if ((source_size & 1) != 0) return EFI_COMPROMISED_DATA;
    while (offset < source_size) {
        UINT32 codepoint = (UINT32)source_bytes[offset] |
                           ((UINT32)source_bytes[offset + 1] << 8);
        offset += sizeof(UINT16);
        if (codepoint == 0) return EFI_COMPROMISED_DATA;
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
            if (source_size - offset < sizeof(UINT16))
                return EFI_COMPROMISED_DATA;
            UINT32 low = (UINT32)source_bytes[offset] |
                         ((UINT32)source_bytes[offset + 1] << 8);
            if (low < 0xDC00 || low > 0xDFFF)
                return EFI_COMPROMISED_DATA;
            offset += sizeof(UINT16);
            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) +
                        (low - 0xDC00);
        } else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF) {
            return EFI_COMPROMISED_DATA;
        }
        UINTN needed = codepoint <= 0x7F ? 1
            : codepoint <= 0x7FF ? 2
            : codepoint <= 0xFFFF ? 3 : 4;
        if (written > UINTPTR_MAX - needed)
            return EFI_BAD_BUFFER_SIZE;
        if (destination_bytes != 0 &&
            written + needed >= destination_capacity)
            return EFI_BAD_BUFFER_SIZE;
        if (destination_bytes != 0) {
            if (needed == 1) {
                destination_bytes[written] = (UINT8)codepoint;
            } else if (needed == 2) {
                destination_bytes[written] = (UINT8)(0xC0 | (codepoint >> 6));
                destination_bytes[written + 1] = (UINT8)(0x80 | (codepoint & 0x3F));
            } else if (needed == 3) {
                destination_bytes[written] = (UINT8)(0xE0 | (codepoint >> 12));
                destination_bytes[written + 1] = (UINT8)(0x80 | ((codepoint >> 6) & 0x3F));
                destination_bytes[written + 2] = (UINT8)(0x80 | (codepoint & 0x3F));
            } else {
                destination_bytes[written] = (UINT8)(0xF0 | (codepoint >> 18));
                destination_bytes[written + 1] = (UINT8)(0x80 | ((codepoint >> 12) & 0x3F));
                destination_bytes[written + 2] = (UINT8)(0x80 | ((codepoint >> 6) & 0x3F));
                destination_bytes[written + 3] = (UINT8)(0x80 | (codepoint & 0x3F));
            }
        }
        written += needed;
    }
    if (destination_bytes != 0) destination_bytes[written] = 0;
    *destination_size = written;
    return EFI_SUCCESS;
}

EFI_STATUS boot_validate_efi_path(const char *path, UINTN path_length,
                                  BOOLEAN allow_spaces) {
    UINTN offset = 1;
    UINT8 component = 0;
    BOOLEAN previous_separator = 1;
    if (path == 0 || path_length < 2 ||
        (path[0] != '/' && path[0] != '\\') ||
        path[path_length - 1] == '/' || path[path_length - 1] == '\\')
        return EFI_INVALID_PARAMETER;
    while (offset < path_length) {
        UINT32 codepoint;
        EFI_STATUS status = decode_utf8((const UINT8 *)path, path_length,
                                        &offset, &codepoint);
        if (EFI_ERROR(status)) return status;
        if (codepoint < 0x80) {
            UINT8 value = (UINT8)codepoint;
            if (value < 0x20 || value == 0x7F || value == ':' ||
                value == '*' || value == '?' || value == '"' ||
                value == '<' || value == '>' || value == '|' ||
                (!allow_spaces && value == ' '))
                return EFI_INVALID_PARAMETER;
            if (value == '/' || value == '\\') {
                if (previous_separator || component == 1 || component == 2)
                    return EFI_INVALID_PARAMETER;
                previous_separator = 1;
                component = 0;
                continue;
            }
        }
        previous_separator = 0;
        if (codepoint == '.')
            component = component == 0 ? 1 : component == 1 ? 2 : 3;
        else
            component = 3;
    }
    if (component == 1 || component == 2) return EFI_INVALID_PARAMETER;
    return EFI_SUCCESS;
}
