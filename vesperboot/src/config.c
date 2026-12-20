#include "boot_manager.h"

static EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static const CHAR16 config_path[] = {
    '\\','E','F','I','\\','N','O','C','T','U','R','N','E','\\',
    'B','O','O','T','.','C','F','G',0
};
static const CHAR16 loader_config_path[] = {
    '\\','l','o','a','d','e','r','\\','l','o','a','d','e','r','.','c','o','n','f',0
};

static EFI_STATUS normalize_status(EFI_STATUS status) {
    return status == EFI_SUCCESS ? status
        : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
}

static EFI_STATUS close_config_file(BootRegistry *registry,
                                    EFI_FILE_PROTOCOL **file) {
    EFI_STATUS status;
    if (registry == 0 || file == 0) return EFI_INVALID_PARAMETER;
    if (*file == 0) return EFI_SUCCESS;
    if ((*file)->Close == 0) {
        status = registry_retain_file_handle(registry, *file);
        if (EFI_ERROR(status)) {
            registry_record_scan_cleanup_status(registry, status);
            return status;
        }
        *file = 0;
        registry_record_scan_cleanup_status(registry, EFI_UNSUPPORTED);
        return EFI_UNSUPPORTED;
    }
    status = (*file)->Close(*file);
    *file = 0;
    status = normalize_status(status);
    registry_record_scan_cleanup_status(registry, status);
    return status;
}

static EFI_STATUS close_config_protocol(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry,
                                       EFI_HANDLE handle, EFI_GUID *guid,
                                       EFI_HANDLE image_handle,
                                       BOOLEAN *opened) {
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || opened == 0)
        return EFI_INVALID_PARAMETER;
    if (!*opened) return EFI_SUCCESS;
    if (handle == 0 || guid == 0 || image_handle == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        status = EFI_UNSUPPORTED;
    else
        status = system_table->BootServices->CloseProtocol(handle, guid,
                                                            image_handle, 0);
    if (status == EFI_SUCCESS) {
        *opened = 0;
        return EFI_SUCCESS;
    }
    registry->resource_ownership_uncertain = 1;
    registry_record_scan_cleanup_status(registry, status);
    return normalize_status(status);
}

static EFI_STATUS release_config_data(EFI_SYSTEM_TABLE *system_table,
                                      BootRegistry *registry, UINT8 **data) {
    void *allocation;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || data == 0)
        return EFI_INVALID_PARAMETER;
    if (*data == 0) return EFI_SUCCESS;
    allocation = *data;
    status = release_transient_pool(system_table, registry, &allocation);
    *data = allocation;
    return status;
}

static void copy_string(char *destination, UINTN capacity, const char *source) {
    UINTN i = 0;
    if (destination == 0 || capacity == 0) return;
    if (source == 0) {
        destination[0] = '\0';
        return;
    }
    while (source[i] != '\0' && i + 1 < capacity) {
        destination[i] = source[i];
        i++;
    }
    destination[i] = '\0';
}

static UINTN string_length(const char *text) {
    UINTN length = 0;
    while (text[length] != '\0') length++;
    return length;
}

static BOOLEAN string_equal(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (left[i] != right[i]) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN has_prefix(const char *text, const char *prefix) {
    UINTN i = 0;
    while (prefix[i] != '\0') {
        if (text[i] == '\0' || text[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static char *trim(char *text) {
    UINTN length;
    while (*text == ' ' || *text == '\t') text++;
    length = string_length(text);
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t' ||
                          text[length - 1] == '\r')) text[--length] = '\0';
    return text;
}

static BOOLEAN valid_id(const char *text) {
    UINTN length = string_length(text);
    if (length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':' ||
              c == '@')) return 0;
    }
    return 1;
}

static BOOLEAN valid_text_field(const char *text, BOOLEAN allow_empty) {
    UINTN length = string_length(text);
    if (!allow_empty && length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT8 c = (UINT8)text[i];
        if (c < 32 || c > 126) return 0;
    }
    return 1;
}

static BOOLEAN valid_title(const char *text) {
    UINTN length;
    if (text == 0) return 0;
    length = string_length(text);
    if (length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT8 c = (UINT8)text[i];
        if (c < 0x20 || c == 0x7F || c == '|') return 0;
    }
    return 1;
}

static BOOLEAN parse_timeout(const char *value, UINT64 *seconds) {
    UINT32 parsed = 0;
    if (*value == '\0') return 0;
    for (UINTN i = 0; value[i] != '\0'; i++) {
        UINT32 digit;
        if (value[i] < '0' || value[i] > '9') return 0;
        digit = (UINT32)(value[i] - '0');
        if (parsed > 6 || (parsed == 6 && digit > 0)) return 0;
        parsed = parsed * 10 + digit;
    }
    if (parsed > 60) return 0;
    *seconds = parsed;
    return 1;
}

static BOOLEAN parse_loader_timeout(const char *value, UINT64 *seconds) {
    UINT64 parsed = 0;
    if (*value == '\0') return 0;
    for (UINTN i = 0; value[i] != '\0'; i++) {
        UINT32 digit;
        if (value[i] < '0' || value[i] > '9') return 0;
        digit = (UINT32)(value[i] - '0');
        if (parsed > (UINT64_MAX - digit) / 10) return 0;
        parsed = parsed * 10 + digit;
    }
    if (parsed > UINT32_MAX) return 0;
    *seconds = parsed;
    return 1;
}

static void note_loader_config(BootRegistry *registry, const char *message) {
    UINTN i = 0;
    if (registry->last_diagnostic[0] != '\0') return;
    while (message[i] != '\0' && i + 1 < sizeof(registry->last_diagnostic)) {
        registry->last_diagnostic[i] = message[i];
        i++;
    }
    registry->last_diagnostic[i] = '\0';
}

static EFI_STATUS parse_loader_config(char *data, BootRegistry *registry) {
    char *line = data;
    while (*line != '\0') {
        char *next = line;
        char *key, *value;
        while (*next != '\0' && *next != '\n') next++;
        if (*next == '\n') *next++ = '\0';
        line = trim(line);
        if (*line == '\0' || *line == '#') { line = next; continue; }
        key = line;
        value = key;
        while (*value != '\0' && *value != ' ' && *value != '\t') value++;
        if (*value == '\0') {
            note_loader_config(registry, "Malformed loader.conf line; automatic boot disabled");
            registry->timeout_seconds = 0;
            registry->force_menu = 1;
            registry->automatic_boot = 0;
            registry->menu_disabled = 0;
            line = next;
            continue;
        }
        *value++ = '\0';
        value = trim(value);
        if (string_equal(key, "default")) {
            if (bli_selector_value_valid(value)) registry->loader_config_default = value;
            else note_loader_config(registry, "Invalid loader.conf default selector ignored");
        } else if (string_equal(key, "preferred")) {
            if (bli_selector_value_valid(value)) registry->loader_config_preferred = value;
            else note_loader_config(registry, "Invalid loader.conf preferred selector ignored");
        } else if (string_equal(key, "timeout")) {
            UINT64 seconds = 0;
            if (parse_loader_timeout(value, &seconds)) {
                if (seconds == UINT32_MAX) {
                    registry->timeout_seconds = 0;
                    registry->force_menu = 1;
                    registry->automatic_boot = 0;
                } else {
                    registry->timeout_seconds = seconds;
                    registry->force_menu = 0;
                    registry->automatic_boot = seconds == 0;
                }
                registry->menu_disabled = 0;
            } else if (string_equal(value, "menu-force")) {
                registry->timeout_seconds = 0;
                registry->force_menu = 1;
                registry->automatic_boot = 0;
                registry->menu_disabled = 0;
            } else if (string_equal(value, "menu-hidden")) {
                registry->timeout_seconds = 0;
                registry->force_menu = 0;
                registry->automatic_boot = 1;
                registry->menu_disabled = 0;
            } else if (string_equal(value, "menu-disabled")) {
                registry->timeout_seconds = 0;
                registry->force_menu = 0;
                registry->automatic_boot = 1;
                registry->menu_disabled = 1;
            } else {
                note_loader_config(registry, "Invalid loader.conf timeout ignored");
            }
        } else if (string_equal(key, "secure-boot-enroll")) {
            if (string_equal(value, "off"))
                registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_OFF;
            else if (string_equal(value, "manual"))
                registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_MANUAL;
            else if (string_equal(value, "if-safe"))
                registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_IF_SAFE;
            else if (string_equal(value, "force"))
                registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_FORCE;
            else {
                registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_OFF;
                note_loader_config(registry, "Invalid secure-boot-enroll value disables enrollment");
            }
        } else if (string_equal(key, "secure-boot-enroll-action")) {
            if (string_equal(value, "reboot"))
                registry->secure_boot_enroll_action = SECURE_BOOT_ENROLL_ACTION_REBOOT;
            else if (string_equal(value, "shutdown"))
                registry->secure_boot_enroll_action = SECURE_BOOT_ENROLL_ACTION_SHUTDOWN;
            else {
                registry->secure_boot_enroll_action = SECURE_BOOT_ENROLL_ACTION_REBOOT;
                note_loader_config(registry, "Invalid secure-boot-enroll-action value selects the safe reboot default");
            }
        } else if (string_equal(key, "secure-boot-enroll-timeout-sec")) {
            UINT64 seconds = 0;
            if (string_equal(value, "hidden")) {
                registry->secure_boot_enroll_timeout_hidden = 1;
                registry->secure_boot_enroll_timeout_sec = 0;
            } else if (parse_loader_timeout(value, &seconds)) {
                registry->secure_boot_enroll_timeout_hidden = 0;
                registry->secure_boot_enroll_timeout_sec = seconds;
            } else {
                registry->secure_boot_enroll_timeout_hidden = 0;
                registry->secure_boot_enroll_timeout_sec = 15;
                note_loader_config(registry, "Invalid secure-boot-enroll-timeout-sec value selects the visible 15-second default");
            }
        } else {
            /* These documented settings are tracked for later implementation; no claim is made. */
            note_loader_config(registry, "An unsupported loader.conf setting was ignored");
        }
        line = next;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS load_loader_config(EFI_HANDLE image_handle,
                                     EFI_SYSTEM_TABLE *system_table,
                                     BootRegistry *registry,
                                     UINT8 **source_storage) {
    EFI_STATUS status, file_close = EFI_SUCCESS, root_close = EFI_SUCCESS;
    EFI_STATUS protocol_close = EFI_SUCCESS;
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = 0;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    EFI_FILE_PROTOCOL *root = 0, *file = 0;
    EFI_HANDLE volume_handle = 0;
    UINTN size = 0;
    UINT8 *data = 0;
    void *protocol = 0, *file_system_interface = 0;
    BOOLEAN loaded_open = 0, file_system_open = 0, config_missing = 0;
    if (source_storage == 0 || registry == 0 || system_table == 0 ||
        system_table->BootServices == 0 || image_handle == 0)
        return EFI_INVALID_PARAMETER;
    *source_storage = 0;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &protocol, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_status(status);
    loaded_open = 1;
    loaded_image = protocol;
    if (loaded_image == 0 || loaded_image->DeviceHandle == 0) {
        status = EFI_NOT_FOUND;
        goto done;
    }
    volume_handle = loaded_image->DeviceHandle;
    status = close_config_protocol(system_table, registry, image_handle,
        &loaded_image_guid, image_handle, &loaded_open);
    if (status != EFI_SUCCESS) return status;
    status = system_table->BootServices->OpenProtocol(volume_handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_status(status);
    file_system_open = 1;
    file_system = file_system_interface;
    if (file_system == 0 || file_system->OpenVolume == 0) {
        status = file_system == 0 ? EFI_COMPROMISED_DATA : EFI_UNSUPPORTED;
        protocol_close = close_config_protocol(system_table, registry,
            volume_handle, &simple_file_system_guid, image_handle,
            &file_system_open);
        if (protocol_close != EFI_SUCCESS) return protocol_close;
        goto done;
    }
    status = file_system->OpenVolume(file_system, &root);
    protocol_close = close_config_protocol(system_table, registry, volume_handle,
        &simple_file_system_guid, image_handle, &file_system_open);
    if (protocol_close != EFI_SUCCESS) {
        if (root != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, root);
            if (retain_status != EFI_SUCCESS) return retain_status;
        }
        return protocol_close;
    }
    if (status != EFI_SUCCESS) {
        if (root != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, root);
            if (retain_status == EFI_SUCCESS) root = 0;
            else status = retain_status;
        }
        status = normalize_status(status);
        goto done;
    }
    if (root == 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (root->Open == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = root->Open(root, &file, (CHAR16 *)loader_config_path, EFI_FILE_MODE_READ, 0);
    if (status != EFI_SUCCESS || file == 0) {
        if (status != EFI_SUCCESS && file != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, file);
            if (retain_status == EFI_SUCCESS) file = 0;
            else status = retain_status;
        }
        config_missing = status == EFI_NOT_FOUND && file == 0;
        if (config_missing) status = EFI_SUCCESS;
        else status = status != EFI_SUCCESS ? normalize_status(status)
                                             : EFI_COMPROMISED_DATA;
        goto done;
    }
    if (file->Read == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    status = registry_read_open_file_contents(system_table, registry, file,
                                              &data, &size);
    if (status != EFI_SUCCESS) status = normalize_status(status);
done:
    file_close = close_config_file(registry, &file);
    root_close = close_config_file(registry, &root);
    protocol_close = close_config_protocol(system_table, registry, image_handle,
        &loaded_image_guid, image_handle, &loaded_open);
    if (status == EFI_SUCCESS) {
        if (file_close != EFI_SUCCESS) status = file_close;
        else if (root_close != EFI_SUCCESS) status = root_close;
        else if (protocol_close != EFI_SUCCESS) status = protocol_close;
    }
    if (file_close != EFI_SUCCESS || root_close != EFI_SUCCESS ||
        protocol_close != EFI_SUCCESS) {
        note_loader_config(registry, status == EFI_SUCCESS
            ? "Loader configuration cleanup failed"
            : "Loader configuration operation or cleanup failed");
    }
    if (status != EFI_SUCCESS || config_missing) {
        EFI_STATUS release_status = release_config_data(system_table, registry,
                                                         &data);
        return status != EFI_SUCCESS ? status : release_status;
    }
    for (UINTN i = 0; i < size; i++) {
        if (data[i] == '\0' || data[i] > 127) {
            status = EFI_COMPROMISED_DATA;
            break;
        }
    }
    if (status == EFI_SUCCESS)
        status = parse_loader_config((char *)data, registry);
    if (EFI_ERROR(status)) {
        (void)release_config_data(system_table, registry, &data);
        return normalize_status(status);
    }
    *source_storage = data;
    data = 0;
    return EFI_SUCCESS;
}

static EFI_STATUS fail_config(char *error, UINTN error_size, const char *message,
                              EFI_STATUS status) {
    copy_string(error, error_size, message);
    return status;
}

static EFI_STATUS fail_config_with_data(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, UINT8 **data,
                                        char *error, UINTN error_size,
                                        const char *message, EFI_STATUS status) {
    EFI_STATUS release_status =
        release_config_data(system_table, registry, data);
    if (EFI_ERROR(release_status) && status == EFI_SUCCESS)
        return fail_config(error, error_size,
                           "Configuration snapshot release failed",
                           release_status);
    return fail_config(error, error_size, message, status);
}

static void format_status(char *output, UINTN capacity, const char *prefix, EFI_STATUS status) {
    static const char hex[] = "0123456789ABCDEF";
    UINTN i = 0;
    if (output == 0 || capacity == 0) return;
    output[0] = '\0';
    if (prefix == 0) return;
    while (prefix[i] != '\0' && i + 1 < capacity) { output[i] = prefix[i]; i++; }
    for (UINTN digit = 0; digit < 16 && i + 1 < capacity; digit++)
        output[i++] = hex[(status >> ((15 - digit) * 4)) & 0xF];
    output[i] = '\0';
}

static EFI_STATUS parse_config(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                               char *data, BootRegistry *registry,
                               char *error, UINTN error_size) {
    BOOLEAN header_seen = 0;
    BOOLEAN timeout_seen = 0;
    BOOLEAN default_seen = 0;
    BOOLEAN remote_uki_seen = 0;
    BOOLEAN remote_http_seen = 0;
    char *line = data;

    while (*line != '\0') {
        char *next = line;
        while (*next != '\0' && *next != '\n') next++;
        if (*next == '\n') *next++ = '\0';
        line = trim(line);
        if (*line == '\0' || *line == '#') {
            line = next;
            continue;
        }
        if (!header_seen) {
            if (!string_equal(line, "VESPERBOOT_CONFIG=2"))
                return fail_config(error, error_size, "Unsupported VesperBoot config version", EFI_COMPROMISED_DATA);
            header_seen = 1;
            line = next;
            continue;
        }
        if (has_prefix(line, "TIMEOUT_SECONDS=")) {
            if (timeout_seen || !parse_timeout(line + 16, &registry->timeout_seconds))
                return fail_config(error, error_size, "Invalid or duplicate timeout setting", EFI_COMPROMISED_DATA);
            timeout_seen = 1;
        } else if (has_prefix(line, "DEFAULT=")) {
            const char *value = line + 8;
            if (default_seen || !valid_id(value))
                return fail_config(error, error_size, "Invalid or duplicate persistent target default", EFI_COMPROMISED_DATA);
            registry->default_id = value;
            default_seen = 1;
        } else if (has_prefix(line, "REMOTE_UKI=")) {
            const char *value = line + 11;
            if (remote_uki_seen ||
                (!string_equal(value, "ENABLED") &&
                 !string_equal(value, "DISABLED")))
                return fail_config(error, error_size,
                    "Invalid or duplicate remote UKI policy", EFI_COMPROMISED_DATA);
            registry->remote_uki_enabled = string_equal(value, "ENABLED");
            remote_uki_seen = 1;
        } else if (has_prefix(line, "REMOTE_HTTP=")) {
            const char *value = line + 12;
            if (remote_http_seen ||
                (!string_equal(value, "ENABLED") &&
                 !string_equal(value, "DISABLED")))
                return fail_config(error, error_size,
                    "Invalid or duplicate remote HTTP policy", EFI_COMPROMISED_DATA);
            registry->remote_http_enabled = string_equal(value, "ENABLED");
            remote_http_seen = 1;
        } else if (has_prefix(line, "ENTRY=")) {
            char *id = line + 6;
            char *title = id;
            char *title_start;
            char *category;
            char *category_start;
            char *path;
            char *path_start;
            char *options;
            EFI_STATUS entry_status;
            while (*title != '\0' && *title != '|') title++;
            if (*title == '\0')
                return fail_config(error, error_size, "Entry is missing its title separator", EFI_COMPROMISED_DATA);
            *title++ = '\0';
            title_start = title;
            category = title_start;
            while (*category != '\0' && *category != '|') category++;
            if (*category == '\0')
                return fail_config(error, error_size, "Entry is missing its category separator", EFI_COMPROMISED_DATA);
            *category++ = '\0';
            category_start = category;
            path = category_start;
            while (*path != '\0' && *path != '|') path++;
            if (*path == '\0')
                return fail_config(error, error_size, "Entry is missing its EFI path separator", EFI_COMPROMISED_DATA);
            *path++ = '\0';
            path_start = path;
            options = path_start;
            while (*options != '\0' && *options != '|') options++;
            if (*options == '\0')
                return fail_config(error, error_size, "Entry is missing its options field", EFI_COMPROMISED_DATA);
            *options++ = '\0';
            if (!valid_id(id) || !valid_title(title_start) ||
                !valid_text_field(options, 1))
                return fail_config(error, error_size, "Entry has an invalid ID, title, or options field", EFI_COMPROMISED_DATA);
            entry_status = registry_add_explicit(image_handle, system_table, registry,
                                                 id, title_start, category_start, path_start, options);
            if (entry_status != EFI_SUCCESS) {
                char diagnostic[BOOT_CONFIG_DIAGNOSTIC_SIZE] = {0};
                if (registry->last_diagnostic[0] != '\0')
                    copy_string(diagnostic, sizeof(diagnostic), registry->last_diagnostic);
                else format_status(diagnostic, sizeof(diagnostic), "Registration EFI status: 0x", entry_status);
                return fail_config(error, error_size, diagnostic,
                                   normalize_status(entry_status));
            }
        } else {
            return fail_config(error, error_size, "Unrecognized VesperBoot config field", EFI_COMPROMISED_DATA);
        }
        line = next;
    }
    if (!header_seen)
        return fail_config(error, error_size, "VesperBoot config is empty", EFI_COMPROMISED_DATA);
    return EFI_SUCCESS;
}

EFI_STATUS config_reset(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    if (registry == 0) return EFI_INVALID_PARAMETER;
    EFI_STATUS release_status = release_transient_pool(
        system_table, registry, &registry->selector_storage);
    if (registry->selector_storage == 0) registry->selector_storage_size = 0;
    registry->default_id = "";
    registry->loader_config_default = "";
    registry->loader_config_preferred = "";
    registry->loader_variable_default = "";
    registry->loader_variable_preferred = "";
    registry->loader_variable_oneshot = "";
    registry->loader_variable_sysfail = "";
    registry->loader_saved_entry = "";
    registry->timeout_seconds = 0;
    registry->remote_uki_enabled = 1;
    registry->remote_http_enabled = 0;
    registry->remote_http_available = 0;
    registry->remote_https_available = 0;
    registry->secure_boot_enroll_policy = SECURE_BOOT_ENROLL_POLICY_OFF;
    registry->secure_boot_enroll_action = SECURE_BOOT_ENROLL_ACTION_REBOOT;
    registry->secure_boot_enroll_timeout_sec = 15;
    registry->secure_boot_enroll_timeout_hidden = 0;
    registry->force_menu = 0;
    registry->automatic_boot = 0;
    registry->menu_disabled = 0;
    registry->last_diagnostic[0] = '\0';
    return release_status;
}

EFI_STATUS registry_pack_selectors(EFI_SYSTEM_TABLE *system_table,
                                   BootRegistry *registry) {
    const char **slots[8];
    const char *values[8];
    const char *empty = "";
    UINTN lengths[8], total = 0;
    char *new_storage = 0;
    void *old_storage;
    EFI_STATUS status, release_status = EFI_SUCCESS;
    if (system_table == 0 || registry == 0) return EFI_INVALID_PARAMETER;
    slots[0] = &registry->default_id;
    slots[1] = &registry->loader_config_default;
    slots[2] = &registry->loader_config_preferred;
    slots[3] = &registry->loader_variable_default;
    slots[4] = &registry->loader_variable_preferred;
    slots[5] = &registry->loader_variable_oneshot;
    slots[6] = &registry->loader_variable_sysfail;
    slots[7] = &registry->loader_saved_entry;
    for (UINTN i = 0; i < 8; i++) {
        values[i] = *slots[i] == 0 ? empty : *slots[i];
        lengths[i] = string_length(values[i]);
        if (lengths[i] == 0) continue;
        if (lengths[i] == UINTPTR_MAX || lengths[i] + 1 > UINTPTR_MAX - total)
            return EFI_BAD_BUFFER_SIZE;
        total += lengths[i] + 1;
    }
    if (total != 0) {
        new_storage = alloc_pool(system_table, registry, total, &status);
        if (EFI_ERROR(status)) return status;
    }
    UINTN cursor = 0;
    const char *new_values[8];
    for (UINTN i = 0; i < 8; i++) {
        if (lengths[i] == 0) {
            new_values[i] = empty;
            continue;
        }
        new_values[i] = new_storage + cursor;
        for (UINTN j = 0; j < lengths[i]; j++) new_storage[cursor + j] = values[i][j];
        new_storage[cursor + lengths[i]] = '\0';
        cursor += lengths[i] + 1;
    }
    old_storage = registry->selector_storage;
    if (old_storage != 0) {
        release_status = release_transient_pool(system_table, registry, &old_storage);
        if (old_storage != 0) {
            void *replacement = new_storage;
            (void)release_transient_pool(system_table, registry, &replacement);
            return release_status;
        }
    }
    registry->selector_storage = new_storage;
    registry->selector_storage_size = total;
    for (UINTN i = 0; i < 8; i++) *slots[i] = new_values[i];
    return release_status;
}

EFI_STATUS config_load(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                       BootRegistry *registry, char *error, UINTN error_size) {
    EFI_STATUS status;
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = 0;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    EFI_FILE_PROTOCOL *root = 0;
    EFI_FILE_PROTOCOL *file = 0;
    EFI_HANDLE volume_handle = 0;
    void *protocol = 0, *file_system_interface = 0;
    BOOLEAN loaded_open = 0, file_system_open = 0;
    UINTN bytes_read = 0, utf16_units = 0;
    UINT8 *data = 0;
    UINT8 *loader_data = 0;

    if (error == 0 && error_size != 0) return EFI_INVALID_PARAMETER;
    if (error != 0 && error_size != 0) error[0] = '\0';
    if (registry == 0 || system_table == 0 || system_table->BootServices == 0 ||
        image_handle == 0)
        return fail_config(error, error_size, "UEFI services are unavailable", EFI_INVALID_PARAMETER);
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return fail_config(error, error_size, "UEFI services are unavailable", EFI_UNSUPPORTED);
    if (registry->resource_ownership_uncertain)
        return fail_config(error, error_size, "Firmware resource ownership is uncertain",
                           EFI_ACCESS_DENIED);
    status = config_reset(system_table, registry);
    if (EFI_ERROR(status))
        return fail_config(error, error_size,
                           "Previous selector storage could not be released",
                           status);
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &protocol, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS)
        return fail_config(error, error_size, "Cannot identify the VesperBoot filesystem",
                           normalize_status(status));
    loaded_open = 1;
    loaded_image = protocol;
    if (loaded_image == 0 || loaded_image->DeviceHandle == 0)
        status = EFI_NOT_FOUND;
    else
        volume_handle = loaded_image->DeviceHandle;
    EFI_STATUS loaded_close_status = close_config_protocol(system_table, registry,
        image_handle, &loaded_image_guid, image_handle, &loaded_open);
    if (status == EFI_SUCCESS && loaded_close_status != EFI_SUCCESS)
        status = loaded_close_status;
    if (status != EFI_SUCCESS)
        return fail_config(error, error_size, "Cannot identify the VesperBoot filesystem",
                           normalize_status(status));
    status = system_table->BootServices->OpenProtocol(volume_handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS)
        return fail_config(error, error_size, "Cannot open the VesperBoot filesystem",
                           normalize_status(status));
    file_system_open = 1;
    file_system = file_system_interface;
    if (file_system == 0 || file_system->OpenVolume == 0)
        status = file_system == 0 ? EFI_COMPROMISED_DATA : EFI_UNSUPPORTED;
    else
        status = file_system->OpenVolume(file_system, &root);
    EFI_STATUS file_system_close_status = close_config_protocol(system_table,
        registry, volume_handle, &simple_file_system_guid, image_handle,
        &file_system_open);
    if (file_system_close_status != EFI_SUCCESS) {
        if (root != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, root);
            if (retain_status != EFI_SUCCESS)
                registry_record_scan_cleanup_status(registry, retain_status);
        }
        EFI_STATUS operation_status = status != EFI_SUCCESS
            ? normalize_status(status) : file_system_close_status;
        return fail_config(error, error_size,
                           "Cannot establish filesystem interface ownership",
                           operation_status);
    }
    if (status != EFI_SUCCESS) {
        if (root != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, root);
            if (retain_status == EFI_SUCCESS) root = 0;
            else registry_record_scan_cleanup_status(registry, retain_status);
        }
        return fail_config(error, error_size, "Cannot open the VesperBoot filesystem root",
                           normalize_status(status));
    }
    if (root == 0)
        return fail_config(error, error_size, "Cannot open the VesperBoot filesystem root",
                           EFI_COMPROMISED_DATA);
    if (root->Open == 0) {
        EFI_STATUS close_status = close_config_file(registry, &root);
        return fail_config(error, error_size, "Cannot open VesperBoot config",
                           close_status != EFI_SUCCESS ? close_status : EFI_UNSUPPORTED);
    }
    status = root->Open(root, &file, (CHAR16 *)config_path, EFI_FILE_MODE_READ, 0);
    if (status != EFI_SUCCESS || file == 0) {
        if (status != EFI_SUCCESS && file != 0) {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, file);
            if (retain_status == EFI_SUCCESS) file = 0;
            else status = retain_status;
        }
        EFI_STATUS file_close = close_config_file(registry, &file);
        EFI_STATUS root_close = close_config_file(registry, &root);
        if (file_close != EFI_SUCCESS || root_close != EFI_SUCCESS)
            return fail_config(error, error_size,
                               "Cannot open VesperBoot config or complete filesystem cleanup",
                               file_close != EFI_SUCCESS ? file_close : root_close);
        if (status == EFI_NOT_FOUND) {
            status = load_loader_config(image_handle, system_table, registry,
                                        &loader_data);
            if (status == EFI_SUCCESS)
                status = registry_pack_selectors(system_table, registry);
            EFI_STATUS release_status = release_config_data(
                system_table, registry, &loader_data);
            if (status == EFI_SUCCESS && EFI_ERROR(release_status))
                status = release_status;
            return status == EFI_SUCCESS ? status
                : fail_config(error, error_size,
                              registry->last_diagnostic[0] != '\0'
                                  ? registry->last_diagnostic
                                  : "Cannot read, validate, or retain loader.conf selectors",
                              normalize_status(status));
        }
        return fail_config(error, error_size, "Cannot open EFI\\NOCTURNE\\BOOT.CFG",
                           status != EFI_SUCCESS ? normalize_status(status)
                                                 : EFI_COMPROMISED_DATA);
    }
    if (file->Read == 0) {
        EFI_STATUS file_close = close_config_file(registry, &file);
        EFI_STATUS root_close = close_config_file(registry, &root);
        return fail_config(error, error_size, "Cannot read VesperBoot config",
                           file_close != EFI_SUCCESS ? file_close
                               : (root_close != EFI_SUCCESS ? root_close : EFI_UNSUPPORTED));
    }
    status = registry_read_open_file_contents(system_table, registry, file,
                                              &data, &bytes_read);
    EFI_STATUS file_close = close_config_file(registry, &file);
    EFI_STATUS root_close = close_config_file(registry, &root);
    if (status != EFI_SUCCESS)
        return fail_config_with_data(
            system_table, registry, &data, error, error_size,
            file_close != EFI_SUCCESS || root_close != EFI_SUCCESS
                ? "Cannot read VesperBoot config or complete filesystem cleanup"
                : "Cannot read VesperBoot config",
            normalize_status(status));
    if (file_close != EFI_SUCCESS || root_close != EFI_SUCCESS)
        return fail_config_with_data(
            system_table, registry, &data, error, error_size,
            "VesperBoot config filesystem cleanup reported failure",
            file_close != EFI_SUCCESS ? file_close : root_close);
    for (UINTN i = 0; i < bytes_read; i++) {
        if (data[i] == '\0')
            return fail_config_with_data(
                system_table, registry, &data, error, error_size,
                "VesperBoot config contains a NUL byte",
                EFI_COMPROMISED_DATA);
    }
    status = boot_utf8_to_utf16((const char *)data, bytes_read, 0, 0,
                                &utf16_units);
    if (EFI_ERROR(status))
        return fail_config_with_data(
            system_table, registry, &data, error, error_size,
            "VesperBoot config is not valid UTF-8", EFI_COMPROMISED_DATA);
    status = parse_config(image_handle, system_table, (char *)data, registry,
                          error, error_size);
    if (status != EFI_SUCCESS) {
        (void)release_config_data(system_table, registry, &data);
        return normalize_status(status);
    }
    status = load_loader_config(image_handle, system_table, registry, &loader_data);
    if (status == EFI_SUCCESS) status = registry_pack_selectors(system_table, registry);
    EFI_STATUS config_release_status = release_config_data(system_table, registry, &data);
    EFI_STATUS loader_release_status = release_config_data(
        system_table, registry, &loader_data);
    if (status != EFI_SUCCESS)
        return fail_config(error, error_size,
                           registry->last_diagnostic[0] != '\0'
                               ? registry->last_diagnostic
                               : "Cannot read, validate, or retain loader.conf selectors",
                           normalize_status(status));
    if (EFI_ERROR(config_release_status) || EFI_ERROR(loader_release_status)) {
        EFI_STATUS release_status = EFI_ERROR(config_release_status)
            ? config_release_status : loader_release_status;
        return fail_config(error, error_size,
                           "Configuration selector source release failed",
                           release_status);
    }
    if (status != EFI_SUCCESS)
        return fail_config(error, error_size,
                           registry->last_diagnostic[0] != '\0'
                               ? registry->last_diagnostic
                               : "Cannot read, validate, or retain loader.conf selectors",
                           normalize_status(status));
    return EFI_SUCCESS;
}
