#include "boot_manager.h"

#define URI_DEVICE_PATH_TYPE 0x03
#define URI_DEVICE_PATH_SUBTYPE 0x18
#define DEVICE_PATH_END_TYPE 0x7F
#define DEVICE_PATH_END_INSTANCE 0x01
#define DEVICE_PATH_END_ENTIRE 0xFF
#define URI_NODE_FIXED_SIZE 5U
#define DEVICE_PATH_END_SIZE 4U

static EFI_GUID http_service_binding_guid =
    EFI_HTTP_SERVICE_BINDING_PROTOCOL_GUID;
static EFI_GUID tls_service_binding_guid =
    EFI_TLS_SERVICE_BINDING_PROTOCOL_GUID;

static UINT16 read_uri_u16(const UINT8 *bytes) {
    return (UINT16)((UINT16)bytes[0] | ((UINT16)bytes[1] << 8));
}

static void write_uri_u16(UINT8 *bytes, UINT16 value) {
    bytes[0] = (UINT8)value;
    bytes[1] = (UINT8)(value >> 8);
}

static BOOLEAN uri_alpha(UINT8 byte) {
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z');
}

static BOOLEAN uri_digit(UINT8 byte) {
    return byte >= '0' && byte <= '9';
}

static BOOLEAN uri_hex(UINT8 byte) {
    return uri_digit(byte) || (byte >= 'A' && byte <= 'F') ||
           (byte >= 'a' && byte <= 'f');
}

static BOOLEAN uri_unreserved(UINT8 byte) {
    return uri_alpha(byte) || uri_digit(byte) || byte == '-' || byte == '.' ||
           byte == '_' || byte == '~';
}

static BOOLEAN uri_sub_delimiter(UINT8 byte) {
    return byte == '!' || byte == '$' || byte == '&' || byte == '\'' ||
           byte == '(' || byte == ')' || byte == '*' || byte == '+' ||
           byte == ',' || byte == ';' || byte == '=';
}

static BOOLEAN uri_pct_encoded(const char *text, UINTN length, UINTN *offset) {
    UINTN i;
    if (text == 0 || offset == 0 || *offset >= length || text[*offset] != '%')
        return 0;
    i = *offset;
    if (length - i < 3 || !uri_hex((UINT8)text[i + 1]) ||
        !uri_hex((UINT8)text[i + 2])) return 0;
    *offset = i + 2;
    return 1;
}

static BOOLEAN uri_component_valid(const char *text, UINTN length,
                                   BOOLEAN allow_colon, BOOLEAN allow_at,
                                   BOOLEAN allow_slash, BOOLEAN allow_question) {
    for (UINTN i = 0; i < length; i++) {
        UINT8 byte = (UINT8)text[i];
        if (byte == '%') {
            if (!uri_pct_encoded(text, length, &i)) return 0;
        } else if (!uri_unreserved(byte) && !uri_sub_delimiter(byte) &&
                   !(allow_colon && byte == ':') && !(allow_at && byte == '@') &&
                   !(allow_slash && byte == '/') &&
                   !(allow_question && byte == '?')) {
            return 0;
        }
    }
    return 1;
}

static BOOLEAN uri_host_valid(const char *text, UINTN length) {
    if (text == 0 || length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT8 byte = (UINT8)text[i];
        if (byte == '%') {
            if (!uri_pct_encoded(text, length, &i)) return 0;
        } else if (!uri_unreserved(byte) && !uri_sub_delimiter(byte)) {
            return 0;
        }
    }
    return 1;
}

static BOOLEAN uri_ipv4_address(const char *text, UINTN length) {
    UINTN position = 0;
    if (text == 0 || length == 0) return 0;
    for (UINTN part = 0; part < 4; part++) {
        UINTN start = position;
        UINTN value = 0;
        while (position < length && text[position] >= '0' &&
               text[position] <= '9') {
            if (position - start == 3) return 0;
            value = value * 10 + (UINTN)(text[position] - '0');
            if (value > 255) return 0;
            position++;
        }
        UINTN digits = position - start;
        if (digits == 0 || (digits > 1 && text[start] == '0')) return 0;
        if (part == 3) return position == length;
        if (position == length || text[position] != '.') return 0;
        position++;
    }
    return 0;
}

static BOOLEAN uri_ipv6_address(const char *text, UINTN length) {
    UINTN position = 0, groups = 0;
    BOOLEAN compressed = 0;
    if (text == 0 || length == 0) return 0;
    if (text[0] == ':') {
        if (length < 2 || text[1] != ':') return 0;
        compressed = 1;
        position = 2;
        if (position == length) return 1;
    }
    while (position < length) {
        UINTN start = position;
        while (position < length && text[position] != ':' &&
               text[position] != '.') position++;
        if (position < length && text[position] == '.') {
            while (position < length && text[position] != ':') position++;
            if (position != length ||
                !uri_ipv4_address(text + start, length - start) ||
                groups > 6)
                return 0;
            groups += 2;
            break;
        }
        UINTN digits = position - start;
        if (digits == 0 || digits > 4) return 0;
        for (UINTN i = start; i < position; i++)
            if (!uri_hex((UINT8)text[i])) return 0;
        if (groups == 8) return 0;
        groups++;
        if (position == length) break;
        position++;
        if (position == length) return 0;
        if (text[position] == ':') {
            if (compressed) return 0;
            compressed = 1;
            position++;
            if (position == length) break;
        }
    }
    return compressed ? groups < 8 : groups == 8;
}

static BOOLEAN uri_ipvfuture(const char *text, UINTN length) {
    UINTN position = 1;
    if (text == 0 || length < 4 ||
        !(text[0] == 'v' || text[0] == 'V'))
        return 0;
    UINTN version_start = position;
    while (position < length && uri_hex((UINT8)text[position])) position++;
    if (position == version_start || position == length || text[position] != '.')
        return 0;
    position++;
    if (position == length) return 0;
    for (; position < length; position++) {
        UINT8 byte = (UINT8)text[position];
        if (!uri_unreserved(byte) && !uri_sub_delimiter(byte) && byte != ':')
            return 0;
    }
    return 1;
}

static BOOLEAN uri_ip_literal_valid(const char *text, UINTN length) {
    if (text == 0 || length == 0) return 0;
    return (text[0] == 'v' || text[0] == 'V')
        ? uri_ipvfuture(text, length)
        : uri_ipv6_address(text, length);
}

static EFI_STATUS uri_absolute_status(const char *uri, UINTN length,
                                     BOOLEAN allow_http, BOOLEAN *is_http) {
    UINTN colon = 0, authority_start, authority_end, host_start, host_end;
    UINTN suffix_start;
    BOOLEAN http;
    if (is_http != 0) *is_http = 0;
    if (uri == 0 || length == 0) return EFI_INVALID_PARAMETER;
    while (colon < length && uri[colon] != ':') {
        UINT8 byte = (UINT8)uri[colon];
        if (colon == 0 ? !uri_alpha(byte)
                       : !(uri_alpha(byte) || uri_digit(byte) || byte == '+' ||
                           byte == '-' || byte == '.'))
            return EFI_COMPROMISED_DATA;
        colon++;
    }
    if (colon == length) return EFI_COMPROMISED_DATA;
    http = colon == 4 && (uri[0] == 'h' || uri[0] == 'H') &&
        (uri[1] == 't' || uri[1] == 'T') &&
        (uri[2] == 't' || uri[2] == 'T') &&
        (uri[3] == 'p' || uri[3] == 'P');
    BOOLEAN https = colon == 5 && (uri[0] == 'h' || uri[0] == 'H') &&
        (uri[1] == 't' || uri[1] == 'T') &&
        (uri[2] == 't' || uri[2] == 'T') &&
        (uri[3] == 'p' || uri[3] == 'P') &&
        (uri[4] == 's' || uri[4] == 'S');
    if (!http && !https) return EFI_UNSUPPORTED;
    if (http && !allow_http) return EFI_ACCESS_DENIED;
    if (length - colon < 3 || uri[colon + 1] != '/' || uri[colon + 2] != '/')
        return EFI_COMPROMISED_DATA;
    authority_start = colon + 3;
    authority_end = authority_start;
    while (authority_end < length && uri[authority_end] != '/' &&
           uri[authority_end] != '?' && uri[authority_end] != '#') {
        if (uri[authority_end] == '@') return EFI_SECURITY_VIOLATION;
        authority_end++;
    }
    if (authority_end == authority_start) return EFI_COMPROMISED_DATA;

    host_start = authority_start;
    if (uri[host_start] == '[') {
        UINTN close = host_start + 1;
        while (close < authority_end && uri[close] != ']') close++;
        if (close == authority_end ||
            !uri_ip_literal_valid(uri + host_start + 1, close - host_start - 1))
            return EFI_COMPROMISED_DATA;
        host_end = close + 1;
        if (host_end < authority_end) {
            if (uri[host_end] != ':') return EFI_COMPROMISED_DATA;
            for (UINTN i = host_end + 1; i < authority_end; i++)
                if (!uri_digit((UINT8)uri[i])) return EFI_COMPROMISED_DATA;
        }
    } else {
        host_end = host_start;
        while (host_end < authority_end && uri[host_end] != ':') host_end++;
        if (!uri_host_valid(uri + host_start, host_end - host_start))
            return EFI_COMPROMISED_DATA;
        if (host_end < authority_end) {
            for (UINTN i = host_end + 1; i < authority_end; i++)
                if (!uri_digit((UINT8)uri[i])) return EFI_COMPROMISED_DATA;
        }
    }

    suffix_start = authority_end;
    BOOLEAN fragment_seen = 0;
    for (UINTN i = suffix_start; i < length; i++) {
        UINT8 byte = (UINT8)uri[i];
        if (byte == '#') {
            if (fragment_seen) return EFI_COMPROMISED_DATA;
            fragment_seen = 1;
            continue;
        }
        if (byte == '?') continue;
        if (byte == '%') {
            if (!uri_pct_encoded(uri, length, &i)) return EFI_COMPROMISED_DATA;
        } else if (byte == '/' || byte == ':' || byte == '@' ||
                   uri_unreserved(byte) || uri_sub_delimiter(byte)) {
            continue;
        } else {
            return EFI_COMPROMISED_DATA;
        }
    }
    if (is_http != 0) *is_http = http;
    return EFI_SUCCESS;
}

static void uri_copy(char *destination, const char *source, UINTN length) {
    for (UINTN i = 0; i < length; i++) destination[i] = source[i];
}

EFI_STATUS boot_uri_resolve(EFI_SYSTEM_TABLE *system_table,
                            BootRegistry *registry,
                            const char *reference, UINTN reference_length,
                            const char *origin, UINTN origin_length,
                            BOOLEAN allow_http,
                            const char **resolved, UINTN *resolved_length,
                            char **owned_storage, BOOLEAN *is_http) {
    EFI_STATUS status;
    if (resolved != 0) *resolved = 0;
    if (resolved_length != 0) *resolved_length = 0;
    if (owned_storage != 0) *owned_storage = 0;
    if (is_http != 0) *is_http = 0;
    if (reference == 0 || reference_length == 0 || resolved == 0 ||
        resolved_length == 0 || owned_storage == 0 || is_http == 0)
        return EFI_INVALID_PARAMETER;
    if (reference[0] != ':') {
        status = uri_absolute_status(reference, reference_length,
                                     allow_http, is_http);
        if (EFI_ERROR(status)) return status;
        if (reference_length > UINT16_MAX - URI_NODE_FIXED_SIZE)
            return EFI_BAD_BUFFER_SIZE;
        *resolved = reference;
        *resolved_length = reference_length;
        return EFI_SUCCESS;
    }

    const char *filename = reference + 1;
    UINTN filename_length = reference_length - 1;
    BOOLEAN ignored_http;
    if (filename_length == 0 || origin == 0 || origin_length == 0)
        return EFI_NOT_FOUND;
    if (filename_length == 1 && filename[0] == '.') return EFI_COMPROMISED_DATA;
    if (filename_length == 2 && filename[0] == '.' && filename[1] == '.')
        return EFI_COMPROMISED_DATA;
    if (!uri_component_valid(filename, filename_length, 1, 1, 0, 0))
        return EFI_COMPROMISED_DATA;
    status = uri_absolute_status(origin, origin_length, 1, &ignored_http);
    if (EFI_ERROR(status)) return EFI_NOT_FOUND;

    UINTN scheme_end = 0;
    while (scheme_end < origin_length && origin[scheme_end] != ':') scheme_end++;
    if (scheme_end == origin_length || origin_length - scheme_end < 3)
        return EFI_NOT_FOUND;
    UINTN authority_end = scheme_end + 3;
    while (authority_end < origin_length && origin[authority_end] != '/' &&
           origin[authority_end] != '?' && origin[authority_end] != '#')
        authority_end++;
    UINTN path_end = authority_end;
    while (path_end < origin_length && origin[path_end] != '?' &&
           origin[path_end] != '#') path_end++;
    UINTN prefix_end;
    BOOLEAN add_root_slash = path_end == authority_end;
    if (add_root_slash) {
        prefix_end = authority_end;
    } else {
        prefix_end = path_end;
        while (prefix_end > authority_end && origin[prefix_end - 1] != '/')
            prefix_end--;
        if (prefix_end == authority_end) prefix_end = authority_end;
    }
    UINTN prefix_length = prefix_end;
    UINTN result_length = prefix_length;
    if (add_root_slash && result_length == UINTPTR_MAX)
        return EFI_BAD_BUFFER_SIZE;
    if (add_root_slash) result_length++;
    if (filename_length > UINTPTR_MAX - result_length)
        return EFI_BAD_BUFFER_SIZE;
    result_length += filename_length;
    if (result_length > UINT16_MAX - URI_NODE_FIXED_SIZE ||
        result_length == UINTPTR_MAX)
        return EFI_BAD_BUFFER_SIZE;
    char *storage = alloc_pool(system_table, registry, result_length + 1, &status);
    if (EFI_ERROR(status)) return status;
    if (storage == 0) return EFI_COMPROMISED_DATA;
    UINTN offset = 0;
    uri_copy(storage + offset, origin, prefix_length);
    offset += prefix_length;
    if (add_root_slash) storage[offset++] = '/';
    uri_copy(storage + offset, filename, filename_length);
    offset += filename_length;
    storage[offset] = '\0';
    status = uri_absolute_status(storage, result_length, allow_http, is_http);
    if (EFI_ERROR(status)) {
        void *allocation = storage;
        (void)release_transient_pool(system_table, registry, &allocation);
        return status;
    }
    *resolved = storage;
    *resolved_length = result_length;
    *owned_storage = storage;
    return EFI_SUCCESS;
}

EFI_STATUS boot_uri_make_device_path(EFI_SYSTEM_TABLE *system_table,
                                     BootRegistry *registry,
                                     const char *uri, UINTN uri_length,
                                     BOOLEAN allow_http,
                                     UINT8 **device_path,
                                     UINTN *device_path_size) {
    EFI_STATUS status;
    UINTN node_length, total_size;
    if (device_path != 0) *device_path = 0;
    if (device_path_size != 0) *device_path_size = 0;
    if (system_table == 0 || registry == 0 || uri == 0 ||
        device_path == 0 || device_path_size == 0)
        return EFI_INVALID_PARAMETER;
    status = uri_absolute_status(uri, uri_length, allow_http, 0);
    if (EFI_ERROR(status)) return status;
    if (uri_length > UINT16_MAX - URI_NODE_FIXED_SIZE)
        return EFI_BAD_BUFFER_SIZE;
    node_length = URI_NODE_FIXED_SIZE + uri_length;
    if (node_length > UINTPTR_MAX - DEVICE_PATH_END_SIZE)
        return EFI_BAD_BUFFER_SIZE;
    total_size = node_length + DEVICE_PATH_END_SIZE;
    UINT8 *path = alloc_pool(system_table, registry, total_size, &status);
    if (EFI_ERROR(status)) return status;
    if (path == 0) return EFI_COMPROMISED_DATA;
    path[0] = URI_DEVICE_PATH_TYPE;
    path[1] = URI_DEVICE_PATH_SUBTYPE;
    write_uri_u16(path + 2, (UINT16)node_length);
    uri_copy((char *)path + 4, uri, uri_length);
    path[4 + uri_length] = 0;
    UINTN end_offset = node_length;
    path[end_offset] = DEVICE_PATH_END_TYPE;
    path[end_offset + 1] = DEVICE_PATH_END_ENTIRE;
    write_uri_u16(path + end_offset + 2, DEVICE_PATH_END_SIZE);
    *device_path = path;
    *device_path_size = total_size;
    return EFI_SUCCESS;
}

EFI_STATUS boot_uri_device_path_status(const UINT8 *device_path,
                                      UINTN device_path_size,
                                      BOOLEAN allow_http,
                                      BOOLEAN *is_http) {
    UINT16 node_length;
    UINTN uri_length;
    if (is_http != 0) *is_http = 0;
    if (device_path == 0 || is_http == 0 || device_path_size < 9 ||
        device_path[0] != URI_DEVICE_PATH_TYPE ||
        device_path[1] != URI_DEVICE_PATH_SUBTYPE)
        return EFI_COMPROMISED_DATA;
    node_length = read_uri_u16(device_path + 2);
    if (node_length < URI_NODE_FIXED_SIZE ||
        node_length > device_path_size ||
        node_length != device_path_size - DEVICE_PATH_END_SIZE ||
        device_path[node_length - 1] != 0 ||
        device_path[node_length] != DEVICE_PATH_END_TYPE ||
        device_path[node_length + 1] != DEVICE_PATH_END_ENTIRE ||
        read_uri_u16(device_path + node_length + 2) != DEVICE_PATH_END_SIZE)
        return EFI_COMPROMISED_DATA;
    uri_length = node_length - URI_NODE_FIXED_SIZE;
    for (UINTN i = 0; i < uri_length; i++)
        if (device_path[4 + i] == 0) return EFI_COMPROMISED_DATA;
    return uri_absolute_status((const char *)device_path + 4, uri_length,
                               allow_http, is_http);
}

EFI_STATUS boot_uri_extract_origin(const EFI_DEVICE_PATH_PROTOCOL *file_path,
                                   const char **uri, UINTN *uri_length) {
    const UINT8 *base = (const UINT8 *)file_path;
    const char *found_uri = 0;
    UINTN found_length = 0, offset = 0, base_address;
    if (uri != 0) *uri = 0;
    if (uri_length != 0) *uri_length = 0;
    if (file_path == 0 || uri == 0 || uri_length == 0)
        return EFI_INVALID_PARAMETER;
    base_address = (UINTN)base;
    for (;;) {
        const UINT8 *node;
        UINT16 node_length;
        if (offset > UINTPTR_MAX - base_address ||
            base_address + offset > UINTPTR_MAX - 4)
            return EFI_NOT_FOUND;
        node = (const UINT8 *)(base_address + offset);
        node_length = read_uri_u16(node + 2);
        if (node_length < 4 || node_length > UINTPTR_MAX - offset ||
            node_length > UINTPTR_MAX - base_address - offset)
            return EFI_NOT_FOUND;
        if (node[0] == DEVICE_PATH_END_TYPE) {
            if (node_length != 4 || node[1] != DEVICE_PATH_END_ENTIRE)
                return EFI_NOT_FOUND;
            break;
        }
        if (node[0] == URI_DEVICE_PATH_TYPE &&
            node[1] == URI_DEVICE_PATH_SUBTYPE) {
            if (found_uri != 0 || node_length < URI_NODE_FIXED_SIZE ||
                node[node_length - 1] != 0)
                return EFI_NOT_FOUND;
            found_uri = (const char *)(node + 4);
            found_length = node_length - URI_NODE_FIXED_SIZE;
            for (UINTN i = 0; i < found_length; i++)
                if (found_uri[i] == '\0') return EFI_NOT_FOUND;
        } else if (found_uri != 0) {
            return EFI_NOT_FOUND;
        }
        offset += node_length;
    }
    BOOLEAN is_http;
    if (found_uri == 0 || EFI_ERROR(uri_absolute_status(found_uri, found_length,
                                                        1, &is_http)))
        return EFI_NOT_FOUND;
    *uri = found_uri;
    *uri_length = found_length;
    return EFI_SUCCESS;
}

EFI_STATUS boot_uri_network_protocol_available(EFI_SYSTEM_TABLE *system_table,
                                                BOOLEAN tls,
                                                BOOLEAN *available) {
    void *interface = 0;
    EFI_STATUS status;
    if (available == 0) return EFI_INVALID_PARAMETER;
    *available = 0;
    if (system_table == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->LoadImage == 0 ||
        system_table->BootServices->LocateProtocol == 0)
        return EFI_SUCCESS;
    status = system_table->BootServices->LocateProtocol(
        tls ? &tls_service_binding_guid : &http_service_binding_guid,
        0, &interface);
    if (status == EFI_NOT_FOUND) return EFI_SUCCESS;
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (interface == 0) return EFI_COMPROMISED_DATA;
    *available = 1;
    return EFI_SUCCESS;
}

EFI_STATUS boot_uri_network_available(EFI_SYSTEM_TABLE *system_table,
                                      BOOLEAN is_http,
                                      BOOLEAN *available) {
    BOOLEAN http_available = 0;
    EFI_STATUS status;
    if (available == 0) return EFI_INVALID_PARAMETER;
    *available = 0;
    status = boot_uri_network_protocol_available(system_table, 0,
                                                 &http_available);
    if (status != EFI_SUCCESS || !http_available) return status;
    if (is_http) {
        *available = 1;
        return EFI_SUCCESS;
    }
    status = boot_uri_network_protocol_available(system_table, 1,
                                                 available);
    if (status != EFI_SUCCESS || !*available) return status;
    return EFI_SUCCESS;
}
