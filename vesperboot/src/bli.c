#include "boot_manager.h"

#define BLI_FEATURE_CONFIG_TIMEOUT (UINT64_C(1) << 0)
#define BLI_FEATURE_CONFIG_TIMEOUT_ONESHOT (UINT64_C(1) << 1)
#define BLI_FEATURE_ENTRY_DEFAULT (UINT64_C(1) << 2)
#define BLI_FEATURE_ENTRY_ONESHOT (UINT64_C(1) << 3)
#define BLI_FEATURE_SAVED_ENTRY (UINT64_C(1) << 9)
#define BLI_FEATURE_ENTRY_PREFERRED (UINT64_C(1) << 19)
#define BLI_FEATURES_BASE (BLI_FEATURE_ENTRY_DEFAULT | BLI_FEATURE_ENTRY_ONESHOT | \
                           BLI_FEATURE_SAVED_ENTRY | BLI_FEATURE_ENTRY_PREFERRED | \
                           BLI_FEATURE_CONFIG_TIMEOUT | BLI_FEATURE_CONFIG_TIMEOUT_ONESHOT)

static EFI_GUID loader_variable_guid = EFI_LOADER_VARIABLE_GUID;
static EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID device_path_guid = EFI_DEVICE_PATH_PROTOCOL_GUID;
static void *retained_bli_pool;
static CHAR16 loader_device_part_uuid_name[] = {
    'L','o','a','d','e','r','D','e','v','i','c','e','P','a','r','t','U','U','I','D',0
};
static CHAR16 loader_image_identifier_name[] = {
    'L','o','a','d','e','r','I','m','a','g','e','I','d','e','n','t','i','f','i','e','r',0
};

static EFI_STATUS write_loader_string(BootRegistry *registry,
                                      EFI_SYSTEM_TABLE *system_table,
                                      const CHAR16 *name, const char *value,
                                      UINT32 attributes);
static BOOLEAN target_external_id_publishable(const BootRegistry *registry, UINTN index);

static EFI_STATUS bli_close_protocol(EFI_SYSTEM_TABLE *system_table,
                                     EFI_HANDLE handle, EFI_GUID *guid,
                                     EFI_HANDLE image_handle,
                                     BootRegistry *registry,
                                     BOOLEAN *opened) {
    EFI_STATUS status;
    if (system_table == 0 || opened == 0) return EFI_INVALID_PARAMETER;
    if (!*opened) return EFI_SUCCESS;
    if (system_table->BootServices == 0 || handle == 0 || guid == 0 ||
        image_handle == 0 || system_table->BootServices->CloseProtocol == 0)
        status = EFI_UNSUPPORTED;
    else
        status = system_table->BootServices->CloseProtocol(handle, guid,
                                                            image_handle, 0);
    if (status == EFI_SUCCESS) {
        *opened = 0;
        return EFI_SUCCESS;
    }
    if (registry != 0) {
        registry->resource_ownership_uncertain = 1;
        registry_record_scan_cleanup_status(registry, status);
    }
    efi_mark_launch_resource_uncertain();
    return normalize_service_status(status);
}

static UINT16 read_device_path_u16(const UINT8 *data) {
    return (UINT16)((UINT16)data[0] | ((UINT16)data[1] << 8));
}

static UINT32 read_device_path_u32(const UINT8 *data) {
    return (UINT32)data[0] | ((UINT32)data[1] << 8) |
           ((UINT32)data[2] << 16) | ((UINT32)data[3] << 24);
}

static UINT64 read_device_path_u64(const UINT8 *data) {
    UINT64 value = 0;
    for (UINTN i = 0; i < 8; i++) value |= (UINT64)data[i] << (i * 8);
    return value;
}

static void append_hex8(CHAR16 *text, UINTN *cursor, UINT8 value) {
    static const CHAR16 hex[] = {'0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'};
    text[(*cursor)++] = hex[value >> 4];
    text[(*cursor)++] = hex[value & 0x0F];
}

static void append_hex16(CHAR16 *text, UINTN *cursor, UINT16 value) {
    static const CHAR16 hex[] = {'0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'};
    for (INTN shift = 12; shift >= 0; shift -= 4)
        text[(*cursor)++] = hex[(value >> shift) & 0xF];
}

static void append_hex32(CHAR16 *text, UINTN *cursor, UINT32 value) {
    append_hex16(text, cursor, (UINT16)(value >> 16));
    append_hex16(text, cursor, (UINT16)value);
}

static EFI_STATUS loaded_image_partition_guid(EFI_SYSTEM_TABLE *system_table,
                                               EFI_HANDLE image_handle,
                                               BootRegistry *registry,
                                               EFI_GUID *partition_guid) {
    EFI_LOADED_IMAGE_PROTOCOL *loaded = 0;
    void *loaded_interface = 0, *device_path_interface = 0;
    UINT8 *device_path = 0;
    EFI_HANDLE volume_handle = 0;
    UINTN offset = 0;
    EFI_STATUS status, close_status;
    BOOLEAN found = 0, loaded_open = 0, device_path_open = 0;
    EFI_GUID candidate = {0};
    if (system_table == 0 || system_table->BootServices == 0 || image_handle == 0 ||
        partition_guid == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &loaded_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    loaded_open = 1;
    if (loaded_interface == 0) { status = EFI_COMPROMISED_DATA; goto close_loaded; }
    loaded = loaded_interface;
    if (loaded->DeviceHandle == 0) { status = EFI_NOT_FOUND; goto close_loaded; }
    volume_handle = loaded->DeviceHandle;
    status = bli_close_protocol(system_table, image_handle,
        &loaded_image_guid, image_handle, registry, &loaded_open);
    if (status != EFI_SUCCESS) return status;
    status = system_table->BootServices->OpenProtocol(volume_handle,
        &device_path_guid, &device_path_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    device_path_open = 1;
    if (device_path_interface == 0) {
        status = EFI_COMPROMISED_DATA;
        goto close_device_path;
    }
    device_path = device_path_interface;
    /* The terminating End Entire node defines device-path size. */
    for (;;) {
        if (offset > UINTPTR_MAX - 4) { status = EFI_COMPROMISED_DATA; goto close_device_path; }
        UINT8 type = device_path[offset], subtype = device_path[offset + 1];
        UINT16 node_length = read_device_path_u16(device_path + offset + 2);
        if (node_length < 4 || offset > UINTPTR_MAX - node_length)
            { status = EFI_COMPROMISED_DATA; goto close_device_path; }
        if (type == 0x7F) {
            if (node_length != 4 || subtype != 0xFF) {
                status = EFI_COMPROMISED_DATA;
                goto close_device_path;
            }
        }
        if (type == 0x04 && subtype == 0x01) {
            if (node_length != 42 || found || device_path[offset + 40] != 2 ||
                device_path[offset + 41] != 2 ||
                read_device_path_u32(device_path + offset + 4) == 0 ||
                read_device_path_u64(device_path + offset + 16) == 0) {
                status = EFI_COMPROMISED_DATA;
                goto close_device_path;
            }
            EFI_GUID current = {0};
            for (UINTN i = 0; i < sizeof(current); i++)
                ((UINT8 *)&current)[i] = device_path[offset + 24 + i];
            candidate = current;
            found = 1;
        }
        offset += node_length;
        if (type == 0x7F) {
            break;
        }
    }
    status = found ? EFI_SUCCESS : EFI_NOT_FOUND;
close_device_path:
    close_status = bli_close_protocol(system_table, volume_handle,
        &device_path_guid, image_handle, registry, &device_path_open);
    if (close_status != EFI_SUCCESS)
        return status != EFI_SUCCESS ? status : close_status;
    if (status == EFI_SUCCESS) *partition_guid = candidate;
    return status;
close_loaded:
    close_status = bli_close_protocol(system_table, image_handle,
        &loaded_image_guid, image_handle, registry, &loaded_open);
    return status != EFI_SUCCESS ? status : close_status;
}

EFI_STATUS bli_publish_device_part_uuid(EFI_HANDLE image_handle,
                                       EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry) {
    UINT32 attributes = 0;
    UINTN data_size = 0;
    EFI_GUID partition_guid;
    CHAR16 value[37];
    UINTN cursor = 0;
    EFI_STATUS status;
    if (system_table == 0 || system_table->RuntimeServices == 0 || registry == 0 ||
        system_table->RuntimeServices->GetVariable == 0 ||
        system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->GetVariable(loader_device_part_uuid_name,
        &loader_variable_guid, &attributes, &data_size, 0);
    if (status == EFI_SUCCESS || status == EFI_BUFFER_TOO_SMALL)
        return EFI_SUCCESS; /* Preserve the originating-loader value across chainloads. */
    if (status != EFI_NOT_FOUND) return status;
    status = loaded_image_partition_guid(system_table, image_handle, registry,
                                         &partition_guid);
    if (EFI_ERROR(status)) return status;
    append_hex32(value, &cursor, partition_guid.Data1);
    value[cursor++] = '-';
    append_hex16(value, &cursor, partition_guid.Data2);
    value[cursor++] = '-';
    append_hex16(value, &cursor, partition_guid.Data3);
    value[cursor++] = '-';
    append_hex16(value, &cursor,
                 (UINT16)(((UINT16)partition_guid.Data4[0] << 8) | partition_guid.Data4[1]));
    value[cursor++] = '-';
    for (UINTN i = 2; i < 8; i++) append_hex8(value, &cursor, partition_guid.Data4[i]);
    value[cursor] = 0;
    return system_table->RuntimeServices->SetVariable(loader_device_part_uuid_name,
        &loader_variable_guid, EFI_VARIABLE_BOOTSERVICE_ACCESS |
        EFI_VARIABLE_RUNTIME_ACCESS, sizeof(value), value);
}

EFI_STATUS bli_device_part_uuid_matches_image(EFI_HANDLE image_handle,
                                               EFI_SYSTEM_TABLE *system_table,
                                               BootRegistry *registry,
                                               BOOLEAN *matches) {
    CHAR16 current[37] = {0};
    CHAR16 expected[37] = {0};
    EFI_GUID partition_guid;
    UINT32 attributes = 0;
    UINTN data_size = sizeof(current), cursor = 0;
    EFI_STATUS status;
    if (matches != 0) *matches = 0;
    if (matches == 0 || system_table == 0 || registry == 0 ||
        system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->GetVariable == 0)
        return EFI_INVALID_PARAMETER;
    status = system_table->RuntimeServices->GetVariable(loader_device_part_uuid_name,
        &loader_variable_guid, &attributes, &data_size, current);
    if (EFI_ERROR(status)) return status;
    if (data_size != sizeof(current) || current[36] != 0)
        return EFI_COMPROMISED_DATA;
    status = loaded_image_partition_guid(system_table, image_handle, registry,
                                         &partition_guid);
    if (EFI_ERROR(status)) return status;
    append_hex32(expected, &cursor, partition_guid.Data1);
    expected[cursor++] = '-';
    append_hex16(expected, &cursor, partition_guid.Data2);
    expected[cursor++] = '-';
    append_hex16(expected, &cursor, partition_guid.Data3);
    expected[cursor++] = '-';
    append_hex16(expected, &cursor,
        (UINT16)(((UINT16)partition_guid.Data4[0] << 8) | partition_guid.Data4[1]));
    expected[cursor++] = '-';
    for (UINTN i = 2; i < 8; i++) append_hex8(expected, &cursor, partition_guid.Data4[i]);
    expected[cursor] = 0;
    for (UINTN i = 0; i < 36; i++) {
        CHAR16 value = current[i];
        if (value >= 'a' && value <= 'f') value = (CHAR16)(value - 'a' + 'A');
        if (value != expected[i]) return EFI_SUCCESS;
    }
    *matches = 1;
    return EFI_SUCCESS;
}

static BOOLEAN path_separator(CHAR16 value) {
    return value == '\\' || value == '/';
}

static EFI_STATUS measure_or_copy_loaded_path(const UINT8 *device_path,
                                             CHAR16 *output,
                                             UINTN output_capacity,
                                             UINTN *path_units) {
    UINTN offset = 0, used = 0;
    BOOLEAN found_file_path = 0, previous_separator = 0;
    if (device_path == 0 || path_units == 0 ||
        ((output == 0) != (output_capacity == 0)))
        return EFI_INVALID_PARAMETER;
    for (;;) {
        UINT8 type, subtype;
        UINT16 node_length;
        if (offset > UINTPTR_MAX - 4) return EFI_COMPROMISED_DATA;
        type = device_path[offset];
        subtype = device_path[offset + 1];
        node_length = read_device_path_u16(device_path + offset + 2);
        if (node_length < 4 || offset > UINTPTR_MAX - node_length)
            return EFI_COMPROMISED_DATA;
        if (type == 0x7F) {
            if (node_length != 4) return EFI_COMPROMISED_DATA;
            if (subtype == 0x01) return EFI_UNSUPPORTED;
            if (subtype != 0xFF) return EFI_COMPROMISED_DATA;
            offset += node_length;
            break;
        }
        if (type == 0x04 && subtype == 0x04) {
            UINTN payload_size = node_length - 4;
            UINTN node_units, content_units, skip_first = 0;
            BOOLEAN insert_separator = 0;
            const UINT8 *source = device_path + offset + 4;
            if (payload_size < sizeof(CHAR16) ||
                (payload_size & (sizeof(CHAR16) - 1)) != 0)
                return EFI_COMPROMISED_DATA;
            node_units = payload_size / sizeof(CHAR16);
            if (read_device_path_u16(source + (node_units - 1) * sizeof(CHAR16)) != 0)
                return EFI_COMPROMISED_DATA;
            content_units = node_units - 1;
            if (content_units != 0 && used == 0 &&
                !path_separator(read_device_path_u16(source)))
                return EFI_COMPROMISED_DATA;
            for (UINTN i = 0; i < content_units; i++) {
                UINT16 value = read_device_path_u16(source + i * sizeof(CHAR16));
                if (value == 0 || value < 0x20 || value == 0x7F)
                    return EFI_COMPROMISED_DATA;
                if (value >= 0xD800 && value <= 0xDBFF) {
                    if (i + 1 >= content_units) return EFI_COMPROMISED_DATA;
                    UINT16 low = read_device_path_u16(source + (i + 1) * sizeof(CHAR16));
                    if (low < 0xDC00 || low > 0xDFFF)
                        return EFI_COMPROMISED_DATA;
                    i++;
                } else if (value >= 0xDC00 && value <= 0xDFFF) {
                    return EFI_COMPROMISED_DATA;
                }
            }
            if (content_units != 0 && used != 0) {
                BOOLEAN starts_separator =
                    path_separator(read_device_path_u16(source));
                if (previous_separator && starts_separator)
                    skip_first = 1;
                else if (!previous_separator && !starts_separator)
                    insert_separator = 1;
            }
            UINTN appended_units = content_units - skip_first +
                                   (insert_separator ? 1 : 0);
            if (appended_units > UINTPTR_MAX - used)
                return EFI_BAD_BUFFER_SIZE;
            if (output != 0 && (used >= output_capacity ||
                appended_units > output_capacity - used - 1))
                return EFI_BAD_BUFFER_SIZE;
            if (insert_separator) {
                if (output != 0) output[used] = '\\';
                used++;
            }
            for (UINTN i = skip_first; i < content_units; i++) {
                UINT16 value = read_device_path_u16(source + i * sizeof(CHAR16));
                if (output != 0) output[used] = value;
                used++;
            }
            if (content_units != 0) {
                UINT16 last = read_device_path_u16(
                    source + (content_units - 1) * sizeof(CHAR16));
                previous_separator = path_separator(last);
            }
            found_file_path = 1;
        }
        offset += node_length;
    }
    if (!found_file_path || used < 2) return EFI_NOT_FOUND;
    if (output != 0) {
        if (used >= output_capacity) return EFI_BAD_BUFFER_SIZE;
        output[used] = 0;
    }
    *path_units = used;
    return EFI_SUCCESS;
}

static EFI_STATUS loaded_image_file_path(EFI_SYSTEM_TABLE *system_table,
                                         BootRegistry *registry,
                                         EFI_HANDLE image_handle,
                                         CHAR16 **output,
                                         UINTN *path_units) {
    EFI_LOADED_IMAGE_PROTOCOL *loaded = 0;
    void *loaded_interface = 0;
    EFI_STATUS status, close_status;
    BOOLEAN loaded_open = 0;
    CHAR16 *path = 0;
    if (system_table == 0 || system_table->BootServices == 0 || image_handle == 0 ||
        registry == 0 || output == 0 || path_units == 0)
        return EFI_INVALID_PARAMETER;
    *output = 0;
    *path_units = 0;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &loaded_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    loaded_open = 1;
    if (loaded_interface == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    loaded = loaded_interface;
    if (loaded->FilePath == 0) { status = EFI_NOT_FOUND; goto done; }
    status = measure_or_copy_loaded_path(loaded->FilePath, 0, 0, path_units);
    if (EFI_ERROR(status)) goto done;
    if (*path_units >= UINTPTR_MAX / sizeof(CHAR16)) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    UINTN allocation_size = (*path_units + 1) * sizeof(CHAR16);
    path = alloc_pool(system_table, registry, allocation_size, &status);
    if (EFI_ERROR(status)) goto done;
    UINTN copied_units = 0;
    status = measure_or_copy_loaded_path(loaded->FilePath, path,
                                         *path_units + 1, &copied_units);
    if (EFI_ERROR(status) || copied_units != *path_units) {
        if (status == EFI_SUCCESS) status = EFI_MEDIA_CHANGED;
        goto done;
    }
done:
    close_status = bli_close_protocol(system_table, image_handle,
        &loaded_image_guid, image_handle, registry, &loaded_open);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    if (status != EFI_SUCCESS) {
        if (path != 0)
            (void)release_transient_pool(system_table, registry, (void **)&path);
        return status;
    }
    *output = path;
    return EFI_SUCCESS;
}

EFI_STATUS bli_publish_image_identifier(EFI_HANDLE image_handle,
                                        EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry) {
    const UINT32 attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    UINTN data_size = 0;
    UINTN path_units = 0;
    CHAR16 *image_path = 0;
    EFI_STATUS status;
    if (system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->GetVariable == 0 ||
        system_table->RuntimeServices->SetVariable == 0 || registry == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->GetVariable(loader_image_identifier_name,
        &loader_variable_guid, 0, &data_size, 0);
    if (status == EFI_SUCCESS || status == EFI_BUFFER_TOO_SMALL)
        return EFI_SUCCESS; /* Preserve the first boot-manager identity across chainloads. */
    if (status != EFI_NOT_FOUND) return status;
    status = loaded_image_file_path(system_table, registry, image_handle,
                                    &image_path, &path_units);
    if (EFI_ERROR(status)) return status;
    status = normalize_service_status(system_table->RuntimeServices->SetVariable(
        loader_image_identifier_name, &loader_variable_guid, attributes,
        (path_units + 1) * sizeof(CHAR16), image_path));
    EFI_STATUS cleanup_status = release_transient_pool(system_table, registry,
                                                       (void **)&image_path);
    return status != EFI_SUCCESS ? status : cleanup_status;
}

static BOOLEAN ascii_equal_fold(char left, char right) {
    if (left >= 'A' && left <= 'Z') left = (char)(left + ('a' - 'A'));
    if (right >= 'A' && right <= 'Z') right = (char)(right + ('a' - 'A'));
    return left == right;
}

static BOOLEAN text_equal_fold(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (!ascii_equal_fold(left[i], right[i])) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN text_equal_exact(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (left[i] != right[i]) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN glob_class_match(const char *pattern, UINTN start, char value,
                                UINTN *next, BOOLEAN *valid) {
    UINTN i = start + 1;
    BOOLEAN matched = 0, any = 0;
    char folded_value = value;
    if (folded_value >= 'A' && folded_value <= 'Z')
        folded_value = (char)(folded_value + ('a' - 'A'));
    while (pattern[i] != '\0' && pattern[i] != ']') {
        char first = pattern[i++];
        char last = first;
        if ((UINT8)first < 0x21 || (UINT8)first > 0x7E || first == '\\') {
            *valid = 0;
            return 0;
        }
        if (pattern[i] == '-' && pattern[i + 1] != '\0' && pattern[i + 1] != ']') {
            last = pattern[i + 1];
            i += 2;
            if ((UINT8)last < 0x21 || (UINT8)last > 0x7E || last == '\\') {
                *valid = 0;
                return 0;
            }
        }
        if (first >= 'A' && first <= 'Z') first = (char)(first + ('a' - 'A'));
        if (last >= 'A' && last <= 'Z') last = (char)(last + ('a' - 'A'));
        if (first > last) { *valid = 0; return 0; }
        any = 1;
        if (folded_value >= first && folded_value <= last) matched = 1;
    }
    if (pattern[i] != ']' || !any) { *valid = 0; return 0; }
    *next = i + 1;
    return matched;
}

static BOOLEAN selector_valid(const char *selector) {
    UINTN i = 0, length = 0;
    if (selector == 0 || selector[0] == '\0') return 0;
    while (selector[length] != '\0') length++;
    if (text_equal_fold(selector, "@saved")) return 1;
    while (i < length) {
        if (selector[i] == '[') {
            UINTN next = i;
            BOOLEAN valid = 1;
            (void)glob_class_match(selector, i, 'a', &next, &valid);
            if (!valid) return 0;
            i = next;
            continue;
        }
        UINT8 value = (UINT8)selector[i];
        if (selector[i] == '\\' || value < 0x21 ||
            value > 0x7E) return 0;
        i++;
    }
    return 1;
}

BOOLEAN bli_selector_value_valid(const char *value) {
    if (value == 0 || value[0] == '\0') return 0;
    for (UINTN i = 0; value[i] != '\0'; i++)
        if ((UINT8)value[i] < 0x20 || (UINT8)value[i] > 0x7E) return 0;
    return 1;
}

static BOOLEAN selector_matches(const char *pattern, const char *text) {
    UINTN p = 0, t = 0, star = UINT64_MAX, retry = 0;
    while (text[t] != '\0') {
        if (pattern[p] == '*') {
            star = p++;
            retry = t;
            continue;
        }
        if (pattern[p] == '?' || ascii_equal_fold(pattern[p], text[t])) {
            p++;
            t++;
            continue;
        }
        if (pattern[p] == '[') {
            UINTN next = p;
            BOOLEAN valid = 1;
            if (glob_class_match(pattern, p, text[t], &next, &valid)) {
                p = next;
                t++;
                continue;
            }
        }
        if (star != UINT64_MAX) {
            p = star + 1;
            t = ++retry;
            continue;
        }
        return 0;
    }
    while (pattern[p] == '*') p++;
    return pattern[p] == '\0';
}

static EFI_STATUS read_selector(EFI_SYSTEM_TABLE *system_table,
                                BootRegistry *registry, const CHAR16 *name,
                                char **output, BOOLEAN *present) {
    UINT32 attributes = 0;
    UINTN size = 0, actual_size, units, length = 0;
    void *allocation = 0;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || name == 0 || output == 0 ||
        present == 0) return EFI_INVALID_PARAMETER;
    *present = 0;
    *output = 0;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->GetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->GetVariable((CHAR16 *)name, &loader_variable_guid,
                                                         &attributes, &size, 0);
    if (status == EFI_NOT_FOUND) return status;
    if (status != EFI_BUFFER_TOO_SMALL) {
        if (status == EFI_SUCCESS) *present = 1;
        return status == EFI_SUCCESS ? EFI_COMPROMISED_DATA : status;
    }
    *present = 1;
    if (size < sizeof(CHAR16) || (size % sizeof(CHAR16)) != 0) {
        return EFI_COMPROMISED_DATA;
    }
    allocation = alloc_pool(system_table, registry, size, &status);
    if (EFI_ERROR(status)) return status;
    actual_size = size;
    attributes = 0;
    status = system_table->RuntimeServices->GetVariable((CHAR16 *)name,
        &loader_variable_guid, &attributes, &actual_size, allocation);
    if (EFI_ERROR(status)) goto failed;
    if (actual_size < sizeof(CHAR16) || (actual_size % sizeof(CHAR16)) != 0 ||
        actual_size > size ||
        (attributes & (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                       EFI_VARIABLE_RUNTIME_ACCESS)) !=
            (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
             EFI_VARIABLE_RUNTIME_ACCESS)) {
        status = EFI_COMPROMISED_DATA;
        goto failed;
    }
    units = actual_size / sizeof(CHAR16);
    UINT8 *bytes = allocation;
    for (UINTN i = 0; i < units; i++) {
        UINT16 value = (UINT16)(bytes[i * 2] | ((UINT16)bytes[i * 2 + 1] << 8));
        if (i + 1 == units) {
            if (value != 0) {
                status = EFI_COMPROMISED_DATA;
                goto failed;
            }
            continue;
        }
        if (value < 0x20 || value > 0x7E) {
            status = EFI_COMPROMISED_DATA;
            goto failed;
        }
        bytes[length++] = (UINT8)value;
    }
    ((char *)bytes)[length] = '\0';
    if (length == 0) {
        status = EFI_COMPROMISED_DATA;
        goto failed;
    }
    *output = allocation;
    return EFI_SUCCESS;
failed:
    {
        EFI_STATUS cleanup_status = release_transient_pool(system_table, registry,
                                                           &allocation);
        return status != EFI_SUCCESS ? status : cleanup_status;
    }
}

static EFI_STATUS read_timeout(EFI_SYSTEM_TABLE *system_table, const CHAR16 *name,
                               UINT64 *seconds, BOOLEAN *force_menu,
                               BOOLEAN *menu_disabled, BOOLEAN *present) {
    UINT8 bytes[32];
    char text[16];
    UINT32 attributes = 0;
    UINTN size = sizeof(bytes);
    UINTN units, length = 0;
    UINT64 value = 0;
    EFI_STATUS status;
    *present = 0;
    *force_menu = 0;
    *menu_disabled = 0;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->GetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->GetVariable((CHAR16 *)name, &loader_variable_guid,
                                                         &attributes, &size, bytes);
    if (status != EFI_SUCCESS) return status;
    *present = 1;
    if (size < 2 * sizeof(CHAR16) || (size % sizeof(CHAR16)) != 0 ||
        (attributes & (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                       EFI_VARIABLE_RUNTIME_ACCESS)) !=
            (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
             EFI_VARIABLE_RUNTIME_ACCESS)) return EFI_COMPROMISED_DATA;
    units = size / sizeof(CHAR16);
    for (UINTN i = 0; i < units; i++) {
        UINT16 unit = (UINT16)(bytes[i * 2] | ((UINT16)bytes[i * 2 + 1] << 8));
        if (i + 1 == units) {
            if (unit != 0) return EFI_COMPROMISED_DATA;
            continue;
        }
        if (unit < 0x20 || unit > 0x7E || length + 1 >= sizeof(text))
            return EFI_COMPROMISED_DATA;
        text[length++] = (char)unit;
    }
    text[length] = '\0';
    if (text_equal_exact(text, "menu-force")) {
        *seconds = 0;
        *force_menu = 1;
        return EFI_SUCCESS;
    }
    if (text_equal_exact(text, "menu-hidden")) {
        *seconds = 0;
        return EFI_SUCCESS;
    }
    if (text_equal_exact(text, "menu-disabled")) {
        *seconds = 0;
        *menu_disabled = 1;
        return EFI_SUCCESS;
    }
    if (length == 0) return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < length; i++) {
        UINT32 digit;
        if (text[i] < '0' || text[i] > '9') return EFI_COMPROMISED_DATA;
        digit = (UINT32)(text[i] - '0');
        if (value > (UINT64_MAX - digit) / 10) return EFI_COMPROMISED_DATA;
        value = value * 10 + digit;
    }
    *seconds = value > UINT32_MAX ? UINT32_MAX : value;
    /* UINT32_MAX represents the menu-force behavior in this interface. */
    if (*seconds == UINT32_MAX) {
        *seconds = 0;
        *force_menu = 1;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS unset_variable(EFI_SYSTEM_TABLE *system_table, CHAR16 *name,
                                 UINT32 attributes) {
    EFI_STATUS status;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->SetVariable(name, &loader_variable_guid,
                                                         attributes, 0, 0);
    return status == EFI_NOT_FOUND ? EFI_SUCCESS : status;
}

static EFI_STATUS unset_oneshot(EFI_SYSTEM_TABLE *system_table) {
    static CHAR16 name[] = {'L','o','a','d','e','r','E','n','t','r','y','O','n','e','S','h','o','t',0};
    return unset_variable(system_table, name,
        EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
        EFI_VARIABLE_RUNTIME_ACCESS);
}

static void note_error(BootRegistry *registry, const char *message) {
    UINTN used = 0, i = 0;
    while (registry->last_diagnostic[used] != '\0' &&
           used + 1 < sizeof(registry->last_diagnostic)) used++;
    if (used != 0) {
        if (used + 2 >= sizeof(registry->last_diagnostic)) return;
        registry->last_diagnostic[used++] = ';';
        registry->last_diagnostic[used++] = ' ';
    }
    while (message[i] != '\0' && used + 1 < sizeof(registry->last_diagnostic))
        registry->last_diagnostic[used++] = message[i++];
    registry->last_diagnostic[used] = '\0';
}

EFI_STATUS bli_load_selection(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    static const CHAR16 default_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','D','e','f','a','u','l','t',0
    };
    static const CHAR16 preferred_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','P','r','e','f','e','r','r','e','d',0
    };
    static const CHAR16 oneshot_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','O','n','e','S','h','o','t',0
    };
    static const CHAR16 sysfail_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','S','y','s','F','a','i','l',0
    };
    static const CHAR16 saved_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','L','a','s','t','B','o','o','t','e','d',0
    };
    static CHAR16 timeout_name[] = {
        'L','o','a','d','e','r','C','o','n','f','i','g','T','i','m','e','o','u','t',0
    };
    static CHAR16 timeout_oneshot_name[] = {
        'L','o','a','d','e','r','C','o','n','f','i','g','T','i','m','e','o','u','t','O','n','e','S','h','o','t',0
    };
    EFI_STATUS status;
    BOOLEAN present = 0;
    BOOLEAN config_preferred_uses_saved, config_default_uses_saved;
    BOOLEAN default_uses_saved;
    UINT64 timeout_seconds = 0;
    char *temporary_selectors[5] = {0};
    registry->loader_variable_default = "";
    registry->loader_variable_preferred = "";
    registry->loader_variable_oneshot = "";
    registry->loader_variable_sysfail = "";
    registry->loader_saved_entry = "";
    status = read_selector(system_table, registry, default_name,
                           &temporary_selectors[0], &present);
    if (status == EFI_SUCCESS) registry->loader_variable_default = temporary_selectors[0];
    if (status != EFI_SUCCESS && status != EFI_NOT_FOUND) {
        note_error(registry, "Invalid LoaderEntryDefault ignored");
    }

    status = read_selector(system_table, registry, preferred_name,
                           &temporary_selectors[1], &present);
    if (status == EFI_SUCCESS) registry->loader_variable_preferred = temporary_selectors[1];
    if (status != EFI_SUCCESS && status != EFI_NOT_FOUND) {
        note_error(registry, "Invalid LoaderEntryPreferred ignored");
    }

    status = read_selector(system_table, registry, sysfail_name,
                           &temporary_selectors[2], &present);
    if (status == EFI_SUCCESS) registry->loader_variable_sysfail = temporary_selectors[2];
    if (status != EFI_SUCCESS && status != EFI_NOT_FOUND)
        note_error(registry, "Invalid LoaderEntrySysFail ignored");

    if (!registry->loader_oneshot_loaded) {
        status = read_selector(system_table, registry, oneshot_name,
                               &temporary_selectors[3], &present);
        if (status == EFI_SUCCESS) registry->loader_variable_oneshot = temporary_selectors[3];
        registry->loader_oneshot_loaded = 1;
        if (status != EFI_SUCCESS && status != EFI_NOT_FOUND) {
            note_error(registry, "Invalid LoaderEntryOneShot ignored");
        } else if (status == EFI_SUCCESS) {
            EFI_STATUS delete_status = unset_oneshot(system_table);
            if (EFI_ERROR(delete_status)) {
                note_error(registry, "LoaderEntryOneShot could not be cleared; it may be reused after restart");
                registry->auto_boot_blocked = 1;
                registry->automatic_boot = 0;
                registry->force_menu = 1;
            }
        }
    }

    /* Only configuration selectors define @saved; EFI selector values are literal IDs. */
    config_preferred_uses_saved = text_equal_fold(registry->loader_config_preferred,
                                                   "@saved");
    config_default_uses_saved = text_equal_fold(registry->loader_config_default,
                                                 "@saved");
    default_uses_saved = registry->loader_variable_default[0] == '\0' &&
                         config_default_uses_saved;
    /* Only default=@saved makes LastBooted persistent across ordinary launches. */
    registry->default_uses_saved = default_uses_saved;
    if (config_preferred_uses_saved || config_default_uses_saved) {
        status = read_selector(system_table, registry, saved_name,
                               &temporary_selectors[4], &present);
        if (status == EFI_SUCCESS) registry->loader_saved_entry = temporary_selectors[4];
        if (status != EFI_SUCCESS && status != EFI_NOT_FOUND) {
            note_error(registry, "Invalid LoaderEntryLastBooted ignored");
        }
    }

    BOOLEAN timeout_force_menu = 0, timeout_menu_disabled = 0;
    status = read_timeout(system_table, timeout_name, &timeout_seconds,
                          &timeout_force_menu, &timeout_menu_disabled, &present);
    if (status == EFI_SUCCESS) {
        registry->timeout_seconds = timeout_seconds;
        registry->force_menu = timeout_force_menu;
        registry->menu_disabled = timeout_menu_disabled;
        registry->automatic_boot = timeout_menu_disabled ||
                                   (timeout_seconds == 0 && !timeout_force_menu);
    } else if (status != EFI_NOT_FOUND) {
        note_error(registry, "Invalid LoaderConfigTimeout; loader.conf value retained");
    }

    if (!registry->loader_timeout_oneshot_loaded) {
        BOOLEAN oneshot_force_menu = 0, oneshot_menu_disabled = 0;
        registry->loader_timeout_oneshot_loaded = 1;
        status = read_timeout(system_table, timeout_oneshot_name, &timeout_seconds,
                              &oneshot_force_menu, &oneshot_menu_disabled, &present);
        if (status == EFI_SUCCESS) {
            registry->timeout_seconds = timeout_seconds;
            registry->force_menu = 1;
            registry->menu_disabled = 0;
            registry->automatic_boot = 0;
            registry->timeout_oneshot = 1;
            EFI_STATUS delete_status = unset_variable(system_table, timeout_oneshot_name,
                EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                EFI_VARIABLE_RUNTIME_ACCESS);
            if (EFI_ERROR(delete_status))
            {
                note_error(registry, "LoaderConfigTimeoutOneShot could not be cleared; automatic boot blocked for safety");
                registry->auto_boot_blocked = 1;
                registry->automatic_boot = 0;
                registry->force_menu = 1;
            }
        } else if (status != EFI_NOT_FOUND) {
            note_error(registry, "Invalid LoaderConfigTimeoutOneShot; persistent timeout retained");
        }
    }
    if (registry->auto_boot_blocked) {
        registry->automatic_boot = 0;
        registry->force_menu = 1;
        registry->menu_disabled = 0;
    }
    BOOLEAN have_temporary_selector = 0;
    for (UINTN i = 0; i < sizeof(temporary_selectors) / sizeof(temporary_selectors[0]); i++)
        if (temporary_selectors[i] != 0) have_temporary_selector = 1;
    EFI_STATUS selector_pack_status = EFI_SUCCESS;
    if (have_temporary_selector) {
        selector_pack_status = registry_pack_selectors(system_table, registry);
        if (EFI_ERROR(selector_pack_status)) {
            if (registry->loader_variable_default == temporary_selectors[0])
                registry->loader_variable_default = "";
            if (registry->loader_variable_preferred == temporary_selectors[1])
                registry->loader_variable_preferred = "";
            if (registry->loader_variable_sysfail == temporary_selectors[2])
                registry->loader_variable_sysfail = "";
            if (registry->loader_variable_oneshot == temporary_selectors[3])
                registry->loader_variable_oneshot = "";
            if (registry->loader_saved_entry == temporary_selectors[4])
                registry->loader_saved_entry = "";
            note_error(registry, "EFI selector storage could not be retained");
            registry->auto_boot_blocked = 1;
            registry->automatic_boot = 0;
            registry->force_menu = 1;
            registry->menu_disabled = 0;
        }
    }
    EFI_STATUS selector_release_status = EFI_SUCCESS;
    for (UINTN i = 0; i < sizeof(temporary_selectors) / sizeof(temporary_selectors[0]); i++) {
        EFI_STATUS current_status = release_transient_pool(
            system_table, registry, (void **)&temporary_selectors[i]);
        if (EFI_ERROR(current_status) && !EFI_ERROR(selector_release_status))
            selector_release_status = current_status;
    }
    if (EFI_ERROR(selector_release_status)) return selector_release_status;
    if (EFI_ERROR(selector_pack_status)) return selector_pack_status;
    return EFI_SUCCESS;
}

static EFI_STATUS clear_bli_entry_publication(EFI_SYSTEM_TABLE *system_table,
                                              BootRegistry *registry) {
    static CHAR16 entries_name[] = {'L','o','a','d','e','r','E','n','t','r','i','e','s',0};
    static CHAR16 features_name[] = {'L','o','a','d','e','r','F','e','a','t','u','r','e','s',0};
    const UINT32 attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    EFI_STATUS entries_status = unset_variable(system_table, entries_name, attributes);
    EFI_STATUS features_status = unset_variable(system_table, features_name, attributes);
    registry_record_scan_cleanup_status(registry, entries_status);
    registry_record_scan_cleanup_status(registry, features_status);
    return EFI_ERROR(entries_status) ? entries_status : features_status;
}

static EFI_STATUS release_bli_pool(BootRegistry *registry,
                                   EFI_SYSTEM_TABLE *system_table,
                                   void **allocation) {
    EFI_STATUS status;
    if (allocation == 0 || *allocation == 0) return EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->FreePool == 0) {
        status = EFI_UNSUPPORTED;
    } else {
        status = system_table->BootServices->FreePool(*allocation);
        if (status == EFI_SUCCESS) {
            *allocation = 0;
            return status;
        }
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    }
    if (retained_bli_pool != 0 && retained_bli_pool != *allocation) {
        efi_mark_launch_resource_uncertain();
        registry_record_scan_cleanup_status(registry, EFI_OUT_OF_RESOURCES);
        return EFI_OUT_OF_RESOURCES;
    }
    retained_bli_pool = *allocation;
    *allocation = 0;
    efi_mark_launch_resource_uncertain();
    registry_record_scan_cleanup_status(registry, status);
    return status;
}

EFI_STATUS bli_publish_entries(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    static CHAR16 info_name[] = {'L','o','a','d','e','r','I','n','f','o',0};
    static CHAR16 entries_name[] = {'L','o','a','d','e','r','E','n','t','r','i','e','s',0};
    static CHAR16 features_name[] = {'L','o','a','d','e','r','F','e','a','t','u','r','e','s',0};
    const UINT32 attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    UINTN maximum = 0, used = 0;
    UINT8 *data = 0;
    void *allocation_result = 0;
    void *data_allocation;
    UINT8 features[8];
    EFI_STATUS status;
    UINT64 features_mask;
    if (system_table == 0 || registry == 0 ||
        (registry->count != 0 && registry->entries == 0)) return EFI_INVALID_PARAMETER;
    if (system_table->BootServices == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    if (retained_bli_pool != 0) return EFI_ACCESS_DENIED;
    status = write_loader_string(registry, system_table, info_name,
                                 "VesperBoot", attributes);
    if (EFI_ERROR(status)) {
        (void)clear_bli_entry_publication(system_table, registry);
        return status;
    }
    for (UINTN i = 0; i < registry->count; i++) {
        UINTN length = registry->entries[i].external_id_length;
        if (!target_external_id_publishable(registry, i)) continue;
        if (length > (UINTPTR_MAX / sizeof(CHAR16)) - 1 ||
            (length + 1) * sizeof(CHAR16) > UINTPTR_MAX - maximum) {
            (void)clear_bli_entry_publication(system_table, registry);
            return EFI_BAD_BUFFER_SIZE;
        }
        maximum += (length + 1) * sizeof(CHAR16);
    }
    UINTN terminator_bytes = maximum == 0 ? 4 : 2;
    if (maximum > UINTPTR_MAX - terminator_bytes) {
        (void)clear_bli_entry_publication(system_table, registry);
        return EFI_BAD_BUFFER_SIZE;
    }
    if (system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
                                                       maximum + terminator_bytes,
                                                       &allocation_result);
    if (status != EFI_SUCCESS) {
        (void)clear_bli_entry_publication(system_table, registry);
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    if (allocation_result == 0) {
        (void)clear_bli_entry_publication(system_table, registry);
        return EFI_COMPROMISED_DATA;
    }
    data = allocation_result;
    for (UINTN i = 0; i < registry->count; i++) {
        const char *id = registry->entries[i].external_id;
        UINTN length = registry->entries[i].external_id_length;
        if (!target_external_id_publishable(registry, i)) continue;
        for (UINTN j = 0; j < length; j++) {
            data[used++] = (UINT8)id[j];
            data[used++] = 0;
        }
        data[used++] = 0;
        data[used++] = 0;
    }
    /* MULTI_SZ has one terminator per string and one final empty string. */
    if (used == 0) {
        data[used++] = 0;
        data[used++] = 0;
        data[used++] = 0;
        data[used++] = 0;
    } else {
        data[used++] = 0;
        data[used++] = 0;
    }
    status = system_table->RuntimeServices->SetVariable(entries_name, &loader_variable_guid,
                                                         attributes, used, data);
    data_allocation = data;
    EFI_STATUS free_status = release_bli_pool(registry, system_table, &data_allocation);
    if (EFI_ERROR(status) || EFI_ERROR(free_status)) {
        (void)clear_bli_entry_publication(system_table, registry);
        return status != EFI_SUCCESS ? status : free_status;
    }
    features_mask = BLI_FEATURES_BASE;
    for (UINTN i = 0; i < sizeof(features); i++)
        features[i] = (UINT8)(features_mask >> (i * 8));
    status = system_table->RuntimeServices->SetVariable(features_name, &loader_variable_guid,
                                                        attributes, sizeof(features), features);
    if (EFI_ERROR(status)) {
        (void)clear_bli_entry_publication(system_table, registry);
    }
    return status;
}

static EFI_STATUS write_loader_string(BootRegistry *registry,
                                      EFI_SYSTEM_TABLE *system_table,
                                      const CHAR16 *name, const char *value,
                                      UINT32 attributes) {
    void *allocation = 0;
    UINTN length;
    EFI_STATUS status;
    if (system_table == 0 || name == 0 || value == 0 ||
        system_table->RuntimeServices == 0 || system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    if (retained_bli_pool != 0) return EFI_ACCESS_DENIED;
    length = text_length(value);
    if (length > UINTPTR_MAX / sizeof(CHAR16) - 1) return EFI_BAD_BUFFER_SIZE;
    if (system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0) return EFI_UNSUPPORTED;
    UINTN data_size = (length + 1) * sizeof(CHAR16);
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, data_size,
                                                       &allocation);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (allocation == 0) return EFI_COMPROMISED_DATA;
    UINT8 *data = allocation;
    for (UINTN i = 0; i < length; i++) {
        UINT8 value_byte = (UINT8)value[i];
        if (value_byte < 0x20 || value_byte > 0x7E) {
            (void)release_bli_pool(registry, system_table, &allocation);
            return EFI_COMPROMISED_DATA;
        }
        data[i * sizeof(CHAR16)] = value_byte;
        data[i * sizeof(CHAR16) + 1] = 0;
    }
    data[length * sizeof(CHAR16)] = 0;
    data[length * sizeof(CHAR16) + 1] = 0;
    status = system_table->RuntimeServices->SetVariable((CHAR16 *)name,
        &loader_variable_guid, attributes, data_size, data);
    EFI_STATUS release_status = release_bli_pool(registry, system_table, &allocation);
    return status != EFI_SUCCESS ? status : release_status;
}

static EFI_STATUS remove_loader_string(EFI_SYSTEM_TABLE *system_table, CHAR16 *name,
                                      UINT32 attributes) {
    return unset_variable(system_table, name, attributes);
}

static INTN target_registry_index(const BootRegistry *registry, const BootTarget *target) {
    if (registry == 0 || target == 0 || registry->entries == 0) return -1;
    for (UINTN i = 0; i < registry->count; i++)
        if (&registry->entries[i] == target) return (INTN)i;
    return -1;
}

static BOOLEAN target_external_id_publishable(const BootRegistry *registry, UINTN index) {
    return !registry->entries[index].identity_ambiguous &&
           !registry->sticky_ambiguity_overflow;
}

EFI_STATUS bli_publish_selected(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                                const BootTarget *target, BOOLEAN *published) {
    static CHAR16 selected_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','S','e','l','e','c','t','e','d',0
    };
    const UINT32 attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    INTN index;
    EFI_STATUS status;
    if (published != 0) *published = 0;
    if (system_table == 0 || registry == 0 || target == 0) return EFI_INVALID_PARAMETER;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    index = target_registry_index(registry, target);
    if (index < 0 || !target_external_id_publishable(registry, (UINTN)index))
        return remove_loader_string(system_table, selected_name, attributes);
    status = write_loader_string(registry, system_table, selected_name,
                                 target->external_id, attributes);
    if (!EFI_ERROR(status) && published != 0) *published = 1;
    return status;
}

EFI_STATUS bli_clear_selected(EFI_SYSTEM_TABLE *system_table) {
    static CHAR16 selected_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','S','e','l','e','c','t','e','d',0
    };
    const UINT32 attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    if (system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    return remove_loader_string(system_table, selected_name, attributes);
}

BOOLEAN bli_is_oneshot_target(const BootRegistry *registry, const BootTarget *target) {
    return registry != 0 && target != 0 && registry->default_available &&
           registry->default_source == BOOT_DEFAULT_BLI_ONESHOT &&
           registry->entries != 0 &&
           registry->default_index < registry->count &&
           &registry->entries[registry->default_index] == target;
}

EFI_STATUS bli_publish_last_booted(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                                   const BootTarget *target) {
    static CHAR16 last_booted_name[] = {
        'L','o','a','d','e','r','E','n','t','r','y','L','a','s','t','B','o','o','t','e','d',0
    };
    const UINT32 attributes = EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                              EFI_VARIABLE_RUNTIME_ACCESS;
    INTN index;
    if (system_table == 0 || registry == 0 || target == 0) return EFI_INVALID_PARAMETER;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    index = target_registry_index(registry, target);
    if (index < 0) return EFI_INVALID_PARAMETER;
    if (bli_is_oneshot_target(registry, target)) return EFI_SUCCESS;
    if (!registry->default_uses_saved ||
        !target_external_id_publishable(registry, (UINTN)index))
        return remove_loader_string(system_table, last_booted_name, attributes);
    return write_loader_string(registry, system_table, last_booted_name,
                               target->external_id, attributes);
}

BOOLEAN bli_selector_matches(const char *selector, const char *entry_id) {
    return selector_valid(selector) && selector_matches(selector, entry_id);
}

BOOLEAN bli_selector_matches_validated(const char *selector, const char *entry_id) {
    return selector != 0 && entry_id != 0 && selector_matches(selector, entry_id);
}

BOOLEAN bli_selector_valid(const char *selector) {
    return selector_valid(selector);
}
