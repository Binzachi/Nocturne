#include "boot_manager.h"

/* Bounded I/O workspace only; GPT entry arrays are streamed in full. */
#define GPT_READ_CHUNK_BYTES UINT32_C(65536)
#define DP_TYPE_MEDIA 0x04
#define DP_SUBTYPE_HARD_DRIVE 0x01
#define DP_SUBTYPE_FILE_PATH 0x04
#define DP_TYPE_END 0x7F
#define DP_SUBTYPE_END_INSTANCE 0x01
#define DP_SUBTYPE_END_ENTIRE 0xFF
#define LOAD_OPTION_HEADER_SIZE 6

static EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static EFI_GUID device_path_guid = EFI_DEVICE_PATH_PROTOCOL_GUID;
static EFI_GUID global_variable_guid = EFI_GLOBAL_VARIABLE_GUID;
static EFI_GUID partition_info_guid = EFI_PARTITION_INFO_PROTOCOL_GUID;
static EFI_GUID block_io_guid = EFI_BLOCK_IO_PROTOCOL_GUID;
static const EFI_GUID esp_partition_guid =
    {0xC12A7328, 0xF81F, 0x11D2, {0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B}};
static const EFI_GUID xbootldr_partition_guid =
    {0xBC13C2FF, 0x59E6, 0x4262, {0xA3,0x52,0xB2,0x75,0xFD,0x6F,0x71,0x72}};
static const CHAR16 bls_entries_path[] = {'\\','l','o','a','d','e','r','\\','e','n','t','r','i','e','s',0};
static const CHAR16 uki_path[] = {'\\','E','F','I','\\','L','i','n','u','x',0};
static char empty_bls_options[] = "";
static const char remote_uki_display_path[] = "Remote UKI";

enum {
    BLS_ARCHITECTURE_SUPPORTED = 1,
    BLS_ARCHITECTURE_UNSUPPORTED
};

typedef struct {
    const char *title;
    char *efi;
    char *uki;
    char *uki_url;
    char *linux;
    void *storage;
    void *options_storage;
    BootTargetResource *resources;
    UINTN resource_count;
    UINTN resource_capacity;
    UINTN resource_path_capacity;
    UINTN resource_path_bytes;
    UINTN uki_url_length;
    char *options;
    UINTN options_capacity;
    UINTN options_length;
    const char *sort_key;
    const char *version;
    char machine_id[33];
    UINTN initrd_count;
    UINTN extra_count;
    UINTN ignored_extension_count;
    UINT32 profile_index;
    BOOLEAN title_seen;
    BOOLEAN efi_seen;
    BOOLEAN uki_seen;
    BOOLEAN uki_url_seen;
    BOOLEAN linux_seen;
    BOOLEAN options_seen;
    UINT8 architecture_status;
    BOOLEAN sort_key_seen;
    BOOLEAN version_seen;
    BOOLEAN machine_id_seen;
    BOOLEAN profile_seen;
    BOOLEAN has_uki_addon;
} BlsRecord;

typedef struct {
    EFI_HANDLE handle;
    UINT8 *device_path;
    UINTN device_path_size;
    UINTN disk_path_size;
    char volume_id[BOOT_VOLUME_ID_SIZE];
    char disk_id[BOOT_VOLUME_ID_SIZE];
    BootVolumeRole role;
    UINTN order;
    BOOLEAN identity_ambiguous;
    BOOLEAN identity_validated;
    BOOLEAN assessment_origin_associated;
} FilesystemVolume;

struct AmbiguousIdentityChunk {
    AmbiguousIdentityChunk *next;
    UINTN length;
    char value[];
};

typedef struct {
    UINT8 *storage;
    char *pretty_name;
    char *image_id;
    char *name;
    char *id;
    char *image_version;
    char *version;
    char *version_id;
    char *build_id;
    char *profile_id;
    UINTN profile_id_length;
    char *profile_title;
} UkiMetadata;

static EFI_STATUS release_uki_metadata(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry,
                                       UkiMetadata *metadata);

static BOOLEAN parse_profile_number(const char *value, UINTN length,
                                    UINT32 *profile) {
    UINT32 parsed = 0;
    if (value == 0 || profile == 0 || length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT32 digit;
        if (value[i] < '0' || value[i] > '9') return 0;
        digit = (UINT32)(value[i] - '0');
        if (parsed > (UINT32_MAX - digit) / 10) return 0;
        parsed = parsed * 10 + digit;
    }
    *profile = parsed;
    return 1;
}

static BOOLEAN leading_profile_selector(const char *options, UINT32 *profile) {
    UINT32 parsed = 0;
    UINTN i = 1;
    if (options[0] != '@' || options[i] < '0' || options[i] > '9') return 0;
    for (; options[i] >= '0' && options[i] <= '9'; i++) {
        UINT32 digit = (UINT32)(options[i] - '0');
        if (parsed > (UINT32_MAX - digit) / 10) return 0;
        parsed = parsed * 10 + digit;
    }
    if (options[i] != '\0' && options[i] != ' ') return 0;
    *profile = parsed;
    return 1;
}

static UINTN text_length(const char *value) {
    UINTN length = 0;
    while (value[length] != '\0') length++;
    return length;
}

static EFI_STATUS normalize_service_status(EFI_STATUS status) {
    return status == EFI_SUCCESS || EFI_ERROR(status)
        ? status : EFI_DEVICE_ERROR;
}

void registry_record_scan_cleanup_status(BootRegistry *registry,
                                         EFI_STATUS status) {
    if (registry != 0 && status != EFI_SUCCESS &&
        registry->scan_cleanup_status == EFI_SUCCESS)
        registry->scan_cleanup_status = normalize_service_status(status);
}

static EFI_STATUS close_registry_protocol(EFI_SYSTEM_TABLE *system_table,
                                          BootRegistry *registry,
                                          EFI_HANDLE handle, EFI_GUID *guid,
                                          EFI_HANDLE image_handle,
                                          BOOLEAN *opened) {
    EFI_STATUS status;
    if (system_table == 0 || opened == 0)
        return EFI_INVALID_PARAMETER;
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

static void copy_text(char *destination, UINTN capacity, const char *source) {
    UINTN i = 0;
    if (capacity == 0) return;
    while (source[i] != '\0' && i + 1 < capacity) {
        destination[i] = source[i];
        i++;
    }
    destination[i] = '\0';
}

const char *boot_target_text(const BootTarget *target, BootText text) {
    if (target == 0 || target->text_storage == 0 ||
        text.offset >= target->text_storage_size ||
        text.length >= target->text_storage_size - text.offset)
        return 0;
    const char *value = (const char *)target->text_storage + text.offset;
    return value[text.length] == '\0' ? value : 0;
}

static BOOLEAN text_equal(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (left[i] != right[i]) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN text_equal_ci(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        char a = left[i], b = right[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN text_has_suffix_ci(const char *text, const char *suffix) {
    UINTN text_size = text_length(text), suffix_size = text_length(suffix);
    if (suffix_size > text_size) return 0;
    return text_equal_ci(text + text_size - suffix_size, suffix);
}

static BOOLEAN text_starts_with_ci(const char *text, const char *prefix) {
    for (UINTN i = 0; prefix[i] != '\0'; i++) {
        char a = text[i], b = prefix[i];
        if (a == '\0') return 0;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static BOOLEAN text_starts_with_text_suffix_ci(const char *text,
                                               const char *prefix,
                                               const char *suffix) {
    UINTN prefix_size = text_length(prefix), suffix_size = text_length(suffix);
    UINTN text_size = text_length(text);
    if (prefix_size > UINTPTR_MAX - suffix_size ||
        prefix_size + suffix_size > text_size)
        return 0;
    for (UINTN i = 0; i < prefix_size; i++) {
        char a = text[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    for (UINTN i = 0; i < suffix_size; i++) {
        char a = text[prefix_size + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static char *trim_text(char *value) {
    UINTN size;
    while (*value == ' ' || *value == '\t') value++;
    size = text_length(value);
    while (size > 0 && (value[size - 1] == ' ' || value[size - 1] == '\t' || value[size - 1] == '\r'))
        value[--size] = '\0';
    return value;
}

static UINT16 read_u16(const UINT8 *data) {
    return (UINT16)(data[0] | ((UINT16)data[1] << 8));
}

static UINT32 read_u32(const UINT8 *data) {
    return (UINT32)data[0] | ((UINT32)data[1] << 8) |
           ((UINT32)data[2] << 16) | ((UINT32)data[3] << 24);
}

static UINT64 read_u64(const UINT8 *data) {
    return (UINT64)read_u32(data) | ((UINT64)read_u32(data + 4) << 32);
}

static BOOLEAN bytes_equal(const UINT8 *left, const UINT8 *right, UINTN size) {
    for (UINTN i = 0; i < size; i++) if (left[i] != right[i]) return 0;
    return 1;
}

static int compare_text(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0' && left[i] == right[i]) i++;
    if ((UINT8)left[i] < (UINT8)right[i]) return -1;
    if ((UINT8)left[i] > (UINT8)right[i]) return 1;
    return 0;
}

static int compare_bytes(const UINT8 *left, UINTN left_size,
                         const UINT8 *right, UINTN right_size) {
    UINTN common = left_size < right_size ? left_size : right_size;
    for (UINTN i = 0; i < common; i++) {
        if (left[i] < right[i]) return -1;
        if (left[i] > right[i]) return 1;
    }
    if (left_size < right_size) return -1;
    if (left_size > right_size) return 1;
    return 0;
}

static int compare_target_text(const BootTarget *left, BootText left_field,
                               const BootTarget *right, BootText right_field) {
    const char *left_value = boot_target_text(left, left_field);
    const char *right_value = boot_target_text(right, right_field);
    if (left_value == 0 || right_value == 0) {
        if (left_value == right_value) return 0;
        return left_value == 0 ? 1 : -1;
    }
    return compare_bytes((const UINT8 *)left_value, left_field.length,
                         (const UINT8 *)right_value, right_field.length);
}

static BOOLEAN target_precedes(const BootTarget *candidate, const BootTarget *existing) {
    int order;
    if (candidate->source != existing->source) return candidate->source < existing->source;
    if (boot_volume_role_rank(candidate->volume_role) != boot_volume_role_rank(existing->volume_role))
        return boot_volume_role_rank(candidate->volume_role) < boot_volume_role_rank(existing->volume_role);
    order = compare_text(candidate->volume_id, existing->volume_id);
    if (order != 0) return order < 0;
    order = compare_target_text(candidate, candidate->title,
                                existing, existing->title);
    if (order != 0) return order < 0;
    order = compare_text(candidate->external_id, existing->external_id);
    if (order != 0) return order < 0;
    order = compare_target_text(candidate, candidate->sort_key,
                                existing, existing->sort_key);
    if (order != 0) return order < 0;
    order = compare_text(candidate->machine_id, existing->machine_id);
    if (order != 0) return order < 0;
    order = compare_target_text(candidate, candidate->version,
                                existing, existing->version);
    if (order != 0) return order < 0;
    order = compare_target_text(candidate, candidate->path,
                                existing, existing->path);
    if (order != 0) return order < 0;
    if (candidate->category != existing->category) return candidate->category < existing->category;
    order = compare_bytes(candidate->device_path, candidate->device_path_size,
                          existing->device_path, existing->device_path_size);
    if (order != 0) return order < 0;
    order = compare_bytes(candidate->load_options, candidate->load_options_size,
                          existing->load_options, existing->load_options_size);
    return order < 0;
}

static BOOLEAN external_registration_alias(const BootTarget *left, const BootTarget *right) {
    if (text_equal(left->external_id, right->external_id) &&
        text_equal(left->external_base_id, right->external_base_id)) return 1;
    /* A VesperBoot registration may intentionally name the same BLS target by its
       stable internal ID. Keep the BLS identifier as the canonical external ID. */
    if (left->source == TARGET_SOURCE_VESPER_CONFIG &&
        (right->source == TARGET_SOURCE_BLS_TYPE1 || right->source == TARGET_SOURCE_BLS_TYPE2) &&
        text_equal(left->external_id, left->id)) return 1;
    if (right->source == TARGET_SOURCE_VESPER_CONFIG &&
        (left->source == TARGET_SOURCE_BLS_TYPE1 || left->source == TARGET_SOURCE_BLS_TYPE2) &&
        text_equal(right->external_id, right->id)) return 1;
    return 0;
}

static BOOLEAN equivalent_registration(const BootTarget *left, const BootTarget *right) {
    BOOLEAN left_stores_bls_filename = left->source == TARGET_SOURCE_BLS_TYPE1 &&
                                      !left->has_boot_count;
    BOOLEAN right_stores_bls_filename = right->source == TARGET_SOURCE_BLS_TYPE1 &&
                                       !right->has_boot_count;
    if (left->category != right->category || left->volume_role != right->volume_role ||
        left->is_linux_kernel != right->is_linux_kernel ||
        left->has_unmanaged_initrd_option != right->has_unmanaged_initrd_option ||
        left->is_uki != right->is_uki ||
        left->is_remote_uki != right->is_remote_uki ||
        left->allow_remote_http != right->allow_remote_http ||
        left->initrd_count != right->initrd_count || left->extra_count != right->extra_count ||
        left->resource_count != right->resource_count)
        return 0;
    for (UINTN i = 0; i < left->resource_count; i++)
        if (left->resources == 0 || right->resources == 0 ||
            left->resources[i].type != right->resources[i].type ||
            left->resources[i].kind != right->resources[i].kind ||
            left->resources[i].discovered_size != right->resources[i].discovered_size ||
            !text_equal(left->resources[i].path, right->resources[i].path)) return 0;
    return left->has_sort_key == right->has_sort_key &&
           left->has_boot_count == right->has_boot_count &&
           (!left->has_boot_count || text_equal(
                boot_target_text(left, left->boot_count_path),
                boot_target_text(right, right->boot_count_path))) &&
           left->profile_index == right->profile_index &&
           text_equal(boot_target_text(left, left->title),
                      boot_target_text(right, right->title)) &&
           text_equal(boot_target_text(left, left->sort_key),
                      boot_target_text(right, right->sort_key)) &&
           text_equal(boot_target_text(left, left->version),
                      boot_target_text(right, right->version)) &&
           text_equal(left->machine_id, right->machine_id) &&
           text_equal(left->volume_id, right->volume_id) && text_equal(left->disk_id, right->disk_id) &&
           text_equal(boot_target_text(left, left->path),
                      boot_target_text(right, right->path)) &&
           (left_stores_bls_filename == right_stores_bls_filename) &&
           (!left_stores_bls_filename ||
            text_equal(boot_target_text(left, left->bls_filename),
                       boot_target_text(right, right->bls_filename))) &&
           left->device_path_size == right->device_path_size &&
           (left->device_path_size == 0 ||
            bytes_equal(left->device_path, right->device_path, left->device_path_size)) &&
           left->load_options_size == right->load_options_size &&
           (left->load_options_size == 0 ||
            bytes_equal(left->load_options, right->load_options, left->load_options_size)) &&
           external_registration_alias(left, right);
}

static BOOLEAN ascii_field(const char *value, BOOLEAN allow_empty) {
    UINTN length = text_length(value);
    if (!allow_empty && length == 0) return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT8 c = (UINT8)value[i];
        if (c < 32 || c > 126) return 0;
    }
    return 1;
}

static BOOLEAN append_bls_options(BlsRecord *record, const char *options,
                                  UINTN addition) {
    UINTN current;
    if (record == 0 || options == 0 || record->options == 0) return 0;
    current = record->options_length;
    UINTN separator = current != 0 && addition != 0 ? 1 : 0;
    if (current > record->options_capacity ||
        separator > UINTPTR_MAX - current ||
        separator > record->options_capacity - current ||
        addition >= record->options_capacity - current - separator)
        return 0;
    if (separator != 0) record->options[current++] = ' ';
    for (UINTN i = 0; i < addition; i++) record->options[current + i] = options[i];
    record->options[current + addition] = '\0';
    record->options_length = current + addition;
    record->options_seen = 1;
    return 1;
}

static EFI_STATUS retain_pool_reference(BootRegistry *registry, void *allocation);
static void block_registry_after_release_failure(BootRegistry *registry);

void *alloc_pool(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                 UINTN size, EFI_STATUS *result_status) {
    void *result = 0;
    EFI_STATUS status;
    if (result_status == 0) return 0;
    *result_status = EFI_INVALID_PARAMETER;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0 || registry == 0 ||
        size == 0)
        return 0;
    if (registry->resource_ownership_uncertain) {
        *result_status = EFI_ACCESS_DENIED;
        return 0;
    }
    if (registry->retained_pool_count >= BOOT_RETAINED_POOL_LIMIT) {
        block_registry_after_release_failure(registry);
        *result_status = EFI_COMPROMISED_DATA;
        return 0;
    }
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, size, &result);
    if (status != EFI_SUCCESS) {
        *result_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        return 0;
    }
    if (result != 0) {
        *result_status = EFI_SUCCESS;
        return result;
    }
    *result_status = EFI_COMPROMISED_DATA;
    return 0;
}

static EFI_STATUS release_pool(EFI_SYSTEM_TABLE *system_table,
                               BootRegistry *registry, void *allocation,
                               BOOLEAN *ownership_transferred);
EFI_STATUS release_transient_pool(EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry,
                                  void **allocation);
static EFI_STATUS allocate_utf16(EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const char *source,
                                 void **allocation);

typedef struct {
    const char *id;
    const char *external_id;
    const char *external_base_id;
    UINTN external_base_id_length;
    const char *id_prefix;
    const char *volume_id;
    const char *stable_stem;
    UINTN stable_stem_length;
    BOOLEAN fold_stable_stem;
    const char *profile_id;
    UINTN profile_id_length;
    UINT32 profile_index;
    BOOLEAN profile_suffix;
    const char *boot_count_path;
    const char *bls_filename;
} TargetIdentitySpec;

typedef struct {
    UINTN offsets[9];
    UINTN lengths[9];
    UINTN total;
    BOOLEAN boot_count_path_alias;
} TargetTextLayout;

static BOOLEAN checked_text_size(UINTN *total, UINTN length) {
    if (total == 0 || *total == UINTPTR_MAX || length > UINTPTR_MAX - *total - 1)
        return 0;
    *total += length + 1;
    return 1;
}

static BOOLEAN checked_size_add(UINTN *total, UINTN amount) {
    if (total == 0 || amount > UINTPTR_MAX - *total) return 0;
    *total += amount;
    return 1;
}

static UINTN decimal_digits(UINT32 value) {
    UINTN count = 1;
    while (value >= 10) {
        value /= 10;
        count++;
    }
    return count;
}

static BOOLEAN profile_suffix_length(const TargetIdentitySpec *identity,
                                     BOOLEAN internal, UINTN *length) {
    UINTN result = 0;
    if (!identity->profile_suffix) {
        *length = 0;
        return 1;
    }
    result = 1;
    if (identity->profile_id == 0 && identity->profile_id_length != 0)
        return 0;
    if (identity->profile_id != 0) {
        if (identity->profile_id_length == 0) return 0;
        for (UINTN i = 0; i < identity->profile_id_length; i++) {
            UINT8 c = (UINT8)identity->profile_id[i];
            if (c < 0x20 || c > 0x7E) return 0;
            BOOLEAN safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
            UINTN width = internal && !safe ? 3 : 1;
            if (width > UINTPTR_MAX - result) return 0;
            result += width;
        }
    } else {
        UINTN digits = decimal_digits(identity->profile_index);
        if (digits > UINTPTR_MAX - result) return 0;
        result += digits;
    }
    *length = result;
    return 1;
}

static void write_decimal(char *destination, UINTN *cursor, UINT32 value) {
    char digits[10];
    UINTN count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    while (count != 0) destination[(*cursor)++] = digits[--count];
}

static BOOLEAN write_profile_suffix(char *destination, UINTN *cursor,
                                    const TargetIdentitySpec *identity,
                                    BOOLEAN internal) {
    static const char hex[] = "0123456789abcdef";
    if (!identity->profile_suffix) return 1;
    destination[(*cursor)++] = '@';
    if (identity->profile_id == 0) {
        write_decimal(destination, cursor, identity->profile_index);
        return 1;
    }
    for (UINTN i = 0; i < identity->profile_id_length; i++) {
        UINT8 c = (UINT8)identity->profile_id[i];
        if (internal && c >= 'A' && c <= 'Z') c = (UINT8)(c + ('a' - 'A'));
        BOOLEAN safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (internal && !safe) {
            destination[(*cursor)++] = '%';
            destination[(*cursor)++] = hex[c >> 4];
            destination[(*cursor)++] = hex[c & 0x0F];
        } else {
            destination[(*cursor)++] = (char)c;
        }
    }
    return 1;
}

static BOOLEAN target_identity_lengths(const TargetIdentitySpec *identity,
                                       UINTN lengths[3]) {
    UINTN suffix_internal = 0, suffix_external = 0;
    if (identity == 0) return 0;
    if (identity->id_prefix != 0) {
        if (identity->volume_id == 0 || identity->stable_stem == 0) return 0;
        lengths[0] = text_length(identity->id_prefix);
        UINTN volume_length = text_length(identity->volume_id);
        UINTN stem_length = identity->stable_stem_length != 0
            ? identity->stable_stem_length : text_length(identity->stable_stem);
        if (!checked_size_add(&lengths[0], 1) ||
            !checked_size_add(&lengths[0], volume_length) ||
            !checked_size_add(&lengths[0], 1) ||
            !checked_size_add(&lengths[0], stem_length) ||
            !profile_suffix_length(identity, 1, &suffix_internal) ||
            !checked_size_add(&lengths[0], suffix_internal))
            return 0;
    } else {
        if (identity->id == 0) return 0;
        lengths[0] = text_length(identity->id);
    }
    if (identity->external_id != 0) {
        lengths[1] = text_length(identity->external_id);
    } else {
        const char *base = identity->external_base_id == 0 ? "" : identity->external_base_id;
        UINTN base_length = identity->external_base_id == 0 ? 0
            : identity->external_base_id_length != 0
                ? identity->external_base_id_length : text_length(base);
        if (!profile_suffix_length(identity, 0, &suffix_external) ||
            suffix_external > UINTPTR_MAX - base_length) return 0;
        lengths[1] = base_length + suffix_external;
    }
    lengths[2] = identity->external_base_id == 0 ? 0
        : identity->external_base_id_length != 0
            ? identity->external_base_id_length
            : text_length(identity->external_base_id);
    return lengths[0] != 0 && lengths[1] != 0;
}

static BOOLEAN write_target_identity(char *destination,
                                     const TargetIdentitySpec *identity,
                                     UINTN lengths[3]) {
    UINTN cursor = 0;
    if (identity->id_prefix != 0) {
        const char *parts[3] = {identity->id_prefix, identity->volume_id,
                                identity->stable_stem};
        UINTN part_lengths[3] = {text_length(identity->id_prefix),
                                 text_length(identity->volume_id),
                                 identity->stable_stem_length != 0
                                     ? identity->stable_stem_length
                                     : text_length(identity->stable_stem)};
        for (UINTN part = 0; part < 3; part++) {
            if (part != 0) destination[cursor++] = '-';
            for (UINTN i = 0; i < part_lengths[part]; i++) {
                char c = parts[part][i];
                if (part == 2 && identity->fold_stable_stem &&
                    c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                destination[cursor++] = c;
            }
        }
        if (!write_profile_suffix(destination, &cursor, identity, 1)) return 0;
    } else {
        for (UINTN i = 0; identity->id[i] != '\0'; i++)
            destination[cursor++] = identity->id[i];
    }
    if (cursor != lengths[0]) return 0;
    destination[cursor] = '\0';

    cursor = 0;
    if (identity->external_id != 0) {
        for (UINTN i = 0; identity->external_id[i] != '\0'; i++)
            destination[lengths[0] + 1 + cursor++] = identity->external_id[i];
    } else {
        const char *base = identity->external_base_id == 0 ? "" : identity->external_base_id;
        UINTN base_length = identity->external_base_id == 0 ? 0
            : identity->external_base_id_length != 0
                ? identity->external_base_id_length : text_length(base);
        for (UINTN i = 0; i < base_length; i++) {
            char c = base[i];
            if (identity->fold_stable_stem && c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            destination[lengths[0] + 1 + cursor++] = c;
        }
        if (!write_profile_suffix(destination + lengths[0] + 1, &cursor,
                                  identity, 0)) return 0;
    }
    if (cursor != lengths[1]) return 0;
    destination[lengths[0] + 1 + cursor] = '\0';

    cursor = 0;
    if (identity->external_base_id != 0) {
        UINTN base_length = identity->external_base_id_length != 0
            ? identity->external_base_id_length
            : text_length(identity->external_base_id);
        for (UINTN i = 0; i < base_length; i++) {
            char c = identity->external_base_id[i];
            if (identity->fold_stable_stem && c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            destination[lengths[0] + lengths[1] + 2 + cursor++] = c;
        }
    }
    if (cursor != lengths[2]) return 0;
    destination[lengths[0] + lengths[1] + 2 + cursor] = '\0';
    return 1;
}

static EFI_STATUS target_text_layout(const TargetIdentitySpec *identity,
                                     UINTN title_length, const char *path,
                                     const char *sort_key, const char *version,
                                     TargetTextLayout *layout) {
    UINTN identity_lengths[3], values[4];
    if (layout == 0 || path == 0 || sort_key == 0 || version == 0 ||
        !target_identity_lengths(identity, identity_lengths))
        return EFI_INVALID_PARAMETER;
    values[0] = title_length;
    values[1] = text_length(path);
    values[2] = text_length(sort_key);
    values[3] = text_length(version);
    layout->total = 0;
    for (UINTN i = 0; i < 3; i++) {
        layout->lengths[i] = identity_lengths[i];
        layout->offsets[i] = layout->total;
        if (!checked_text_size(&layout->total, identity_lengths[i]))
            return EFI_BAD_BUFFER_SIZE;
    }
    for (UINTN i = 0; i < 4; i++) {
        layout->lengths[i + 3] = values[i];
        layout->offsets[i + 3] = layout->total;
        if (!checked_text_size(&layout->total, values[i])) return EFI_BAD_BUFFER_SIZE;
    }
    layout->lengths[7] = identity->boot_count_path == 0
        ? 0 : text_length(identity->boot_count_path);
    layout->boot_count_path_alias = identity->boot_count_path != 0 &&
        layout->lengths[7] == values[1] &&
        text_equal(identity->boot_count_path, path);
    layout->offsets[7] = layout->boot_count_path_alias
        ? layout->offsets[4] : layout->total;
    if (identity->boot_count_path != 0 && !layout->boot_count_path_alias &&
        !checked_text_size(&layout->total, layout->lengths[7]))
        return EFI_BAD_BUFFER_SIZE;
    layout->lengths[8] = identity->bls_filename == 0
        ? 0 : text_length(identity->bls_filename);
    layout->offsets[8] = layout->total;
    if (identity->bls_filename != 0 &&
        !checked_text_size(&layout->total, layout->lengths[8]))
        return EFI_BAD_BUFFER_SIZE;
    return EFI_SUCCESS;
}

static EFI_STATUS allocate_target_text(EFI_SYSTEM_TABLE *system_table,
                                      BootRegistry *registry, BootTarget *target,
                                      const TargetIdentitySpec *identity,
                                      UINTN title_length, const char *path,
                                      const char *sort_key, const char *version,
                                      TargetTextLayout *layout) {
    EFI_STATUS status;
    if (target == 0 || target->text_storage != 0) return EFI_INVALID_PARAMETER;
    status = target_text_layout(identity, title_length, path, sort_key, version, layout);
    if (EFI_ERROR(status)) return status;
    char *allocation = alloc_pool(system_table, registry, layout->total, &status);
    if (EFI_ERROR(status)) return status;
    if (!write_target_identity(allocation, identity, layout->lengths)) {
        void *storage = allocation;
        (void)release_transient_pool(system_table, registry, &storage);
        return EFI_COMPROMISED_DATA;
    }
    const char *values[3] = {path, sort_key, version};
    for (UINTN i = 0; i < 3; i++) {
        UINTN offset = layout->offsets[i + 4];
        UINTN length = layout->lengths[i + 4];
        for (UINTN j = 0; j < length; j++) allocation[offset + j] = values[i][j];
        allocation[offset + length] = '\0';
    }
    const char *optional_values[2] = {
        identity->boot_count_path, identity->bls_filename
    };
    for (UINTN i = 0; i < 2; i++) {
        if (optional_values[i] == 0 || (i == 0 && layout->boot_count_path_alias))
            continue;
        UINTN offset = layout->offsets[i + 7];
        UINTN length = layout->lengths[i + 7];
        for (UINTN j = 0; j < length; j++)
            allocation[offset + j] = optional_values[i][j];
        allocation[offset + length] = '\0';
    }
    target->id = allocation + layout->offsets[0];
    target->external_id = allocation + layout->offsets[1];
    target->external_base_id = allocation + layout->offsets[2];
    target->id_length = layout->lengths[0];
    target->external_id_length = layout->lengths[1];
    target->external_base_id_length = layout->lengths[2];
    target->title = (BootText){.offset = layout->offsets[3], .length = title_length};
    target->path = (BootText){.offset = layout->offsets[4], .length = layout->lengths[4]};
    target->sort_key = (BootText){.offset = layout->offsets[5], .length = layout->lengths[5]};
    target->version = (BootText){.offset = layout->offsets[6], .length = layout->lengths[6]};
    target->boot_count_path = (BootText){
        .offset = layout->offsets[7], .length = layout->lengths[7]
    };
    target->bls_filename = (BootText){
        .offset = layout->offsets[8], .length = layout->lengths[8]
    };
    target->text_storage = allocation;
    target->text_storage_size = layout->total;
    return EFI_SUCCESS;
}

static EFI_STATUS create_target_text(EFI_SYSTEM_TABLE *system_table,
                                    BootRegistry *registry,
                                    BootTarget *target,
                                    const TargetIdentitySpec *identity,
                                    const char *title, const char *path,
                                    const char *sort_key, const char *version,
                                    TargetTextLayout *layout) {
    EFI_STATUS status;
    if (title == 0) return EFI_INVALID_PARAMETER;
    UINTN title_length = text_length(title);
    status = allocate_target_text(system_table, registry, target, identity,
                                  title_length, path, sort_key, version,
                                  layout);
    if (EFI_ERROR(status)) return status;
    char *allocation = target->text_storage;
    for (UINTN i = 0; i < title_length; i++)
        allocation[target->title.offset + i] = title[i];
    allocation[target->title.offset + target->title.length] = '\0';
    return EFI_SUCCESS;
}

static EFI_STATUS set_target_text_from_utf16le(
    EFI_SYSTEM_TABLE *system_table, BootRegistry *registry, BootTarget *target,
    const UINT8 *title_source, UINTN title_source_size, UINTN title_size,
    const char *path, const char *sort_key, const char *version) {
    TargetIdentitySpec identity = {
        .id = target == 0 ? 0 : target->id,
        .external_id = target == 0 ? 0 : target->external_id,
        .external_base_id = target == 0 ? 0 : target->external_base_id
    };
    TargetTextLayout layout;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || target == 0 ||
        title_source == 0 || title_source_size == 0 || title_size == 0 ||
        title_size == UINTPTR_MAX || path == 0 || sort_key == 0 ||
        version == 0 || target->text_storage != 0)
        return EFI_INVALID_PARAMETER;
    status = allocate_target_text(system_table, registry, target, &identity,
                                  title_size, path, sort_key, version, &layout);
    if (EFI_ERROR(status)) return status;
    char *allocation = target->text_storage;
    UINTN converted_size = 0;
    status = boot_utf16le_to_utf8(title_source, title_source_size,
                                  (UINT8 *)allocation + target->title.offset,
                                  title_size + 1,
                                  &converted_size);
    if (EFI_ERROR(status) || converted_size != title_size) {
        if (status == EFI_SUCCESS) status = EFI_COMPROMISED_DATA;
        void *storage_allocation = target->text_storage;
        (void)release_transient_pool(system_table, registry,
                                     &storage_allocation);
        if (storage_allocation == 0) {
            target->text_storage = 0;
            target->text_storage_size = 0;
            target->id = target->external_id = target->external_base_id = 0;
            target->id_length = target->external_id_length =
                target->external_base_id_length = 0;
        }
        return status;
    }
    allocation[target->title.offset + title_size] = '\0';
    return EFI_SUCCESS;
}

static EFI_STATUS set_target_text_identity(EFI_SYSTEM_TABLE *system_table,
                                           BootRegistry *registry,
                                           BootTarget *target,
                                           const TargetIdentitySpec *identity,
                                           const char *title, const char *path,
                                           const char *sort_key,
                                           const char *version) {
    TargetTextLayout layout;
    return create_target_text(system_table, registry, target, identity,
                              title, path, sort_key, version, &layout);
}

static EFI_STATUS set_target_text(EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry, BootTarget *target,
                                  const char *title, const char *path,
                                  const char *sort_key, const char *version) {
    if (target == 0) return EFI_INVALID_PARAMETER;
    TargetIdentitySpec identity = {
        .id = target->id,
        .external_id = target->external_id,
        .external_base_id = target->external_base_id,
        .boot_count_path = target->has_boot_count
            ? boot_target_text(target, target->boot_count_path) : 0,
        .bls_filename = target->source == TARGET_SOURCE_BLS_TYPE1 &&
                        !target->has_boot_count
            ? boot_target_text(target, target->bls_filename) : 0
    };
    return set_target_text_identity(system_table, registry, target, &identity,
                                    title, path, sort_key, version);
}

EFI_STATUS registry_update_target_paths(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, BootTarget *target,
                                        const char *path,
                                        const char *boot_count_path,
                                        const char *bls_filename) {
    BootTarget replacement = {0};
    void *old_storage;
    EFI_STATUS status, release_status;
    BOOLEAN transferred;
    const char *old_title, *old_sort_key, *old_version;
    if (target == 0 || path == 0 ||
        (target->has_boot_count && boot_count_path == 0) ||
        (target->source == TARGET_SOURCE_BLS_TYPE1 &&
         !target->has_boot_count && bls_filename == 0))
        return EFI_INVALID_PARAMETER;
    old_title = boot_target_text(target, target->title);
    old_sort_key = boot_target_text(target, target->sort_key);
    old_version = boot_target_text(target, target->version);
    if (old_title == 0 || boot_target_text(target, target->path) == 0 ||
        old_sort_key == 0 || old_version == 0)
        return EFI_COMPROMISED_DATA;
    TargetIdentitySpec identity = {
        .id = target->id,
        .external_id = target->external_id,
        .external_base_id = target->external_base_id,
        .boot_count_path = target->has_boot_count ? boot_count_path : 0,
        .bls_filename = target->source == TARGET_SOURCE_BLS_TYPE1 &&
                        !target->has_boot_count
            ? bls_filename : 0
    };
    TargetTextLayout layout;
    status = create_target_text(system_table, registry, &replacement, &identity,
                                old_title, path, old_sort_key, old_version, &layout);
    if (EFI_ERROR(status)) return status;
    old_storage = target->text_storage;
    release_status = release_pool(system_table, registry, old_storage, &transferred);
    if (!transferred) {
        void *replacement_storage = replacement.text_storage;
        (void)release_transient_pool(system_table, registry,
                                     &replacement_storage);
        return release_status;
    }
    target->id = replacement.id;
    target->external_id = replacement.external_id;
    target->external_base_id = replacement.external_base_id;
    target->id_length = replacement.id_length;
    target->external_id_length = replacement.external_id_length;
    target->external_base_id_length = replacement.external_base_id_length;
    target->text_storage = replacement.text_storage;
    target->text_storage_size = replacement.text_storage_size;
    target->title = replacement.title;
    target->path = replacement.path;
    target->sort_key = replacement.sort_key;
    target->version = replacement.version;
    target->boot_count_path = replacement.boot_count_path;
    target->bls_filename = replacement.bls_filename;
    return release_status;
}

static EFI_STATUS release_pool(EFI_SYSTEM_TABLE *system_table,
                               BootRegistry *registry, void *allocation,
                               BOOLEAN *ownership_transferred);

static EFI_STATUS alloc_block_io_buffer(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, UINTN size,
                                        UINT32 io_align, void **allocation, void **buffer) {
    UINTN alignment = io_align > 1 ? io_align : 1;
    UINTN padding = alignment - 1;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || allocation == 0 || buffer == 0 || size == 0)
        return EFI_INVALID_PARAMETER;
    *allocation = 0;
    *buffer = 0;
    if ((alignment & (alignment - 1)) != 0) return EFI_COMPROMISED_DATA;
    if (size > UINTPTR_MAX - padding) return EFI_BAD_BUFFER_SIZE;
    *allocation = alloc_pool(system_table, registry, size + padding, &status);
    if (EFI_ERROR(status)) return status;
    UINTN address = (UINTN)*allocation;
    UINTN remainder = address % alignment;
    UINTN adjustment = remainder == 0 ? 0 : alignment - remainder;
    if (adjustment > padding || address > UINTPTR_MAX - adjustment) {
        BOOLEAN transferred;
        (void)release_pool(system_table, registry, *allocation, &transferred);
        if (transferred) *allocation = 0;
        return EFI_OUT_OF_RESOURCES;
    }
    *buffer = (void *)(address + adjustment);
    return EFI_SUCCESS;
}

static void note_skipped(BootRegistry *registry, const char *message) {
    registry->skipped_count++;
    if (registry->last_diagnostic[0] == '\0')
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic), message);
}

static void mark_bls_diagnostic_details_incomplete(BootRegistry *registry,
                                                    EFI_STATUS status) {
    if (registry == 0) return;
    if (registry->bls_diagnostic_details_incomplete) return;
    registry->bls_diagnostic_details_incomplete = 1;
    registry->bls_diagnostic_details_status = EFI_ERROR(status)
        ? status : EFI_OUT_OF_RESOURCES;
    registry->auto_boot_blocked = 1;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
    if ((registry->diagnostic_kinds & BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON) != 0) {
        static const char combined[] =
            BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT "; "
            BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT;
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                  combined);
    } else {
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                  BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT);
    }
}

static EFI_STATUS reserve_bls_diagnostic_details(EFI_SYSTEM_TABLE *system_table,
                                                 BootRegistry *registry,
                                                 UINTN required_capacity) {
    EFI_STATUS status;
    char *grown;
    UINTN capacity;
    if (system_table == 0 || registry == 0 || required_capacity == 0)
        return EFI_INVALID_PARAMETER;
    if (registry->bls_diagnostic_details_capacity >= required_capacity) {
        if (registry->bls_diagnostic_details == 0 ||
            registry->bls_diagnostic_details_length >=
                registry->bls_diagnostic_details_capacity ||
            registry->bls_diagnostic_details[
                registry->bls_diagnostic_details_length] != '\0')
            return EFI_COMPROMISED_DATA;
        return EFI_SUCCESS;
    }
    if ((registry->bls_diagnostic_details == 0) !=
        (registry->bls_diagnostic_details_capacity == 0) ||
        (registry->bls_diagnostic_details == 0 &&
         registry->bls_diagnostic_details_length != 0) ||
        (registry->bls_diagnostic_details != 0 &&
         (registry->bls_diagnostic_details_length >=
              registry->bls_diagnostic_details_capacity ||
          registry->bls_diagnostic_details[
              registry->bls_diagnostic_details_length] != '\0')))
        return EFI_COMPROMISED_DATA;
    capacity = registry->bls_diagnostic_details_capacity;
    if (capacity == 0) {
        capacity = required_capacity;
    } else {
        while (capacity < required_capacity) {
            if (capacity > UINTPTR_MAX / 2) {
                capacity = required_capacity;
                break;
            }
            capacity *= 2;
        }
    }
    grown = alloc_pool(system_table, registry, capacity, &status);
    if (EFI_ERROR(status)) return status;
    if (registry->bls_diagnostic_details == 0) {
        grown[0] = '\0';
    } else {
        for (UINTN i = 0; i <= registry->bls_diagnostic_details_length; i++)
            grown[i] = registry->bls_diagnostic_details[i];
        BOOLEAN transferred;
        status = release_pool(system_table, registry,
                              registry->bls_diagnostic_details, &transferred);
        if (!transferred) {
            void *unneeded = grown;
            (void)release_transient_pool(system_table, registry, &unneeded);
            return status != EFI_SUCCESS ? status : EFI_COMPROMISED_DATA;
        }
        registry->bls_diagnostic_details = grown;
        registry->bls_diagnostic_details_capacity = capacity;
        if (EFI_ERROR(status)) return status;
        return EFI_SUCCESS;
    }
    registry->bls_diagnostic_details = grown;
    registry->bls_diagnostic_details_capacity = capacity;
    return EFI_SUCCESS;
}

static EFI_STATUS initialize_bls_diagnostic_details(
    EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    UINTN length = text_length(registry->last_diagnostic);
    if (length == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
    EFI_STATUS status = reserve_bls_diagnostic_details(
        system_table, registry, length + 1);
    if (EFI_ERROR(status)) return status;
    for (UINTN i = 0; i <= length; i++)
        registry->bls_diagnostic_details[i] = registry->last_diagnostic[i];
    registry->bls_diagnostic_details_length = length;
    return EFI_SUCCESS;
}

static EFI_STATUS append_bls_duplicate_details(
    EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
    const char *filename, UINTN filename_length, const UINT8 *data,
    UINTN data_size, UINTN key_start, UINTN key_length) {
    static const char prefix[] = "BLS duplicate key ";
    static const char key_separator[] = " in ";
    static const char list_separator[] = "; ";
    UINTN detail_length, required_capacity, length;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || filename == 0 || data == 0 ||
        key_length == 0 ||
        key_start > data_size || key_length > data_size - key_start ||
        filename_length > BOOT_BLS_TYPE1_FILENAME_MAX ||
        key_length > sizeof("devicetree-overlay") - 1 ||
        sizeof(prefix) - 1 > UINTPTR_MAX - key_length ||
        sizeof(prefix) - 1 + key_length > UINTPTR_MAX - (sizeof(key_separator) - 1) ||
        sizeof(prefix) - 1 + key_length + sizeof(key_separator) - 1 >
            UINTPTR_MAX - filename_length)
        return EFI_BAD_BUFFER_SIZE;
    detail_length = sizeof(prefix) - 1 + key_length +
                    sizeof(key_separator) - 1 + filename_length;
    length = registry->bls_diagnostic_details_length;
    if (length > UINTPTR_MAX - (sizeof(list_separator) - 1) ||
        length + sizeof(list_separator) - 1 > UINTPTR_MAX - detail_length ||
        length + sizeof(list_separator) - 1 + detail_length == UINTPTR_MAX)
        return EFI_BAD_BUFFER_SIZE;
    required_capacity = length + sizeof(list_separator) - 1 + detail_length + 1;
    status = reserve_bls_diagnostic_details(system_table, registry,
                                             required_capacity);
    if (EFI_ERROR(status)) return status;
    char *output = registry->bls_diagnostic_details + length;
    for (UINTN i = 0; i < sizeof(list_separator) - 1; i++)
        output[i] = list_separator[i];
    UINTN position = sizeof(list_separator) - 1;
    for (UINTN i = 0; i < sizeof(prefix) - 1; i++)
        output[position++] = prefix[i];
    for (UINTN i = 0; i < key_length; i++)
        output[position++] = (char)data[key_start + i];
    for (UINTN i = 0; i < sizeof(key_separator) - 1; i++)
        output[position++] = key_separator[i];
    for (UINTN i = 0; i < filename_length; i++)
        output[position++] = filename[i];
    output[position] = '\0';
    registry->bls_diagnostic_details_length = length + position;
    return EFI_SUCCESS;
}

static EFI_STATUS prepend_bls_diagnostic_details(
    EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
    const char *message, UINTN message_length) {
    static const char separator[] = "; ";
    UINTN old_length, shift, required_capacity;
    EFI_STATUS status;
    if (registry->bls_diagnostic_details == 0 || message == 0)
        return EFI_COMPROMISED_DATA;
    old_length = registry->bls_diagnostic_details_length;
    if (message_length > UINTPTR_MAX - (sizeof(separator) - 1))
        return EFI_BAD_BUFFER_SIZE;
    shift = message_length + sizeof(separator) - 1;
    if (old_length > UINTPTR_MAX - shift || old_length + shift == UINTPTR_MAX)
        return EFI_BAD_BUFFER_SIZE;
    required_capacity = old_length + shift + 1;
    status = reserve_bls_diagnostic_details(system_table, registry,
                                             required_capacity);
    if (EFI_ERROR(status)) return status;
    for (UINTN i = old_length + 1; i != 0; i--)
        registry->bls_diagnostic_details[shift + i - 1] =
            registry->bls_diagnostic_details[i - 1];
    for (UINTN i = 0; i < message_length; i++)
        registry->bls_diagnostic_details[i] = message[i];
    for (UINTN i = 0; i < sizeof(separator) - 1; i++)
        registry->bls_diagnostic_details[message_length + i] = separator[i];
    registry->bls_diagnostic_details_length = old_length + shift;
    return EFI_SUCCESS;
}

static BOOLEAN prepend_registry_diagnostic(EFI_SYSTEM_TABLE *system_table,
                                           BootRegistry *registry,
                                           const char *message) {
    UINTN current_length = text_length(registry->last_diagnostic);
    UINTN message_length = text_length(message);
    UINTN shift;
    if (current_length == 0 || current_length > UINTPTR_MAX - 2)
        return 0;
    if (message_length > UINTPTR_MAX - 2) return 0;
    shift = message_length + 2;
    if (current_length > UINTPTR_MAX - shift ||
        current_length + shift >= sizeof(registry->last_diagnostic))
        return 0;
    EFI_STATUS details_status = EFI_SUCCESS;
    if ((registry->diagnostic_kinds & BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE) != 0 &&
        !registry->bls_diagnostic_details_incomplete) {
        details_status = prepend_bls_diagnostic_details(
            system_table, registry, message, message_length);
    }
    for (UINTN i = current_length + 1; i != 0; i--)
        registry->last_diagnostic[shift + i - 1] =
            registry->last_diagnostic[i - 1];
    for (UINTN i = 0; i < message_length; i++)
        registry->last_diagnostic[i] = message[i];
    registry->last_diagnostic[message_length] = ';';
    registry->last_diagnostic[message_length + 1] = ' ';
    if (EFI_ERROR(details_status))
        mark_bls_diagnostic_details_incomplete(registry, details_status);
    return 1;
}

static void note_warning(BootRegistry *registry, const char *message) {
    if (registry->last_diagnostic[0] == '\0')
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic), message);
}

static void block_registry_after_release_failure(BootRegistry *registry) {
    if (registry == 0) return;
    registry->resource_ownership_uncertain = 1;
    registry->auto_boot_blocked = 1;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
    note_warning(registry,
        "Firmware resource ownership is uncertain; automatic boot and further discovery are blocked");
}

static void mark_registry_unusable(BootRegistry *registry) {
    if (registry == 0) return;
    registry->count = 0;
    registry->default_index = 0;
    registry->default_available = 0;
    registry->automatic_boot = 0;
    registry->auto_boot_blocked = 1;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
}

static void block_auto_boot_for_incomplete_inventory(BootRegistry *registry) {
    if (registry == 0) return;
    registry->auto_boot_blocked = 1;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
}

static EFI_STATUS retain_pool_reference(BootRegistry *registry, void *allocation) {
    if (registry == 0 || allocation == 0) return EFI_INVALID_PARAMETER;
    if (registry->retained_pool_count > BOOT_RETAINED_POOL_LIMIT) {
        block_registry_after_release_failure(registry);
        return EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < registry->retained_pool_count; i++) {
        if (registry->retained_pool_allocations[i] == allocation) {
            block_registry_after_release_failure(registry);
            return EFI_SUCCESS;
        }
    }
    if (registry->retained_pool_count >= BOOT_RETAINED_POOL_LIMIT) {
        block_registry_after_release_failure(registry);
        return EFI_OUT_OF_RESOURCES;
    }
    registry->retained_pool_allocations[registry->retained_pool_count++] = allocation;
    block_registry_after_release_failure(registry);
    return EFI_SUCCESS;
}

static EFI_STATUS release_pool(EFI_SYSTEM_TABLE *system_table,
                               BootRegistry *registry, void *allocation,
                               BOOLEAN *ownership_transferred) {
    EFI_STATUS status;
    if (ownership_transferred == 0) return EFI_INVALID_PARAMETER;
    *ownership_transferred = allocation == 0;
    if (allocation == 0) return EFI_SUCCESS;
    if (registry == 0) return EFI_INVALID_PARAMETER;
    if (registry->resource_ownership_uncertain) {
        status = retain_pool_reference(registry, allocation);
        if (!EFI_ERROR(status)) *ownership_transferred = 1;
        registry_record_scan_cleanup_status(registry,
            EFI_ERROR(status) ? status : EFI_ACCESS_DENIED);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->FreePool == 0) {
        status = EFI_UNSUPPORTED;
    } else {
        status = system_table->BootServices->FreePool(allocation);
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS release_status = normalize_service_status(status);
        registry_record_scan_cleanup_status(registry, release_status);
        EFI_STATUS retain_status = retain_pool_reference(registry, allocation);
        if (EFI_ERROR(retain_status)) {
            block_registry_after_release_failure(registry);
            registry_record_scan_cleanup_status(registry, retain_status);
            return retain_status;
        }
        *ownership_transferred = 1;
        return release_status;
    }
    *ownership_transferred = 1;
    return EFI_SUCCESS;
}

EFI_STATUS release_transient_pool(EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry,
                                  void **allocation) {
    BOOLEAN transferred;
    EFI_STATUS status;
    if (registry == 0 || allocation == 0) return EFI_INVALID_PARAMETER;
    if (*allocation == 0) return EFI_SUCCESS;
    status = release_pool(system_table, registry, *allocation, &transferred);
    if (transferred) {
        *allocation = 0;
        return status;
    }
    if (registry->unreleased_temporary_allocation == 0) {
        registry->unreleased_temporary_allocation = *allocation;
        *allocation = 0;
    }
    block_registry_after_release_failure(registry);
    return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
}

EFI_STATUS registry_retain_file_handle(BootRegistry *registry,
                                       EFI_FILE_PROTOCOL *file) {
    if (registry == 0 || file == 0) return EFI_INVALID_PARAMETER;
    if (registry->retained_file_count > BOOT_RETAINED_FILE_LIMIT) {
        block_registry_after_release_failure(registry);
        return EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < registry->retained_file_count; i++) {
        if (registry->retained_file_handles[i] == file) {
            block_registry_after_release_failure(registry);
            return EFI_SUCCESS;
        }
    }
    if (registry->retained_file_count >= BOOT_RETAINED_FILE_LIMIT) {
        block_registry_after_release_failure(registry);
        return EFI_OUT_OF_RESOURCES;
    }
    registry->retained_file_handles[registry->retained_file_count++] = file;
    block_registry_after_release_failure(registry);
    return EFI_SUCCESS;
}

static EFI_STATUS close_file_handle(BootRegistry *registry,
                                    EFI_FILE_PROTOCOL **file) {
    EFI_STATUS status;
    if (file == 0) return EFI_INVALID_PARAMETER;
    if (*file == 0) return EFI_SUCCESS;
    if (registry == 0) return EFI_INVALID_PARAMETER;
    if (registry->resource_ownership_uncertain) {
        status = registry_retain_file_handle(registry, *file);
        if (!EFI_ERROR(status)) *file = 0;
        registry_record_scan_cleanup_status(registry,
            EFI_ERROR(status) ? status : EFI_ACCESS_DENIED);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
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
    status = normalize_service_status(status);
    registry_record_scan_cleanup_status(registry, status);
    return status;
}

static void reconnect_firmware_controllers(EFI_SYSTEM_TABLE *system_table,
                                           BootRegistry *registry) {
    EFI_HANDLE *handles = 0;
    UINTN count = 0;
    EFI_STATUS status;
    BOOLEAN complete = 1;
    if (registry == 0) return;
    registry->controller_reconnection_complete = 0;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->LocateHandleBuffer == 0 ||
        system_table->BootServices->ConnectController == 0) {
        note_warning(registry, "UEFI controller reconnection is unavailable; discovery uses currently exposed handles");
        return;
    }
    status = normalize_service_status(
        system_table->BootServices->LocateHandleBuffer(EFI_LOCATE_ALL_HANDLES,
                                                         0, 0, &count, &handles));
    if (status == EFI_NOT_FOUND && count == 0 && handles == 0) {
        if (registry != 0) registry->controller_reconnection_complete = 1;
        return;
    }
    if (status != EFI_SUCCESS || handles == 0) {
        BOOLEAN transferred;
        EFI_STATUS cleanup_status = release_pool(system_table, registry, handles,
                                                 &transferred);
        note_warning(registry, "UEFI controller handles could not be enumerated before storage discovery");
        if (EFI_ERROR(cleanup_status))
            note_warning(registry, "UEFI controller handle ownership is uncertain");
        return;
    }
    for (UINTN i = 0; i < count; i++) {
        status = normalize_service_status(
            system_table->BootServices->ConnectController(handles[i], 0, 0, 1));
        if (status != EFI_SUCCESS && status != EFI_UNSUPPORTED && status != EFI_NOT_FOUND &&
            status != EFI_ALREADY_STARTED)
            complete = 0;
    }
    BOOLEAN transferred;
    status = release_pool(system_table, registry, handles, &transferred);
    if (EFI_ERROR(status)) complete = 0;
    if (!complete)
        note_warning(registry, "UEFI controller reconnection or handle release was incomplete; assessment ownership cannot be assumed");
    registry->controller_reconnection_complete = complete;
}

static EFI_STATUS free_target(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                              BootTarget *target) {
    EFI_STATUS first_status, second_status, third_status, fourth_status;
    BOOLEAN transferred;
    if (target == 0) return EFI_INVALID_PARAMETER;
    first_status = release_pool(system_table, registry, target->device_path, &transferred);
    if (transferred) target->device_path = 0;
    second_status = release_pool(system_table, registry, target->load_options, &transferred);
    if (transferred) target->load_options = 0;
    third_status = release_pool(system_table, registry, target->resources, &transferred);
    if (transferred) {
        target->resources = 0;
        target->resource_count = 0;
        target->initrd_count = 0;
        target->extra_count = 0;
    }
    fourth_status = release_pool(system_table, registry, target->text_storage,
                                 &transferred);
    if (transferred) {
        target->text_storage = 0;
        target->text_storage_size = 0;
        target->id = target->external_id = target->external_base_id = 0;
        target->id_length = target->external_id_length =
            target->external_base_id_length = 0;
        target->boot_count_path = target->bls_filename = (BootText){0};
        target->title = (BootText){0};
        target->path = (BootText){0};
        target->sort_key = (BootText){0};
        target->version = (BootText){0};
    }
    if (EFI_ERROR(first_status)) return first_status;
    if (EFI_ERROR(second_status)) return second_status;
    if (EFI_ERROR(third_status)) return third_status;
    return fourth_status;
}

static BOOLEAN ambiguity_chunks_valid(BootRegistry *registry,
                                     AmbiguousIdentityChunk *head,
                                     AmbiguousIdentityChunk *tail) {
    AmbiguousIdentityChunk *last = 0;
    AmbiguousIdentityChunk *slow = head;
    AmbiguousIdentityChunk *fast = head;
    if ((head == 0) != (tail == 0)) goto invalid;
    while (fast != 0 && fast->next != 0) {
        slow = slow->next;
        fast = fast->next->next;
        if (slow == fast) goto invalid;
    }
    for (AmbiguousIdentityChunk *chunk = head; chunk != 0; chunk = chunk->next) {
        if (chunk->length > UINTPTR_MAX - sizeof(*chunk) - 1 ||
            chunk->value[chunk->length] != '\0')
            goto invalid;
        for (UINTN i = 0; i < chunk->length; i++)
            if (chunk->value[i] == '\0') goto invalid;
        last = chunk;
    }
    if (last != tail || (tail != 0 && tail->next != 0)) goto invalid;
    return 1;
invalid:
    if (registry != 0) {
        registry->sticky_ambiguity_overflow = 1;
        block_auto_boot_for_incomplete_inventory(registry);
        note_warning(registry,
            "Ambiguous identity history is inconsistent; automatic boot is blocked");
    }
    return 0;
}

static BOOLEAN ambiguity_contains(BootRegistry *registry,
                                  AmbiguousIdentityChunk *head,
                                  AmbiguousIdentityChunk *tail,
                                  const char *identity) {
    AmbiguousIdentityChunk *last = 0;
    AmbiguousIdentityChunk *slow = head;
    AmbiguousIdentityChunk *fast = head;
    BOOLEAN found = 0;
    if (identity == 0 || (head == 0) != (tail == 0))
        goto invalid;
    for (AmbiguousIdentityChunk *chunk = head; chunk != 0; chunk = chunk->next) {
        if (chunk->length > UINTPTR_MAX - sizeof(*chunk) - 1 ||
            chunk->value[chunk->length] != '\0')
            goto invalid;
        if (text_equal(chunk->value, identity)) found = 1;
        last = chunk;
        if (fast != 0 && fast->next != 0) {
            slow = slow->next;
            fast = fast->next->next;
            if (slow == fast) goto invalid;
        }
    }
    if (last != tail || (tail != 0 && tail->next != 0)) goto invalid;
    return found;
invalid:
    if (registry != 0) {
        registry->sticky_ambiguity_overflow = 1;
        block_auto_boot_for_incomplete_inventory(registry);
        note_warning(registry,
            "Ambiguous identity history is inconsistent; automatic boot is blocked");
    }
    return 1;
}

static BOOLEAN sticky_identity_ambiguous(BootRegistry *registry, const char *id) {
    if (registry == 0) return 1;
    return ambiguity_contains(registry, registry->sticky_ambiguous_ids,
        registry->sticky_ambiguous_ids_tail, id);
}

static BOOLEAN sticky_volume_identity_ambiguous(BootRegistry *registry,
                                                 const char *volume_id) {
    if (registry == 0) return 1;
    return ambiguity_contains(registry, registry->sticky_ambiguous_volume_ids,
        registry->sticky_ambiguous_volume_ids_tail, volume_id);
}

static AmbiguousIdentityChunk *new_ambiguity_chunk(EFI_SYSTEM_TABLE *system_table,
                                                   BootRegistry *registry,
                                                   const char *identity,
                                                   EFI_STATUS *result_status) {
    UINTN length = text_length(identity);
    if (identity == 0 || sizeof(AmbiguousIdentityChunk) > UINTPTR_MAX ||
        length > UINTPTR_MAX - sizeof(AmbiguousIdentityChunk) - 1) {
        *result_status = EFI_BAD_BUFFER_SIZE;
        return 0;
    }
    AmbiguousIdentityChunk *chunk = alloc_pool(system_table, registry,
        sizeof(*chunk) + length + 1, result_status);
    if (chunk == 0) return 0;
    chunk->next = 0;
    chunk->length = length;
    for (UINTN i = 0; i < length; i++) chunk->value[i] = identity[i];
    chunk->value[length] = '\0';
    return chunk;
}

static void remember_ambiguous_identity(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, const char *id) {
    EFI_STATUS status;
    if (sticky_identity_ambiguous(registry, id)) return;
    AmbiguousIdentityChunk *tail = registry->sticky_ambiguous_ids_tail;
    AmbiguousIdentityChunk *grown = new_ambiguity_chunk(system_table, registry,
                                                        id, &status);
    if (grown == 0) goto failed;
    if (tail != 0) tail->next = grown;
    else registry->sticky_ambiguous_ids = grown;
    registry->sticky_ambiguous_ids_tail = grown;
    return;
failed:
    registry->sticky_ambiguity_overflow = 1;
    block_auto_boot_for_incomplete_inventory(registry);
    note_warning(registry,
        "Ambiguous target identity could not be retained; automatic boot is blocked");
}

static void remember_ambiguous_volume_identity(EFI_SYSTEM_TABLE *system_table,
                                               BootRegistry *registry,
                                               const char *volume_id) {
    EFI_STATUS status;
    if (sticky_volume_identity_ambiguous(registry, volume_id)) return;
    AmbiguousIdentityChunk *tail = registry->sticky_ambiguous_volume_ids_tail;
    AmbiguousIdentityChunk *grown = new_ambiguity_chunk(system_table, registry,
                                                        volume_id, &status);
    if (grown == 0) goto failed;
    if (tail != 0) tail->next = grown;
    else registry->sticky_ambiguous_volume_ids = grown;
    registry->sticky_ambiguous_volume_ids_tail = grown;
    return;
failed:
    registry->sticky_ambiguity_overflow = 1;
    block_auto_boot_for_incomplete_inventory(registry);
    note_warning(registry,
        "Ambiguous partition identity could not be retained; automatic boot is blocked");
}

static BOOLEAN same_volume_path(const FilesystemVolume *left, const FilesystemVolume *right) {
    return left->device_path_size == right->device_path_size &&
           bytes_equal(left->device_path, right->device_path, left->device_path_size);
}

static void mark_ambiguous_volume_identities(EFI_SYSTEM_TABLE *system_table,
                                             BootRegistry *registry,
                                             FilesystemVolume *volumes,
                                             UINTN volume_count) {
    for (UINTN i = 0; i < volume_count; i++) {
        FilesystemVolume *volume = &volumes[i];
        if (sticky_volume_identity_ambiguous(registry, volume->volume_id))
            volume->identity_ambiguous = 1;
        for (UINTN j = i + 1; j < volume_count; j++) {
            FilesystemVolume *other = &volumes[j];
            if (text_equal(volume->volume_id, other->volume_id) &&
                !same_volume_path(volume, other)) {
                volume->identity_ambiguous = 1;
                other->identity_ambiguous = 1;
                remember_ambiguous_volume_identity(system_table, registry,
                                                    volume->volume_id);
            }
        }
    }

    for (UINTN i = 0; i < volume_count; i++) {
        FilesystemVolume *volume = &volumes[i];
        if (!volume->identity_ambiguous) continue;
        for (UINTN j = 0; j < registry->count; j++) {
            BootTarget *target = &registry->entries[j];
            if (!text_equal(target->volume_id, volume->volume_id)) continue;
            target->volume_identity_ambiguous = 1;
            target->identity_ambiguous = 1;
            remember_ambiguous_identity(system_table, registry, target->id);
        }
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Duplicate partition identity detected; matching defaults are disabled");
    }
}

static EFI_STATUS registry_destroy_targets(EFI_SYSTEM_TABLE *system_table,
                                           BootRegistry *registry) {
    EFI_STATUS status;
    BOOLEAN transferred;
    if (system_table == 0 || system_table->BootServices == 0 || registry == 0)
        return EFI_INVALID_PARAMETER;
    if (registry->resource_ownership_uncertain) {
        mark_registry_unusable(registry);
        return EFI_ACCESS_DENIED;
    }
    if (registry->unreleased_registry_allocation != 0) {
        registry->resource_ownership_uncertain = 1;
        block_registry_after_release_failure(registry);
        mark_registry_unusable(registry);
        return EFI_ACCESS_DENIED;
    }
    if (registry->count > registry->capacity ||
        registry->capacity > UINTPTR_MAX / sizeof(BootTarget) ||
        ((registry->capacity == 0) != (registry->entries == 0)) ||
        registry->boot_filesystem_count > UINTPTR_MAX / sizeof(BootFilesystem) ||
        ((registry->boot_filesystem_count == 0) !=
         (registry->boot_filesystems == 0))) {
        registry->resource_ownership_uncertain = 1;
        block_registry_after_release_failure(registry);
        mark_registry_unusable(registry);
        return EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < registry->count; i++) {
        status = free_target(system_table, registry, &registry->entries[i]);
        if (EFI_ERROR(status)) {
            mark_registry_unusable(registry);
            return status;
        }
    }
    status = release_pool(system_table, registry, registry->entries, &transferred);
    if (transferred) registry->entries = 0;
    if (EFI_ERROR(status)) {
        if (transferred) {
            registry->count = 0;
            registry->capacity = 0;
        }
        mark_registry_unusable(registry);
        return status;
    }
    registry->count = 0;
    registry->capacity = 0;
    status = release_pool(system_table, registry, registry->boot_filesystems, &transferred);
    if (transferred) registry->boot_filesystems = 0;
    if (EFI_ERROR(status)) {
        if (transferred) registry->boot_filesystem_count = 0;
        mark_registry_unusable(registry);
        return status;
    }
    registry->boot_filesystem_count = 0;
    registry->boot_filesystem_inventory_complete = 0;
    registry->controller_reconnection_complete = 0;
    registry->loader_device_part_uuid_matches_origin = 0;
    registry->default_index = 0;
    registry->default_available = 0;
    return EFI_SUCCESS;
}

static EFI_STATUS release_ambiguity_chunks(EFI_SYSTEM_TABLE *system_table,
                                           BootRegistry *registry,
                                           AmbiguousIdentityChunk **head,
                                           AmbiguousIdentityChunk **tail) {
    if (head == 0 || tail == 0 ||
        !ambiguity_chunks_valid(registry, *head, *tail))
        return EFI_COMPROMISED_DATA;
    while (*head != 0) {
        AmbiguousIdentityChunk *chunk = *head;
        AmbiguousIdentityChunk *next = chunk->next;
        BOOLEAN transferred;
        EFI_STATUS status = release_pool(system_table, registry, chunk, &transferred);
        if (!transferred) return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
        *head = next;
        if (next == 0) *tail = 0;
        if (EFI_ERROR(status)) return status;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS release_bls_diagnostic_batches(EFI_SYSTEM_TABLE *system_table,
                                                 BootRegistry *registry) {
    if (system_table == 0 || registry == 0) return EFI_INVALID_PARAMETER;
    while (registry->bls_diagnostic_batches != 0) {
        BootBlsDiagnosticBatch *batch = registry->bls_diagnostic_batches;
        BootBlsDiagnosticBatch *next = batch->next;
        BOOLEAN transferred;
        EFI_STATUS status;
        if (batch->filename_storage != 0) {
            status = release_pool(system_table, registry,
                                  batch->filename_storage, &transferred);
            if (transferred) batch->filename_storage = 0;
            if (EFI_ERROR(status)) return status;
            if (!transferred) return EFI_COMPROMISED_DATA;
        }
        status = release_pool(system_table, registry, batch, &transferred);
        if (transferred) registry->bls_diagnostic_batches = next;
        if (EFI_ERROR(status)) return status;
        if (!transferred) return EFI_COMPROMISED_DATA;
    }
    registry->bls_diagnostic_fallback_count = 0;
    return EFI_SUCCESS;
}

EFI_STATUS registry_destroy(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    EFI_STATUS status;
    if (system_table == 0 || system_table->BootServices == 0 || registry == 0)
        return EFI_INVALID_PARAMETER;
    status = registry_destroy_targets(system_table, registry);
    if (EFI_ERROR(status)) return status;
    status = release_transient_pool(system_table, registry,
        (void **)&registry->bls_diagnostic_details);
    if (registry->bls_diagnostic_details == 0) {
        registry->bls_diagnostic_details_length = 0;
        registry->bls_diagnostic_details_capacity = 0;
    }
    if (EFI_ERROR(status)) {
        mark_registry_unusable(registry);
        return status;
    }
    status = release_bls_diagnostic_batches(system_table, registry);
    if (EFI_ERROR(status)) {
        mark_registry_unusable(registry);
        return status;
    }
    status = release_ambiguity_chunks(system_table, registry,
        &registry->sticky_ambiguous_ids, &registry->sticky_ambiguous_ids_tail);
    if (EFI_ERROR(status)) {
        mark_registry_unusable(registry);
        return status;
    }
    status = release_ambiguity_chunks(system_table, registry,
        &registry->sticky_ambiguous_volume_ids,
        &registry->sticky_ambiguous_volume_ids_tail);
    if (EFI_ERROR(status)) {
        mark_registry_unusable(registry);
        return status;
    }
    status = release_transient_pool(system_table, registry,
                                    &registry->selector_storage);
    if (registry->selector_storage == 0) {
        registry->selector_storage_size = 0;
        registry->default_id = "";
        registry->loader_config_default = "";
        registry->loader_config_preferred = "";
        registry->loader_variable_default = "";
        registry->loader_variable_preferred = "";
        registry->loader_variable_oneshot = "";
        registry->loader_variable_sysfail = "";
        registry->loader_saved_entry = "";
    }
    if (EFI_ERROR(status)) {
        mark_registry_unusable(registry);
        return status;
    }
    return EFI_SUCCESS;
}

static BOOLEAN path_list_valid(const UINT8 *path, UINTN size) {
    UINTN offset = 0;
    BOOLEAN end_entire = 0;
    if (path == 0 || size < 4) return 0;
    while (offset <= size && size - offset >= 4) {
        UINT8 type = path[offset], subtype = path[offset + 1];
        UINT16 length = read_u16(path + offset + 2);
        if (length < 4 || length > size - offset) return 0;
        if (type == DP_TYPE_END) {
            if (length != 4 || (subtype != DP_SUBTYPE_END_INSTANCE && subtype != DP_SUBTYPE_END_ENTIRE)) return 0;
            offset += length;
            if (subtype == DP_SUBTYPE_END_ENTIRE) {
                end_entire = 1;
                break;
            }
        } else {
            offset += length;
        }
    }
    return end_entire && offset == size;
}

static void hex_append(char *out, UINTN capacity, const UINT8 *bytes, UINTN count) {
    static const char hex[] = "0123456789abcdef";
    UINTN pos = text_length(out);
    for (UINTN i = 0; i < count && pos + 2 < capacity; i++) {
        out[pos++] = hex[bytes[i] >> 4];
        out[pos++] = hex[bytes[i] & 0xF];
    }
    out[pos] = '\0';
}

static void append_char(char *out, UINTN capacity, char c) {
    UINTN length = text_length(out);
    if (length + 1 < capacity) {
        out[length] = c;
        out[length + 1] = '\0';
    }
}

static void make_volume_id(const UINT8 *device_path, UINTN device_path_size,
                           char *volume_id, UINTN capacity) {
    UINTN offset = 0;
    UINT64 hash = UINT64_C(14695981039346656037);
    volume_id[0] = '\0';
    if (device_path != 0 && path_list_valid(device_path, device_path_size)) {
        while (offset + 4 <= device_path_size) {
            UINT8 type = device_path[offset], subtype = device_path[offset + 1];
            UINT16 length = read_u16(device_path + offset + 2);
            if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_HARD_DRIVE && length == 42 &&
                device_path[offset + 41] == 2) {
                hex_append(volume_id, capacity, device_path + offset + 24, 16);
                return;
            }
            if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE) break;
            offset += length;
        }
        for (UINTN i = 0; i < device_path_size; i++) {
            hash ^= device_path[i];
            hash *= UINT64_C(1099511628211);
        }
    }
    append_char(volume_id, capacity, 'p');
    for (INTN shift = 60; shift >= 0; shift -= 4)
        append_char(volume_id, capacity, "0123456789abcdef"[(hash >> shift) & 0xF]);
}

static EFI_STATUS get_device_path(EFI_HANDLE image_handle,
                                  EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry, EFI_HANDLE handle,
                                  UINT8 **path, UINTN *path_size) {
    void *protocol = 0;
    UINTN offset = 0, base_address;
    EFI_STATUS status, close_status;
    UINT8 *allocation = 0;
    BOOLEAN protocol_open = 0;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0 || image_handle == 0 ||
        registry == 0 ||
        handle == 0 || path == 0 || path_size == 0)
        return EFI_INVALID_PARAMETER;
    *path = 0;
    *path_size = 0;
    status = system_table->BootServices->OpenProtocol(handle, &device_path_guid,
        &protocol, image_handle, 0, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    protocol_open = 1;
    if (protocol == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    base_address = (UINTN)protocol;
    for (;;) {
        const UINT8 *node;
        if (offset > UINTPTR_MAX - base_address ||
            base_address + offset > UINTPTR_MAX - 4) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        node = (const UINT8 *)(base_address + offset);
        UINT16 length = read_u16(node + 2);
        if (length < 4 || length > UINTPTR_MAX - offset ||
            length > UINTPTR_MAX - base_address - offset) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        offset += length;
        if (node[0] == DP_TYPE_END && node[1] == DP_SUBTYPE_END_ENTIRE) {
            if (length != 4) {
                status = EFI_COMPROMISED_DATA;
                goto done;
            }
            break;
        }
    }
    if (!path_list_valid((const UINT8 *)protocol, offset)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    allocation = alloc_pool(system_table, registry, offset, &status);
    if (EFI_ERROR(status)) goto done;
    for (UINTN i = 0; i < offset; i++) allocation[i] = ((const UINT8 *)protocol)[i];
    status = EFI_SUCCESS;
done:
    close_status = close_registry_protocol(system_table, registry, handle,
        &device_path_guid, image_handle, &protocol_open);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    if (status != EFI_SUCCESS) {
        BOOLEAN transferred = 0;
        (void)release_pool(system_table, registry, allocation, &transferred);
        return status;
    }
    *path = allocation;
    *path_size = offset;
    return EFI_SUCCESS;
}

static BOOLEAN guid_equal(const EFI_GUID *left, const EFI_GUID *right) {
    return left->Data1 == right->Data1 && left->Data2 == right->Data2 &&
           left->Data3 == right->Data3 && bytes_equal(left->Data4, right->Data4, 8);
}

static BOOLEAN hard_drive_node(const UINT8 *device_path, UINTN device_path_size,
                               UINTN *node_offset) {
    UINTN offset = 0, found_offset = 0;
    BOOLEAN found = 0;
    if (node_offset != 0) *node_offset = 0;
    if (!path_list_valid(device_path, device_path_size)) return 0;
    while (offset + 4 <= device_path_size) {
        UINT8 type = device_path[offset], subtype = device_path[offset + 1];
        UINT16 length = read_u16(device_path + offset + 2);
        /* A multi-instance path can describe more than one physical candidate.
         * Do not use one of its alternatives to establish disk ownership. */
        if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_INSTANCE) return 0;
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_HARD_DRIVE) {
            if (length != 42 || found) return 0;
            found = 1;
            found_offset = offset;
        }
        if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE) break;
        offset += length;
    }
    if (!found) return 0;
    const UINT8 *node = device_path + found_offset;
    UINT32 partition_number = read_u32(node + 4);
    UINT64 start = read_u64(node + 8), size = read_u64(node + 16);
    if (partition_number == 0 || size == 0 || start > UINT64_MAX - (size - 1))
        return 0;
    if ((node[40] == 1 && node[41] > 1) ||
        (node[40] == 2 && node[41] != 2) ||
        (node[40] != 1 && node[40] != 2))
        return 0;
    if (node[40] == 1 && node[41] == 0) {
        for (UINTN i = 24; i < 40; i++)
            if (node[i] != 0) return 0;
    }
    if (node_offset != 0) *node_offset = found_offset;
    return 1;
}

static BOOLEAN device_path_has_mbr_partition(const UINT8 *device_path,
                                             UINTN device_path_size) {
    UINTN offset = 0;
    if (!path_list_valid(device_path, device_path_size)) return 0;
    while (offset + 4 <= device_path_size) {
        UINT8 type = device_path[offset], subtype = device_path[offset + 1];
        UINT16 length = read_u16(device_path + offset + 2);
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_HARD_DRIVE &&
            length > 40 && device_path[offset + 40] == 1)
            return 1;
        if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE) break;
        offset += length;
    }
    return 0;
}

static EFI_STATUS locate_parent_block_io(EFI_SYSTEM_TABLE *system_table,
                                         BootRegistry *registry,
                                         const UINT8 *device_path,
                                         UINTN device_path_size,
                                         UINTN *hard_drive_offset,
                                         EFI_HANDLE *disk_handle) {
    UINT8 *parent_path = 0;
    UINTN hd_offset = 0, parent_path_size;
    EFI_STATUS status;
    if (hard_drive_offset != 0) *hard_drive_offset = 0;
    if (disk_handle != 0) *disk_handle = 0;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->LocateDevicePath == 0 ||
        disk_handle == 0 ||
        !hard_drive_node(device_path, device_path_size, &hd_offset))
        return EFI_INVALID_PARAMETER;
    if (hd_offset > UINT64_MAX - 4) return EFI_BAD_BUFFER_SIZE;
    parent_path_size = hd_offset + 4;
    parent_path = alloc_pool(system_table, registry, parent_path_size, &status);
    if (EFI_ERROR(status)) return status;
    for (UINTN i = 0; i < hd_offset; i++) parent_path[i] = device_path[i];
    parent_path[hd_offset] = DP_TYPE_END;
    parent_path[hd_offset + 1] = DP_SUBTYPE_END_ENTIRE;
    parent_path[hd_offset + 2] = 4;
    parent_path[hd_offset + 3] = 0;
    void *path_cursor = parent_path;
    status = normalize_service_status(
        system_table->BootServices->LocateDevicePath(&block_io_guid,
                                                       &path_cursor, disk_handle));
    if (status != EFI_SUCCESS || *disk_handle == 0) {
        if (status == EFI_SUCCESS) status = EFI_NOT_FOUND;
        goto done;
    }
    /* A parent handle is usable only if it accounts for the complete path
     * prefix. A partial match is not evidence that the partition belongs to it. */
    if (path_cursor != parent_path + hd_offset) {
        status = EFI_NOT_FOUND;
        goto done;
    }
    if (hard_drive_offset != 0) *hard_drive_offset = hd_offset;
    status = EFI_SUCCESS;
done: {
    BOOLEAN transferred;
    EFI_STATUS cleanup_status = release_pool(system_table, registry, parent_path,
                                             &transferred);
    if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
        status = cleanup_status;
    return status;
}
}

static BOOLEAN same_physical_disk_path(const UINT8 *left, UINTN left_size,
                                       const UINT8 *right, UINTN right_size) {
    UINTN left_node = 0, right_node = 0;
    if (!hard_drive_node(left, left_size, &left_node) ||
        !hard_drive_node(right, right_size, &right_node) ||
        left_node == 0 || left_node != right_node)
        return 0;
    return bytes_equal(left, right, left_node);
}

static BOOLEAN partition_info_matches_device_path(
    const EFI_PARTITION_INFO_PROTOCOL *partition,
    const UINT8 *device_path, UINTN device_path_size) {
    UINTN node_offset = 0;
    if (partition == 0 || !hard_drive_node(device_path, device_path_size, &node_offset))
        return 0;
    const UINT8 *node = device_path + node_offset;
    UINT64 start = read_u64(node + 8);
    UINT64 size = read_u64(node + 16);
    if (partition->Type != EFI_PARTITION_TYPE_GPT || node[40] != 2 || node[41] != 2)
        return 0;
    EFI_GUID unique = {0};
    for (UINTN i = 0; i < sizeof(unique); i++)
        ((UINT8 *)&unique)[i] = node[24 + i];
    return partition->Info.Gpt.StartingLBA == start &&
           partition->Info.Gpt.EndingLBA == start + size - 1 &&
           guid_equal(&partition->Info.Gpt.UniquePartitionGUID, &unique);
}

static UINT32 crc32_gpt_update(UINT32 crc, const UINT8 *data, UINTN size) {
    for (UINTN i = 0; i < size; i++) {
        crc ^= data[i];
        for (UINTN bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((crc & 1) != 0 ? UINT32_C(0xEDB88320) : 0);
    }
    return crc;
}

static UINT32 crc32_gpt(const UINT8 *data, UINTN size) {
    return ~crc32_gpt_update(UINT32_C(0xFFFFFFFF), data, size);
}

static EFI_STATUS read_gpt_partition_role(EFI_SYSTEM_TABLE *system_table,
                                          BootRegistry *registry,
                                          EFI_BLOCK_IO_PROTOCOL *block_io,
                                          EFI_BLOCK_IO_MEDIA *media,
                                          UINT32 expected_media_id,
                                          UINT64 header_lba,
                                          UINT64 expected_alternate_lba,
                                          UINT32 partition_number,
                                          const UINT8 *hard_drive_node,
                                          BOOLEAN *table_valid,
                                          BootVolumeRole *role) {
    UINT8 *header = 0, *entries = 0;
    void *header_allocation = 0, *entries_allocation = 0;
    EFI_STATUS status;
    *table_valid = 0;
    *role = BOOT_VOLUME_UNCLASSIFIED;
    if (media->MediaId != expected_media_id) return EFI_MEDIA_CHANGED;
    if (header_lba > media->LastBlock || expected_alternate_lba > media->LastBlock)
        return EFI_COMPROMISED_DATA;
    void *header_buffer = 0;
    status = alloc_block_io_buffer(system_table, registry, media->BlockSize, media->IoAlign,
                                   &header_allocation, &header_buffer);
    if (EFI_ERROR(status)) return status;
    header = header_buffer;
    status = normalize_service_status(
        block_io->ReadBlocks(block_io, expected_media_id, header_lba,
                             media->BlockSize, header));
    if (media->MediaId != expected_media_id) {
        status = EFI_MEDIA_CHANGED;
        goto done;
    }
    if (status != EFI_SUCCESS ||
        !bytes_equal(header, (const UINT8 *)"EFI PART", 8)) {
        if (status == EFI_SUCCESS) status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT32 revision = read_u32(header + 8);
    UINT32 header_size = read_u32(header + 12);
    UINT32 expected_header_crc = read_u32(header + 16);
    if (revision != UINT32_C(0x00010000) || header_size < 92 ||
        header_size > media->BlockSize || read_u32(header + 20) != 0 ||
        read_u64(header + 24) != header_lba ||
        read_u64(header + 32) != expected_alternate_lba) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    for (UINTN i = 92; i < media->BlockSize; i++) {
        if (header[i] != 0) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
    }
    UINT64 first_usable_lba = read_u64(header + 40);
    UINT64 last_usable_lba = read_u64(header + 48);
    if (header_lba == expected_alternate_lba || first_usable_lba < 2 ||
        first_usable_lba > last_usable_lba ||
        last_usable_lba >= media->LastBlock ||
        (header_lba >= first_usable_lba && header_lba <= last_usable_lba) ||
        (expected_alternate_lba >= first_usable_lba &&
         expected_alternate_lba <= last_usable_lba)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    header[16] = header[17] = header[18] = header[19] = 0;
    UINT32 actual_header_crc = crc32_gpt(header, header_size);
    header[16] = (UINT8)expected_header_crc;
    header[17] = (UINT8)(expected_header_crc >> 8);
    header[18] = (UINT8)(expected_header_crc >> 16);
    header[19] = (UINT8)(expected_header_crc >> 24);
    if (actual_header_crc != expected_header_crc) {
        status = EFI_CRC_ERROR;
        goto done;
    }
    UINT64 entries_lba = read_u64(header + 72);
    UINT32 entry_count = read_u32(header + 80);
    UINT32 entry_size = read_u32(header + 84);
    UINT32 expected_entries_crc = read_u32(header + 88);
    if (entry_size < 128 || (entry_size & (entry_size - 1)) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 entries_bytes = (UINT64)entry_count * entry_size;
    if (entries_bytes < UINT64_C(16384) ||
        entries_bytes > UINT64_MAX - (media->BlockSize - 1)) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    UINT64 rounded_bytes = ((entries_bytes + media->BlockSize - 1) /
                            media->BlockSize) * media->BlockSize;
    UINT64 block_count = rounded_bytes / media->BlockSize;
    if (entries_lba < 2 || entries_lba > media->LastBlock || block_count == 0 ||
        block_count - 1 > media->LastBlock - entries_lba) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 entries_last_lba = entries_lba + block_count - 1;
    if ((header_lba < expected_alternate_lba &&
         (entries_lba <= header_lba || entries_last_lba >= first_usable_lba)) ||
        (header_lba > expected_alternate_lba &&
         (entries_lba <= last_usable_lba || entries_last_lba >= header_lba))) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 chunk_block_limit = GPT_READ_CHUNK_BYTES / media->BlockSize;
    if (chunk_block_limit == 0) chunk_block_limit = 1;
    if (chunk_block_limit > UINTPTR_MAX / media->BlockSize)
        chunk_block_limit = UINTPTR_MAX / media->BlockSize;
    if (chunk_block_limit == 0) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    UINTN chunk_read_size = (UINTN)(chunk_block_limit * media->BlockSize);
    void *entries_buffer = 0;
    status = alloc_block_io_buffer(system_table, registry, chunk_read_size, media->IoAlign,
                                   &entries_allocation, &entries_buffer);
    if (EFI_ERROR(status)) goto done;
    entries = entries_buffer;
    UINT8 target_entry_prefix[128];
    UINTN target_entry_captured = 0;
    BOOLEAN target_partition_present =
        partition_number != 0 && partition_number <= entry_count;
    UINT64 target_entry_offset = 0, target_entry_end = 0;
    if (target_partition_present) {
        target_entry_offset = (UINT64)(partition_number - 1) * entry_size;
        if (target_entry_offset > entries_bytes ||
            sizeof(target_entry_prefix) > entries_bytes - target_entry_offset) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        target_entry_end = target_entry_offset + sizeof(target_entry_prefix);
    }
    UINT32 entries_crc = UINT32_C(0xFFFFFFFF);
    UINT64 blocks_read = 0, bytes_hashed = 0;
    while (blocks_read < block_count) {
        UINT64 remaining_blocks = block_count - blocks_read;
        UINTN blocks_this = (UINTN)(remaining_blocks < chunk_block_limit
            ? remaining_blocks : chunk_block_limit);
        UINTN read_size = blocks_this * (UINTN)media->BlockSize;
        UINT64 current_lba = entries_lba + blocks_read;
        if (media->MediaId != expected_media_id) {
            status = EFI_MEDIA_CHANGED;
            goto done;
        }
        status = normalize_service_status(block_io->ReadBlocks(
            block_io, expected_media_id, current_lba, read_size, entries));
        if (status != EFI_SUCCESS) goto done;
        if (media->MediaId != expected_media_id) {
            status = EFI_MEDIA_CHANGED;
            goto done;
        }
        UINT64 remaining_bytes = entries_bytes - bytes_hashed;
        UINTN hash_size = (UINTN)(remaining_bytes < read_size
            ? remaining_bytes : read_size);
        entries_crc = crc32_gpt_update(entries_crc, entries, hash_size);
        if (entry_size > sizeof(target_entry_prefix)) {
            UINT64 chunk_end = bytes_hashed + hash_size;
            UINT64 reserved_offset = bytes_hashed;
            while (reserved_offset < chunk_end) {
                UINTN entry_offset = (UINTN)(reserved_offset % entry_size);
                if (entry_offset < sizeof(target_entry_prefix)) {
                    UINT64 skip = sizeof(target_entry_prefix) - entry_offset;
                    if (skip >= chunk_end - reserved_offset) break;
                    reserved_offset += skip;
                    continue;
                }
                UINT64 reserved_size = entry_size - entry_offset;
                if (reserved_size > chunk_end - reserved_offset)
                    reserved_size = chunk_end - reserved_offset;
                UINTN source_offset = (UINTN)(reserved_offset - bytes_hashed);
                for (UINTN i = 0; i < reserved_size; i++) {
                    if (entries[source_offset + i] != 0) {
                        status = EFI_COMPROMISED_DATA;
                        goto done;
                    }
                }
                reserved_offset += reserved_size;
            }
        }
        if (target_partition_present) {
            UINT64 chunk_end = bytes_hashed + hash_size;
            if (target_entry_offset < chunk_end && target_entry_end > bytes_hashed) {
                UINT64 copy_start = target_entry_offset > bytes_hashed
                    ? target_entry_offset : bytes_hashed;
                UINT64 copy_end = target_entry_end < chunk_end
                    ? target_entry_end : chunk_end;
                UINTN source_offset = (UINTN)(copy_start - bytes_hashed);
                UINTN destination_offset = (UINTN)(copy_start - target_entry_offset);
                UINTN copy_size = (UINTN)(copy_end - copy_start);
                for (UINTN i = 0; i < copy_size; i++)
                    target_entry_prefix[destination_offset + i] =
                        entries[source_offset + i];
                target_entry_captured += copy_size;
            }
        }
        bytes_hashed += hash_size;
        blocks_read += blocks_this;
    }
    if (bytes_hashed != entries_bytes) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (~entries_crc != expected_entries_crc) {
        status = EFI_CRC_ERROR;
        goto done;
    }
    *table_valid = 1;
    if (!target_partition_present) {
        status = EFI_NOT_FOUND;
        goto done;
    }
    if (target_entry_captured != sizeof(target_entry_prefix)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (!bytes_equal(target_entry_prefix + 16, hard_drive_node + 24, 16)) {
        status = EFI_NOT_FOUND;
        goto done;
    }
    BOOLEAN type_guid_nonzero = 0, unique_guid_nonzero = 0;
    BOOLEAN name_terminated = 0;
    for (UINTN i = 0; i < 16; i++) {
        if (target_entry_prefix[i] != 0) type_guid_nonzero = 1;
        if (target_entry_prefix[16 + i] != 0) unique_guid_nonzero = 1;
    }
    for (UINTN i = 56; i < sizeof(target_entry_prefix); i += sizeof(UINT16)) {
        if (read_u16(target_entry_prefix + i) == 0) {
            name_terminated = 1;
            break;
        }
    }
    if (!type_guid_nonzero || !unique_guid_nonzero || !name_terminated ||
        (read_u64(target_entry_prefix + 48) & UINT64_C(0x0000FFFFFFFFFFF8)) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 partition_start_lba = read_u64(target_entry_prefix + 32);
    UINT64 partition_end_lba = read_u64(target_entry_prefix + 40);
    UINT64 device_path_start_lba = read_u64(hard_drive_node + 8);
    UINT64 device_path_size_lba = read_u64(hard_drive_node + 16);
    if (partition_start_lba < first_usable_lba ||
        partition_start_lba > partition_end_lba ||
        partition_end_lba > last_usable_lba ||
        partition_end_lba - partition_start_lba == UINT64_MAX ||
        device_path_start_lba != partition_start_lba ||
        device_path_size_lba != partition_end_lba - partition_start_lba + 1) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    EFI_GUID type_guid;
    for (UINTN i = 0; i < sizeof(type_guid); i++)
        ((UINT8 *)&type_guid)[i] = target_entry_prefix[i];
    if (guid_equal(&type_guid, &esp_partition_guid)) *role = BOOT_VOLUME_ESP;
    else if (guid_equal(&type_guid, &xbootldr_partition_guid)) *role = BOOT_VOLUME_XBOOTLDR;
    else *role = BOOT_VOLUME_OTHER;
    status = EFI_SUCCESS;
done: {
    BOOLEAN transferred;
    EFI_STATUS cleanup_status = release_pool(system_table, registry, entries_allocation,
                                             &transferred);
    if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
        status = cleanup_status;
    cleanup_status = release_pool(system_table, registry, header_allocation, &transferred);
    if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
        status = cleanup_status;
    return status;
}
}

static BootVolumeRole classify_gpt_from_disk(EFI_HANDLE image_handle,
                                             EFI_SYSTEM_TABLE *system_table,
                                             BootRegistry *registry,
                                             const UINT8 *device_path,
                                             UINTN device_path_size,
                                             BOOLEAN *identity_validated,
                                             BOOLEAN *parent_path_resolved,
                                             BOOLEAN *table_valid,
                                             BOOLEAN *unsupported_partition) {
    UINTN hard_drive_offset = 0;
    UINT32 partition_number;
    EFI_HANDLE disk_handle = 0;
    EFI_BLOCK_IO_PROTOCOL *block_io = 0;
    void *block_io_interface = 0;
    EFI_BLOCK_IO_MEDIA *media;
    BootVolumeRole result = BOOT_VOLUME_UNCLASSIFIED;
    EFI_STATUS status, close_status;
    BOOLEAN block_io_open = 0;
    if (identity_validated != 0) *identity_validated = 0;
    if (parent_path_resolved != 0) *parent_path_resolved = 0;
    if (table_valid != 0) *table_valid = 0;
    if (unsupported_partition != 0) *unsupported_partition = 0;
    if (!hard_drive_node(device_path, device_path_size, &hard_drive_offset)) {
        if (device_path_has_mbr_partition(device_path, device_path_size)) {
            if (unsupported_partition != 0) *unsupported_partition = 1;
            if (registry != 0)
                note_skipped(registry, "MBR-backed volume is unsupported; GPT is required");
        }
        return result;
    }
    const UINT8 *node = device_path + hard_drive_offset;
    if (node[40] == 1) {
        if (unsupported_partition != 0) *unsupported_partition = 1;
        if (registry != 0)
            note_skipped(registry, "MBR-backed volume is unsupported; GPT is required");
        return result;
    }
    if (node[40] != 2 || node[41] != 2) return result;
    partition_number = read_u32(node + 4);
    if (image_handle == 0 || system_table == 0 ||
        system_table->BootServices == 0 ||
        system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return result;
    status = locate_parent_block_io(system_table, registry, device_path,
                                    device_path_size, 0, &disk_handle);
    if (EFI_ERROR(status)) return result;
    if (parent_path_resolved != 0) *parent_path_resolved = 1;
    status = system_table->BootServices->OpenProtocol(disk_handle, &block_io_guid,
        &block_io_interface, image_handle, 0, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return result;
    block_io_open = 1;
    if (block_io_interface == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    block_io = block_io_interface;
    if (block_io->Media == 0 || block_io->ReadBlocks == 0) goto done;
    media = block_io->Media;
    if (media->LogicalPartition || !media->MediaPresent || media->BlockSize < 512 ||
        media->LastBlock < 1) goto done;
    UINT32 media_id = media->MediaId;
    BOOLEAN primary_table_valid = 0;
    status = read_gpt_partition_role(system_table, registry, block_io, media,
        media_id, 1,
        media->LastBlock, partition_number, node, &primary_table_valid, &result);
    if (registry != 0 && registry->resource_ownership_uncertain)
        { result = BOOT_VOLUME_UNCLASSIFIED; goto done; }
    if (primary_table_valid && table_valid != 0) *table_valid = 1;
    if (!EFI_ERROR(status)) {
        if (identity_validated != 0) *identity_validated = 1;
        goto done;
    }
    /* A valid primary table that contradicts the path is authoritative. Never
     * use a stale backup copy to override that conflict. */
    if (primary_table_valid || media->MediaId != media_id) {
        result = BOOT_VOLUME_UNCLASSIFIED;
        goto done;
    }
    BOOLEAN backup_table_valid = 0;
    status = read_gpt_partition_role(system_table, registry, block_io, media,
        media_id, media->LastBlock, 1, partition_number, node,
        &backup_table_valid, &result);
    if (registry != 0 && registry->resource_ownership_uncertain)
        { result = BOOT_VOLUME_UNCLASSIFIED; goto done; }
    if (backup_table_valid && table_valid != 0) *table_valid = 1;
    if (EFI_ERROR(status)) result = BOOT_VOLUME_UNCLASSIFIED;
    else if (identity_validated != 0) *identity_validated = 1;
done:
    close_status = close_registry_protocol(system_table, registry, disk_handle,
        &block_io_guid, image_handle, &block_io_open);
    if (close_status != EFI_SUCCESS) {
        if (identity_validated != 0) *identity_validated = 0;
        if (table_valid != 0) *table_valid = 0;
        result = BOOT_VOLUME_UNCLASSIFIED;
    }
    return result;
}

static EFI_STATUS get_partition_info(EFI_HANDLE image_handle,
                                     EFI_SYSTEM_TABLE *system_table,
                                     BootRegistry *registry, EFI_HANDLE handle,
                                     EFI_PARTITION_INFO_PROTOCOL *partition) {
    void *partition_interface = 0;
    EFI_STATUS status, close_status;
    BOOLEAN protocol_open = 0;
    if (partition == 0) return EFI_INVALID_PARAMETER;
    *partition = (EFI_PARTITION_INFO_PROTOCOL){0};
    if (image_handle == 0 || system_table == 0 ||
        system_table->BootServices == 0 || handle == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->OpenProtocol(handle,
        &partition_info_guid, &partition_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    protocol_open = 1;
    if (partition_interface == 0) {
        status = EFI_COMPROMISED_DATA;
    } else {
        *partition = *(EFI_PARTITION_INFO_PROTOCOL *)partition_interface;
        status = EFI_SUCCESS;
    }
    close_status = close_registry_protocol(system_table, registry, handle,
        &partition_info_guid, image_handle, &protocol_open);
    return status != EFI_SUCCESS ? status : close_status;
}

static BootVolumeRole classify_volume(EFI_HANDLE image_handle,
                                     EFI_SYSTEM_TABLE *system_table, EFI_HANDLE handle,
                                     const UINT8 *device_path, UINTN device_path_size,
                                     BootRegistry *registry,
                                     BOOLEAN *identity_validated,
                                     BOOLEAN *unsupported_partition) {
    EFI_PARTITION_INFO_PROTOCOL partition_info = {0};
    EFI_PARTITION_INFO_PROTOCOL *partition = &partition_info;
    BOOLEAN partition_available = 0;
    if (identity_validated != 0) *identity_validated = 0;
    if (unsupported_partition != 0) *unsupported_partition = 0;
    EFI_STATUS status = get_partition_info(image_handle, system_table, registry,
                                           handle, &partition_info);
    partition_available = status == EFI_SUCCESS;
    if (registry != 0 && registry->resource_ownership_uncertain)
        return BOOT_VOLUME_UNCLASSIFIED;
    if (!partition_available) {
        EFI_HANDLE block_handle = 0;
        void *path_cursor = (void *)device_path;
        if (device_path != 0 && device_path_size >= 4) {
            status = system_table->BootServices->LocateDevicePath == 0
                ? EFI_UNSUPPORTED
                : normalize_service_status(system_table->BootServices->LocateDevicePath(
                      &block_io_guid, &path_cursor, &block_handle));
            if (status == EFI_SUCCESS && block_handle != 0) {
                status = get_partition_info(image_handle, system_table, registry,
                                            block_handle, &partition_info);
                partition_available = status == EFI_SUCCESS;
                if (registry != 0 && registry->resource_ownership_uncertain)
                    return BOOT_VOLUME_UNCLASSIFIED;
            }
        }
    }
    if (partition_available && partition->Type == EFI_PARTITION_TYPE_MBR) {
        if (unsupported_partition != 0) *unsupported_partition = 1;
        if (registry != 0)
            note_skipped(registry, "Firmware reports an MBR-backed volume; GPT is required");
        return BOOT_VOLUME_UNCLASSIFIED;
    }
    if (!partition_available || partition->Revision < EFI_PARTITION_INFO_REVISION) {
        BootVolumeRole role = classify_gpt_from_disk(image_handle, system_table,
            registry, device_path,
            device_path_size, identity_validated, 0, 0, unsupported_partition);
        if (registry != 0 && registry->resource_ownership_uncertain)
            return BOOT_VOLUME_UNCLASSIFIED;
        if (registry != 0 &&
            (unsupported_partition == 0 || !*unsupported_partition))
            registry->raw_gpt_volume_count++;
        return role;
    }
    if (!partition_info_matches_device_path(partition, device_path, device_path_size)) {
        BootVolumeRole role = classify_gpt_from_disk(image_handle, system_table,
            registry, device_path,
            device_path_size, identity_validated, 0, 0, unsupported_partition);
        if (registry != 0 && registry->resource_ownership_uncertain)
            return BOOT_VOLUME_UNCLASSIFIED;
        if (unsupported_partition != 0 && *unsupported_partition) return role;
        if (registry != 0) {
            registry->raw_gpt_volume_count++;
            note_skipped(registry,
                "Partition Information conflicts with the firmware device path; validated GPT fallback used");
        }
        return role;
    }
    if (partition->Type == EFI_PARTITION_TYPE_GPT) {
        BootVolumeRole partition_role;
        BOOLEAN raw_identity = 0, parent_resolved = 0, raw_table_valid = 0;
        if (guid_equal(&partition->Info.Gpt.PartitionTypeGUID, &xbootldr_partition_guid))
            partition_role = BOOT_VOLUME_XBOOTLDR;
        else if (partition->System != 0 ||
                 guid_equal(&partition->Info.Gpt.PartitionTypeGUID, &esp_partition_guid))
            partition_role = BOOT_VOLUME_ESP;
        else
            partition_role = BOOT_VOLUME_OTHER;
        BootVolumeRole raw_role = classify_gpt_from_disk(image_handle, system_table,
            registry, device_path,
            device_path_size, &raw_identity, &parent_resolved, &raw_table_valid,
            unsupported_partition);
        if (registry != 0 && registry->resource_ownership_uncertain)
            return BOOT_VOLUME_UNCLASSIFIED;
        if (raw_table_valid && (!raw_identity || raw_role != partition_role)) {
            if (registry != 0)
                note_skipped(registry,
                    "Partition Information conflicts with a valid primary or backup GPT; volume identity rejected");
            return BOOT_VOLUME_UNCLASSIFIED;
        }
        if (identity_validated != 0)
            *identity_validated = raw_identity && raw_role == partition_role;
        if (registry != 0) registry->partition_info_volume_count++;
        return partition_role;
    }
    if (partition->Type == EFI_PARTITION_TYPE_OTHER) {
        if (registry != 0) registry->partition_info_volume_count++;
        return BOOT_VOLUME_UNCLASSIFIED;
    }
    BootVolumeRole role = classify_gpt_from_disk(image_handle, system_table,
        registry, device_path,
        device_path_size, identity_validated, 0, 0, unsupported_partition);
    if (registry != 0 && registry->resource_ownership_uncertain)
        return BOOT_VOLUME_UNCLASSIFIED;
    if (registry != 0 &&
        (unsupported_partition == 0 || !*unsupported_partition))
        registry->raw_gpt_volume_count++;
    return role;
}

static UINTN disk_path_prefix_size(const UINT8 *device_path, UINTN device_path_size) {
    UINTN offset = 0;
    while (offset + 4 <= device_path_size) {
        UINT8 type = device_path[offset], subtype = device_path[offset + 1];
        UINT16 length = read_u16(device_path + offset + 2);
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_HARD_DRIVE) return offset;
        if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE) return offset;
        if (length < 4 || length > device_path_size - offset) return 0;
        offset += length;
    }
    return 0;
}

static void make_disk_id(const UINT8 *device_path, UINTN prefix_size,
                         char *disk_id, UINTN capacity) {
    UINT64 hash = UINT64_C(14695981039346656037);
    disk_id[0] = '\0';
    for (UINTN i = 0; i < prefix_size; i++) {
        hash ^= device_path[i];
        hash *= UINT64_C(1099511628211);
    }
    for (INTN shift = 60; shift >= 0; shift -= 4)
        append_char(disk_id, capacity, "0123456789abcdef"[(hash >> shift) & 0xF]);
}

static INTN manager_volume_index(const FilesystemVolume *volumes, UINTN volume_count,
                                EFI_HANDLE manager_handle,
                                const UINT8 *manager_path, UINTN manager_path_size) {
    UINTN match_count = 0;
    INTN match = -1;
    if (manager_handle != 0) {
        for (UINTN i = 0; i < volume_count; i++) {
            if (volumes[i].handle != manager_handle) continue;
            match = (INTN)i;
            match_count++;
        }
    }
    if (match_count == 1) return match;
    if (match_count > 1) return -1;

    match_count = 0;
    match = -1;
    if (!path_list_valid(manager_path, manager_path_size)) return -1;
    for (UINTN i = 0; i < volume_count; i++) {
        if (volumes[i].device_path_size != manager_path_size ||
            !bytes_equal(volumes[i].device_path, manager_path, manager_path_size))
            continue;
        match = (INTN)i;
        match_count++;
    }
    return match_count == 1 ? match : -1;
}

static void assign_volume_precedence(FilesystemVolume *volumes, UINTN volume_count,
                                     INTN manager_index) {
    if (volumes == 0) return;
    for (UINTN i = 0; i < volume_count; i++) {
        volumes[i].order = i + 2;
        volumes[i].assessment_origin_associated = 0;
    }
    if (manager_index < 0 || (UINTN)manager_index >= volume_count) return;

    FilesystemVolume *manager = &volumes[(UINTN)manager_index];
    manager->order = 0;
    manager->assessment_origin_associated =
        manager->identity_validated && !manager->identity_ambiguous &&
        (manager->role == BOOT_VOLUME_ESP || manager->role == BOOT_VOLUME_XBOOTLDR);

    if (manager->role != BOOT_VOLUME_ESP) return;
    UINTN xbootldr_count = 0;
    INTN xbootldr_index = -1;
    for (UINTN i = 0; i < volume_count; i++) {
        if (volumes[i].role != BOOT_VOLUME_XBOOTLDR ||
            !same_physical_disk_path(manager->device_path, manager->device_path_size,
                                     volumes[i].device_path, volumes[i].device_path_size))
            continue;
        xbootldr_count++;
        xbootldr_index = (INTN)i;
    }
    /* Standard ESP/XBOOTLDR ownership is unambiguous only with one XBOOTLDR
       on the manager's firmware-reported disk. Keep all candidates visible,
       but do not guess which one owns assessment paths when there are several. */
    if (xbootldr_count == 1) {
        FilesystemVolume *xbootldr = &volumes[(UINTN)xbootldr_index];
        xbootldr->order = 1;
        xbootldr->assessment_origin_associated =
            manager->identity_validated && xbootldr->identity_validated &&
            !manager->identity_ambiguous && !xbootldr->identity_ambiguous;
    }
}

static int compare_volume(const FilesystemVolume *left, const FilesystemVolume *right) {
    int order;
    if (boot_volume_role_rank(left->role) != boot_volume_role_rank(right->role))
        return boot_volume_role_rank(left->role) < boot_volume_role_rank(right->role) ? -1 : 1;
    order = compare_bytes(left->device_path, left->disk_path_size,
                          right->device_path, right->disk_path_size);
    if (order != 0) return order;
    order = compare_text(left->volume_id, right->volume_id);
    if (order != 0) return order;
    order = compare_bytes(left->device_path, left->device_path_size,
                          right->device_path, right->device_path_size);
    if (order != 0) return order;
    return left->order < right->order ? -1 : left->order > right->order ? 1 : 0;
}

static void sift_volume_heap(FilesystemVolume *volumes, UINTN root, UINTN count) {
    while (root < count / 2) {
        UINTN child = root * 2 + 1;
        if (child + 1 < count && compare_volume(&volumes[child], &volumes[child + 1]) < 0)
            child++;
        if (compare_volume(&volumes[root], &volumes[child]) >= 0) return;
        FilesystemVolume item = volumes[root];
        volumes[root] = volumes[child];
        volumes[child] = item;
        root = child;
    }
}

static void sort_volume_array(FilesystemVolume *volumes, UINTN count) {
    for (UINTN start = count / 2; start > 0; start--)
        sift_volume_heap(volumes, start - 1, count);
    for (UINTN end = count; end > 1; end--) {
        FilesystemVolume item = volumes[0];
        volumes[0] = volumes[end - 1];
        volumes[end - 1] = item;
        sift_volume_heap(volumes, 0, end - 1);
    }
}

static EFI_STATUS populate_target_volume(EFI_HANDLE image_handle,
                                        EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, EFI_HANDLE handle,
                                        BootTarget *target) {
    EFI_STATUS status, cleanup_status;
    BOOLEAN transferred;
    BOOLEAN unsupported_partition = 0;
    UINT8 *device_path = 0;
    UINTN device_path_size = 0;
    status = get_device_path(image_handle, system_table, registry, handle,
                             &device_path, &device_path_size);
    if (EFI_ERROR(status)) return status;
    target->volume_role = classify_volume(image_handle, system_table, handle,
                                          device_path,
                                          device_path_size, registry, 0,
                                          &unsupported_partition);
    if (registry->resource_ownership_uncertain) {
        status = EFI_ACCESS_DENIED;
        goto cleanup;
    }
    if (unsupported_partition) {
        status = EFI_UNSUPPORTED;
    } else {
        make_volume_id(device_path, device_path_size, target->volume_id,
                       sizeof(target->volume_id));
        UINTN prefix_size = disk_path_prefix_size(device_path, device_path_size);
        make_disk_id(device_path, prefix_size, target->disk_id, sizeof(target->disk_id));
        status = EFI_SUCCESS;
    }
cleanup:
    cleanup_status = release_pool(system_table, registry, device_path, &transferred);
    return status != EFI_SUCCESS ? status : cleanup_status;
}

static EFI_STATUS is_self_path(EFI_HANDLE current_image, EFI_HANDLE target_handle,
                               const char *target_path, EFI_SYSTEM_TABLE *system_table,
                               BootRegistry *registry, BOOLEAN *is_self) {
    EFI_LOADED_IMAGE_PROTOCOL *loaded = 0;
    void *loaded_interface = 0;
    void *target_wide_allocation = 0;
    const CHAR16 *target_wide;
    UINTN target_length = 0, target_units = 0, i = 0, matched_units = 0;
    const UINT8 *bytes;
    UINTN base_address;
    BOOLEAN instance_matches = 0;
    BOOLEAN loaded_open = 0;
    EFI_STATUS status;
    if (current_image == 0 || target_handle == 0 || target_path == 0 ||
        system_table == 0 || system_table->BootServices == 0 || registry == 0 ||
        is_self == 0)
        return EFI_INVALID_PARAMETER;
    *is_self = 0;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0) {
        status = EFI_UNSUPPORTED;
        goto unverified;
    }
    status = system_table->BootServices->OpenProtocol(current_image,
        &loaded_image_guid, &loaded_interface, current_image, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status == EFI_SUCCESS) loaded_open = 1;
    else status = normalize_service_status(status);
    if (status != EFI_SUCCESS) goto unverified;
    loaded = loaded_interface;
    if (loaded == 0 || loaded->DeviceHandle == 0) {
        status = EFI_COMPROMISED_DATA;
        goto unverified;
    }
    if (loaded->DeviceHandle != target_handle) {
        status = EFI_SUCCESS;
        goto cleanup;
    }
    if (loaded->FilePath == 0) {
        status = EFI_NOT_FOUND;
        goto unverified;
    }
    target_length = text_length(target_path);
    if (target_length == 0 || EFI_ERROR(boot_validate_efi_path(
            target_path, target_length, 1))) {
        status = EFI_INVALID_PARAMETER;
        goto unverified;
    }
    status = allocate_utf16(system_table, registry, target_path,
                            &target_wide_allocation);
    if (EFI_ERROR(status)) goto unverified;
    target_wide = target_wide_allocation;
    while (target_units <= target_length && target_wide[target_units] != 0)
        target_units++;
    if (target_units > target_length) {
        status = EFI_COMPROMISED_DATA;
        goto unverified;
    }
    bytes = (const UINT8 *)loaded->FilePath;
    base_address = (UINTN)bytes;
    for (;;) {
        const UINT8 *node;
        if (i > UINTPTR_MAX - base_address ||
            base_address + i > UINTPTR_MAX - 4) {
            status = EFI_COMPROMISED_DATA;
            goto unverified;
        }
        node = (const UINT8 *)(base_address + i);
        UINT16 node_size = read_u16(node + 2);
        if (node_size < 4 || node_size > UINTPTR_MAX - i ||
            node_size > UINTPTR_MAX - base_address - i) {
            status = EFI_COMPROMISED_DATA;
            goto unverified;
        }
        if (node[0] == DP_TYPE_MEDIA && node[1] == DP_SUBTYPE_FILE_PATH) {
            if (((node_size - 4) & 1) != 0) {
                status = EFI_COMPROMISED_DATA;
                goto unverified;
            }
            UINTN node_units = (node_size - 4) / sizeof(CHAR16);
            if (node_units == 0 || read_u16(node + node_size - 2) != 0) {
                status = EFI_COMPROMISED_DATA;
                goto unverified;
            }
            for (UINTN unit = 0; unit + 1 < node_units; unit++) {
                UINT16 current = read_u16(node + 4 + unit * sizeof(CHAR16));
                if (current == 0) {
                    status = EFI_COMPROMISED_DATA;
                    goto unverified;
                }
                if (matched_units >= target_units) {
                    instance_matches = 0;
                    matched_units = UINTPTR_MAX;
                    break;
                }
                UINT16 expected = (UINT16)target_wide[matched_units];
                if (current == '/') current = '\\';
                if (expected == '/') expected = '\\';
                if (current >= 'A' && current <= 'Z')
                    current = (UINT16)(current - 'A' + 'a');
                if (expected >= 'A' && expected <= 'Z')
                    expected = (UINT16)(expected - 'A' + 'a');
                if (current != expected) {
                    instance_matches = 0;
                    matched_units = UINTPTR_MAX;
                    break;
                }
                matched_units++;
            }
        }
        if (node[0] == DP_TYPE_END && node[1] == DP_SUBTYPE_END_INSTANCE) {
            if (node_size != 4) {
                status = EFI_COMPROMISED_DATA;
                goto unverified;
            }
            instance_matches = matched_units == target_units;
            if (instance_matches) break;
            matched_units = 0;
        } else if (node[0] == DP_TYPE_END && node[1] == DP_SUBTYPE_END_ENTIRE) {
            if (node_size != 4) {
                status = EFI_COMPROMISED_DATA;
                goto unverified;
            }
            instance_matches = matched_units == target_units;
            break;
        }
        i += node_size;
    }
    *is_self = instance_matches;
    status = EFI_SUCCESS;
    goto cleanup;
unverified:
    block_auto_boot_for_incomplete_inventory(registry);
    note_skipped(registry, "Running-manager path could not be verified against a discovered target");
cleanup:
    {
        EFI_STATUS protocol_close_status = close_registry_protocol(
            system_table, registry, current_image, &loaded_image_guid,
            current_image, &loaded_open);
        if (status == EFI_SUCCESS && protocol_close_status != EFI_SUCCESS)
            status = protocol_close_status;
        EFI_STATUS cleanup_status = release_transient_pool(
            system_table, registry, &target_wide_allocation);
        if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
            status = cleanup_status;
    }
    return status;
}

static BOOLEAN bls_filename_size_from_unicode(const UINT8 *source,
                                              UINTN source_size,
                                              BOOLEAN type2,
                                              UINTN *filename_size) {
    if (source == 0 || filename_size == 0 || source_size < 2 ||
        (source_size & 1) != 0) return 0;
    UINTN units = source_size / sizeof(CHAR16);
    if (units < 2 || read_u16(source + (units - 1) * sizeof(CHAR16)) != 0)
        return 0;
    UINTN length = units - 1;
    if (length == 0 || (!type2 && length > BOOT_BLS_TYPE1_FILENAME_MAX))
        return 0;
    for (UINTN i = 0; i < length; i++) {
        UINT16 unit = read_u16(source + i * sizeof(CHAR16));
        if (unit > 0x7F) return 0;
        char c = (char)unit;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '+' || c == '-' ||
              c == '_' || c == '.')) return 0;
    }
    *filename_size = length;
    return 1;
}

static BOOLEAN unicode_filename_suffix_ci(const UINT8 *source,
                                         UINTN filename_size,
                                         const char *suffix) {
    UINTN suffix_size;
    if (source == 0 || suffix == 0) return 0;
    suffix_size = text_length(suffix);
    if (filename_size < suffix_size) return 0;
    UINTN start = filename_size - suffix_size;
    for (UINTN i = 0; i < suffix_size; i++) {
        UINT16 unit = read_u16(source + (start + i) * sizeof(CHAR16));
        if (unit > 0x7F) return 0;
        char left = (char)unit, right = suffix[i];
        if (left >= 'A' && left <= 'Z') left = (char)(left + ('a' - 'A'));
        if (right >= 'A' && right <= 'Z') right = (char)(right + ('a' - 'A'));
        if (left != right) return 0;
    }
    return 1;
}

static BOOLEAN path_append_type1(char *path, UINTN capacity,
                                 const char *directory, const char *name,
                                 UINTN name_size) {
    UINTN dir_size = text_length(directory);
    BOOLEAN separator = dir_size != 0 && directory[dir_size - 1] != '\\';
    if (dir_size > UINTPTR_MAX - (UINTN)separator ||
        name_size > UINTPTR_MAX - dir_size - (UINTN)separator - 1 ||
        dir_size + (UINTN)separator + name_size + 1 > capacity)
        return 0;
    for (UINTN i = 0; i < dir_size; i++) path[i] = directory[i];
    UINTN cursor = dir_size;
    if (separator) path[cursor++] = '\\';
    for (UINTN i = 0; i < name_size; i++) path[cursor++] = name[i];
    path[cursor] = '\0';
    return 1;
}

static EFI_STATUS path_append_alloc(EFI_SYSTEM_TABLE *system_table,
                                    BootRegistry *registry,
                                    const char *directory, const char *name,
                                    UINTN name_size, char **path_out,
                                    UINTN *path_size_out) {
    UINTN dir_size, total;
    BOOLEAN separator;
    EFI_STATUS status;
    if (path_out == 0 || path_size_out == 0 || directory == 0 || name == 0)
        return EFI_INVALID_PARAMETER;
    *path_out = 0;
    *path_size_out = 0;
    dir_size = text_length(directory);
    separator = dir_size != 0 && directory[dir_size - 1] != '\\';
    total = dir_size;
    if (!checked_size_add(&total, (UINTN)separator) ||
        !checked_size_add(&total, name_size) ||
        !checked_size_add(&total, 1)) return EFI_BAD_BUFFER_SIZE;
    char *path = alloc_pool(system_table, registry, total, &status);
    if (EFI_ERROR(status)) return status;
    UINTN cursor = 0;
    for (UINTN i = 0; i < dir_size; i++) path[cursor++] = directory[i];
    if (separator) path[cursor++] = '\\';
    for (UINTN i = 0; i < name_size; i++) path[cursor++] = name[i];
    path[cursor] = '\0';
    *path_out = path;
    *path_size_out = cursor;
    return EFI_SUCCESS;
}

static EFI_STATUS open_volume(EFI_HANDLE image_handle,
                              EFI_SYSTEM_TABLE *system_table,
                              BootRegistry *registry,
                              EFI_HANDLE handle,
                              EFI_FILE_PROTOCOL **root) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    void *file_system_interface = 0;
    BOOLEAN protocol_open = 0;
    if (system_table == 0 || system_table->BootServices == 0 || registry == 0 ||
        image_handle == 0 || root == 0 || handle == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    *root = 0;
    EFI_STATUS status = system_table->BootServices->OpenProtocol(handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return normalize_service_status(status);
    protocol_open = 1;
    file_system = file_system_interface;
    if (file_system == 0) status = EFI_COMPROMISED_DATA;
    else if (file_system->OpenVolume == 0) status = EFI_UNSUPPORTED;
    else status = normalize_service_status(file_system->OpenVolume(file_system, root));
    EFI_STATUS protocol_close_status = close_registry_protocol(system_table,
        registry, handle, &simple_file_system_guid, image_handle, &protocol_open);
    if (protocol_close_status != EFI_SUCCESS) {
        if (*root != 0) {
            (void)close_file_handle(registry, root);
        }
        return status != EFI_SUCCESS ? status : protocol_close_status;
    }
    /* The caller owns and closes a non-null root even when OpenVolume fails. */
    if (status != EFI_SUCCESS) return status;
    if (*root == 0) return EFI_COMPROMISED_DATA;
    if ((*root)->Open == 0 || (*root)->Close == 0) {
        if ((*root)->Close != 0) {
            (void)close_file_handle(registry, root);
        } else {
            EFI_STATUS retain_status = registry_retain_file_handle(registry, *root);
            if (retain_status != EFI_SUCCESS) {
                registry_record_scan_cleanup_status(registry, retain_status);
            } else {
                *root = 0;
            }
        }
        return EFI_UNSUPPORTED;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS get_file_size(EFI_SYSTEM_TABLE *system_table,
                                BootRegistry *registry, EFI_FILE_PROTOCOL *file,
                                UINT64 *file_size) {
    EFI_STATUS status, cleanup_status;
    void *allocation = 0;
    EFI_GUID info_guid = EFI_FILE_INFO_GUID;
    UINTN info_size = 0;
    UINT8 *storage;
    const UINTN name_offset = offsetof(EFI_FILE_INFO, FileName);
    if (system_table == 0 || registry == 0 || file == 0 ||
        file_size == 0 || file->GetInfo == 0)
        return EFI_INVALID_PARAMETER;
    *file_size = 0;
    status = file->GetInfo(file, &info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL)
        return status == EFI_SUCCESS ? EFI_COMPROMISED_DATA
                                     : normalize_service_status(status);
    if (info_size < name_offset + sizeof(CHAR16)) return EFI_COMPROMISED_DATA;
    allocation = alloc_pool(system_table, registry, info_size, &status);
    if (EFI_ERROR(status)) return status;
    if (allocation == 0) return EFI_COMPROMISED_DATA;
    storage = allocation;
    UINTN info_capacity = info_size;
    status = file->GetInfo(file, &info_guid, &info_size, storage);
    if (status == EFI_SUCCESS) {
        if (info_size > info_capacity ||
            info_size < name_offset + sizeof(CHAR16))
            status = EFI_COMPROMISED_DATA;
        else {
            UINT64 record_size = read_u64(storage + offsetof(EFI_FILE_INFO, Size));
            if (record_size != info_size || record_size < name_offset + sizeof(CHAR16) ||
                ((record_size - name_offset) % sizeof(CHAR16)) != 0) {
                status = EFI_COMPROMISED_DATA;
                goto done;
            }
            UINTN name_units =
                (UINTN)(record_size - name_offset) / sizeof(CHAR16);
            if (read_u16(storage + name_offset + (name_units - 1) * sizeof(CHAR16)) != 0)
                status = EFI_COMPROMISED_DATA;
            for (UINTN i = 0; i + 1 < name_units; i++)
                if (read_u16(storage + name_offset + i * sizeof(CHAR16)) == 0)
                    status = EFI_COMPROMISED_DATA;
            if (status != EFI_SUCCESS) goto done;
            if ((read_u64(storage + offsetof(EFI_FILE_INFO, Attribute)) &
                 EFI_FILE_DIRECTORY) != 0) {
                status = EFI_UNSUPPORTED;
                goto done;
            }
            *file_size = read_u64(storage + offsetof(EFI_FILE_INFO, FileSize));
        }
    } else if (!EFI_ERROR(status)) {
        status = EFI_DEVICE_ERROR;
    }
done:
    cleanup_status = release_transient_pool(system_table, registry, &allocation);
    return status != EFI_SUCCESS ? status : cleanup_status;
}

static EFI_STATUS read_exact_file(EFI_FILE_PROTOCOL *file, void *buffer,
                                  UINTN size) {
    UINT8 *bytes = buffer;
    UINTN total = 0;
    if (file == 0 || file->Read == 0 || (size != 0 && buffer == 0))
        return EFI_INVALID_PARAMETER;
    while (total < size) {
        UINTN amount = size - total;
        EFI_STATUS status = normalize_service_status(
            file->Read(file, &amount, bytes + total));
        if (status != EFI_SUCCESS) return status;
        if (amount == 0 || amount > size - total) return EFI_DEVICE_ERROR;
        total += amount;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS allocate_utf16(EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const char *source,
                                 void **allocation) {
    UINTN source_size, unit_count;
    EFI_STATUS status;
    if (allocation == 0 || source == 0)
        return EFI_INVALID_PARAMETER;
    *allocation = 0;
    source_size = text_length(source);
    status = boot_utf8_to_utf16(source, source_size, 0, 0, &unit_count);
    if (EFI_ERROR(status)) return status;
    if (unit_count >= UINTPTR_MAX / sizeof(CHAR16)) return EFI_BAD_BUFFER_SIZE;
    UINTN allocation_size = (unit_count + 1) * sizeof(CHAR16);
    void *wide = alloc_pool(system_table, registry, allocation_size, &status);
    if (EFI_ERROR(status)) return status;
    status = boot_utf8_to_utf16(source, source_size, wide, unit_count + 1,
                                &unit_count);
    if (EFI_ERROR(status)) {
        (void)release_transient_pool(system_table, registry, &wide);
        return status;
    }
    *allocation = wide;
    return EFI_SUCCESS;
}

static EFI_STATUS open_target(EFI_HANDLE image_handle,
                              EFI_SYSTEM_TABLE *system_table,
                              BootRegistry *registry,
                              EFI_HANDLE handle,
                              const char *path, EFI_FILE_PROTOCOL **file, EFI_FILE_PROTOCOL **root_out) {
    EFI_STATUS status;
    EFI_FILE_PROTOCOL *root = 0;
    void *wide_path = 0;
    if (system_table == 0 || registry == 0 || handle == 0 || path == 0 || file == 0)
        return EFI_INVALID_PARAMETER;
    *file = 0;
    if (root_out != 0) *root_out = 0;
    status = open_volume(image_handle, system_table, registry, handle, &root);
    if (status != EFI_SUCCESS) {
        (void)close_file_handle(registry, &root);
        return status;
    }
    if (root->Open == 0) {
        (void)close_file_handle(registry, &root);
        return EFI_UNSUPPORTED;
    }
    status = allocate_utf16(system_table, registry, path, &wide_path);
    if (EFI_ERROR(status)) {
        (void)close_file_handle(registry, &root);
        return status;
    }
    status = root->Open(root, file, (CHAR16 *)wide_path,
                        EFI_FILE_MODE_READ, 0);
    EFI_STATUS operation_status = status != EFI_SUCCESS
        ? (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR)
        : (*file == 0 ? EFI_NOT_FOUND : EFI_SUCCESS);
    EFI_STATUS path_status = release_transient_pool(system_table, registry,
                                                    &wide_path);
    if (EFI_ERROR(path_status)) {
        (void)close_file_handle(registry, file);
        (void)close_file_handle(registry, &root);
        return operation_status != EFI_SUCCESS ? operation_status : path_status;
    }
    if (operation_status != EFI_SUCCESS) {
        (void)close_file_handle(registry, file);
        (void)close_file_handle(registry, &root);
        return operation_status;
    }
    if (root_out != 0) *root_out = root;
    else {
        EFI_STATUS close_status = close_file_handle(registry, &root);
        if (close_status != EFI_SUCCESS) {
            (void)close_file_handle(registry, file);
            return close_status;
        }
    }
    return EFI_SUCCESS;
}

EFI_STATUS registry_read_open_file_contents(EFI_SYSTEM_TABLE *system_table,
                                            BootRegistry *registry,
                                            EFI_FILE_PROTOCOL *file,
                                            UINT8 **data, UINTN *size) {
    EFI_STATUS status;
    void *allocation = 0;
    UINT64 file_size = 0;
    if (system_table == 0 || registry == 0 || file == 0 ||
        data == 0 || size == 0)
        return EFI_INVALID_PARAMETER;
    *data = 0;
    *size = 0;
    status = get_file_size(system_table, registry, file, &file_size);
    if (status != EFI_SUCCESS) goto done;
    if (file_size > UINTPTR_MAX - 1) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    if (file->Read == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    allocation = alloc_pool(system_table, registry,
                            (UINTN)file_size + 1, &status);
    if (EFI_ERROR(status)) goto done;
    if (allocation == 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    status = read_exact_file(file, allocation, (UINTN)file_size);
    if (status != EFI_SUCCESS) goto done;
    UINTN extra_size = 1;
    UINT8 extra_byte;
    status = normalize_service_status(file->Read(file, &extra_size, &extra_byte));
    if (status != EFI_SUCCESS) goto done;
    if (extra_size > 1) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (extra_size != 0) {
        status = EFI_MEDIA_CHANGED;
        goto done;
    }
    UINT64 observed_file_size = 0;
    status = get_file_size(system_table, registry, file, &observed_file_size);
    if (status != EFI_SUCCESS) goto done;
    if (observed_file_size != file_size) {
        status = EFI_MEDIA_CHANGED;
        goto done;
    }
    ((UINT8 *)allocation)[file_size] = 0;
    *size = (UINTN)file_size;
done:
    if (status == EFI_SUCCESS) {
        *data = allocation;
        allocation = 0;
    } else if (allocation != 0) {
        (void)release_transient_pool(system_table, registry, &allocation);
        if (allocation != 0) *data = allocation;
    }
    if (status != EFI_SUCCESS) *size = 0;
    return status;
}

static EFI_STATUS read_file(EFI_HANDLE image_handle,
                            EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                            EFI_HANDLE handle, const char *path,
                            UINT8 **data, UINTN *size) {
    EFI_STATUS status;
    EFI_FILE_PROTOCOL *file = 0, *root = 0;
    if (image_handle == 0 || system_table == 0 || registry == 0 || handle == 0 ||
        path == 0 || data == 0 || size == 0)
        return EFI_INVALID_PARAMETER;
    *data = 0;
    *size = 0;
    status = open_target(image_handle, system_table, registry, handle, path,
                         &file, &root);
    if (status != EFI_SUCCESS) return status;
    status = registry_read_open_file_contents(system_table, registry, file,
                                              data, size);
    EFI_STATUS close_status = close_file_handle(registry, &file);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    close_status = close_file_handle(registry, &root);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    if (status != EFI_SUCCESS) *size = 0;
    return status;
}

static EFI_STATUS check_target_file_sized(EFI_HANDLE image_handle,
                                          EFI_SYSTEM_TABLE *system_table,
                                          BootRegistry *registry, EFI_HANDLE handle,
                                          const char *path, UINT64 *file_size,
                                          BOOLEAN allow_empty) {
    EFI_STATUS status;
    EFI_FILE_PROTOCOL *file = 0;
    if (image_handle == 0 || system_table == 0 || registry == 0 || handle == 0 ||
        path == 0 || file_size == 0)
        return EFI_INVALID_PARAMETER;
    status = open_target(image_handle, system_table, registry, handle, path,
                         &file, 0);
    if (EFI_ERROR(status)) return status;
    status = get_file_size(system_table, registry, file, file_size);
    EFI_STATUS close_status = close_file_handle(registry, &file);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    if (status == EFI_SUCCESS && !allow_empty && *file_size == 0)
        return EFI_BAD_BUFFER_SIZE;
    return status;
}

static EFI_STATUS next_file_path_node_chunk(const char *path,
                                           UINTN path_length,
                                           UINTN offset,
                                           UINTN *chunk_bytes,
                                           UINTN *chunk_units) {
    const UINTN maximum_units = BOOT_DEVICE_PATH_FILE_NODE_MAX_CHARS;
    UINTN cursor = offset, units = 0;
    UINTN separator_end = UINTPTR_MAX, separator_units = 0;
    if (path == 0 || chunk_bytes == 0 || chunk_units == 0 ||
        offset >= path_length)
        return EFI_INVALID_PARAMETER;
    while (cursor < path_length) {
        UINT8 first = (UINT8)path[cursor];
        UINTN byte_count = first < 0x80 ? 1 : first <= 0xDF ? 2
            : first <= 0xEF ? 3 : 4;
        UINTN unit_count = byte_count == 4 ? 2 : 1;
        if (byte_count > path_length - cursor)
            return EFI_COMPROMISED_DATA;
        if (unit_count > maximum_units - units) break;
        cursor += byte_count;
        units += unit_count;
        if (byte_count == 1 && (first == '\\' || first == '/')) {
            separator_end = cursor;
            separator_units = units;
        }
    }
    if (cursor == path_length) {
        *chunk_bytes = cursor - offset;
        *chunk_units = units;
        return EFI_SUCCESS;
    }
    if (cursor > offset &&
        (path[cursor] == '\\' || path[cursor] == '/') &&
        units == maximum_units) {
        *chunk_bytes = cursor - offset;
        *chunk_units = units;
        return EFI_SUCCESS;
    }
    if (separator_end != UINTPTR_MAX && separator_end > offset) {
        *chunk_bytes = separator_end - offset;
        *chunk_units = separator_units;
        return EFI_SUCCESS;
    }
    return EFI_BAD_BUFFER_SIZE;
}

EFI_STATUS boot_encode_file_path_nodes(const char *path, UINTN path_length,
                                       UINT8 *destination,
                                       UINTN destination_capacity,
                                       UINTN *encoded_size) {
    const UINTN maximum_units = BOOT_DEVICE_PATH_FILE_NODE_MAX_CHARS;
    UINTN required = 0, offset = 0, total_units = 0;
    BOOLEAN single_node;
    EFI_STATUS status;
    if (encoded_size == 0) return EFI_INVALID_PARAMETER;
    *encoded_size = 0;
    if (path == 0 || path_length == 0 ||
        (path[0] != '\\' && path[0] != '/') ||
        ((destination == 0) != (destination_capacity == 0)))
        return EFI_INVALID_PARAMETER;
    UINTN expected_units = 0;
    status = boot_utf8_to_utf16(path, path_length, 0, 0, &expected_units);
    if (EFI_ERROR(status)) return status;
    if (expected_units == 0) return EFI_COMPROMISED_DATA;
    single_node = expected_units <= maximum_units;
    if (single_node) {
        required = 4 + (expected_units + 1) * sizeof(CHAR16);
    } else {
        while (offset < path_length) {
            UINTN chunk_bytes, chunk_units, node_size;
            status = next_file_path_node_chunk(path, path_length, offset,
                                               &chunk_bytes, &chunk_units);
            if (EFI_ERROR(status)) return status;
            node_size = 4 + (chunk_units + 1) * sizeof(CHAR16);
            if (node_size > UINT16_MAX || node_size > UINTPTR_MAX - required ||
                chunk_units > UINTPTR_MAX - total_units)
                return EFI_BAD_BUFFER_SIZE;
            required += node_size;
            total_units += chunk_units;
            offset += chunk_bytes;
        }
        if (total_units != expected_units)
            return EFI_COMPROMISED_DATA;
    }
    *encoded_size = required;
    if (destination == 0) return EFI_SUCCESS;
    if (destination_capacity < required) return EFI_BUFFER_TOO_SMALL;
    offset = 0;
    UINTN output_offset = 0;
    while (offset < path_length) {
        UINTN chunk_bytes = path_length - offset;
        UINTN chunk_units = expected_units;
        UINTN written_units = 0;
        if (!single_node) {
            status = next_file_path_node_chunk(path, path_length, offset,
                                               &chunk_bytes, &chunk_units);
            if (EFI_ERROR(status)) {
                *encoded_size = 0;
                return status;
            }
        }
        UINTN node_size = 4 + (chunk_units + 1) * sizeof(CHAR16);
        destination[output_offset] = DP_TYPE_MEDIA;
        destination[output_offset + 1] = DP_SUBTYPE_FILE_PATH;
        destination[output_offset + 2] = (UINT8)node_size;
        destination[output_offset + 3] = (UINT8)(node_size >> 8);
        status = boot_utf8_to_utf16(path + offset, chunk_bytes,
                                    destination + output_offset + 4,
                                    chunk_units + 1, &written_units);
        if (EFI_ERROR(status) || written_units != chunk_units) {
            *encoded_size = 0;
            return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
        }
        for (UINTN i = 0; i < chunk_units; i++) {
            UINT8 *character = destination + output_offset + 4 +
                               i * sizeof(CHAR16);
            if (character[0] == '/' && character[1] == 0)
                character[0] = '\\';
        }
        output_offset += node_size;
        offset += chunk_bytes;
    }
    if (output_offset != required) {
        *encoded_size = 0;
        return EFI_COMPROMISED_DATA;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS append_file_device_path(EFI_HANDLE image_handle,
                                         EFI_SYSTEM_TABLE *system_table,
                                         BootRegistry *registry, EFI_HANDLE handle,
                                         const char *path, UINT8 **result, UINTN *result_size) {
    EFI_STATUS status;
    UINT8 *base = 0, *combined = 0;
    UINTN base_size = 0, path_length, node_bytes = 0, total_size = 0;
    UINTN base_prefix_size, result_offset;
    if (system_table == 0 || registry == 0 || handle == 0 || path == 0 ||
        result == 0 || result_size == 0)
        return EFI_INVALID_PARAMETER;
    *result = 0;
    *result_size = 0;
    path_length = text_length(path);
    status = boot_encode_file_path_nodes(path, path_length, 0, 0,
                                         &node_bytes);
    if (EFI_ERROR(status)) return status;
    status = get_device_path(image_handle, system_table, registry, handle,
                             &base, &base_size);
    if (EFI_ERROR(status)) return status;
    if (base_size < 4 || !path_list_valid(base, base_size)) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    base_prefix_size = base_size - 4;
    if (node_bytes > UINTPTR_MAX - 4 ||
        base_prefix_size > UINTPTR_MAX - node_bytes - 4) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    total_size = base_prefix_size + node_bytes + 4;
    combined = alloc_pool(system_table, registry, total_size, &status);
    if (EFI_ERROR(status)) goto done;
    for (UINTN i = 0; i < base_prefix_size; i++) combined[i] = base[i];
    status = boot_encode_file_path_nodes(path, path_length,
        combined + base_prefix_size, node_bytes, &result_offset);
    if (EFI_ERROR(status) || result_offset != node_bytes) {
        if (status == EFI_SUCCESS) status = EFI_COMPROMISED_DATA;
        goto done;
    }
    result_offset += base_prefix_size;
    combined[result_offset] = DP_TYPE_END;
    combined[result_offset + 1] = DP_SUBTYPE_END_ENTIRE;
    combined[result_offset + 2] = 4;
    combined[result_offset + 3] = 0;
    status = EFI_SUCCESS;
done:
    {
        EFI_STATUS cleanup_status = release_transient_pool(system_table, registry,
                                                           (void **)&base);
        if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
            status = cleanup_status;
        if (status == EFI_SUCCESS) {
            *result = combined;
            *result_size = total_size;
            return EFI_SUCCESS;
        }
        cleanup_status = release_transient_pool(system_table, registry,
                                                (void **)&combined);
        if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
            status = cleanup_status;
    }
    return status;
}

static EFI_STATUS make_options(EFI_SYSTEM_TABLE *system_table,
                               BootRegistry *registry, const char *utf8,
                               UINT8 **options, UINTN *size) {
    UINTN length, units = 0;
    EFI_STATUS status;
    if (system_table == 0 || registry == 0 || utf8 == 0 ||
        options == 0 || size == 0)
        return EFI_INVALID_PARAMETER;
    *options = 0;
    *size = 0;
    length = text_length(utf8);
    if (length == 0) return EFI_SUCCESS;
    status = boot_utf8_to_utf16(utf8, length, 0, 0, &units);
    if (EFI_ERROR(status)) return status;
    if (units >= UINT32_MAX / sizeof(CHAR16)) return EFI_BAD_BUFFER_SIZE;
    UINTN allocation_size = (units + 1) * sizeof(CHAR16);
    void *wide = alloc_pool(system_table, registry, allocation_size, &status);
    if (EFI_ERROR(status)) return status;
    status = boot_utf8_to_utf16(utf8, length, wide, units + 1, &units);
    if (EFI_ERROR(status)) {
        (void)release_transient_pool(system_table, registry, &wide);
        return status;
    }
    *options = wide;
    *size = allocation_size;
    return EFI_SUCCESS;
}

static void gate_assessment_on_manager_origin(BootRegistry *registry, BootTarget *target) {
    if (target->has_boot_count && !registry->loader_device_part_uuid_matches_origin)
        target->assessment_origin_associated = 0;
}

static EFI_STATUS bls_candidate_cleanup(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry, BootTarget *target,
                                       BlsRecord *record, UINT8 **data,
                                       UkiMetadata *metadata,
                                       void **path_allocation,
                                       EFI_STATUS result) {
    EFI_STATUS cleanup_status = EFI_SUCCESS, current_status;
    BOOLEAN transferred;
    if (target != 0) {
        current_status = free_target(system_table, registry, target);
        if (EFI_ERROR(current_status)) cleanup_status = current_status;
    }
    if (record != 0 && record->storage != 0) {
        current_status = release_pool(system_table, registry, record->storage,
                                      &transferred);
        if (transferred) {
            record->storage = 0;
            record->resources = 0;
            record->resource_count = 0;
            record->resource_capacity = 0;
        }
        if (EFI_ERROR(current_status) && !EFI_ERROR(cleanup_status))
            cleanup_status = current_status;
    }
    if (record != 0 && record->options_storage != 0) {
        current_status = release_pool(system_table, registry,
                                      record->options_storage, &transferred);
        if (transferred) {
            record->options_storage = 0;
            record->options = empty_bls_options;
            record->options_capacity = 0;
            record->options_length = 0;
        }
        if (EFI_ERROR(current_status) && !EFI_ERROR(cleanup_status))
            cleanup_status = current_status;
    }
    if (data != 0 && *data != 0) {
        current_status = release_pool(system_table, registry, *data, &transferred);
        if (transferred) *data = 0;
        if (EFI_ERROR(current_status) && !EFI_ERROR(cleanup_status))
            cleanup_status = current_status;
    }
    if (metadata != 0) {
        current_status = release_uki_metadata(system_table, registry, metadata);
        if (EFI_ERROR(current_status) && !EFI_ERROR(cleanup_status))
            cleanup_status = current_status;
    }
    if (path_allocation != 0 && *path_allocation != 0) {
        current_status = release_transient_pool(system_table, registry,
                                                path_allocation);
        if (EFI_ERROR(current_status) && !EFI_ERROR(cleanup_status))
            cleanup_status = current_status;
    }
    return result != EFI_SUCCESS ? result : cleanup_status;
}

static BOOLEAN target_string_owned(const BootTarget *target, const char *value,
                                   UINTN length, BOOLEAN allow_empty) {
    if (target == 0 || target->text_storage == 0 || target->text_storage_size == 0 ||
        value == 0) return 0;
    UINTN begin = (UINTN)target->text_storage;
    UINTN address = (UINTN)value;
    if (target->text_storage_size > UINTPTR_MAX - begin ||
        address < begin || address >= begin + target->text_storage_size)
        return 0;
    UINTN remaining = begin + target->text_storage_size - address;
    if (length >= remaining) return 0;
    if (!allow_empty && value[0] == '\0') return 0;
    for (UINTN i = 0; i < length; i++)
        if (value[i] == '\0') return 0;
    return value[length] == '\0';
}

static EFI_STATUS registry_add(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                               BootTarget *target) {
    EFI_STATUS status;
    BOOLEAN conflicting_identity = 0;
    if (registry == 0 || target == 0) return EFI_INVALID_PARAMETER;
    if (registry->resource_ownership_uncertain) {
        status = free_target(system_table, registry, target);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
    if (target->text_storage == 0 || target->text_storage_size == 0 ||
        target->title.length == 0 || target->path.length == 0 ||
        !target_string_owned(target, target->id, target->id_length, 0) ||
        !target_string_owned(target, target->external_id,
                             target->external_id_length, 0) ||
        !target_string_owned(target, target->external_base_id,
                             target->external_base_id_length, 1) ||
        boot_target_text(target, target->title) == 0 ||
        boot_target_text(target, target->path) == 0 ||
        boot_target_text(target, target->sort_key) == 0 ||
        boot_target_text(target, target->version) == 0 ||
        (target->resource_count != 0 && target->resources == 0) ||
        (target->resource_count == 0 && target->resources != 0) ||
        (target->device_path_size != 0 && target->device_path == 0) ||
        (target->load_options_size != 0 && target->load_options == 0)) {
        status = free_target(system_table, registry, target);
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < target->resource_count; i++) {
        if (target->resources[i].path != 0) continue;
        status = free_target(system_table, registry, target);
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
    }
    if (registry->count > registry->capacity ||
        registry->capacity > UINTPTR_MAX / sizeof(BootTarget) ||
        ((registry->capacity == 0) != (registry->entries == 0)) ||
        registry->boot_filesystem_count > UINTPTR_MAX / sizeof(BootFilesystem) ||
        ((registry->boot_filesystem_count == 0) !=
         (registry->boot_filesystems == 0)) ||
        registry->unreleased_registry_allocation != 0) {
        registry->resource_ownership_uncertain = 1;
        block_registry_after_release_failure(registry);
        status = free_target(system_table, registry, target);
        mark_registry_unusable(registry);
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
    }
    gate_assessment_on_manager_origin(registry, target);
    if ((UINT32)target->source < 32)
        target->provenance_mask |= UINT32_C(1) << (UINT32)target->source;
    target->volume_identity_ambiguous |=
        sticky_volume_identity_ambiguous(registry, target->volume_id);
    target->identity_ambiguous = target->volume_identity_ambiguous ||
                                 sticky_identity_ambiguous(registry, target->id);
    if (target->volume_identity_ambiguous)
        remember_ambiguous_identity(system_table, registry, target->id);
    if (target->identity_ambiguous && registry->last_diagnostic[0] == '\0')
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                  target->volume_identity_ambiguous
                      ? "Duplicate partition identity detected; matching defaults are disabled"
                      : "Previously ambiguous persistent target identity remains blocked after rescan");
    /* Persist collisions here so selection does not rescan all entries per match. */
    for (UINTN i = 0; i < registry->count; i++) {
        BootTarget *existing = &registry->entries[i];
        BOOLEAN same_internal_id = text_equal(existing->id, target->id);
        if (same_internal_id) {
            if (equivalent_registration(existing, target)) {
                registry->duplicate_count++;
                UINT32 combined_provenance = existing->provenance_mask | target->provenance_mask;
                if (target_precedes(target, existing)) {
                    BootTarget displaced = *existing;
                    *existing = *target;
                    existing->provenance_mask = combined_provenance;
                    target->device_path = 0;
                    target->load_options = 0;
                    target->resources = 0;
                    target->resource_count = 0;
                    target->initrd_count = 0;
                    target->extra_count = 0;
                    target->text_storage = 0;
                    target->text_storage_size = 0;
                    target->boot_count_path = target->bls_filename = (BootText){0};
                    status = free_target(system_table, registry, &displaced);
                    if (EFI_ERROR(status)) return status;
                } else {
                    existing->provenance_mask = combined_provenance;
                    status = free_target(system_table, registry, target);
                    if (EFI_ERROR(status)) return status;
                }
                return EFI_SUCCESS;
            }
            registry->conflict_count++;
            conflicting_identity = 1;
            existing->identity_ambiguous = 1;
        }
        if (text_equal_fold(existing->external_id, target->external_id)) {
            if (!same_internal_id) registry->conflict_count++;
            conflicting_identity = 1;
            existing->identity_ambiguous = 1;
            remember_ambiguous_identity(system_table, registry, existing->id);
        }
    }
    if (conflicting_identity) {
        target->identity_ambiguous = 1;
        remember_ambiguous_identity(system_table, registry, target->id);
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Conflicting internal or external target identity retained; automatic selection is disabled");
    }
    if (registry->count == registry->capacity) {
        UINTN maximum_capacity = UINTPTR_MAX / sizeof(BootTarget);
        UINTN new_capacity;
        BootTarget *grown = 0;
        BOOLEAN transferred;
        if (registry->capacity >= maximum_capacity) {
            note_skipped(registry, "Target registry exceeds addressable allocation capacity");
            block_auto_boot_for_incomplete_inventory(registry);
            status = free_target(system_table, registry, target);
            return EFI_ERROR(status) ? status : EFI_OUT_OF_RESOURCES;
        }
        if (registry->capacity == 0) {
            new_capacity = 1;
        } else if (registry->capacity > maximum_capacity / 2) {
            new_capacity = maximum_capacity;
        } else {
            new_capacity = registry->capacity * 2;
        }
        if (new_capacity <= registry->capacity) {
            note_skipped(registry, "Target registry cannot grow within addressable allocation size");
            block_auto_boot_for_incomplete_inventory(registry);
            status = free_target(system_table, registry, target);
            return EFI_ERROR(status) ? status : EFI_OUT_OF_RESOURCES;
        }
        grown = alloc_pool(system_table, registry,
                           new_capacity * sizeof(BootTarget), &status);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Target registry allocation failed");
            block_auto_boot_for_incomplete_inventory(registry);
            (void)free_target(system_table, registry, target);
            return status;
        }
        for (UINTN i = 0; i < registry->count; i++) {
            BootTarget *old_entry = &registry->entries[i];
            grown[i] = *old_entry;
            old_entry->device_path = 0;
            old_entry->device_path_size = 0;
            old_entry->load_options = 0;
            old_entry->load_options_size = 0;
            old_entry->resources = 0;
            old_entry->resource_count = 0;
            old_entry->initrd_count = 0;
            old_entry->extra_count = 0;
            old_entry->text_storage = 0;
            old_entry->text_storage_size = 0;
            old_entry->boot_count_path = old_entry->bls_filename = (BootText){0};
        }
        if (registry->entries != 0) {
            status = release_pool(system_table, registry, registry->entries, &transferred);
            if (EFI_ERROR(status)) {
                if (!transferred) {
                    if (registry->unreleased_registry_allocation != 0) {
                        registry->resource_ownership_uncertain = 1;
                        mark_registry_unusable(registry);
                        return EFI_COMPROMISED_DATA;
                    }
                    registry->unreleased_registry_allocation = registry->entries;
                }
                registry->resource_ownership_uncertain = 1;
                registry->entries = grown;
                registry->capacity = new_capacity;
                registry->entries[registry->count++] = *target;
                target->device_path = 0;
                target->load_options = 0;
                target->resources = 0;
                target->resource_count = 0;
                target->initrd_count = 0;
                target->extra_count = 0;
                target->text_storage = 0;
                target->text_storage_size = 0;
                target->boot_count_path = target->bls_filename = (BootText){0};
                mark_registry_unusable(registry);
                return status;
            }
            registry->entries = 0;
        }
        registry->entries = grown;
        registry->capacity = new_capacity;
    }
    registry->entries[registry->count++] = *target;
    target->device_path = 0;
    target->load_options = 0;
    target->resources = 0;
    target->resource_count = 0;
    target->initrd_count = 0;
    target->extra_count = 0;
    target->text_storage = 0;
    target->text_storage_size = 0;
    target->boot_count_path = target->bls_filename = (BootText){0};
    return EFI_SUCCESS;
}

EFI_STATUS registry_add_explicit(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const char *id, const char *title,
                                 const char *category, const char *path, const char *options) {
    EFI_STATUS status;
    BOOLEAN self_target = 0;
    BOOLEAN loaded_open = 0;
    EFI_HANDLE device_handle = 0;
    void *protocol = 0;
    BootTarget target = {0};
    UINTN path_length, title_length, title_units = 0;
    UINT64 size = 0;
    if (image_handle == 0 || system_table == 0 || system_table->BootServices == 0 ||
        registry == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    if (id == 0 || title == 0 || category == 0 || path == 0 || options == 0) {
        note_skipped(registry, "Explicit VesperBoot registration has a missing field");
        return EFI_COMPROMISED_DATA;
    }
    path_length = text_length(path);
    title_length = text_length(title);
    if (!ascii_field(id, 0) || title_length == 0 ||
        EFI_ERROR(boot_utf8_to_utf16(title, title_length, 0, 0,
                                     &title_units)) ||
        title_units == 0) {
        note_skipped(registry, "Explicit VesperBoot ID or display name is invalid");
        return EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < title_length; i++) {
        UINT8 c = (UINT8)title[i];
        if (c < 0x20 || c == 0x7F || c == '|') {
            note_skipped(registry, "Explicit VesperBoot display name is invalid");
            return EFI_COMPROMISED_DATA;
        }
    }
    if (path_length < 6 || EFI_ERROR(boot_validate_efi_path(path, path_length, 1))) {
        note_skipped(registry, "Explicit VesperBoot path length is invalid");
        return EFI_COMPROMISED_DATA;
    }
    if (!(path[0] == '\\' && path[1] == 'E' && path[2] == 'F' && path[3] == 'I' && path[4] == '\\')) {
        note_skipped(registry, "Explicit VesperBoot path must begin with \\EFI\\");
        return EFI_COMPROMISED_DATA;
    }
    if (text_equal(category, "os")) target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
    else if (text_equal(category, "profile")) target.category = TARGET_CATEGORY_BOOT_PROFILE;
    else if (text_equal(category, "utility")) target.category = TARGET_CATEGORY_DIAGNOSTIC;
    else if (text_equal(category, "application")) target.category = TARGET_CATEGORY_EFI_APPLICATION;
    else {
        note_skipped(registry, "Unsupported explicit target category rejected");
        return EFI_COMPROMISED_DATA;
    }
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &protocol, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    loaded_open = 1;
    EFI_LOADED_IMAGE_PROTOCOL *loaded = protocol;
    if (loaded == 0 || loaded->DeviceHandle == 0) {
        status = EFI_NOT_FOUND;
    } else {
        device_handle = loaded->DeviceHandle;
        status = EFI_SUCCESS;
    }
    EFI_STATUS close_status = close_registry_protocol(system_table, registry,
        image_handle, &loaded_image_guid, image_handle, &loaded_open);
    if (status != EFI_SUCCESS) return status;
    if (close_status != EFI_SUCCESS) return close_status;
    status = check_target_file_sized(image_handle, system_table, registry,
                                     device_handle, path, &size, 0);
    if (status != EFI_SUCCESS) {
        note_skipped(registry, "Explicit VesperBoot registration target is unavailable");
        return status;
    }
    status = is_self_path(image_handle, device_handle, path, system_table,
                          registry, &self_target);
    if (status != EFI_SUCCESS) return status;
    if (self_target) {
        note_skipped(registry, "VesperBoot explicit self-target excluded");
        return EFI_UNSUPPORTED;
    }
    target.id = id;
    target.external_id = id;
    target.external_base_id = "";
    target.source = TARGET_SOURCE_VESPER_CONFIG;
    target.device_handle = device_handle;
    target.source_order = registry->count;
    status = populate_target_volume(image_handle, system_table, registry,
                                    target.device_handle, &target);
    if (status != EFI_SUCCESS) return status;
    status = set_target_text(system_table, registry, &target, title, path, "", "");
    if (EFI_ERROR(status)) return status;
    status = append_file_device_path(image_handle, system_table, registry,
                                    target.device_handle, path,
                                    &target.device_path, &target.device_path_size);
    if (status != EFI_SUCCESS) {
        (void)free_target(system_table, registry, &target);
        return status;
    }
    status = make_options(system_table, registry, options,
                          &target.load_options, &target.load_options_size);
    if (status != EFI_SUCCESS) {
        (void)free_target(system_table, registry, &target);
        return status;
    }
    status = registry_add(system_table, registry, &target);
    return status;
}

static BOOLEAN bls_key_equal(const UINT8 *data, UINTN start, UINTN end,
                             const char *key) {
    UINTN i = 0;
    while (start + i < end && key[i] != '\0' && data[start + i] == (UINT8)key[i]) i++;
    return start + i == end && key[i] == '\0';
}

typedef enum {
    BLS_KEY_UNKNOWN = 0,
    /* Keep singleton keys contiguous through BLS_KEY_UKI_URL for the mask. */
    BLS_KEY_TITLE,
    BLS_KEY_EFI,
    BLS_KEY_UKI,
    BLS_KEY_LINUX,
    BLS_KEY_ARCHITECTURE,
    BLS_KEY_VERSION,
    BLS_KEY_SORT_KEY,
    BLS_KEY_MACHINE_ID,
    BLS_KEY_PROFILE,
    BLS_KEY_DEVICETREE,
    BLS_KEY_DEVICETREE_OVERLAY,
    BLS_KEY_UKI_URL,
    BLS_KEY_INITRD,
    BLS_KEY_EXTRA,
    BLS_KEY_OPTIONS
} BlsKey;

const char *registry_bls_duplicate_key_name(UINT8 key_id) {
    static const char *const names[] = {
        [BLS_KEY_TITLE] = "title",
        [BLS_KEY_EFI] = "efi",
        [BLS_KEY_UKI] = "uki",
        [BLS_KEY_LINUX] = "linux",
        [BLS_KEY_ARCHITECTURE] = "architecture",
        [BLS_KEY_VERSION] = "version",
        [BLS_KEY_SORT_KEY] = "sort-key",
        [BLS_KEY_MACHINE_ID] = "machine-id",
        [BLS_KEY_PROFILE] = "profile",
        [BLS_KEY_DEVICETREE] = "devicetree",
        [BLS_KEY_DEVICETREE_OVERLAY] = "devicetree-overlay",
        [BLS_KEY_UKI_URL] = "uki-url"
    };
    return key_id < sizeof(names) / sizeof(names[0]) ? names[key_id] : 0;
}

static BlsKey bls_key_kind(const UINT8 *data, UINTN start, UINTN end) {
    if (start >= end) return BLS_KEY_UNKNOWN;
    switch (data[start]) {
    case 'a':
        return bls_key_equal(data, start, end, "architecture")
            ? BLS_KEY_ARCHITECTURE : BLS_KEY_UNKNOWN;
    case 'd':
        if (bls_key_equal(data, start, end, "devicetree"))
            return BLS_KEY_DEVICETREE;
        return bls_key_equal(data, start, end, "devicetree-overlay")
            ? BLS_KEY_DEVICETREE_OVERLAY : BLS_KEY_UNKNOWN;
    case 'e':
        if (bls_key_equal(data, start, end, "efi")) return BLS_KEY_EFI;
        return bls_key_equal(data, start, end, "extra")
            ? BLS_KEY_EXTRA : BLS_KEY_UNKNOWN;
    case 'i':
        return bls_key_equal(data, start, end, "initrd")
            ? BLS_KEY_INITRD : BLS_KEY_UNKNOWN;
    case 'l':
        return bls_key_equal(data, start, end, "linux")
            ? BLS_KEY_LINUX : BLS_KEY_UNKNOWN;
    case 'm':
        return bls_key_equal(data, start, end, "machine-id")
            ? BLS_KEY_MACHINE_ID : BLS_KEY_UNKNOWN;
    case 'o':
        return bls_key_equal(data, start, end, "options")
            ? BLS_KEY_OPTIONS : BLS_KEY_UNKNOWN;
    case 'p':
        return bls_key_equal(data, start, end, "profile")
            ? BLS_KEY_PROFILE : BLS_KEY_UNKNOWN;
    case 's':
        return bls_key_equal(data, start, end, "sort-key")
            ? BLS_KEY_SORT_KEY : BLS_KEY_UNKNOWN;
    case 't':
        return bls_key_equal(data, start, end, "title")
            ? BLS_KEY_TITLE : BLS_KEY_UNKNOWN;
    case 'u':
        if (bls_key_equal(data, start, end, "uki")) return BLS_KEY_UKI;
        return bls_key_equal(data, start, end, "uki-url")
            ? BLS_KEY_UKI_URL : BLS_KEY_UNKNOWN;
    case 'v':
        return bls_key_equal(data, start, end, "version")
            ? BLS_KEY_VERSION : BLS_KEY_UNKNOWN;
    default:
        return BLS_KEY_UNKNOWN;
    }
}

static EFI_STATUS set_bls_duplicate_diagnostic(
    BootRegistry *registry, const char *filename, UINTN filename_length,
    const char *key_name, UINTN key_length, BOOLEAN retention_failed) {
    static const char prefix[] = "BLS duplicate key ";
    static const char key_separator[] = " in ";
    static const char list_separator[] = "; ";
    BOOLEAN include_remote;
    const char *failure_text = 0;
    UINTN failure_length = 0;
    UINTN remote_length = 0, duplicate_length, total_length, position = 0;
    if (registry == 0 || filename == 0 || key_name == 0 || key_length == 0 ||
        filename_length > BOOT_BLS_TYPE1_FILENAME_MAX ||
        key_length > sizeof("devicetree-overlay") - 1 ||
        sizeof(prefix) - 1 > UINTPTR_MAX - key_length ||
        sizeof(prefix) - 1 + key_length >
            UINTPTR_MAX - (sizeof(key_separator) - 1) ||
        sizeof(prefix) - 1 + key_length + sizeof(key_separator) - 1 >
            UINTPTR_MAX - filename_length)
        return EFI_BAD_BUFFER_SIZE;
    include_remote = (registry->diagnostic_kinds &
                      BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON) != 0;
    if (include_remote)
        remote_length = sizeof(BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT) - 1;
    if (retention_failed) {
        failure_text = BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT;
        failure_length = sizeof(BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT) - 1;
    } else if (registry->bls_diagnostic_details_incomplete) {
        failure_text = BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT;
        failure_length = sizeof(BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT) - 1;
    }
    duplicate_length = sizeof(prefix) - 1 + key_length +
                       sizeof(key_separator) - 1 + filename_length;
    total_length = duplicate_length;
    if (include_remote) {
        if (remote_length > UINTPTR_MAX - (sizeof(list_separator) - 1) ||
            remote_length + sizeof(list_separator) - 1 >
                UINTPTR_MAX - total_length)
            return EFI_BAD_BUFFER_SIZE;
        total_length += remote_length + sizeof(list_separator) - 1;
    }
    if (failure_text != 0) {
        if (total_length > UINTPTR_MAX - (sizeof(list_separator) - 1) ||
            total_length + sizeof(list_separator) - 1 >
                UINTPTR_MAX - failure_length)
            return EFI_BAD_BUFFER_SIZE;
        total_length += sizeof(list_separator) - 1 + failure_length;
    }
    if (total_length >= sizeof(registry->last_diagnostic))
        return EFI_BAD_BUFFER_SIZE;
    if (include_remote) {
        for (UINTN i = 0; i < remote_length; i++)
            registry->last_diagnostic[position++] =
                BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT[i];
        for (UINTN i = 0; i < sizeof(list_separator) - 1; i++)
            registry->last_diagnostic[position++] = list_separator[i];
    }
    for (UINTN i = 0; i < sizeof(prefix) - 1; i++)
        registry->last_diagnostic[position++] = prefix[i];
    for (UINTN i = 0; i < key_length; i++)
        registry->last_diagnostic[position++] = key_name[i];
    for (UINTN i = 0; i < sizeof(key_separator) - 1; i++)
        registry->last_diagnostic[position++] = key_separator[i];
    for (UINTN i = 0; i < filename_length; i++)
        registry->last_diagnostic[position++] = filename[i];
    if (failure_text != 0) {
        for (UINTN i = 0; i < sizeof(list_separator) - 1; i++)
            registry->last_diagnostic[position++] = list_separator[i];
        for (UINTN i = 0; i < failure_length; i++)
            registry->last_diagnostic[position++] = failure_text[i];
    }
    registry->last_diagnostic[position] = '\0';
    return EFI_SUCCESS;
}

static void report_bls_duplicate_retention_failure(
    BootRegistry *registry, const char *filename, UINTN filename_length,
    UINT8 key_id) {
    const char *key_name = registry_bls_duplicate_key_name(key_id);
    EFI_STATUS status = key_name != 0 && filename != 0
        ? set_bls_duplicate_diagnostic(registry, filename, filename_length,
                                       key_name, text_length(key_name), 1)
        : EFI_COMPROMISED_DATA;
    if (!EFI_ERROR(status)) return;
    if ((registry->diagnostic_kinds & BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON) != 0) {
        static const char combined[] =
            BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT "; "
            BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT;
        copy_text(registry->last_diagnostic,
                  sizeof(registry->last_diagnostic), combined);
    } else {
        copy_text(registry->last_diagnostic,
                  sizeof(registry->last_diagnostic),
                  BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT);
    }
}

static EFI_STATUS note_bls_duplicate(EFI_SYSTEM_TABLE *system_table,
                                     BootRegistry *registry,
                                     const char *filename,
                                     UINTN filename_length, const UINT8 *data,
                                     UINTN data_size, UINTN key_start,
                                     UINTN key_length) {
    if (system_table == 0 || registry == 0) return EFI_INVALID_PARAMETER;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
    registry->skipped_count++;
    BOOLEAN duplicate_already_reported =
        (registry->diagnostic_kinds & BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE) != 0;
    if (registry->bls_diagnostic_details_incomplete) {
        (void)set_bls_duplicate_diagnostic(
            registry, filename, filename_length,
            (const char *)data + key_start, key_length, 0);
        return EFI_ERROR(registry->bls_diagnostic_details_status)
            ? registry->bls_diagnostic_details_status : EFI_OUT_OF_RESOURCES;
    }
    if (duplicate_already_reported) {
        EFI_STATUS status = append_bls_duplicate_details(
            system_table, registry, filename, filename_length, data,
            data_size, key_start, key_length);
        if (EFI_ERROR(status)) {
            mark_bls_diagnostic_details_incomplete(registry, status);
            (void)set_bls_duplicate_diagnostic(
                registry, filename, filename_length,
                (const char *)data + key_start, key_length, 0);
        }
        return status;
    }
    EFI_STATUS summary_status = set_bls_duplicate_diagnostic(
        registry, filename, filename_length,
        (const char *)data + key_start, key_length, 0);
    if (EFI_ERROR(summary_status)) {
        registry->diagnostic_kinds = (UINT8)(registry->diagnostic_kinds |
            BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE);
        mark_bls_diagnostic_details_incomplete(registry, summary_status);
        return summary_status;
    }
    registry->diagnostic_kinds = (UINT8)(registry->diagnostic_kinds |
        BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE);
    EFI_STATUS status = initialize_bls_diagnostic_details(system_table, registry);
    if (EFI_ERROR(status)) {
        mark_bls_diagnostic_details_incomplete(registry, status);
        (void)set_bls_duplicate_diagnostic(
            registry, filename, filename_length,
            (const char *)data + key_start, key_length, 0);
    }
    return status;
}

static BOOLEAN bls_value_has_suffix_ci(const UINT8 *data, UINTN start,
                                       UINTN end, const char *suffix) {
    UINTN suffix_length = text_length(suffix);
    if (suffix_length > end - start) return 0;
    start = end - suffix_length;
    for (UINTN i = 0; i < suffix_length; i++) {
        char value = (char)data[start + i], expected = suffix[i];
        if (value >= 'A' && value <= 'Z') value = (char)(value + ('a' - 'A'));
        if (expected >= 'A' && expected <= 'Z') expected = (char)(expected + ('a' - 'A'));
        if (value != expected) return 0;
    }
    return 1;
}

static BOOLEAN bls_path_span_valid(UINT8 *data, UINTN start, UINTN end) {
    if (data == 0 || start >= end) return 0;
    UINTN length = end - start;
    if (length == UINTPTR_MAX) return 0;
    for (UINTN i = start; i < end; i++)
        if (data[i] == '\\') return 0;
    if (data[start] == '/')
        return boot_validate_efi_path((const char *)data + start,
                                      length, 1) == EFI_SUCCESS;
    if (start == 0 ||
        (data[start - 1] != ' ' && data[start - 1] != '\t'))
        return 0;
    UINT8 separator = data[start - 1];
    data[start - 1] = '/';
    EFI_STATUS status = boot_validate_efi_path(
        (const char *)data + start - 1, length + 1, 1);
    data[start - 1] = separator;
    return status == EFI_SUCCESS;
}

static EFI_STATUS normalize_bls_path_to_efi(char **path) {
    if (path == 0 || *path == 0 || **path == '\0')
        return EFI_COMPROMISED_DATA;
    char *value = *path;
    UINTN length = text_length(value);
    if (value[0] != '/') {
        if (value[-1] != '\0' && value[-1] != ' ' && value[-1] != '\t')
            return EFI_COMPROMISED_DATA;
        if (length == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
        value--;
        value[0] = '\\';
        length++;
    } else {
        value[0] = '\\';
    }
    for (UINTN i = 1; i < length; i++)
        if (value[i] == '/') value[i] = '\\';
    *path = value;
    return EFI_SUCCESS;
}

static EFI_STATUS measure_bls_record(UINT8 *data, UINTN size,
                                    UINTN *resource_slots,
                                    UINTN *resource_path_bytes,
                                    UINTN *options_capacity,
                                    BOOLEAN *options_seen,
                                    UINTN *duplicate_key_start,
                                    UINTN *duplicate_key_length) {
    UINTN position = 0, slots = 0, paths = 0, option_bytes = 0;
    UINT16 singleton_keys = 0;
    BOOLEAN has_options = 0;
    EFI_STATUS deferred_status = EFI_SUCCESS;
    if (data == 0 || resource_slots == 0 || resource_path_bytes == 0 ||
        options_capacity == 0 || options_seen == 0 ||
        duplicate_key_start == 0 || duplicate_key_length == 0)
        return EFI_INVALID_PARAMETER;
    *duplicate_key_start = 0;
    *duplicate_key_length = 0;
    while (position < size) {
        UINTN end = position, content_end, key_start, key_end, value_start, value_end;
        UINTN ignored_units = 0;
        BOOLEAN has_nul = 0;
        BlsKey key = BLS_KEY_UNKNOWN;
        EFI_STATUS status = EFI_SUCCESS;
        while (end < size && data[end] != '\n') {
            if (data[end] == 0) has_nul = 1;
            end++;
        }
        content_end = end;
        if (content_end > position && data[content_end - 1] == '\r')
            content_end--;
        key_start = position;
        while (key_start < content_end &&
               (data[key_start] == ' ' || data[key_start] == '\t'))
            key_start++;
        if (key_start < content_end && data[key_start] != '#') {
            key_end = key_start;
            while (key_end < content_end &&
                   data[key_end] != ' ' && data[key_end] != '\t')
                key_end++;
            key = bls_key_kind(data, key_start, key_end);
            if (key >= BLS_KEY_TITLE && key <= BLS_KEY_UKI_URL) {
                UINT16 bit = (UINT16)(1U << ((UINTN)key - 1));
                if ((singleton_keys & bit) != 0) {
                    *duplicate_key_start = key_start;
                    *duplicate_key_length = key_end - key_start;
                    return EFI_COMPROMISED_DATA;
                }
                singleton_keys |= bit;
            }
        } else {
            key_end = key_start;
        }

        /* After an error, scan keys only so a duplicate is not hidden. */
        if (deferred_status == EFI_SUCCESS) {
            if (has_nul) status = EFI_COMPROMISED_DATA;
            else status = boot_utf8_to_utf16((const char *)data + position,
                                             end - position, 0, 0, &ignored_units);
            if (EFI_ERROR(status)) deferred_status = status;
        }
        if (deferred_status == EFI_SUCCESS && key_start < content_end &&
            data[key_start] != '#') {
            if (key_end == content_end) {
                deferred_status = EFI_COMPROMISED_DATA;
            } else {
                value_start = key_end;
                while (value_start < content_end &&
                       (data[value_start] == ' ' || data[value_start] == '\t'))
                    value_start++;
                value_end = content_end;
                if (key == BLS_KEY_INITRD || key == BLS_KEY_EXTRA) {
                    BOOLEAN resource = key == BLS_KEY_INITRD ||
                        bls_value_has_suffix_ci(data, value_start, value_end, ".cred") ||
                        bls_value_has_suffix_ci(data, value_start, value_end, ".sysext.raw") ||
                        bls_value_has_suffix_ci(data, value_start, value_end, ".confext.raw") ||
                        bls_value_has_suffix_ci(data, value_start, value_end, ".addon.efi");
                    UINTN length = value_end - value_start;
                    if (length == 0) status = EFI_COMPROMISED_DATA;
                    else if (resource) {
                        if (!bls_path_span_valid(data, value_start, value_end)) {
                            status = EFI_COMPROMISED_DATA;
                        } else {
                            UINTN prefix = data[value_start] == '/' ? 0 : 1;
                            if (slots == UINTPTR_MAX ||
                                length > UINTPTR_MAX - prefix - 1 ||
                                paths > UINTPTR_MAX - length - prefix - 1)
                                status = EFI_BAD_BUFFER_SIZE;
                            else {
                                slots++;
                                paths += length + prefix + 1;
                            }
                        }
                    }
                } else if (key == BLS_KEY_EFI || key == BLS_KEY_UKI ||
                           key == BLS_KEY_LINUX) {
                    if (!bls_path_span_valid(data, value_start, value_end))
                        status = EFI_COMPROMISED_DATA;
                } else if (key == BLS_KEY_OPTIONS) {
                    UINTN length = value_end - value_start;
                    has_options = 1;
                    if (length != 0) {
                        UINTN separator = option_bytes != 0 ? 1 : 0;
                        if (separator > UINTPTR_MAX - option_bytes ||
                            length > UINTPTR_MAX - option_bytes - separator)
                            status = EFI_BAD_BUFFER_SIZE;
                        else option_bytes += separator + length;
                    }
                } else if (key == BLS_KEY_DEVICETREE ||
                           key == BLS_KEY_DEVICETREE_OVERLAY) {
                    status = EFI_UNSUPPORTED;
                }
                if (EFI_ERROR(status)) deferred_status = status;
            }
        }
        position = end < size ? end + 1 : end;
    }
    if (EFI_ERROR(deferred_status)) return deferred_status;
    if (has_options) {
        if (option_bytes == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
        option_bytes++;
    }
    *resource_slots = slots;
    *resource_path_bytes = paths;
    *options_capacity = option_bytes;
    *options_seen = has_options;
    return EFI_SUCCESS;
}

static EFI_STATUS append_bls_resource(BlsRecord *record,
                                      BootTargetResourceType type,
                                      BootExtraKind kind, char *path,
                                      UINTN length) {
    if (record == 0 || path == 0 || record->resources == 0 ||
        length == UINTPTR_MAX || path[length] != '\0' ||
        record->resource_count >= record->resource_capacity)
        return EFI_COMPROMISED_DATA;
    UINTN prefix = path[0] == '/' ? 0 : 1;
    if (length > UINTPTR_MAX - prefix - 1)
        return EFI_BAD_BUFFER_SIZE;
    UINTN stored_length = length + prefix;
    if (record->resource_path_bytes > record->resource_path_capacity ||
        stored_length >= record->resource_path_capacity ||
        stored_length + 1 >
            record->resource_path_capacity - record->resource_path_bytes)
        return EFI_COMPROMISED_DATA;
    char *path_storage = (char *)record->storage +
                         record->resource_capacity * sizeof(BootTargetResource);
    char *stored_path = path_storage + record->resource_path_bytes;
    if (prefix != 0) stored_path[0] = '\\';
    for (UINTN i = 0; i < length; i++)
        stored_path[prefix + i] = path[i] == '/' ? '\\' : path[i];
    stored_path[stored_length] = '\0';
    record->resources[record->resource_count++] = (BootTargetResource){
        .path = stored_path,
        .kind = kind,
        .type = type
    };
    record->resource_path_bytes += stored_length + 1;
    return EFI_SUCCESS;
}

/* measure_bls_record validates path spans before this pass normalizes them. */
static EFI_STATUS parse_bls(EFI_SYSTEM_TABLE *system_table,
                            BootRegistry *registry, UINT8 *data,
                            UINTN size, BlsRecord *record,
                            UINTN *duplicate_key_start,
                            UINTN *duplicate_key_length) {
    char *text = (char *)data;
    UINTN position = 0, resource_slots = 0, resource_path_bytes = 0;
    UINTN options_capacity = 0, resource_array_bytes = 0, allocation_size = 0;
    BOOLEAN options_seen = 0;
    EFI_STATUS status;
    if (record == 0 || data == 0)
        return EFI_INVALID_PARAMETER;
    *record = (BlsRecord){0};
    record->options = empty_bls_options;
    status = measure_bls_record(data, size, &resource_slots,
                                &resource_path_bytes, &options_capacity,
                                &options_seen, duplicate_key_start,
                                duplicate_key_length);
    if (EFI_ERROR(status)) return status;
    if (resource_slots > UINTPTR_MAX / sizeof(BootTargetResource))
        return EFI_BAD_BUFFER_SIZE;
    resource_array_bytes = resource_slots * sizeof(BootTargetResource);
    if (resource_array_bytes > UINTPTR_MAX - resource_path_bytes)
        return EFI_BAD_BUFFER_SIZE;
    allocation_size = resource_array_bytes + resource_path_bytes;
    if (allocation_size != 0) {
        record->storage = alloc_pool(system_table, registry, allocation_size, &status);
        if (EFI_ERROR(status)) return status;
        if (resource_slots != 0) record->resources = record->storage;
        record->resource_capacity = resource_slots;
        record->resource_path_capacity = resource_path_bytes;
    }
    if (options_seen && options_capacity > 1) {
        record->options_storage = alloc_pool(system_table, registry,
                                             options_capacity, &status);
        if (EFI_ERROR(status)) return status;
        record->options = record->options_storage;
        record->options_capacity = options_capacity;
        record->options[0] = '\0';
    } else if (options_seen) {
        record->options_capacity = 1;
    }
    /* read_file() provides size + 1 writable bytes; parse the owned buffer in place. */
    text[size] = '\0';
    while (position < size) {
        UINTN end = position;
        UINTN line_end_offset;
        char *line;
        while (end < size && text[end] != '\n') end++;
        line_end_offset = end;
        if (end < size) text[end++] = '\0';
        line = text + position;
        while (*line == ' ' || *line == '\t') line++;
        char *line_end = text + line_end_offset;
        if (line_end > text + position && line_end[-1] == '\r')
            *--line_end = '\0';
        position = end;
        if (line >= line_end || *line == '#') continue;
        char *value = line;
        while (value < line_end && *value != ' ' && *value != '\t') value++;
        if (value == line_end) return EFI_COMPROMISED_DATA;
        *value++ = '\0';
        while (value < line_end && (*value == ' ' || *value == '\t')) value++;
        UINTN value_length = (UINTN)(line_end - value);
        if (text_equal(line, "title")) {
            if (record->title_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            record->title = value;
            record->title_seen = 1;
        } else if (text_equal(line, "efi")) {
            if (record->efi_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            status = normalize_bls_path_to_efi(&value);
            if (EFI_ERROR(status)) return status;
            record->efi = value;
            record->efi_seen = 1;
        } else if (text_equal(line, "uki")) {
            if (record->uki_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            status = normalize_bls_path_to_efi(&value);
            if (EFI_ERROR(status)) return status;
            record->uki = value;
            record->uki_seen = 1;
        } else if (text_equal(line, "linux")) {
            if (record->linux_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            status = normalize_bls_path_to_efi(&value);
            if (EFI_ERROR(status)) return status;
            record->linux = value;
            record->linux_seen = 1;
        } else if (text_equal(line, "initrd")) {
            if (value_length == 0 ||
                EFI_ERROR(append_bls_resource(record, BOOT_TARGET_RESOURCE_INITRD,
                                               BOOT_EXTRA_CREDENTIAL, value,
                                               value_length)))
                return EFI_COMPROMISED_DATA;
            record->initrd_count++;
        } else if (text_equal(line, "extra")) {
            BootExtraKind kind;
            if (value_length == 0) return EFI_COMPROMISED_DATA;
            if (text_has_suffix_ci(value, ".cred")) kind = BOOT_EXTRA_CREDENTIAL;
            else if (text_has_suffix_ci(value, ".sysext.raw")) kind = BOOT_EXTRA_SYSEXT;
            else if (text_has_suffix_ci(value, ".confext.raw")) kind = BOOT_EXTRA_CONFEXT;
            else if (text_has_suffix_ci(value, ".addon.efi")) kind = BOOT_EXTRA_UKI_ADDON;
            else {
                /* UAPI.1 requires unknown future resource suffixes to be ignored. */
                record->ignored_extension_count++;
                continue;
            }
            if (EFI_ERROR(append_bls_resource(record, BOOT_TARGET_RESOURCE_EXTRA,
                                              kind, value, value_length)))
                return EFI_COMPROMISED_DATA;
            if (kind == BOOT_EXTRA_UKI_ADDON) record->has_uki_addon = 1;
            record->extra_count++;
        } else if (text_equal(line, "options")) {
            if (!append_bls_options(record, value, value_length))
                return EFI_COMPROMISED_DATA;
        } else if (text_equal(line, "architecture")) {
            if (record->architecture_status != 0 || value_length == 0)
                return EFI_COMPROMISED_DATA;
            record->architecture_status = text_equal_ci(value, "x64")
                ? BLS_ARCHITECTURE_SUPPORTED : BLS_ARCHITECTURE_UNSUPPORTED;
        } else if (text_equal(line, "version")) {
            if (record->version_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            record->version = value;
            record->version_seen = 1;
        } else if (text_equal(line, "sort-key")) {
            if (record->sort_key_seen || value_length == 0) return EFI_COMPROMISED_DATA;
            record->sort_key = value;
            record->sort_key_seen = 1;
        } else if (text_equal(line, "machine-id")) {
            if (record->machine_id_seen || value_length != 32)
                return EFI_COMPROMISED_DATA;
            for (UINTN i = 0; i < 32; i++)
                if (!((value[i] >= '0' && value[i] <= '9') ||
                      (value[i] >= 'a' && value[i] <= 'f'))) return EFI_COMPROMISED_DATA;
            copy_text(record->machine_id, sizeof(record->machine_id), value);
            record->machine_id_seen = 1;
        } else if (text_equal(line, "profile")) {
            if (record->profile_seen ||
                !parse_profile_number(value, value_length, &record->profile_index))
                return EFI_COMPROMISED_DATA;
            record->profile_seen = 1;
        } else if (text_equal(line, "devicetree") ||
                   text_equal(line, "devicetree-overlay")) {
            return EFI_UNSUPPORTED;
        } else if (text_equal(line, "uki-url")) {
            if (record->uki_url_seen || value_length == 0)
                return EFI_COMPROMISED_DATA;
            record->uki_url = value;
            record->uki_url_length = value_length;
            record->uki_url_seen = 1;
        } else {
            /* BLS permits forward-compatible non-critical extension keys. */
            record->ignored_extension_count++;
        }
    }
    UINTN image_keys = (UINTN)record->efi_seen + (UINTN)record->uki_seen +
                       (UINTN)record->uki_url_seen;
    if (image_keys > 1) return EFI_COMPROMISED_DATA;
    if (record->profile_seen && !record->uki_seen && !record->uki_url_seen)
        return EFI_COMPROMISED_DATA;
    if (image_keys != 0 &&
        (record->linux_seen || record->initrd_count != 0))
        return EFI_COMPROMISED_DATA;
    /* A valid Linux image does not require an initrd or an options directive. */
    if (!record->linux_seen && record->initrd_count != 0) return EFI_COMPROMISED_DATA;
    if (record->architecture_status == BLS_ARCHITECTURE_UNSUPPORTED)
        return EFI_UNSUPPORTED;
    return EFI_SUCCESS;
}

static EFI_STATUS validate_x64_efi_application(EFI_HANDLE image_handle,
                                                EFI_SYSTEM_TABLE *system_table,
                                                BootRegistry *registry, EFI_HANDLE handle,
                                                const char *path,
                                                BOOLEAN require_linux_header) {
    EFI_STATUS status;
    EFI_FILE_PROTOCOL *file = 0;
    UINT64 file_size = 0, section_offset;
    UINT8 dos[64], header[24], optional[70];
    UINT8 *sections = 0;
    void *section_workspace = 0;
    UINT8 linux_header[6];
    UINT32 pe_offset;
    UINT16 count, optional_size;
    UINTN section_bytes;
    status = open_target(image_handle, system_table, registry, handle, path,
                         &file, 0);
    if (EFI_ERROR(status)) return status;
    if (file->Read == 0 || file->SetPosition == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    status = get_file_size(system_table, registry, file, &file_size);
    if (EFI_ERROR(status)) goto done;
    if (file_size < sizeof(dos)) { status = EFI_BAD_BUFFER_SIZE; goto done; }
    status = read_exact_file(file, dos, sizeof(dos));
    if (status != EFI_SUCCESS) goto done;
    if (dos[0] != 'M' || dos[1] != 'Z') {
        status = EFI_LOAD_ERROR;
        goto done;
    }
    pe_offset = read_u32(dos + 0x3C);
    if ((UINT64)pe_offset + sizeof(header) > file_size) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    status = normalize_service_status(file->SetPosition(file, pe_offset));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, header, sizeof(header));
    if (status != EFI_SUCCESS) goto done;
    if (header[0] != 'P' ||
        header[1] != 'E' || header[2] != 0 || header[3] != 0 ||
        read_u16(header + 4) != 0x8664) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    count = read_u16(header + 6);
    optional_size = read_u16(header + 20);
    if (count == 0 || optional_size < sizeof(optional) ||
        (UINT64)pe_offset + sizeof(header) + optional_size > file_size) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    status = normalize_service_status(file->SetPosition(file,
                                      (UINT64)pe_offset + sizeof(header)));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, optional, sizeof(optional));
    if (status != EFI_SUCCESS) goto done;
    if (read_u16(optional) != 0x20B ||
        read_u16(optional + 68) != 10) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    section_offset = (UINT64)pe_offset + sizeof(header) + optional_size;
    if (section_offset > file_size || (UINT64)count * 40 > file_size - section_offset) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if ((UINTN)count > UINTPTR_MAX / 40) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    section_bytes = (UINTN)count * 40;
    section_workspace = alloc_pool(system_table, registry, section_bytes, &status);
    if (EFI_ERROR(status)) goto done;
    sections = section_workspace;
    status = normalize_service_status(file->SetPosition(file, section_offset));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, sections, section_bytes);
    if (status != EFI_SUCCESS) goto done;
    for (UINTN i = 0; i < count; i++) {
        UINT8 *section = sections + i * 40;
        UINT32 raw_size = read_u32(section + 16), raw_offset = read_u32(section + 20);
        if (raw_offset > file_size || raw_size > file_size - raw_offset) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
    }
    if (require_linux_header) {
        /* A Type 1 `linux` target must be a Linux bzImage, not just any EFI app. */
        status = normalize_service_status(file->SetPosition(file, 0x202));
        if (status != EFI_SUCCESS) goto done;
        status = read_exact_file(file, linux_header, sizeof(linux_header));
        if (status != EFI_SUCCESS) goto done;
        if (
            linux_header[0] != 'H' || linux_header[1] != 'd' ||
            linux_header[2] != 'r' || linux_header[3] != 'S' ||
            read_u16(linux_header + 4) < 0x020A) {
            status = EFI_UNSUPPORTED;
            goto done;
        }
    }
    status = EFI_SUCCESS;
done:
    if (section_workspace != 0) {
        BOOLEAN transferred;
        EFI_STATUS cleanup_status = release_pool(system_table, registry,
                                                 section_workspace, &transferred);
        if (transferred) section_workspace = 0;
        if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
            status = cleanup_status;
    }
    {
        EFI_STATUS close_status = close_file_handle(registry, &file);
        if (status == EFI_SUCCESS && close_status != EFI_SUCCESS)
            status = close_status;
    }
    return status;
}

static EFI_STATUS parse_metadata_value(UINT8 *source, UINTN size,
                                      char **value, BOOLEAN ascii_only,
                                      UINTN *value_length) {
    UINTN start = 0, end = size, out;
    UINT8 quote = 0;
    UINTN utf16_units = 0;
    EFI_STATUS status;
    if (source == 0 || value == 0) return EFI_INVALID_PARAMETER;
    while (start < end && (source[start] == ' ' || source[start] == '\t')) start++;
    while (end > start && (source[end - 1] == ' ' || source[end - 1] == '\t' || source[end - 1] == '\r')) end--;
    if (start < end && (source[start] == '\'' || source[start] == '"')) {
        quote = source[start++];
        if (end <= start || source[end - 1] != quote)
            return EFI_COMPROMISED_DATA;
        end--;
    }
    out = start;
    for (UINTN i = start; i < end; i++) {
        UINT8 c = source[i];
        if (quote == '"' && c == '\\') {
            if (++i >= end) return EFI_COMPROMISED_DATA;
            c = source[i];
        }
        if (c < 32 || c == 0 || c == 0x7F) return EFI_COMPROMISED_DATA;
        if (ascii_only && c > 0x7F) return EFI_COMPROMISED_DATA;
        source[out++] = c;
    }
    source[out] = 0;
    if (!ascii_only) {
        status = boot_utf8_to_utf16((const char *)source + start, out - start,
                                   0, 0, &utf16_units);
        if (EFI_ERROR(status)) return EFI_COMPROMISED_DATA;
    }
    *value = (char *)source + start;
    if (value_length != 0) *value_length = out - start;
    return EFI_SUCCESS;
}

static EFI_STATUS osrelease_assign(UkiMetadata *metadata, const UINT8 *key,
                                  UINTN key_size, UINT8 *value,
                                  UINTN value_size) {
    char **destination = 0;
#define OSREL_FIELD(name, field) \
    if (key_size == sizeof(name) - 1 && bytes_equal(key, (const UINT8 *)(name), sizeof(name) - 1)) { \
        destination = &metadata->field; \
    }
    OSREL_FIELD("PRETTY_NAME", pretty_name)
    else OSREL_FIELD("IMAGE_ID", image_id)
    else OSREL_FIELD("NAME", name)
    else OSREL_FIELD("ID", id)
    else OSREL_FIELD("IMAGE_VERSION", image_version)
    else OSREL_FIELD("VERSION", version)
    else OSREL_FIELD("VERSION_ID", version_id)
    else OSREL_FIELD("BUILD_ID", build_id)
#undef OSREL_FIELD
    if (destination == 0) return EFI_SUCCESS;
    return parse_metadata_value(value, value_size, destination, 0, 0);
}

static EFI_STATUS parse_osrelease_metadata(UINT8 *data, UINTN size,
                                           UkiMetadata *metadata) {
    UINTN position = 0;
    while (position < size) {
        UINTN end = position, equals = position;
        while (end < size && data[end] != '\n' && data[end] != 0) end++;
        while (equals < end && data[equals] != '=') equals++;
        if (equals < end && equals > position) {
            EFI_STATUS status = osrelease_assign(metadata, data + position,
                                                 equals - position,
                                                 data + equals + 1,
                                                 end - equals - 1);
            if (EFI_ERROR(status)) return status;
        }
        position = end + 1;
    }
    return EFI_SUCCESS;
}

static const char *uki_display_name(const UkiMetadata *metadata);

static BOOLEAN pe_section_name_is(const UINT8 name[8], const char *expected) {
    UINTN length = text_length(expected);
    if (length > 8) return 0;
    for (UINTN i = 0; i < 8; i++) {
        UINT8 byte = i < length ? (UINT8)expected[i] : 0;
        if (name[i] != byte) return 0;
    }
    return 1;
}

static BOOLEAN uki_collect_section_indices(const UINT8 *sections, UINTN start, UINTN end,
                                           UINTN *linux_index, UINTN *osrel_index,
                                           UINTN *cmdline_index) {
    for (UINTN i = start; i < end; i++) {
        const UINT8 *section = sections + i * 40;
        UINTN *slot = 0;
        if (pe_section_name_is(section, ".linux")) slot = linux_index;
        else if (pe_section_name_is(section, ".osrel")) slot = osrel_index;
        else if (pe_section_name_is(section, ".cmdline")) slot = cmdline_index;
        if (slot != 0) {
            if (*slot != UINT64_MAX) return 0;
            *slot = i;
        }
    }
    return 1;
}

static EFI_STATUS read_pe_section(EFI_FILE_PROTOCOL *file,
                                  const UINT8 *section, UINT64 file_size,
                                  UINT8 *buffer, UINTN buffer_capacity,
                                  UINTN *read_size) {
    UINT32 raw_size, raw_offset;
    EFI_STATUS status;
    if (file == 0 || section == 0 || buffer == 0 || read_size == 0)
        return EFI_INVALID_PARAMETER;
    raw_size = read_u32(section + 16);
    raw_offset = read_u32(section + 20);
    *read_size = 0;
    if (raw_size == 0 || raw_offset > file_size ||
        raw_size > file_size - raw_offset ||
        (UINTN)raw_size >= buffer_capacity)
        return EFI_COMPROMISED_DATA;
    status = normalize_service_status(file->SetPosition(file, raw_offset));
    if (status != EFI_SUCCESS) return status;
    status = read_exact_file(file, buffer, raw_size);
    if (EFI_ERROR(status)) return status;
    buffer[raw_size] = 0;
    *read_size = raw_size;
    return EFI_SUCCESS;
}

static EFI_STATUS parse_profile_metadata(UINT8 *data, UINTN size,
                                         UkiMetadata *metadata) {
    UINTN position = 0;
    while (position < size) {
        UINTN end = position, next_position, cursor;
        while (end < size && data[end] != '\n' && data[end] != 0) end++;
        next_position = end < size ? end + 1 : end;
        if (end > position && data[end - 1] == '\r') end--;
        cursor = position;
        while (cursor < end) {
            UINTN key_start, key_size, value_start, value_end;
            char **destination = 0;
            char *parsed_value = 0;
            UINTN parsed_length = 0;
            UINT8 quote = 0;
            while (cursor < end && (data[cursor] == ' ' || data[cursor] == '\t'))
                cursor++;
            if (cursor == end || data[cursor] == '#') break;

            key_start = cursor;
            while (cursor < end && data[cursor] != '=' &&
                   data[cursor] != ' ' && data[cursor] != '\t')
                cursor++;
            if (cursor == key_start || cursor == end || data[cursor] != '=')
                return EFI_COMPROMISED_DATA;
            key_size = cursor - key_start;
            for (UINTN i = key_start; i < cursor; i++)
                if (data[i] < 0x21 || data[i] > 0x7E)
                    return EFI_COMPROMISED_DATA;
            if (key_size == 2 && bytes_equal(data + key_start,
                                             (const UINT8 *)"ID", 2)) {
                destination = &metadata->profile_id;
                if (metadata->profile_id != 0) return EFI_COMPROMISED_DATA;
            } else if (key_size == 5 && bytes_equal(data + key_start,
                                                    (const UINT8 *)"TITLE", 5)) {
                destination = &metadata->profile_title;
            }

            value_start = ++cursor;
            if (cursor < end && (data[cursor] == '\'' || data[cursor] == '"')) {
                quote = data[cursor++];
                BOOLEAN closed = 0;
                while (cursor < end) {
                    if (quote == '"' && data[cursor] == '\\') {
                        if (cursor + 1 >= end) return EFI_COMPROMISED_DATA;
                        cursor += 2;
                    } else if (data[cursor] == quote) {
                        cursor++;
                        closed = 1;
                        break;
                    } else {
                        cursor++;
                    }
                }
                if (!closed || (cursor < end && data[cursor] != ' ' &&
                                data[cursor] != '\t'))
                    return EFI_COMPROMISED_DATA;
                value_end = cursor;
            } else {
                while (cursor < end && data[cursor] != ' ' && data[cursor] != '\t')
                    cursor++;
                value_end = cursor;
            }

            UINTN next_assignment = cursor;
            while (next_assignment < end &&
                   (data[next_assignment] == ' ' || data[next_assignment] == '\t'))
                next_assignment++;
            EFI_STATUS status = parse_metadata_value(data + value_start,
                value_end - value_start, &parsed_value,
                destination == &metadata->profile_id, &parsed_length);
            if (EFI_ERROR(status)) return status;
            if (destination != 0) *destination = parsed_value;
            if (destination == &metadata->profile_id) {
                if (parsed_length == 0) return EFI_COMPROMISED_DATA;
                metadata->profile_id_length = parsed_length;
            }
            cursor = next_assignment;
        }
        position = next_position;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS release_uki_metadata(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry,
                                       UkiMetadata *metadata) {
    if (metadata == 0) return EFI_INVALID_PARAMETER;
    EFI_STATUS status = release_transient_pool(system_table, registry,
                                               (void **)&metadata->storage);
    metadata->profile_id = 0;
    metadata->profile_id_length = 0;
    metadata->profile_title = 0;
    metadata->pretty_name = 0;
    metadata->image_id = 0;
    metadata->name = 0;
    metadata->id = 0;
    metadata->image_version = 0;
    metadata->version = 0;
    metadata->version_id = 0;
    metadata->build_id = 0;
    return status;
}

static EFI_STATUS pe_sections(EFI_HANDLE image_handle,
                              EFI_SYSTEM_TABLE *system_table,
                              BootRegistry *registry,
                              EFI_HANDLE handle,
                              const char *path, UINT32 requested_profile,
                              UINT32 *profile_count, BOOLEAN *has_linux,
                              UkiMetadata *metadata) {
    EFI_STATUS status;
    EFI_STATUS close_status;
    EFI_FILE_PROTOCOL *file = 0;
    UINT64 file_size = 0;
    UINT8 dos[64], pe[24], optional[64];
    UINT8 *sections = 0;
    UINTN *profile_markers = 0;
    void *section_workspace = 0;
    UINTN section_bytes = 0;
    UINTN workspace_bytes = 0;
    UINT32 pe_offset;
    UINT16 count, optional_size;
    UINT64 section_offset;
    UINT32 image_size;
    UINTN marker_count = 0;
    UINTN none = UINT64_MAX;
    UINT8 *profile_data = 0, *osrel_data = 0;
    UINTN profile_data_size = 0;
    UINTN profile_storage_size = 0, osrel_storage_size = 0;
    *has_linux = 0;
    *profile_count = 0;
    *metadata = (UkiMetadata){0};
    status = open_target(image_handle, system_table, registry, handle, path,
                         &file, 0);
    if (EFI_ERROR(status)) return status;
    if (file->Read == 0 || file->SetPosition == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    status = get_file_size(system_table, registry, file, &file_size);
    if (status != EFI_SUCCESS) goto done;
    if (file_size < sizeof(dos)) { status = EFI_BAD_BUFFER_SIZE; goto done; }
    status = read_exact_file(file, dos, sizeof(dos));
    if (status != EFI_SUCCESS) goto done;
    if (dos[0] != 'M' || dos[1] != 'Z') {
        status = EFI_LOAD_ERROR;
        goto done;
    }
    pe_offset = read_u32(dos + 0x3C);
    if ((UINT64)pe_offset > file_size || sizeof(pe) > file_size - pe_offset) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    status = normalize_service_status(file->SetPosition(file, pe_offset));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, pe, sizeof(pe));
    if (status != EFI_SUCCESS) goto done;
    if (pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0) {
        status = EFI_LOAD_ERROR;
        goto done;
    }
    count = read_u16(pe + 6);
    optional_size = read_u16(pe + 20);
    if (read_u16(pe + 4) != UINT16_C(0x8664) || count == 0 ||
        optional_size < sizeof(optional)) { status = EFI_UNSUPPORTED; goto done; }
    status = normalize_service_status(file->SetPosition(file,
                                      (UINT64)pe_offset + sizeof(pe)));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, optional, sizeof(optional));
    if (status != EFI_SUCCESS) goto done;
    if (read_u16(optional) != UINT16_C(0x20B)) {
        status = EFI_LOAD_ERROR;
        goto done;
    }
    image_size = read_u32(optional + 56);
    if (image_size == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    section_offset = (UINT64)pe_offset + sizeof(pe) + optional_size;
    if (section_offset > file_size || (UINT64)count * 40 > file_size - section_offset) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if ((UINTN)count > UINTPTR_MAX / 40) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    section_bytes = (UINTN)count * 40;
    if ((UINTN)count > (UINTPTR_MAX - section_bytes) / sizeof(UINTN)) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    workspace_bytes = section_bytes + (UINTN)count * sizeof(UINTN);
    section_workspace = alloc_pool(system_table, registry, workspace_bytes, &status);
    if (EFI_ERROR(status)) goto done;
    sections = section_workspace;
    profile_markers = (UINTN *)((UINT8 *)section_workspace + section_bytes);
    status = normalize_service_status(file->SetPosition(file, section_offset));
    if (status != EFI_SUCCESS) goto done;
    status = read_exact_file(file, sections, (UINTN)count * 40);
    if (status != EFI_SUCCESS) goto done;
    for (UINTN i = 0; i < count; i++) {
        UINT8 *section = sections + i * 40;
        UINT32 virtual_size = read_u32(section + 8), virtual_address = read_u32(section + 12);
        UINT32 raw_size = read_u32(section + 16), raw_offset = read_u32(section + 20);
        if ((raw_size != 0 && (raw_offset > file_size || raw_size > file_size - raw_offset)) ||
            virtual_address > image_size || virtual_size > image_size - virtual_address) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        if (pe_section_name_is(section, ".profile")) {
            profile_markers[marker_count++] = i;
        }
    }
    *profile_count = marker_count == 0 ? 1 : (UINT32)marker_count;
    if (requested_profile >= *profile_count) { status = EFI_NOT_FOUND; goto done; }

    UINTN base_linux = none, base_osrel = none, base_cmdline = none;
    UINTN base_end = marker_count == 0 ? count : profile_markers[0];
    if (!uki_collect_section_indices(sections, 0, base_end,
                                     &base_linux, &base_osrel, &base_cmdline)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINTN linux_index = base_linux, osrel_index = base_osrel, cmdline_index = base_cmdline;
    if (marker_count != 0) {
        UINTN start = profile_markers[requested_profile];
        UINTN end = requested_profile + 1 < marker_count ? profile_markers[requested_profile + 1] : count;
        UINTN profile_linux = none, profile_osrel = none, profile_cmdline = none;
        if (!uki_collect_section_indices(sections, start + 1, end,
                                         &profile_linux, &profile_osrel, &profile_cmdline)) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        if (profile_linux != none) linux_index = profile_linux;
        if (profile_osrel != none) osrel_index = profile_osrel;
        if (profile_cmdline != none) cmdline_index = profile_cmdline;
        profile_data_size = read_u32(sections + start * 40 + 16);
    }
    if (linux_index == none || osrel_index == none) { status = EFI_UNSUPPORTED; goto done; }

    /* A Linux EFI-stub kernel carries the x86 boot-protocol signatures in .linux. */
    {
        UINT8 linux_signature[8];
        const UINT8 *linux_section = sections + linux_index * 40;
        UINT32 raw_size = read_u32(linux_section + 16);
        UINT32 raw_offset = read_u32(linux_section + 20);
        if (raw_size < 0x206 || raw_offset > file_size || raw_size > file_size - raw_offset) {
            status = EFI_UNSUPPORTED;
            goto done;
        }
        status = normalize_service_status(file->SetPosition(file,
                                          (UINT64)raw_offset + 0x1FE));
        if (status != EFI_SUCCESS) goto done;
        status = read_exact_file(file, linux_signature, sizeof(linux_signature));
        if (status != EFI_SUCCESS) goto done;
        if (
            linux_signature[0] != 0x55 || linux_signature[1] != 0xAA ||
            linux_signature[4] != 'H' || linux_signature[5] != 'd' ||
            linux_signature[6] != 'r' || linux_signature[7] != 'S') {
            status = EFI_UNSUPPORTED;
            goto done;
        }
        *has_linux = 1;
    }

    {
        UINTN osrel_size = 0;
        UINT32 osrel_raw_size = read_u32(sections + osrel_index * 40 + 16);
        if (osrel_raw_size == 0 || (UINTN)osrel_raw_size == UINTPTR_MAX ||
            (marker_count != 0 &&
             (profile_data_size == 0 || (UINTN)profile_data_size == UINTPTR_MAX))) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        profile_storage_size = marker_count == 0 ? 0 : profile_data_size + 1;
        osrel_storage_size = (UINTN)osrel_raw_size + 1;
        if (profile_storage_size > UINTPTR_MAX - osrel_storage_size) {
            status = EFI_BAD_BUFFER_SIZE;
            goto done;
        }
        UINTN metadata_storage_size = profile_storage_size + osrel_storage_size;
        metadata->storage = alloc_pool(system_table, registry,
                                      metadata_storage_size, &status);
        if (EFI_ERROR(status)) goto done;
        profile_data = marker_count == 0 ? 0 : metadata->storage;
        osrel_data = metadata->storage + profile_storage_size;
        if (profile_data != 0) {
            status = read_pe_section(file,
                                     sections + profile_markers[requested_profile] * 40,
                                     file_size, profile_data,
                                     profile_storage_size, &profile_data_size);
            if (EFI_ERROR(status)) goto done;
            status = parse_profile_metadata(profile_data, profile_data_size,
                                            metadata);
            if (EFI_ERROR(status)) goto done;
        }
        status = read_pe_section(file, sections + osrel_index * 40, file_size,
                                 osrel_data, osrel_storage_size, &osrel_size);
        if (EFI_ERROR(status)) goto done;
        status = parse_osrelease_metadata(osrel_data, osrel_size, metadata);
        if (EFI_ERROR(status)) goto done;
    }
    if (uki_display_name(metadata)[0] == '\0') { status = EFI_COMPROMISED_DATA; goto done; }
    (void)cmdline_index;
    status = EFI_SUCCESS;
done:
    if (section_workspace != 0) {
        BOOLEAN transferred;
        EFI_STATUS cleanup_status = release_pool(system_table, registry,
                                                 section_workspace, &transferred);
        if (transferred) section_workspace = 0;
        if (status == EFI_SUCCESS && EFI_ERROR(cleanup_status))
            status = cleanup_status;
    }
    close_status = close_file_handle(registry, &file);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS)
        status = close_status;
    if (EFI_ERROR(status))
        (void)release_uki_metadata(system_table, registry, metadata);
    return status;
}

static BOOLEAN parse_boot_counter(const char *stem, UINTN length,
                                  UINTN *left_offset,
                                  UINTN *left_width, UINTN *done_offset,
                                  UINTN *done_width, UINTN *counter_offset) {
    UINTN plus = length;
    UINTN position;
    if (left_offset == 0 || left_width == 0 || done_offset == 0 ||
        done_width == 0 || counter_offset == 0) return 0;
    *left_offset = *left_width = *done_offset = *done_width = *counter_offset = 0;
    for (UINTN i = 0; i < length; i++) if (stem[i] == '+') plus = i;
    if (plus == length) return 0;
    position = plus + 1;
    UINTN digits = position;
    *left_offset = position;
    while (position < length && stem[position] >= '0' && stem[position] <= '9') {
        position++;
    }
    if (position == digits) return 0;
    *left_width = position - digits;
    if (position < length && stem[position] == '-') {
        position++;
        digits = position;
        *done_offset = position;
        while (position < length && stem[position] >= '0' && stem[position] <= '9') {
            position++;
        }
        if (position == digits) return 0;
        *done_width = position - digits;
    }
    if (position != length) return 0;
    *counter_offset = plus;
    return 1;
}

static BOOLEAN filename_identity(const char *filename, UINTN filename_length,
                                 const char *suffix, const char **stable_stem,
                                 UINTN *stable_stem_length,
                                 BOOLEAN *has_boot_count, UINTN *left_offset,
                                 UINTN *left_width, UINTN *done_offset,
                                 UINTN *done_width) {
    UINTN stem_size, counter_offset = 0;
    UINTN suffix_size = text_length(suffix);
    if (filename == 0 || stable_stem == 0 || stable_stem_length == 0 ||
        has_boot_count == 0 || left_offset == 0 || left_width == 0 ||
        done_offset == 0 || done_width == 0 || filename_length <= suffix_size)
        return 0;
    *has_boot_count = 0;
    *left_offset = *left_width = *done_offset = *done_width = 0;
    for (UINTN i = 0; i < suffix_size; i++) {
        char a = filename[filename_length - suffix_size + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return 0;
    }
    stem_size = filename_length - suffix_size;
    *has_boot_count = parse_boot_counter(filename, stem_size,
                                         left_offset, left_width,
                                         done_offset, done_width, &counter_offset);
    if (*has_boot_count) stem_size = counter_offset;
    *stable_stem = filename;
    *stable_stem_length = stem_size;
    return 1;
}

static BOOLEAN set_boot_count_location(BootTarget *target,
                                       const char *boot_count_path,
                                       UINTN path_length,
                                       const char *filename,
                                       UINTN filename_length,
                                       UINTN left_offset, UINTN left_width,
                                       UINTN done_offset, UINTN done_width) {
    UINTN prefix_length;
    if (target == 0 || boot_count_path == 0 || filename == 0) return 0;
    target->boot_count_left_offset = 0;
    target->boot_count_left_width = 0;
    target->boot_count_done_offset = 0;
    target->boot_count_done_width = 0;
    if (!target->has_boot_count) return 1;
    if (filename_length > path_length || left_width == 0 ||
        left_offset > filename_length || left_width > filename_length - left_offset ||
        (done_width != 0 &&
         (done_offset > filename_length || done_width > filename_length - done_offset)))
        return 0;
    prefix_length = path_length - filename_length;
    for (UINTN i = 0; i < filename_length; i++)
        if (boot_count_path[prefix_length + i] != filename[i]) return 0;
    if (left_offset > UINTPTR_MAX - prefix_length ||
        (done_width != 0 && done_offset > UINTPTR_MAX - prefix_length))
        return 0;
    target->boot_count_left_offset = prefix_length + left_offset;
    target->boot_count_left_width = left_width;
    target->boot_count_done_offset = done_width == 0 ? 0
        : prefix_length + done_offset;
    target->boot_count_done_width = done_width;
    return 1;
}

static const char *uki_display_name(const UkiMetadata *metadata) {
    if (metadata->pretty_name != 0 && metadata->pretty_name[0] != '\0') return metadata->pretty_name;
    if (metadata->image_id != 0 && metadata->image_id[0] != '\0') return metadata->image_id;
    if (metadata->name != 0 && metadata->name[0] != '\0') return metadata->name;
    if (metadata->id != 0 && metadata->id[0] != '\0') return metadata->id;
    return "";
}

static const char *uki_version(const UkiMetadata *metadata) {
    if (metadata->image_version != 0 && metadata->image_version[0] != '\0') return metadata->image_version;
    if (metadata->version != 0 && metadata->version[0] != '\0') return metadata->version;
    if (metadata->version_id != 0 && metadata->version_id[0] != '\0') return metadata->version_id;
    return metadata->build_id == 0 ? "" : metadata->build_id;
}

static const char *uki_sort_key(const UkiMetadata *metadata) {
    if (metadata->image_id != 0 && metadata->image_id[0] != '\0') return metadata->image_id;
    return metadata->id == 0 ? "" : metadata->id;
}

static BOOLEAN append_text(char *destination, UINTN capacity, const char *text) {
    UINTN current = text_length(destination), length = text_length(text);
    if (current >= capacity || length >= capacity - current) return 0;
    for (UINTN i = 0; i < length; i++) destination[current + i] = text[i];
    destination[current + length] = '\0';
    return 1;
}

static BOOLEAN append_number(char *destination, UINTN capacity, UINT32 value) {
    char digits[11];
    UINTN count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0 && count < sizeof(digits));
    while (count != 0) {
        char digit[2] = {digits[--count], '\0'};
        if (!append_text(destination, capacity, digit)) return 0;
    }
    return 1;
}

static EFI_STATUS set_target_profile_text(EFI_SYSTEM_TABLE *system_table,
                                          BootRegistry *registry,
                                          BootTarget *target,
                                          const UkiMetadata *metadata,
                                          const TargetIdentitySpec *identity,
                                          UINT32 profile, BOOLEAN show_profile,
                                          const char *path,
                                          const char *sort_key,
                                          const char *version) {
    if (metadata == 0 || target == 0 || identity == 0 || path == 0 ||
        sort_key == 0 || version == 0)
        return EFI_INVALID_PARAMETER;
    const char *base = uki_display_name(metadata);
    const char *label = metadata->profile_title != 0 && metadata->profile_title[0] != '\0'
        ? metadata->profile_title
        : metadata->profile_id != 0 && metadata->profile_id[0] != '\0'
            ? metadata->profile_id : 0;
    BOOLEAN add_suffix = show_profile || label != 0 || profile != 0;
    const char *tail = label == 0 && add_suffix ? "Profile #" : "";
    UINTN title_length;
    char profile_number[11] = {0};
    EFI_STATUS status;
    if (target->text_storage != 0 || base[0] == '\0')
        return EFI_INVALID_PARAMETER;
    UINTN base_length = text_length(base);
    UINTN label_length = label == 0 ? 0 : text_length(label);
    UINTN tail_length = text_length(tail);
    UINTN number_length = 0;
    if (add_suffix && label == 0) {
        if (!append_number(profile_number, sizeof(profile_number), profile + 1))
            return EFI_BAD_BUFFER_SIZE;
        number_length = text_length(profile_number);
    }
    title_length = base_length;
    if (add_suffix) {
        if (title_length > UINTPTR_MAX - 3 || label_length > UINTPTR_MAX - title_length - 3)
            return EFI_BAD_BUFFER_SIZE;
        title_length += label_length + 3;
        if (tail_length > UINTPTR_MAX - title_length) return EFI_BAD_BUFFER_SIZE;
        title_length += tail_length;
        if (number_length > UINTPTR_MAX - title_length) return EFI_BAD_BUFFER_SIZE;
        title_length += number_length;
    }
    TargetTextLayout layout;
    status = allocate_target_text(system_table, registry, target, identity,
                                  title_length, path, sort_key, version, &layout);
    if (EFI_ERROR(status)) return status;
    char *allocation = target->text_storage;
    UINTN cursor = 0;
    for (UINTN i = 0; i < base_length; i++) allocation[cursor++] = base[i];
    if (add_suffix) {
        allocation[cursor++] = ' ';
        allocation[cursor++] = '(';
        for (UINTN i = 0; i < label_length; i++) allocation[cursor++] = label[i];
        for (UINTN i = 0; i < tail_length; i++) allocation[cursor++] = tail[i];
        for (UINTN i = 0; i < number_length; i++) allocation[cursor++] = profile_number[i];
        allocation[cursor++] = ')';
    }
    if (cursor != title_length) {
        void *storage = target->text_storage;
        (void)release_transient_pool(system_table, registry, &storage);
        if (storage == 0) {
            target->text_storage = 0;
            target->text_storage_size = 0;
            target->id = target->external_id = target->external_base_id = 0;
            target->id_length = target->external_id_length =
                target->external_base_id_length = 0;
            target->boot_count_path = target->bls_filename = (BootText){0};
            target->title = target->path = target->sort_key =
                target->version = (BootText){0};
        }
        return EFI_COMPROMISED_DATA;
    }
    allocation[cursor] = '\0';
    return EFI_SUCCESS;
}

static EFI_STATUS make_profile_options(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry, const char *options,
                                       UINTN option_length,
                                       UINT32 profile, BOOLEAN include_profile,
                                       UINT8 **wide_options,
                                       UINTN *wide_options_size) {
    char profile_prefix[12] = {0};
    UINTN option_units = 0, prefix_length = 0, total_units;
    EFI_STATUS status;
    if (options == 0 || wide_options == 0 || wide_options_size == 0)
        return EFI_INVALID_PARAMETER;
    *wide_options = 0;
    *wide_options_size = 0;
    if (option_length != 0) {
        status = boot_utf8_to_utf16(options, option_length, 0, 0, &option_units);
        if (EFI_ERROR(status)) return status;
    }
    if (include_profile) {
        if (!append_text(profile_prefix, sizeof(profile_prefix), "@") ||
            !append_number(profile_prefix, sizeof(profile_prefix), profile))
            return EFI_BAD_BUFFER_SIZE;
        prefix_length = text_length(profile_prefix);
    }
    if (option_units > UINTPTR_MAX - prefix_length ||
        (option_length != 0 && include_profile &&
         prefix_length + option_units == UINTPTR_MAX))
        return EFI_BAD_BUFFER_SIZE;
    total_units = prefix_length + option_units +
                  (option_length != 0 && include_profile ? 1 : 0);
    if (total_units == 0) return EFI_SUCCESS;
    if (total_units >= UINT32_MAX / sizeof(CHAR16)) return EFI_BAD_BUFFER_SIZE;
    UINTN allocation_size = (total_units + 1) * sizeof(CHAR16);
    void *wide = alloc_pool(system_table, registry, allocation_size, &status);
    if (EFI_ERROR(status)) return status;
    UINT8 *wide_bytes = wide;
    UINTN cursor = 0;
    if (prefix_length != 0) {
        UINTN written = 0;
        status = boot_utf8_to_utf16(profile_prefix, prefix_length, wide_bytes,
                                    total_units + 1, &written);
        if (EFI_ERROR(status)) goto failed;
        cursor = written;
    }
    if (option_length != 0) {
        if (cursor != 0) {
            wide_bytes[cursor * sizeof(CHAR16)] = ' ';
            wide_bytes[cursor * sizeof(CHAR16) + 1] = 0;
            cursor++;
        }
        UINTN written = 0;
        status = boot_utf8_to_utf16(options, option_length,
                                    wide_bytes + cursor * sizeof(CHAR16),
                                    total_units + 1 - cursor, &written);
        if (EFI_ERROR(status)) goto failed;
        cursor += written;
    }
    if (cursor != total_units) {
        status = EFI_COMPROMISED_DATA;
        goto failed;
    }
    *wide_options = wide;
    *wide_options_size = allocation_size;
    return EFI_SUCCESS;
failed:
    {
        (void)release_transient_pool(system_table, registry, &wide);
        return status;
    }
}

static EFI_STATUS add_raw_uki_profiles(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry,
                                       const FilesystemVolume *volume_info,
                                       const char *filename,
                                       UINTN filename_length,
                                       const char *stem, UINTN stem_length,
                                       BOOLEAN has_boot_count,
                                       UINTN left_offset, UINTN left_width,
                                       UINTN done_offset, UINTN done_width,
                                       const char *image_path,
                                       UINTN image_path_length) {
    EFI_STATUS status;
    UINT32 profile_count = 0;
    BOOLEAN has_linux = 0;
    UkiMetadata metadata = {0};
    status = pe_sections(image_handle, system_table, registry,
                        volume_info->handle, image_path, 0,
                         &profile_count, &has_linux, &metadata);
    if (registry->resource_ownership_uncertain) {
        EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                         &metadata);
        return EFI_ERROR(status) ? status
            : EFI_ERROR(cleanup_status) ? cleanup_status : EFI_ACCESS_DENIED;
    }
    if (EFI_ERROR(status)) {
        note_skipped(registry, "UKI profile zero has malformed or unsupported PE metadata");
        if (profile_count == 0) return status;
    }
    EFI_STATUS first_error = EFI_SUCCESS;
    UINTN added = 0;
    for (UINT32 profile = 0; profile < profile_count; profile++) {
        if (registry->resource_ownership_uncertain) {
            EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                             &metadata);
            return EFI_ERROR(cleanup_status) ? cleanup_status : EFI_ACCESS_DENIED;
        }
        if (profile != 0) {
            status = release_uki_metadata(system_table, registry, &metadata);
            if (EFI_ERROR(status)) return status;
            metadata = (UkiMetadata){0};
            status = pe_sections(image_handle, system_table, registry,
                                 volume_info->handle, image_path, profile,
                                 &profile_count, &has_linux, &metadata);
            if (registry->resource_ownership_uncertain) {
                EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                                 &metadata);
                return EFI_ERROR(status) ? status
                    : EFI_ERROR(cleanup_status) ? cleanup_status : EFI_ACCESS_DENIED;
            }
        }
        if (EFI_ERROR(status) || !has_linux) {
            note_skipped(registry, "UKI profile with invalid Linux payload or metadata was omitted");
            EFI_STATUS profile_status = EFI_ERROR(status) ? status : EFI_UNSUPPORTED;
            if (first_error == EFI_SUCCESS) first_error = profile_status;
            EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                             &metadata);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        BootTarget target = {0};
        target.source = TARGET_SOURCE_BLS_TYPE2;
        target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
        target.profile_index = profile;
        target.volume_role = volume_info->role;
        target.volume_order = volume_info->order;
        target.assessment_origin_associated = volume_info->assessment_origin_associated;
        target.has_boot_count = has_boot_count;
        if (!set_boot_count_location(&target, image_path, image_path_length,
                                     filename, filename_length,
                                     left_offset, left_width,
                                     done_offset, done_width)) {
            note_skipped(registry, "Boot counter location exceeds the target path bounds");
            if (first_error == EFI_SUCCESS) first_error = EFI_BAD_BUFFER_SIZE;
            EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                             &metadata);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        copy_text(target.volume_id, sizeof(target.volume_id), volume_info->volume_id);
        copy_text(target.disk_id, sizeof(target.disk_id), volume_info->disk_id);
        TargetIdentitySpec identity = {
            .external_base_id = stem,
            .external_base_id_length = stem_length,
            .id_prefix = "BLS2",
            .volume_id = volume_info->volume_id,
            .stable_stem = stem,
            .stable_stem_length = stem_length,
            .fold_stable_stem = 1,
            .profile_id = metadata.profile_id,
            .profile_id_length = metadata.profile_id_length,
            .profile_index = profile,
            .profile_suffix = profile_count > 1,
            .boot_count_path = has_boot_count ? image_path : 0,
            .bls_filename = 0
        };
        if (uki_display_name(&metadata)[0] == '\0') {
            note_skipped(registry, "UKI profile display name is invalid");
            if (first_error == EFI_SUCCESS) first_error = EFI_COMPROMISED_DATA;
            EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                             &metadata);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        target.has_sort_key = uki_sort_key(&metadata)[0] != '\0';
        status = set_target_profile_text(system_table, registry, &target, &metadata,
                                         &identity, profile, profile_count > 1,
                                         image_path,
                                         uki_sort_key(&metadata), uki_version(&metadata));
        if (EFI_ERROR(status)) {
            note_skipped(registry, "UKI profile text storage allocation failed");
            if (first_error == EFI_SUCCESS) first_error = status;
            EFI_STATUS cleanup_status = release_uki_metadata(system_table, registry,
                                                             &metadata);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        status = release_uki_metadata(system_table, registry, &metadata);
        if (EFI_ERROR(status)) {
            (void)free_target(system_table, registry, &target);
            return status;
        }
        target.device_handle = volume_info->handle;
        status = append_file_device_path(image_handle, system_table, registry,
                                         volume_info->handle, image_path,
                                         &target.device_path, &target.device_path_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Could not construct UKI profile device path");
            if (first_error == EFI_SUCCESS) first_error = status;
            EFI_STATUS cleanup_status = free_target(system_table, registry, &target);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        status = make_profile_options(system_table, registry, "", 0, profile,
                                      profile_count > 1,
                                      &target.load_options, &target.load_options_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "UKI profile selection options exceed implementation limits");
            if (first_error == EFI_SUCCESS) first_error = status;
            EFI_STATUS cleanup_status = free_target(system_table, registry, &target);
            if (EFI_ERROR(cleanup_status)) return first_error;
            continue;
        }
        status = registry_add(system_table, registry, &target);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "UKI profile registration failed");
            if (first_error == EFI_SUCCESS) first_error = status;
            continue;
        }
        added++;
    }
    (void)image_handle;
    (void)filename;
    if (registry->resource_ownership_uncertain) return EFI_ACCESS_DENIED;
    return added != 0 ? EFI_SUCCESS
        : first_error != EFI_SUCCESS ? first_error : EFI_NOT_FOUND;
}

static EFI_STATUS add_bls_record(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const FilesystemVolume *volume_info,
                                 const char *filename, UINTN filename_length,
                                 const char *origin_uri, UINTN origin_uri_length,
                                 BOOLEAN raw_uki,
                                 UINT8 *unretained_duplicate_key_id) {
    EFI_STATUS status;
    BootTarget target = {0};
    UINT8 *data = 0;
    UINTN data_size = 0;
    char record_path[BOOT_BLS_TYPE1_PATH_CAPACITY];
    char *temporary_path_storage = 0;
    const char *image_path = 0;
    const char *resolved_uri = 0;
    const char *stem = 0;
    UINTN stem_length = 0, record_path_length = 0;
    UINTN raw_uki_path_length = 0, image_path_length = 0;
    UINTN resolved_uri_length = 0;
    BOOLEAN has_boot_count = 0;
    UINTN left_offset = 0, left_width = 0, done_offset = 0, done_width = 0;
    UINTN duplicate_key_start = 0, duplicate_key_length = 0;
    UINT64 image_size = 0;
    UINT64 total_initrd_size = 0;
    UINT64 total_extra_size = 0;
    BOOLEAN has_linux = 0;
    UINT32 profile_count = 0;
    BOOLEAN is_linux_kernel = 0;
    BOOLEAN is_remote_uki = 0;
    BOOLEAN resolved_uri_is_http = 0;
    UkiMetadata metadata = {0};
    const char *target_title = 0;
    BOOLEAN generated_profile_title = 0;
    BlsRecord record = {0};
    EFI_HANDLE volume = volume_info->handle;
#define BLS_RETURN(value) do { \
        EFI_STATUS bls_result_ = (value); \
        return bls_candidate_cleanup(system_table, registry, &target, &record, &data, \
                                     &metadata, &temporary_path_storage, bls_result_); \
    } while (0)
    if (unretained_duplicate_key_id == 0) return EFI_INVALID_PARAMETER;
    *unretained_duplicate_key_id = 0;
    if (!filename_identity(filename, filename_length,
                           raw_uki ? ".efi" : ".conf",
                           &stem, &stem_length,
                           &has_boot_count, &left_offset, &left_width,
                           &done_offset, &done_width)) {
        note_skipped(registry, "BLS filename identity could not be derived");
        BLS_RETURN(EFI_BAD_BUFFER_SIZE);
    }
    if (raw_uki) {
        status = path_append_alloc(system_table, registry, "\\EFI\\Linux",
                                   filename, filename_length,
                                   &temporary_path_storage, &raw_uki_path_length);
        if (EFI_ERROR(status)) BLS_RETURN(status);
        image_path = temporary_path_storage;
        image_path_length = raw_uki_path_length;
        target.source = TARGET_SOURCE_BLS_TYPE2;
        target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
    } else {
        if (filename_length > BOOT_BLS_TYPE1_FILENAME_MAX ||
            !path_append_type1(record_path, sizeof(record_path),
                               BOOT_BLS_TYPE1_DIRECTORY, filename,
                               filename_length)) {
            note_skipped(registry, "BLS Type 1 filename violates its format bound");
            BLS_RETURN(EFI_BAD_BUFFER_SIZE);
        }
        record_path_length = text_length(record_path);
        status = read_file(image_handle, system_table, registry, volume, record_path,
                           &data, &data_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "BLS entry could not be read completely");
            BLS_RETURN(status);
        }
        status = parse_bls(system_table, registry, data, data_size, &record,
                           &duplicate_key_start, &duplicate_key_length);
        if (EFI_ERROR(status)) {
            if (duplicate_key_length != 0) {
                EFI_STATUS diagnostic_status = note_bls_duplicate(
                    system_table, registry, filename, filename_length, data,
                    data_size, duplicate_key_start, duplicate_key_length);
                if (EFI_ERROR(diagnostic_status)) {
                    BlsKey duplicate_key = bls_key_kind(
                        data, duplicate_key_start,
                        duplicate_key_start + duplicate_key_length);
                    if (duplicate_key < BLS_KEY_TITLE ||
                        duplicate_key > BLS_KEY_UKI_URL) {
                        registry->boot_filesystem_inventory_complete = 0;
                        block_auto_boot_for_incomplete_inventory(registry);
                        copy_text(registry->last_diagnostic,
                                  sizeof(registry->last_diagnostic),
                                  "Duplicate BLS key identity is invalid; automatic boot disabled");
                        status = EFI_COMPROMISED_DATA;
                    } else {
                        *unretained_duplicate_key_id = (UINT8)duplicate_key;
                        status = diagnostic_status;
                    }
                }
            } else {
                note_skipped(registry, status == EFI_UNSUPPORTED
                    ? "BLS entry requires an unsupported operation or architecture; entry rejected"
                    : status == EFI_OUT_OF_RESOURCES
                        ? "BLS resource-list allocation failed"
                        : "Malformed or unsupported BLS Type 1 entry rejected");
            }
            BLS_RETURN(status);
        }
        if ((record.uki_seen || record.uki_url_seen) && record.options_seen) {
            UINT32 options_profile = 0;
            if (leading_profile_selector(record.options, &options_profile) &&
                options_profile != record.profile_index) {
                note_skipped(registry,
                             "BLS UKI profile conflicts with the leading options @N selector");
                BLS_RETURN(EFI_COMPROMISED_DATA);
            }
        }
        if (record.uki_url_seen) {
            if (record.has_uki_addon) {
                static const char unsupported_remote_addon[] =
                    BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT;
                if ((registry->diagnostic_kinds &
                     BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON) == 0) {
                    if ((registry->diagnostic_kinds &
                         BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE) != 0) {
                        registry->diagnostic_kinds = (UINT8)(
                            registry->diagnostic_kinds |
                            BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON);
                        if (!prepend_registry_diagnostic(
                                system_table, registry,
                                unsupported_remote_addon)) {
                            static const char combined[] =
                                BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT "; "
                                BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT;
                            mark_bls_diagnostic_details_incomplete(
                                registry, EFI_BAD_BUFFER_SIZE);
                            copy_text(registry->last_diagnostic,
                                      sizeof(registry->last_diagnostic),
                                      combined);
                            registry->auto_boot_blocked = 1;
                            registry->automatic_boot = 0;
                            registry->force_menu = 1;
                            registry->menu_disabled = 0;
                        }
                    } else {
                        copy_text(registry->last_diagnostic,
                                  sizeof(registry->last_diagnostic),
                                  unsupported_remote_addon);
                        registry->diagnostic_kinds = (UINT8)(
                            registry->diagnostic_kinds |
                            BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON);
                    }
                }
                note_skipped(registry, unsupported_remote_addon);
                BLS_RETURN(EFI_UNSUPPORTED);
            }
            if (!registry->remote_uki_enabled) {
                note_skipped(registry, "Remote UKI entry is disabled by VesperBoot policy");
                BLS_RETURN(EFI_UNSUPPORTED);
            }
            status = boot_uri_resolve(system_table, registry,
                record.uki_url, record.uki_url_length,
                origin_uri, origin_uri_length, registry->remote_http_enabled,
                &resolved_uri, &resolved_uri_length,
                &temporary_path_storage, &resolved_uri_is_http);
            if (EFI_ERROR(status)) {
                EFI_STATUS uri_status = status;
                note_skipped(registry, status == EFI_NOT_FOUND
                    ? "Remote UKI origin is unavailable or its URI cannot be resolved"
                    : status == EFI_SECURITY_VIOLATION
                        ? "Remote UKI URI contains embedded credentials; entry rejected"
                    : status == EFI_ACCESS_DENIED
                        ? "Remote HTTP UKI is disabled by VesperBoot policy"
                        : status == EFI_OUT_OF_RESOURCES
                            ? "Remote UKI URI storage allocation failed"
                            : "Remote UKI URI is malformed or unsupported");
                BLS_RETURN(uri_status == EFI_ACCESS_DENIED
                    ? EFI_UNSUPPORTED : uri_status);
            }
            if (!registry->remote_http_query_attempted) {
                registry->remote_http_query_status =
                    boot_uri_network_protocol_available(system_table, 0,
                        &registry->remote_http_available);
                registry->remote_http_query_attempted = 1;
            }
            EFI_STATUS network_status = registry->remote_http_query_status;
            BOOLEAN network_available = registry->remote_http_available;
            if (!resolved_uri_is_http && network_status == EFI_SUCCESS &&
                network_available) {
                if (!registry->remote_https_query_attempted) {
                    registry->remote_https_query_status =
                        boot_uri_network_protocol_available(system_table, 1,
                            &registry->remote_https_available);
                    registry->remote_https_query_attempted = 1;
                }
                network_status = registry->remote_https_query_status;
                network_available = registry->remote_https_available;
            }
            if (network_status != EFI_SUCCESS) {
                note_skipped(registry,
                    "Firmware network capability query failed; remote entry hidden");
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                if (registry->remote_query_failure_status == EFI_SUCCESS)
                    registry->remote_query_failure_status = network_status;
                BLS_RETURN(network_status);
            }
            if (!network_available) {
                note_skipped(registry,
                    "Required firmware network-loading capability is unavailable");
                BLS_RETURN(EFI_UNSUPPORTED);
            }
            is_remote_uki = 1;
        }
        if (record.efi_seen) {
            image_path = record.efi;
            target.category = TARGET_CATEGORY_EFI_APPLICATION;
        } else if (record.uki_seen) {
            image_path = record.uki;
            target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
        } else if (record.uki_url_seen) {
            image_path = remote_uki_display_path;
            target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
        } else if (record.linux_seen) {
            image_path = record.linux;
            target.category = TARGET_CATEGORY_OPERATING_SYSTEM;
            is_linux_kernel = 1;
        } else {
            note_skipped(registry, record.linux_seen || record.initrd_count != 0
                         ? "Linux/initrd Type 1 entry is incomplete or unsupported"
                         : "BLS Type 1 entry has no supported efi, uki, or uki-url key");
            BLS_RETURN(EFI_UNSUPPORTED);
        }
        target.source = TARGET_SOURCE_BLS_TYPE1;
        image_path_length = text_length(image_path);
    }
    if (!is_remote_uki && is_linux_kernel) {
        static const UINT8 initrd_option_prefix[] = "initrd=";
        const UINTN prefix_size = sizeof(initrd_option_prefix) - 1;
        BOOLEAN explicit_initrd_option = 0;
        BOOLEAN provider_resources_declared = record.initrd_count != 0;
        if (record.options_length >= prefix_size) {
            for (UINTN i = 0; i <= record.options_length - prefix_size; i++) {
                /* EFI-stub recognition scans raw LoadOptions, without token or
                   quote parsing; a resource provider takes precedence. */
                if (bytes_equal((const UINT8 *)record.options + i,
                                initrd_option_prefix, prefix_size)) {
                    explicit_initrd_option = 1;
                    break;
                }
            }
        }
        if (explicit_initrd_option && !provider_resources_declared) {
            for (UINTN i = 0; i < record.resource_count; i++) {
                const BootTargetResource *resource = &record.resources[i];
                if (resource->type == BOOT_TARGET_RESOURCE_EXTRA &&
                    resource->kind != BOOT_EXTRA_UKI_ADDON) {
                    provider_resources_declared = 1;
                    break;
                }
            }
        }
        if (explicit_initrd_option && provider_resources_declared) {
            note_skipped(registry,
                "BLS resources conflict with an explicit initrd option; entry rejected");
            BLS_RETURN(EFI_COMPROMISED_DATA);
        }
        target.has_unmanaged_initrd_option = explicit_initrd_option;
    }
    if (!is_remote_uki) {
        BOOLEAN self_target = 0;
        status = is_self_path(image_handle, volume, image_path, system_table,
                              registry, &self_target);
        if (status != EFI_SUCCESS) BLS_RETURN(status);
        if (self_target) {
            note_skipped(registry, "VesperBoot self-target excluded from discovery");
            BLS_RETURN(EFI_UNSUPPORTED);
        }
        status = check_target_file_sized(image_handle, system_table, registry,
                                         volume, image_path,
                                         &image_size, 0);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "BLS target is unavailable on its source filesystem");
            BLS_RETURN(status);
        }
    }
    target.is_linux_kernel = is_linux_kernel;
    target.is_uki = raw_uki || (!raw_uki &&
        (record.uki_seen || record.uki_url_seen));
    target.is_remote_uki = is_remote_uki;
    target.allow_remote_http = is_remote_uki && registry->remote_http_enabled;
    if (!raw_uki && record.extra_count != 0) {
        for (UINTN i = 0; i < record.resource_count; i++) {
            BootTargetResource *extra = &record.resources[i];
            if (extra->type != BOOT_TARGET_RESOURCE_EXTRA) continue;
            char *normalized_path = extra->path;
            UINT64 resource_size = 0;
            BOOLEAN applicable_addon_path = 0;
            if (extra->kind == BOOT_EXTRA_UKI_ADDON) {
                static const char extra_suffix[] = ".extra.d\\";
                if (!target.is_uki) {
                    note_skipped(registry, "BLS add-on resource is only supported for a local UKI");
                    BLS_RETURN(EFI_UNSUPPORTED);
                }
                applicable_addon_path = text_starts_with_ci(normalized_path, "\\loader\\addons\\") ||
                    text_starts_with_text_suffix_ci(normalized_path, image_path,
                                                    extra_suffix);
                if (!applicable_addon_path) {
                    note_skipped(registry,
                        "BLS add-on must be in a permitted global or image-associated directory");
                    BLS_RETURN(EFI_UNSUPPORTED);
                }
            } else if (target.category != TARGET_CATEGORY_OPERATING_SYSTEM) {
                note_skipped(registry, "BLS credential or extension resource has no Linux consumer for this EFI target");
                BLS_RETURN(EFI_UNSUPPORTED);
            }
            status = check_target_file_sized(image_handle, system_table, registry,
                                             volume, normalized_path,
                                             &resource_size, 0);
            if (EFI_ERROR(status) ||
                (extra->kind != BOOT_EXTRA_UKI_ADDON &&
                 resource_size > UINT64_MAX - total_extra_size)) {
                note_skipped(registry,
                    "Required BLS extra resource is missing, empty, inaccessible, or overflows the aggregate size");
                BLS_RETURN(EFI_ERROR(status) ? status : EFI_BAD_BUFFER_SIZE);
            }
            if (extra->kind == BOOT_EXTRA_UKI_ADDON) {
                status = validate_x64_efi_application(image_handle, system_table,
                                                      registry, volume,
                                                      normalized_path, 0);
                if (EFI_ERROR(status)) {
                    note_skipped(registry, "BLS UKI add-on is not a supported x86-64 EFI application");
                    BLS_RETURN(status);
                }
            }
            const char *base = normalized_path;
            for (UINTN j = 0; normalized_path[j] != '\0'; j++)
                if (normalized_path[j] == '\\') base = normalized_path + j + 1;
            UINTN base_length = text_length(base);
            if (base_length == 0) {
                note_skipped(registry, "BLS extra resource has an empty delivered filename");
                BLS_RETURN(EFI_BAD_BUFFER_SIZE);
            }
            for (UINTN j = 0; j < i; j++) {
                BootTargetResource *prior = &record.resources[j];
                if (prior->type != BOOT_TARGET_RESOURCE_EXTRA) continue;
                const char *prior_base = prior->path;
                for (UINTN k = 0; prior->path[k] != '\0'; k++)
                    if (prior->path[k] == '\\') prior_base = prior->path + k + 1;
                if (prior->kind == extra->kind && text_equal_ci(prior_base, base)) {
                    note_skipped(registry, "Conflicting BLS extra resources share a delivered filename");
                    BLS_RETURN(EFI_COMPROMISED_DATA);
                }
            }
            extra->discovered_size = resource_size;
            if (extra->kind != BOOT_EXTRA_UKI_ADDON) total_extra_size += resource_size;
        }
    }
    if (raw_uki) {
        status = validate_x64_efi_application(image_handle, system_table, registry,
                                              volume, image_path, 0);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "UKI is not a valid x86-64 EFI application image");
            BLS_RETURN(status);
        }
        BLS_RETURN(add_raw_uki_profiles(image_handle, system_table, registry, volume_info,
                                    filename, filename_length, stem, stem_length,
                                    has_boot_count,
                                    left_offset, left_width, done_offset, done_width,
                                    image_path, image_path_length));
    }
    if (is_linux_kernel) {
        status = validate_x64_efi_application(image_handle, system_table, registry,
                                              volume, image_path, 1);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Linux kernel is not a valid x86-64 EFI application image");
            BLS_RETURN(status);
        }
        for (UINTN i = 0; i < record.resource_count; i++) {
            BootTargetResource *initrd = &record.resources[i];
            if (initrd->type != BOOT_TARGET_RESOURCE_INITRD) continue;
            UINT64 initrd_size = 0;
            status = check_target_file_sized(image_handle, system_table, registry,
                                             volume, initrd->path,
                                             &initrd_size, 0);
            if (EFI_ERROR(status)) {
                note_skipped(registry,
                    "Required initrd is missing, empty, inaccessible, or too large");
                BLS_RETURN(status);
            }
            initrd->discovered_size = initrd_size;
            if (initrd_size > UINT64_MAX - total_initrd_size) {
                note_skipped(registry, "Combined Linux initramfs size overflows the aggregate size");
                BLS_RETURN(EFI_BAD_BUFFER_SIZE);
            }
            total_initrd_size += initrd_size;
        }
    } else if (!is_remote_uki &&
               target.category == TARGET_CATEGORY_OPERATING_SYSTEM) {
        status = validate_x64_efi_application(image_handle, system_table, registry,
                                              volume, image_path, 0);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "UKI is not a valid x86-64 EFI application image");
            BLS_RETURN(status);
        }
        status = pe_sections(image_handle, system_table, registry, volume, image_path,
                             record.profile_seen ? record.profile_index : 0,
                             &profile_count, &has_linux, &metadata);
        if (EFI_ERROR(status) || !has_linux) {
            note_skipped(registry, "BLS UKI profile is unavailable or lacks a valid Linux kernel section");
            BLS_RETURN(EFI_UNSUPPORTED);
        }
    }
    if (!raw_uki && record.title_seen) {
        target_title = record.title;
    } else if (!raw_uki && record.uki_seen) {
        target_title = uki_display_name(&metadata);
        if (target_title[0] == '\0') {
            note_skipped(registry, "BLS UKI profile has no valid display name");
            BLS_RETURN(EFI_COMPROMISED_DATA);
        }
        generated_profile_title = 1;
    } else if (is_remote_uki) {
        target_title = remote_uki_display_path;
    } else if (target.category == TARGET_CATEGORY_OPERATING_SYSTEM && uki_display_name(&metadata)[0] != '\0') {
        target_title = uki_display_name(&metadata);
    } else {
        target_title = target.category == TARGET_CATEGORY_OPERATING_SYSTEM
            ? "EFI image" : "EFI application";
    }
    if (target_title[0] == '\0') {
        note_skipped(registry, "BLS display name is empty");
        BLS_RETURN(EFI_COMPROMISED_DATA);
    }
    BOOLEAN profile_identity = !raw_uki &&
        ((record.uki_seen && profile_count > 1) ||
         (record.uki_url_seen && record.profile_seen));
    TargetIdentitySpec target_identity = {
        .external_base_id = stem,
        .external_base_id_length = stem_length,
        .id_prefix = raw_uki ? "BLS2" : "BLS1",
        .volume_id = volume_info->volume_id,
        .stable_stem = stem,
        .stable_stem_length = stem_length,
        .fold_stable_stem = 1,
        .profile_id = !raw_uki && record.uki_seen ? metadata.profile_id : 0,
        .profile_id_length = !raw_uki && record.uki_seen
            ? metadata.profile_id_length : 0,
        .profile_index = !raw_uki &&
                         (record.uki_seen || record.uki_url_seen)
            ? record.profile_index : 0,
        .profile_suffix = profile_identity,
        .boot_count_path = has_boot_count
            ? (raw_uki ? image_path : record_path) : 0,
        .bls_filename = !raw_uki && !has_boot_count ? filename : 0
    };
    target.volume_role = volume_info->role;
    target.volume_order = volume_info->order;
    target.assessment_origin_associated = volume_info->assessment_origin_associated;
    target.has_boot_count = has_boot_count;
    if (!set_boot_count_location(&target,
                                 raw_uki ? image_path : record_path,
                                 raw_uki ? image_path_length : record_path_length,
                                 filename, filename_length,
                                 left_offset, left_width,
                                 done_offset, done_width)) {
        note_skipped(registry, "Boot counter location exceeds the target path bounds");
        BLS_RETURN(EFI_BAD_BUFFER_SIZE);
    }
    copy_text(target.volume_id, sizeof(target.volume_id), volume_info->volume_id);
    copy_text(target.disk_id, sizeof(target.disk_id), volume_info->disk_id);
    target.profile_index = !raw_uki &&
                           (record.uki_seen || record.uki_url_seen)
        ? record.profile_index : 0;
    if (!raw_uki) {
        copy_text(target.machine_id, sizeof(target.machine_id), record.machine_id);
        target.has_sort_key = record.sort_key_seen;
    } else {
        target.has_sort_key = uki_sort_key(&metadata)[0] != '\0';
    }
    if (!raw_uki && is_linux_kernel && record.options_length != 0) {
        status = make_options(system_table, registry, record.options,
                              &target.load_options,
                              &target.load_options_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Linux options exceed the EFI interface or available resources");
            BLS_RETURN(status);
        }
    } else if (!raw_uki &&
               (record.options_seen || profile_identity)) {
        status = make_profile_options(system_table, registry, record.options,
                                      record.options_length,
                                      (record.uki_seen || record.uki_url_seen)
                                          ? record.profile_index : 0,
                                      profile_identity,
                                      &target.load_options,
                                      &target.load_options_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Invalid BLS options rejected");
            BLS_RETURN(status);
        }
    }
    /* Command-line conversion is complete; release its scratch storage before
       allocating the remaining target representation. */
    if (record.options_storage != 0) {
        BOOLEAN transferred;
        EFI_STATUS release_status = release_pool(system_table, registry,
                                                 record.options_storage,
                                                 &transferred);
        if (transferred) {
            record.options_storage = 0;
            record.options = empty_bls_options;
            record.options_capacity = 0;
            record.options_length = 0;
        }
        if (EFI_ERROR(release_status)) {
            note_skipped(registry, "BLS option assembly storage could not be released");
            BLS_RETURN(release_status);
        }
    }
    status = generated_profile_title
        ? set_target_profile_text(system_table, registry, &target, &metadata,
                                  &target_identity, record.profile_index,
                                  profile_identity, image_path,
                                  record.sort_key, record.version)
        : set_target_text_identity(system_table, registry, &target,
                                   &target_identity, target_title, image_path,
                                   raw_uki ? uki_sort_key(&metadata) : record.sort_key,
                                   raw_uki ? uki_version(&metadata) : record.version);
    if (EFI_ERROR(status)) {
        note_skipped(registry, "BLS target text storage allocation failed");
        BLS_RETURN(status);
    }
    /* target.path now owns the later-needed image-path copy. */
    if (target.is_remote_uki) {
        status = boot_uri_make_device_path(system_table, registry,
            resolved_uri, resolved_uri_length, registry->remote_http_enabled,
            &target.device_path, &target.device_path_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry,
                "Could not construct a validated remote UKI device path");
            BLS_RETURN(status);
        }
        if (temporary_path_storage != 0) {
            void *uri_allocation = temporary_path_storage;
            status = release_transient_pool(system_table, registry,
                                            &uri_allocation);
            temporary_path_storage = uri_allocation;
            if (EFI_ERROR(status)) {
                note_skipped(registry,
                    "Resolved remote UKI URI storage could not be released");
                BLS_RETURN(status);
            }
        }
    }
    status = release_uki_metadata(system_table, registry, &metadata);
    if (EFI_ERROR(status)) {
        note_skipped(registry, "UKI metadata storage could not be released");
        BLS_RETURN(status);
    }
    void *data_allocation = data;
    status = release_transient_pool(system_table, registry, &data_allocation);
    data = data_allocation;
    if (EFI_ERROR(status)) {
            note_skipped(registry, "BLS input storage could not be released");
        BLS_RETURN(status);
    }
    target.device_handle = volume;
    if (!target.is_remote_uki) {
        image_path = boot_target_text(&target, target.path);
        if (image_path == 0) {
            note_skipped(registry, "BLS target path storage is inconsistent");
            BLS_RETURN(EFI_COMPROMISED_DATA);
        }
        status = append_file_device_path(image_handle, system_table, registry,
                                        volume, image_path,
                                        &target.device_path,
                                        &target.device_path_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "Could not construct BLS target device path");
            BLS_RETURN(status);
        }
    }
    if (record.resource_count != 0) {
        target.resources = record.resources;
        target.resource_count = record.resource_count;
        target.initrd_count = record.initrd_count;
        target.extra_count = record.extra_count;
        record.storage = 0;
        record.resources = 0;
        record.resource_count = 0;
        record.resource_capacity = 0;
    }
    status = registry_add(system_table, registry, &target);
    registry->ignored_extension_count += record.ignored_extension_count;
    (void)image_size;
#undef BLS_RETURN
    return bls_candidate_cleanup(system_table, registry, 0, &record, &data,
                                 &metadata, &temporary_path_storage, status);
}

typedef BootBlsDiagnosticEntry DirectoryFilename;

static BOOLEAN directory_filename_batch_size(UINTN capacity, UINTN *size) {
    UINTN header_size = offsetof(BootBlsDiagnosticBatch, filenames);
    UINTN entry_size = sizeof(DirectoryFilename) + sizeof(UINT8);
    if (size == 0 ||
        capacity > (UINTPTR_MAX - header_size) / entry_size)
        return 0;
    *size = header_size + capacity * entry_size;
    return 1;
}

static EFI_STATUS retain_unrecorded_bls_diagnostics(
    BootRegistry *registry, BootBlsDiagnosticBatch **batch_pointer,
    char **filename_storage_pointer, UINTN filename_storage_size) {
    BootBlsDiagnosticBatch *batch;
    UINTN retained_count = 0;
    if (registry == 0 || batch_pointer == 0 ||
        filename_storage_pointer == 0)
        return EFI_INVALID_PARAMETER;
    batch = *batch_pointer;
    if (batch == 0) return EFI_SUCCESS;
    if (batch->filename_count > batch->filename_capacity ||
        batch->duplicate_key_ids == 0)
        return EFI_COMPROMISED_DATA;
    char *filename_storage = *filename_storage_pointer;
    for (UINTN i = 0; i < batch->filename_count; i++) {
        UINT8 key_id = batch->duplicate_key_ids[i];
        if (key_id == 0) continue;
        if (registry_bls_duplicate_key_name(key_id) == 0)
            return EFI_COMPROMISED_DATA;
        const DirectoryFilename *entry = &batch->filenames[i];
        if (filename_storage == 0 || entry->length == 0 ||
            entry->offset > filename_storage_size ||
            entry->length >= filename_storage_size - entry->offset ||
            filename_storage[entry->offset + entry->length] != '\0')
            return EFI_COMPROMISED_DATA;
        if (retained_count == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
        retained_count++;
    }
    if (retained_count == 0) return EFI_SUCCESS;
    if (*filename_storage_pointer == 0 || filename_storage_size == 0 ||
        retained_count > UINTPTR_MAX - registry->bls_diagnostic_fallback_count)
        return EFI_BAD_BUFFER_SIZE;
    UINTN destination = 0;
    for (UINTN i = 0; i < batch->filename_count; i++) {
        UINT8 key_id = batch->duplicate_key_ids[i];
        if (key_id == 0) continue;
        if (destination != i) {
            batch->filenames[destination] = batch->filenames[i];
            batch->duplicate_key_ids[destination] = key_id;
        }
        destination++;
    }
    batch->filename_count = retained_count;
    batch->filename_storage = *filename_storage_pointer;
    batch->filename_storage_size = filename_storage_size;
    batch->first_diagnostic_index = registry->bls_diagnostic_fallback_count;
    batch->next = registry->bls_diagnostic_batches;
    registry->bls_diagnostic_batches = batch;
    registry->bls_diagnostic_fallback_count += retained_count;
    *batch_pointer = 0;
    *filename_storage_pointer = 0;
    return EFI_SUCCESS;
}

static void swap_directory_filenames(DirectoryFilename *left,
                                     DirectoryFilename *right) {
    DirectoryFilename temporary = *left;
    *left = *right;
    *right = temporary;
}

static void sift_directory_filename_heap(DirectoryFilename *filenames,
                                         const char *filename_storage,
                                         UINTN root, UINTN count) {
    while (root < count / 2) {
        UINTN child = root * 2 + 1;
        if (child + 1 < count &&
            compare_text(filename_storage + filenames[child].offset,
                         filename_storage + filenames[child + 1].offset) < 0)
            child++;
        if (compare_text(filename_storage + filenames[root].offset,
                         filename_storage + filenames[child].offset) >= 0) return;
        swap_directory_filenames(filenames[root], filenames[child]);
        root = child;
    }
}

static void sort_directory_filenames(DirectoryFilename *filenames,
                                     const char *filename_storage,
                                     UINTN count) {
    for (UINTN start = count / 2; start > 0; start--)
        sift_directory_filename_heap(filenames, filename_storage, start - 1, count);
    for (UINTN end = count; end > 1;) {
        end--;
        swap_directory_filenames(filenames[0], filenames[end]);
        sift_directory_filename_heap(filenames, filename_storage, 0, end);
    }
}

static EFI_STATUS scan_directory(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const FilesystemVolume *volume_info,
                                 const char *origin_uri, UINTN origin_uri_length,
                                 const CHAR16 *directory, BOOLEAN raw_uki) {
    EFI_STATUS status;
    EFI_FILE_PROTOCOL *root = 0, *dir = 0;
    UINT8 *storage = 0;
    UINTN storage_capacity = 0;
    void *previous_name_storage = 0;
    void *pending_previous_name = 0;
    UINTN previous_name_capacity = 0;
    UINTN previous_name_size = 0;
    BOOLEAN previous_name_valid = 0;
    BootBlsDiagnosticBatch *filename_batch = 0;
    BootBlsDiagnosticBatch *pending_filename_batch = 0;
    DirectoryFilename *filenames = 0;
    void *raw_filename_allocation = 0;
    void *pending_raw_filename_allocation = 0;
    UINTN filename_list_capacity = 0;
    char *filename_storage = 0, *pending_filename_storage = 0;
    UINTN filename_storage_capacity = 0, filename_storage_used = 0;
    UINTN filename_count = 0;
    const char *last_unretained_duplicate_filename = 0;
    UINTN last_unretained_duplicate_filename_length = 0;
    UINT8 last_unretained_duplicate_key_id = 0;
    EFI_STATUS first_entry_status = EFI_SUCCESS;
    EFI_STATUS first_cleanup_status = EFI_SUCCESS;
    if (image_handle == 0 || system_table == 0 || registry == 0 ||
        volume_info == 0 || directory == 0)
        return EFI_INVALID_PARAMETER;
    status = open_volume(image_handle, system_table, registry,
                         volume_info->handle, &root);
    if (EFI_ERROR(status)) {
        (void)close_file_handle(registry, &root);
        registry->boot_filesystem_inventory_complete = 0;
        note_skipped(registry, "UEFI filesystem became unavailable during target discovery");
        return status;
    }
    if (root->Open == 0) {
        status = EFI_UNSUPPORTED;
        registry->boot_filesystem_inventory_complete = 0;
        note_skipped(registry, "UEFI discovery directory could not be opened");
        (void)close_file_handle(registry, &root);
        return status;
    }
    status = normalize_service_status(
        root->Open(root, &dir, (CHAR16 *)directory, EFI_FILE_MODE_READ, 0));
    if (status != EFI_SUCCESS || dir == 0) {
        EFI_STATUS operation_status = status;
        BOOLEAN malformed_result = (operation_status == EFI_SUCCESS && dir == 0) ||
                                   (operation_status != EFI_SUCCESS && dir != 0);
        (void)close_file_handle(registry, &dir);
        (void)close_file_handle(registry, &root);
        if (operation_status == EFI_SUCCESS && malformed_result)
            operation_status = EFI_COMPROMISED_DATA;
        if (operation_status == EFI_SUCCESS) operation_status = EFI_NOT_FOUND;
        status = operation_status;
        if (status != EFI_NOT_FOUND) {
            registry->boot_filesystem_inventory_complete = 0;
            note_skipped(registry, "UEFI discovery directory could not be opened or closed");
        }
        return status;
    }
    if (dir->Read == 0 || dir->Close == 0) {
        status = EFI_UNSUPPORTED;
        (void)close_file_handle(registry, &dir);
        (void)close_file_handle(registry, &root);
        registry->boot_filesystem_inventory_complete = 0;
        note_skipped(registry, "UEFI discovery directory does not provide required file operations");
        return status;
    }
    const UINTN minimum_info_size =
        offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16);
    storage = alloc_pool(system_table, registry, minimum_info_size, &status);
    if (EFI_ERROR(status)) {
        registry->boot_filesystem_inventory_complete = 0;
        block_auto_boot_for_incomplete_inventory(registry);
        note_skipped(registry, "UEFI directory record buffer allocation failed");
        goto close_directory;
    }
    storage_capacity = minimum_info_size;
    for (;;) {
        UINTN info_size = storage_capacity;
        status = normalize_service_status(dir->Read(dir, &info_size, storage));
        if (status == EFI_BUFFER_TOO_SMALL) {
            UINTN required_size = info_size;
            void *old_storage = storage;
            if (required_size <= storage_capacity || required_size < minimum_info_size) {
                status = EFI_COMPROMISED_DATA;
                note_skipped(registry, "UEFI directory record size did not advance");
                break;
            }
            status = release_transient_pool(system_table, registry, &old_storage);
            storage = old_storage;
            if (EFI_ERROR(status)) {
                break;
            }
            storage = alloc_pool(system_table, registry, required_size, &status);
            if (EFI_ERROR(status)) {
                storage_capacity = 0;
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "UEFI directory record buffer growth failed");
                break;
            }
            storage_capacity = required_size;
            info_size = storage_capacity;
            status = normalize_service_status(dir->Read(dir, &info_size, storage));
            if (status == EFI_BUFFER_TOO_SMALL) {
                status = info_size > storage_capacity ? EFI_MEDIA_CHANGED
                                                       : EFI_COMPROMISED_DATA;
                note_skipped(registry, "UEFI directory record changed during sized read");
                break;
            }
        }
        if (status != EFI_SUCCESS) {
            note_skipped(registry, "UEFI directory enumeration stopped after a read error");
            break;
        }
        if (info_size == 0) { status = EFI_SUCCESS; break; }
        const UINTN name_offset = offsetof(EFI_FILE_INFO, FileName);
        if (info_size > storage_capacity ||
            info_size < name_offset + sizeof(CHAR16)) {
            status = EFI_COMPROMISED_DATA;
            note_skipped(registry, "Invalid directory record stopped discovery");
            break;
        }
        UINT64 record_size = read_u64(storage + offsetof(EFI_FILE_INFO, Size));
        if (record_size < name_offset + sizeof(CHAR16) || record_size != info_size ||
            ((record_size - name_offset) % sizeof(CHAR16)) != 0) {
            status = EFI_COMPROMISED_DATA;
            note_skipped(registry, "Invalid directory record stopped discovery");
            break;
        }
        UINTN filename_capacity = (UINTN)(record_size - name_offset) / sizeof(CHAR16);
        if (read_u16(storage + name_offset + (filename_capacity - 1) * sizeof(CHAR16)) != 0) {
            status = EFI_COMPROMISED_DATA;
            note_skipped(registry, "Invalid firmware filename terminator stopped discovery");
            break;
        }
        BOOLEAN embedded_terminator = 0;
        for (UINTN name_index = 0; name_index + 1 < filename_capacity; name_index++)
            if (read_u16(storage + name_offset + name_index * sizeof(CHAR16)) == 0)
                embedded_terminator = 1;
        if (embedded_terminator) {
            status = EFI_COMPROMISED_DATA;
            note_skipped(registry, "Invalid firmware filename terminator stopped discovery");
            break;
        }
        UINTN name_bytes = (UINTN)(record_size - name_offset);
        if (previous_name_valid && name_bytes == previous_name_size &&
            bytes_equal(previous_name_storage, storage + name_offset, name_bytes)) {
            status = EFI_COMPROMISED_DATA;
            note_skipped(registry, "Repeated firmware directory entry stopped discovery");
            break;
        }
        if (name_bytes > previous_name_capacity) {
            void *grown = alloc_pool(system_table, registry, name_bytes, &status);
            if (EFI_ERROR(status)) {
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Directory progress-tracking storage allocation failed");
                break;
            }
            for (UINTN i = 0; i < name_bytes; i++)
                ((UINT8 *)grown)[i] = storage[name_offset + i];
            if (previous_name_storage != 0) {
                BOOLEAN transferred;
                EFI_STATUS release_status = release_pool(system_table, registry,
                                                         previous_name_storage,
                                                         &transferred);
                if (transferred) previous_name_storage = 0;
                if (EFI_ERROR(release_status)) {
                    if (transferred) {
                        previous_name_storage = grown;
                        previous_name_capacity = name_bytes;
                    } else {
                        pending_previous_name = grown;
                    }
                    status = release_status;
                    note_skipped(registry, "Directory progress-tracking storage release failed");
                    break;
                }
            }
            previous_name_storage = grown;
            previous_name_capacity = name_bytes;
        } else {
            for (UINTN i = 0; i < name_bytes; i++)
                ((UINT8 *)previous_name_storage)[i] = storage[name_offset + i];
        }
        previous_name_size = name_bytes;
        previous_name_valid = 1;
        if ((read_u64(storage + offsetof(EFI_FILE_INFO, Attribute)) &
             EFI_FILE_DIRECTORY) != 0)
            continue;
        UINTN filename_length = 0;
        const UINT8 *unicode_filename = storage + name_offset;
        const char *suffix = raw_uki ? ".efi" : ".conf";
        if (!bls_filename_size_from_unicode(unicode_filename, name_bytes,
                                            raw_uki, &filename_length)) {
            note_skipped(registry, "Non-conforming BLS filename ignored");
            continue;
        }
        if (read_u16(unicode_filename) == '.' ||
            !unicode_filename_suffix_ci(unicode_filename, filename_length, suffix))
            continue;
        if (filename_storage_used == UINTPTR_MAX ||
            filename_length > UINTPTR_MAX - filename_storage_used - 1) {
            status = EFI_OUT_OF_RESOURCES;
            registry->boot_filesystem_inventory_complete = 0;
            block_auto_boot_for_incomplete_inventory(registry);
            note_skipped(registry, "Directory filename storage exceeds addressable size");
            break;
        }
        UINTN filename_bytes_required = filename_storage_used + filename_length + 1;
        if (filename_bytes_required > filename_storage_capacity) {
            UINTN new_capacity = filename_storage_capacity;
            if (new_capacity == 0) {
                new_capacity = filename_bytes_required;
            } else if (new_capacity > UINTPTR_MAX / 2) {
                new_capacity = UINTPTR_MAX;
            } else {
                new_capacity *= 2;
                if (new_capacity < filename_bytes_required)
                    new_capacity = filename_bytes_required;
            }
            if (new_capacity < filename_bytes_required) {
                status = EFI_OUT_OF_RESOURCES;
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Directory filename storage cannot grow within addressable size");
                break;
            }
            char *grown = alloc_pool(system_table, registry, new_capacity, &status);
            if (EFI_ERROR(status)) {
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Directory filename storage allocation failed");
                break;
            }
            for (UINTN i = 0; i < filename_storage_used; i++)
                grown[i] = filename_storage[i];
            if (filename_storage != 0) {
                BOOLEAN transferred;
                EFI_STATUS release_status = release_pool(system_table, registry,
                                                         filename_storage,
                                                         &transferred);
                if (transferred) filename_storage = 0;
                if (EFI_ERROR(release_status)) {
                    pending_filename_storage = grown;
                    status = release_status;
                    note_skipped(registry, "Directory filename storage release failed");
                    break;
                }
            }
            filename_storage = grown;
            filename_storage_capacity = new_capacity;
            if (filename_batch != 0) {
                filename_batch->filename_storage = filename_storage;
                filename_batch->filename_storage_size = filename_storage_used;
            }
        }
        UINTN filename_offset = filename_storage_used;
        for (UINTN i = 0; i < filename_length; i++)
            filename_storage[filename_offset + i] =
                (char)read_u16(unicode_filename + i * sizeof(CHAR16));
        filename_storage[filename_offset + filename_length] = '\0';
        filename_storage_used = filename_bytes_required;
        if (filename_batch != 0) {
            filename_batch->filename_storage = filename_storage;
            filename_batch->filename_storage_size = filename_storage_used;
        }
        if (filename_count == filename_list_capacity) {
            UINTN allocation_header = offsetof(BootBlsDiagnosticBatch, filenames);
            UINTN bytes_per_entry = sizeof(*filenames) + sizeof(UINT8);
            UINTN maximum_capacity = raw_uki
                ? UINTPTR_MAX / sizeof(*filenames)
                : (UINTPTR_MAX - allocation_header) / bytes_per_entry;
            UINTN new_capacity;
            if (filename_list_capacity >= maximum_capacity) {
                status = EFI_OUT_OF_RESOURCES;
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Directory filename index exceeds addressable allocation capacity");
                break;
            }
            if (filename_list_capacity == 0) {
                new_capacity = 1;
            } else if (filename_list_capacity > maximum_capacity / 2) {
                new_capacity = maximum_capacity;
            } else {
                new_capacity = filename_list_capacity * 2;
            }
            if (new_capacity <= filename_list_capacity) {
                status = EFI_OUT_OF_RESOURCES;
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Directory filename index cannot grow within addressable allocation size");
                break;
            }
            if (raw_uki) {
                DirectoryFilename *grown = alloc_pool(
                    system_table, registry,
                    new_capacity * sizeof(*filenames), &status);
                if (EFI_ERROR(status)) {
                    registry->boot_filesystem_inventory_complete = 0;
                    block_auto_boot_for_incomplete_inventory(registry);
                    note_skipped(registry, "Directory filename index allocation failed");
                    break;
                }
                for (UINTN i = 0; i < filename_count; i++)
                    grown[i] = filenames[i];
                if (raw_filename_allocation != 0) {
                    BOOLEAN transferred;
                    EFI_STATUS release_status = release_pool(
                        system_table, registry, raw_filename_allocation,
                        &transferred);
                    if (transferred) raw_filename_allocation = 0;
                    if (EFI_ERROR(release_status)) {
                        pending_raw_filename_allocation = grown;
                        status = release_status;
                        break;
                    }
                }
                raw_filename_allocation = grown;
                filenames = grown;
            } else {
                UINTN allocation_size;
                if (filename_batch == 0 && filename_count != 0) {
                    status = EFI_COMPROMISED_DATA;
                    registry->boot_filesystem_inventory_complete = 0;
                    block_auto_boot_for_incomplete_inventory(registry);
                    note_skipped(registry, "Directory filename-index ownership is inconsistent");
                    break;
                }
                if (!directory_filename_batch_size(new_capacity,
                                                   &allocation_size)) {
                    status = EFI_BAD_BUFFER_SIZE;
                    registry->boot_filesystem_inventory_complete = 0;
                    block_auto_boot_for_incomplete_inventory(registry);
                    note_skipped(registry, "Directory filename index size overflow");
                    break;
                }
                BootBlsDiagnosticBatch *grown = alloc_pool(
                    system_table, registry, allocation_size, &status);
                if (EFI_ERROR(status)) {
                    registry->boot_filesystem_inventory_complete = 0;
                    block_auto_boot_for_incomplete_inventory(registry);
                    note_skipped(registry, "Directory filename index allocation failed");
                    break;
                }
                grown->next = 0;
                grown->filename_storage = filename_storage;
                grown->duplicate_key_ids =
                    (UINT8 *)(grown->filenames + new_capacity);
                grown->filename_storage_size = filename_storage_used;
                grown->filename_count = filename_count;
                grown->filename_capacity = new_capacity;
                grown->first_diagnostic_index = 0;
                if (filename_batch != 0) {
                    for (UINTN i = 0; i < filename_count; i++) {
                        grown->filenames[i] = filenames[i];
                        grown->duplicate_key_ids[i] =
                            filename_batch->duplicate_key_ids[i];
                    }
                    BOOLEAN transferred;
                    EFI_STATUS release_status = release_pool(
                        system_table, registry, filename_batch, &transferred);
                    if (transferred) {
                        filename_batch = 0;
                        filenames = 0;
                    }
                    if (EFI_ERROR(release_status)) {
                        pending_filename_batch = grown;
                        status = release_status;
                        break;
                    }
                }
                filename_batch = grown;
                filenames = filename_batch->filenames;
            }
            filename_list_capacity = new_capacity;
        }
        filenames[filename_count] = (DirectoryFilename){
            .offset = filename_offset, .length = filename_length
        };
        if (!raw_uki) {
            filename_batch->duplicate_key_ids[filename_count] = 0;
            filename_batch->filename_count = filename_count + 1;
        }
        filename_count++;
    }
close_directory:
    {
        EFI_STATUS operation_status = status;
        EFI_STATUS close_status = close_file_handle(registry, &dir);
        if (close_status != EFI_SUCCESS && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = close_status;
        close_status = close_file_handle(registry, &root);
        if (close_status != EFI_SUCCESS && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = close_status;

        /* Keep cleanup status separate and retain the directory operation result. */
        status = operation_status;
    }
    /* Directory records are dead after enumeration; release before parsing entries. */
    {
        void *directory_storage = storage;
        EFI_STATUS release_status = release_transient_pool(system_table, registry,
                                                           &directory_storage);
        storage = directory_storage;
        if (EFI_ERROR(release_status)) {
            if (first_cleanup_status == EFI_SUCCESS)
                first_cleanup_status = release_status;
            note_skipped(registry, "UEFI directory record storage could not be released");
        }
    }
    {
        EFI_STATUS release_status = release_transient_pool(system_table, registry,
                                                           &previous_name_storage);
        if (EFI_ERROR(release_status)) {
            if (first_cleanup_status == EFI_SUCCESS)
                first_cleanup_status = release_status;
            note_skipped(registry, "Directory progress-tracking storage could not be released");
        }
        release_status = release_transient_pool(system_table, registry,
                                                &pending_previous_name);
        if (EFI_ERROR(release_status)) {
            if (first_cleanup_status == EFI_SUCCESS)
                first_cleanup_status = release_status;
            note_skipped(registry, "Pending directory progress storage could not be released");
        }
    }
    if (status == EFI_SUCCESS && first_cleanup_status != EFI_SUCCESS)
        status = first_cleanup_status;
    if (registry->resource_ownership_uncertain) {
        if (!EFI_ERROR(status)) status = EFI_ACCESS_DENIED;
        goto cleanup_filenames;
    }
    if (EFI_ERROR(status)) {
        if (status != EFI_NOT_FOUND) {
            registry->boot_filesystem_inventory_complete = 0;
            block_auto_boot_for_incomplete_inventory(registry);
        }
        goto cleanup_filenames;
    }
    sort_directory_filenames(filenames, filename_storage, filename_count);
    for (UINTN i = 0; i < filename_count; i++) {
        const DirectoryFilename *entry = &filenames[i];
        UINT8 unretained_duplicate_key_id = 0;
        status = add_bls_record(image_handle, system_table, registry, volume_info,
                                filename_storage + entry->offset,
                                entry->length, origin_uri, origin_uri_length,
                                raw_uki, &unretained_duplicate_key_id);
        if (unretained_duplicate_key_id != 0) {
            last_unretained_duplicate_filename =
                filename_storage + entry->offset;
            last_unretained_duplicate_filename_length = entry->length;
            last_unretained_duplicate_key_id = unretained_duplicate_key_id;
            if (filename_batch == 0 ||
                i >= filename_batch->filename_capacity ||
                filename_batch->duplicate_key_ids == 0) {
                status = EFI_COMPROMISED_DATA;
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                report_bls_duplicate_retention_failure(registry,
                    last_unretained_duplicate_filename,
                    last_unretained_duplicate_filename_length,
                    unretained_duplicate_key_id);
            } else {
                filename_batch->duplicate_key_ids[i] =
                    unretained_duplicate_key_id;
            }
        }
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            status != EFI_UNSUPPORTED && status != EFI_COMPROMISED_DATA &&
            first_entry_status == EFI_SUCCESS)
            first_entry_status = status;
        if (registry->resource_ownership_uncertain) {
            if (status == EFI_SUCCESS) status = EFI_ACCESS_DENIED;
            break;
        }
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            status != EFI_UNSUPPORTED && status != EFI_COMPROMISED_DATA) {
            registry->boot_filesystem_inventory_complete = 0;
            block_auto_boot_for_incomplete_inventory(registry);
        }
    }
cleanup_filenames:
    {
        EFI_STATUS retention_status = retain_unrecorded_bls_diagnostics(
            registry, &filename_batch, &filename_storage,
            filename_storage_used);
        if (EFI_ERROR(retention_status)) {
            registry->boot_filesystem_inventory_complete = 0;
            block_auto_boot_for_incomplete_inventory(registry);
            report_bls_duplicate_retention_failure(registry,
                last_unretained_duplicate_filename,
                last_unretained_duplicate_filename_length,
                last_unretained_duplicate_key_id);
            if (status == EFI_SUCCESS) status = retention_status;
        }
        EFI_STATUS operation_status = status;
        if (first_entry_status != EFI_SUCCESS)
            operation_status = first_entry_status;
        BOOLEAN transferred;
        EFI_STATUS cleanup_status = release_pool(system_table, registry,
                                                 filename_batch,
                                                 &transferred);
        if (transferred) {
            filename_batch = 0;
            filenames = 0;
        }
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_pool(system_table, registry,
                                      pending_filename_batch,
                                      &transferred);
        if (transferred) pending_filename_batch = 0;
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_pool(system_table, registry,
                                      raw_filename_allocation, &transferred);
        if (transferred) raw_filename_allocation = 0;
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_pool(system_table, registry,
                                      pending_raw_filename_allocation,
                                      &transferred);
        if (transferred) pending_raw_filename_allocation = 0;
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_transient_pool(system_table, registry,
                                                (void **)&filename_storage);
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_transient_pool(system_table, registry,
                                                (void **)&pending_filename_storage);
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_transient_pool(system_table, registry,
                                                &previous_name_storage);
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        cleanup_status = release_transient_pool(system_table, registry,
                                                &pending_previous_name);
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        void *storage_allocation = storage;
        cleanup_status = release_transient_pool(system_table, registry,
                                                &storage_allocation);
        storage = storage_allocation;
        if (EFI_ERROR(cleanup_status) && first_cleanup_status == EFI_SUCCESS)
            first_cleanup_status = cleanup_status;
        status = operation_status != EFI_SUCCESS
            ? operation_status : first_cleanup_status;
        if (registry->resource_ownership_uncertain && !EFI_ERROR(status))
            status = registry->scan_cleanup_status != EFI_SUCCESS
                ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
    }
    return status;
}

static EFI_STATUS read_device_path_file(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry,
                                        const UINT8 *path, UINTN size,
                                        char **filename, BOOLEAN *has_file) {
    UINTN offset = 0, total_bytes = 0, cursor = 0;
    BOOLEAN file_seen = 0, have_segment = 0, previous_separator = 0;
    EFI_STATUS status;
    void *allocation = 0;
    if (system_table == 0 || registry == 0 || path == 0 ||
        filename == 0 || has_file == 0)
        return EFI_INVALID_PARAMETER;
    *filename = 0;
    *has_file = 0;
    if (!path_list_valid(path, size)) return EFI_COMPROMISED_DATA;
    while (offset < size) {
        UINT8 type = path[offset], subtype = path[offset + 1];
        UINT16 node_size = read_u16(path + offset + 2);
        if (node_size < 4 || node_size > size - offset)
            return EFI_COMPROMISED_DATA;
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_FILE_PATH) {
            UINTN payload_size = node_size - 4;
            UINTN units, segment_bytes = 0;
            const UINT8 *source = path + offset + 4;
            if ((payload_size & 1) != 0 || payload_size < sizeof(CHAR16))
                return EFI_COMPROMISED_DATA;
            units = payload_size / sizeof(CHAR16);
            if (read_u16(source + (units - 1) * sizeof(CHAR16)) != 0)
                return EFI_COMPROMISED_DATA;
            UINTN source_size = payload_size - sizeof(CHAR16);
            status = boot_utf16le_to_utf8(source, source_size, 0, 0,
                                          &segment_bytes);
            if (EFI_ERROR(status)) return status;
            if (source_size != 0) {
                BOOLEAN starts_separator = read_u16(source) == '\\';
                BOOLEAN ends_separator =
                    read_u16(source + source_size - sizeof(CHAR16)) == '\\';
                if (have_segment && previous_separator && starts_separator) {
                    if (segment_bytes == 0) return EFI_COMPROMISED_DATA;
                    segment_bytes--;
                } else if (have_segment && !previous_separator &&
                           !starts_separator) {
                    if (total_bytes == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
                    total_bytes++;
                }
                if (segment_bytes > UINTPTR_MAX - total_bytes)
                    return EFI_BAD_BUFFER_SIZE;
                total_bytes += segment_bytes;
                previous_separator = ends_separator;
                have_segment = 1;
            }
            file_seen = 1;
        }
        offset += node_size;
    }
    if (offset != size) return EFI_COMPROMISED_DATA;
    if (!file_seen) return EFI_SUCCESS;
    if (total_bytes == 0 || total_bytes == UINTPTR_MAX)
        return EFI_COMPROMISED_DATA;
    allocation = alloc_pool(system_table, registry, total_bytes + 1, &status);
    if (EFI_ERROR(status)) return status;
    offset = 0;
    previous_separator = 0;
    have_segment = 0;
    while (offset < size) {
        UINT8 type = path[offset], subtype = path[offset + 1];
        UINT16 node_size = read_u16(path + offset + 2);
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_FILE_PATH) {
            UINTN payload_size = node_size - 4;
            UINTN source_size = payload_size - sizeof(CHAR16);
            const UINT8 *source = path + offset + 4;
            BOOLEAN starts_separator =
                source_size >= sizeof(CHAR16) && read_u16(source) == '\\';
            if (source_size != 0) {
                BOOLEAN ends_separator =
                    read_u16(source + source_size - sizeof(CHAR16)) == '\\';
                if (have_segment && previous_separator && starts_separator) {
                    source += sizeof(CHAR16);
                    source_size -= sizeof(CHAR16);
                } else if (have_segment && !previous_separator &&
                           !starts_separator) {
                    ((UINT8 *)allocation)[cursor++] = '\\';
                }
                if (source_size != 0) {
                    UINTN written = 0;
                    status = boot_utf16le_to_utf8(
                        source, source_size, (UINT8 *)allocation + cursor,
                        total_bytes + 1 - cursor, &written);
                    if (EFI_ERROR(status)) goto failed;
                    cursor += written;
                }
                previous_separator = ends_separator;
                have_segment = 1;
            }
        }
        offset += node_size;
    }
    if (cursor != total_bytes) {
        status = EFI_COMPROMISED_DATA;
        goto failed;
    }
    status = boot_validate_efi_path(allocation, total_bytes, 1);
    if (EFI_ERROR(status)) {
        status = EFI_COMPROMISED_DATA;
        goto failed;
    }
    *filename = allocation;
    *has_file = 1;
    return EFI_SUCCESS;
failed:
    {
        (void)release_transient_pool(system_table, registry, &allocation);
        return status;
    }
}

static void boot_option_fallback(char *title, UINTN capacity, UINT16 number) {
    static const char hex[] = "0123456789ABCDEF";
    static const char prefix[] = "UEFI boot option Boot";
    UINTN offset = text_length(prefix);
    copy_text(title, capacity, prefix);
    if (capacity < offset + 5) return;
    for (UINTN i = 0; i < 4; i++) title[offset + i] = hex[(number >> ((3 - i) * 4)) & 0xF];
    title[offset + 4] = '\0';
}

static EFI_STATUS cleanup_boot_option_candidate(EFI_SYSTEM_TABLE *system_table,
                                                BootRegistry *registry,
                                                BootTarget *target,
                                                void **path_storage,
                                                EFI_STATUS result) {
    EFI_STATUS target_status = free_target(system_table, registry, target);
    EFI_STATUS path_status = release_transient_pool(system_table, registry,
                                                    path_storage);
    if (EFI_ERROR(target_status)) return target_status;
    if (EFI_ERROR(path_status)) return path_status;
    return result;
}

static EFI_STATUS add_boot_option(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry, UINT16 number,
                                  const UINT8 *data, UINTN size, UINTN order) {
    EFI_STATUS status;
    BootTarget target = {0};
    UINT32 attributes;
    UINT16 path_size;
    UINTN description_offset = LOAD_OPTION_HEADER_SIZE;
    UINTN description_end = description_offset;
    UINTN title_size = 0;
    UINTN path_offset, optional_offset;
    const UINT8 *title_source = 0;
    UINTN title_source_size = 0;
    char fallback_title[sizeof("UEFI boot option Boot") + 4] = {0};
    char *path_text = 0;
    void *path_storage = 0;
    const char *target_path;
    char id[24] = "UEFI-BOOT-0000";
    EFI_HANDLE image_device = 0;
    void *path_cursor;
    UINT64 target_size = 0;
    BOOLEAN has_file_path = 0;
    static const char fallback_path[] = "\\EFI\\BOOT\\BOOTX64.EFI";
    const char *invalid_reason = "Malformed Boot#### load option rejected";
    static const char hex[] = "0123456789ABCDEF";
    if (size < LOAD_OPTION_HEADER_SIZE) { invalid_reason = "Boot#### record is shorter than its fixed header"; goto invalid; }
    attributes = read_u32(data);
    path_size = read_u16(data + 4);
    if ((attributes & EFI_LOAD_OPTION_ACTIVE) == 0) {
        note_skipped(registry, "Inactive Boot#### record omitted from menu");
        return EFI_UNSUPPORTED;
    }
    if ((attributes & EFI_LOAD_OPTION_HIDDEN) != 0) {
        note_skipped(registry, "Hidden Boot#### record omitted from menu");
        return EFI_UNSUPPORTED;
    }
    if ((attributes & EFI_LOAD_OPTION_FORCE_RECONNECT) != 0) {
        note_skipped(registry, "Boot#### requires unsupported controller reconnect behavior");
        return EFI_UNSUPPORTED;
    }
    UINT32 option_category = attributes & EFI_LOAD_OPTION_CATEGORY_MASK;
    if (option_category != EFI_LOAD_OPTION_CATEGORY_BOOT && option_category != EFI_LOAD_OPTION_CATEGORY_APP) {
        note_skipped(registry, "Boot#### uses a reserved load-option category");
        return EFI_UNSUPPORTED;
    }
    while (description_end <= size && size - description_end >= sizeof(UINT16) &&
           read_u16(data + description_end) != 0)
        description_end += 2;
    if (description_end > size || size - description_end < sizeof(UINT16)) {
        invalid_reason = "Boot#### description is unterminated";
        goto invalid;
    }
    UINTN title_chars = (description_end - description_offset) / 2;
    if (title_chars == 0) {
        boot_option_fallback(fallback_title, sizeof(fallback_title), number);
    } else {
        title_source = data + description_offset;
        title_source_size = description_end - description_offset;
        status = boot_utf16le_to_utf8(title_source, title_source_size, 0, 0,
                                      &title_size);
        if (EFI_ERROR(status) || title_size == 0) {
            invalid_reason = "Boot#### display description is not valid UTF-16";
            goto invalid;
        }
    }
    path_offset = description_end + 2;
    if (path_size < 4 || path_size > size - path_offset) { invalid_reason = "Boot#### device path length is invalid"; goto invalid; }
    optional_offset = path_offset + path_size;
    status = read_device_path_file(system_table, registry, data + path_offset,
                                   path_size, &path_text, &has_file_path);
    if (status != EFI_SUCCESS) {
        invalid_reason = "Boot#### device path lacks a supported absolute file path";
        note_skipped(registry, invalid_reason);
        return status;
    }
    path_storage = path_text;
    target_path = has_file_path ? path_text : fallback_path;
    optional_offset = path_offset + path_size;
    for (UINTN i = 0; i < 4; i++) id[10 + i] = hex[(number >> ((3 - i) * 4)) & 0xF];
    id[14] = '\0';
    target.device_path = alloc_pool(system_table, registry, path_size, &status);
    if (EFI_ERROR(status))
        return cleanup_boot_option_candidate(system_table, registry, &target,
                                             &path_storage, status);
    target.device_path_size = path_size;
    for (UINTN i = 0; i < path_size; i++) target.device_path[i] = data[path_offset + i];
    path_cursor = target.device_path;
    status = system_table->BootServices->LocateDevicePath == 0
        ? EFI_UNSUPPORTED
        : normalize_service_status(system_table->BootServices->LocateDevicePath(
              &simple_file_system_guid, &path_cursor, &image_device));
    if (status != EFI_SUCCESS || image_device == 0) {
        note_skipped(registry, "BootOrder target is stale or inaccessible");
        return cleanup_boot_option_candidate(
            system_table, registry, &target, &path_storage,
            status != EFI_SUCCESS ? status : EFI_NOT_FOUND);
    }
    status = check_target_file_sized(image_handle, system_table, registry,
                                     image_device,
                                     target_path, &target_size, 0);
    if (status != EFI_SUCCESS) {
        note_skipped(registry, "BootOrder target is stale or inaccessible");
        return cleanup_boot_option_candidate(system_table, registry, &target,
                                             &path_storage, status);
    }
    BOOLEAN self_target = 0;
    status = is_self_path(image_handle, image_device, target_path, system_table,
                          registry, &self_target);
    if (status != EFI_SUCCESS || self_target) {
        if (self_target) note_skipped(registry, "VesperBoot Boot#### self-target excluded");
        return cleanup_boot_option_candidate(
            system_table, registry, &target, &path_storage,
            status != EFI_SUCCESS ? status : EFI_UNSUPPORTED);
    }
    target.id = id;
    target.external_id = id;
    target.external_base_id = "";
    target.source = TARGET_SOURCE_BOOT_ORDER;
    target.category = option_category == EFI_LOAD_OPTION_CATEGORY_APP
                          ? TARGET_CATEGORY_EFI_APPLICATION : TARGET_CATEGORY_UEFI_OPTION;
    target.device_handle = image_device;
    target.source_order = order;
    status = populate_target_volume(image_handle, system_table, registry,
                                    image_device, &target);
    if (EFI_ERROR(status)) {
        return cleanup_boot_option_candidate(system_table, registry, &target,
                                             &path_storage, status);
    }
    status = title_chars == 0
        ? set_target_text(system_table, registry, &target, fallback_title,
                          target_path, "", "")
        : set_target_text_from_utf16le(system_table, registry, &target,
                                       title_source, title_source_size,
                                       title_size, target_path, "", "");
    if (EFI_ERROR(status)) {
        return cleanup_boot_option_candidate(system_table, registry, &target,
                                             &path_storage, status);
    }
    status = release_transient_pool(system_table, registry, &path_storage);
    path_text = 0;
    if (EFI_ERROR(status)) {
        (void)free_target(system_table, registry, &target);
        return status;
    }
    if (!has_file_path) {
        BOOLEAN transferred;
        status = release_pool(system_table, registry, target.device_path, &transferred);
        if (transferred) target.device_path = 0;
        if (EFI_ERROR(status)) {
            (void)free_target(system_table, registry, &target);
            return status;
        }
        target.device_path_size = 0;
        status = append_file_device_path(image_handle, system_table, registry,
                                        image_device,
                                        fallback_path,
                                        &target.device_path, &target.device_path_size);
        if (EFI_ERROR(status)) {
            note_skipped(registry, "BootOrder short-form path could not be expanded");
            (void)free_target(system_table, registry, &target);
            return status;
        }
    }
    target.load_options_size = size - optional_offset;
    if (target.load_options_size != 0) {
        target.load_options = alloc_pool(system_table, registry,
                                         target.load_options_size, &status);
        if (EFI_ERROR(status)) {
            (void)free_target(system_table, registry, &target);
            return status;
        }
        for (UINTN i = 0; i < target.load_options_size; i++)
            target.load_options[i] = data[optional_offset + i];
    }
    return registry_add(system_table, registry, &target);
invalid:
    note_skipped(registry, invalid_reason);
    return cleanup_boot_option_candidate(system_table, registry, &target,
                                         &path_storage, EFI_COMPROMISED_DATA);
}

static EFI_STATUS read_variable(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                                const CHAR16 *name, UINT8 **data, UINTN *size) {
    EFI_STATUS status;
    UINT32 attributes = 0;
    UINTN bytes = 0;
    if (system_table == 0 || registry == 0 || name == 0 || data == 0 || size == 0)
        return EFI_INVALID_PARAMETER;
    *data = 0;
    *size = 0;
    if (system_table->RuntimeServices == 0 || system_table->RuntimeServices->GetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->GetVariable((CHAR16 *)name, &global_variable_guid,
                                                         &attributes, &bytes, 0);
    if (status != EFI_BUFFER_TOO_SMALL) {
        if (status == EFI_SUCCESS && bytes != 0) return EFI_COMPROMISED_DATA;
        return normalize_service_status(status);
    }
    if (bytes == 0) return EFI_BAD_BUFFER_SIZE;
    *data = alloc_pool(system_table, registry, bytes, &status);
    if (EFI_ERROR(status)) return status;
    *size = bytes;
    status = system_table->RuntimeServices->GetVariable((CHAR16 *)name, &global_variable_guid,
                                                         &attributes, size, *data);
    if (status == EFI_SUCCESS) {
        if (*size > bytes) {
            status = EFI_COMPROMISED_DATA;
        } else if (*size == 0) {
            /* A previously non-empty variable changed while it was read. */
            status = EFI_MEDIA_CHANGED;
        }
    } else {
        status = normalize_service_status(status);
    }
    if (status != EFI_SUCCESS) {
        BOOLEAN transferred;
        (void)release_pool(system_table, registry, *data, &transferred);
        if (transferred) *data = 0;
        *size = 0;
    }
    return status;
}

static EFI_STATUS scan_boot_order(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry) {
    static const CHAR16 boot_order_name[] = {'B','o','o','t','O','r','d','e','r',0};
    EFI_STATUS status;
    UINT8 *order_data = 0;
    UINTN order_size = 0;
    UINT8 seen_numbers[UINT16_MAX / 8 + 1];
    status = read_variable(system_table, registry, boot_order_name,
                           &order_data, &order_size);
    if (EFI_ERROR(status)) return status;
    if (order_size == 0) return EFI_SUCCESS;
    if ((order_size & 1) != 0) {
        BOOLEAN transferred;
        (void)release_pool(system_table, registry, order_data, &transferred);
        note_skipped(registry, "Malformed BootOrder variable rejected");
        return EFI_COMPROMISED_DATA;
    }
    for (UINTN i = 0; i < sizeof(seen_numbers); i++) seen_numbers[i] = 0;
    for (UINTN i = 0; i < order_size / 2; i++) {
        UINT16 number = read_u16(order_data + i * 2);
        UINTN byte_index = number / 8;
        UINT8 mask = (UINT8)(1U << (number % 8));
        if ((seen_numbers[byte_index] & mask) != 0) {
            registry->duplicate_count++;
            continue;
        }
        seen_numbers[byte_index] |= mask;
        CHAR16 name[] = {'B','o','o','t','0','0','0','0',0};
        UINT8 *option = 0;
        UINTN option_size = 0;
        static const char hex[] = "0123456789ABCDEF";
        for (UINTN digit = 0; digit < 4; digit++)
            name[4 + digit] = (CHAR16)hex[(number >> ((3 - digit) * 4)) & 0xF];
        status = read_variable(system_table, registry, name, &option, &option_size);
        if (EFI_ERROR(status)) {
            if (registry->resource_ownership_uncertain) {
                BOOLEAN transferred;
                (void)release_pool(system_table, registry, order_data,
                                   &transferred);
                return status;
            }
            note_skipped(registry, "BootOrder references a missing or unreadable Boot#### record");
            if (status != EFI_NOT_FOUND && status != EFI_UNSUPPORTED &&
                status != EFI_COMPROMISED_DATA)
                block_auto_boot_for_incomplete_inventory(registry);
            continue;
        }
        status = add_boot_option(image_handle, system_table, registry, number, option,
                                  option_size, i);
        BOOLEAN transferred;
        EFI_STATUS cleanup_status = release_pool(system_table, registry, option, &transferred);
        if (registry->resource_ownership_uncertain) {
            EFI_STATUS order_status = release_pool(system_table, registry, order_data,
                                                   &transferred);
            if (EFI_ERROR(order_status) && cleanup_status == EFI_SUCCESS)
                cleanup_status = order_status;
            return status != EFI_SUCCESS ? status
                : cleanup_status != EFI_SUCCESS ? cleanup_status
                : EFI_ACCESS_DENIED;
        }
        if (EFI_ERROR(cleanup_status)) return cleanup_status;
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            status != EFI_UNSUPPORTED && status != EFI_COMPROMISED_DATA)
            block_auto_boot_for_incomplete_inventory(registry);
    }
    BOOLEAN transferred;
    return release_pool(system_table, registry, order_data, &transferred);
}

static EFI_STATUS sort_registry(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    EFI_STATUS status, release_status;
    BOOLEAN transferred;
    UINTN *workspace = 0, *order, *scratch, *source, *destination;
    UINTN invalid_index = (UINTN)-1;
    if (system_table == 0 || registry == 0) return EFI_INVALID_PARAMETER;
    if (registry->count > registry->capacity ||
        registry->capacity > UINTPTR_MAX / sizeof(BootTarget) ||
        ((registry->capacity == 0) != (registry->entries == 0)))
        return EFI_COMPROMISED_DATA;
    if (registry->count < 2) return EFI_SUCCESS;
    if (registry->count > UINTPTR_MAX / sizeof(UINTN) / 2)
        return EFI_OUT_OF_RESOURCES;
    workspace = alloc_pool(system_table, registry,
                           registry->count * (2 * sizeof(UINTN)), &status);
    if (EFI_ERROR(status)) return status;
    order = workspace;
    scratch = workspace + registry->count;
    source = order;
    destination = scratch;
    for (UINTN i = 0; i < registry->count; i++) order[i] = i;
    for (UINTN width = 1; width < registry->count;) {
        UINTN base = 0;
        while (base < registry->count) {
            UINTN left, right, output;
            UINTN middle = base +
                (registry->count - base < width ? registry->count - base : width);
            UINTN end = middle +
                (registry->count - middle < width ? registry->count - middle : width);
            left = base;
            right = middle;
            output = base;
            while (left < middle && right < end) {
                if (boot_target_compare(&registry->entries[source[left]],
                                        &registry->entries[source[right]]) <= 0)
                    destination[output++] = source[left++];
                else
                    destination[output++] = source[right++];
            }
            while (left < middle) destination[output++] = source[left++];
            while (right < end) destination[output++] = source[right++];
            base = end;
        }
        UINTN *swap = source;
        source = destination;
        destination = swap;
        if (width > registry->count / 2) break;
        width *= 2;
    }
    if (source != order)
        for (UINTN i = 0; i < registry->count; i++) order[i] = source[i];
    for (UINTN i = 0; i < registry->count; i++) scratch[i] = 0;
    for (UINTN i = 0; i < registry->count; i++) {
        if (order[i] >= registry->count || scratch[order[i]] != 0) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        scratch[order[i]] = 1;
    }
    for (UINTN i = 0; i < registry->count; i++) {
        if (order[i] == invalid_index) continue;
        if (order[i] == i) {
            order[i] = invalid_index;
            continue;
        }
        BootTarget saved = registry->entries[i];
        UINTN current = i;
        for (;;) {
            UINTN next = order[current];
            order[current] = invalid_index;
            if (next == i) {
                registry->entries[current] = saved;
                break;
            }
            registry->entries[current] = registry->entries[next];
            current = next;
        }
    }
    status = EFI_SUCCESS;
done:
    release_status = release_pool(system_table, registry, workspace, &transferred);
    if (transferred) workspace = 0;
    return status != EFI_SUCCESS ? status : release_status;
}

static BOOLEAN text_equal_folded(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        char a = left[i], b = right[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return 0;
        i++;
    }
    return left[i] == right[i];
}

static BOOLEAN selector_has_pattern_syntax(const char *selector) {
    for (UINTN i = 0; selector[i] != '\0'; i++)
        if (selector[i] == '*' || selector[i] == '?' ||
            selector[i] == '[' || selector[i] == ']')
            return 1;
    return 0;
}

static INTN resolve_external_identity(const BootRegistry *registry,
                                      const char *identity,
                                      BOOLEAN check_assessment) {
    if (registry == 0 || identity == 0 || identity[0] == '\0') return -1;
    if (registry->count != 0 && registry->entries == 0) return -2;
    for (UINTN i = 0; i < registry->count; i++) {
        const BootTarget *entry = &registry->entries[i];
        if (!text_equal_folded(entry->external_id, identity)) continue;
        if (entry->identity_ambiguous || registry->sticky_ambiguity_overflow)
            return -2;
        if (check_assessment && boot_target_counter_exhausted(entry)) return -1;
        return (INTN)i;
    }
    return -1;
}

static INTN resolve_external_pattern_validated(const BootRegistry *registry,
                                               const char *pattern,
                                               BOOLEAN check_assessment) {
    if (registry == 0 || pattern == 0 ||
        (registry->count != 0 && registry->entries == 0)) return -2;
    for (UINTN i = 0; i < registry->count; i++) {
        const BootTarget *entry = &registry->entries[i];
        if (!bli_selector_matches_validated(pattern, entry->external_id)) continue;
        if (entry->identity_ambiguous || registry->sticky_ambiguity_overflow) {
            return -2;
        }
        if (check_assessment && boot_target_counter_exhausted(entry)) continue;
        return (INTN)i;
    }
    return -1;
}

static BOOLEAN fallback_target_eligible(const BootTarget *entry) {
    if (entry->profile_index != 0) return 0;
    if (entry->source == TARGET_SOURCE_BLS_TYPE2)
        return entry->category == TARGET_CATEGORY_OPERATING_SYSTEM;
    if (entry->source == TARGET_SOURCE_BLS_TYPE1)
        return entry->category == TARGET_CATEGORY_OPERATING_SYSTEM ||
               entry->category == TARGET_CATEGORY_EFI_APPLICATION;
    return 0;
}

static INTN resolve_external_selector(const BootRegistry *registry, const char *selector,
                                      BOOLEAN check_assessment,
                                      BootDefaultSource source) {
    if (registry == 0 || selector == 0 || selector[0] == '\0') return -1;
    BOOLEAN allow_pattern = source == BOOT_DEFAULT_LOADER_CONFIG ||
                            source == BOOT_DEFAULT_LOADER_CONFIG_PREFERRED;
    if (allow_pattern && text_equal_folded(selector, "@saved"))
        return resolve_external_identity(registry, registry->loader_saved_entry,
                                         check_assessment);

    INTN literal = resolve_external_identity(registry, selector, 0);
    if (!allow_pattern || !selector_has_pattern_syntax(selector)) {
        if (literal < 0) return literal;
        return check_assessment &&
               boot_target_counter_exhausted(&registry->entries[(UINTN)literal])
            ? -1 : literal;
    }

    BOOLEAN pattern_valid = bli_selector_valid(selector);
    if (!pattern_valid) return -1;

    INTN pattern = resolve_external_pattern_validated(registry, selector,
                                                       check_assessment);
    if (literal == -2) return -2;
    if (literal >= 0) {
        if (pattern == -2 || (pattern >= 0 && pattern != literal)) return -2;
        return check_assessment &&
               boot_target_counter_exhausted(&registry->entries[(UINTN)literal])
            ? -1 : literal;
    }
    return pattern;
}

static void select_default_index(BootRegistry *registry, UINTN index,
                                 BootDefaultSource source) {
    registry->default_available = 1;
    registry->default_index = index;
    registry->default_source = source;
}

static BOOLEAN try_external_selection(BootRegistry *registry, const char *selector,
                                      BootDefaultSource source, BOOLEAN check_assessment) {
    INTN index;
    if (selector[0] == '\0') return 0;
    index = resolve_external_selector(registry, selector, check_assessment,
                                      source);
    if (index >= 0) {
        select_default_index(registry, (UINTN)index, source);
        return 1;
    }
    if (index == -2) {
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Configured external entry identity is ambiguous; automatic boot disabled");
        return 1;
    }
    return 0;
}

static void resolve_default(BootRegistry *registry) {
    UINTN match_count = 0, match_index = 0;
    BOOLEAN ambiguous = 0;
    registry->default_available = 0;
    registry->default_index = 0;
    registry->default_source = BOOT_DEFAULT_NONE;
    registry->ambiguous_identity_count = 0;
    for (UINTN i = 0; i < registry->count; i++)
        if (registry->entries[i].identity_ambiguous) registry->ambiguous_identity_count++;

    if (registry->sysfail_detection_uncertain) return;

    if (registry->sysfail_occurred &&
        try_external_selection(registry, registry->loader_variable_sysfail,
                               BOOT_DEFAULT_BLI_SYSFAIL, 0)) return;

    if (try_external_selection(registry, registry->loader_variable_oneshot,
                               BOOT_DEFAULT_BLI_ONESHOT, 0)) return;
    if (try_external_selection(registry, registry->loader_variable_preferred,
                               BOOT_DEFAULT_BLI_PREFERRED, 1)) return;
    if (try_external_selection(registry, registry->loader_config_preferred,
                               BOOT_DEFAULT_LOADER_CONFIG_PREFERRED, 1)) return;
    if (try_external_selection(registry, registry->loader_variable_default,
                               BOOT_DEFAULT_BLI, 0)) return;
    if (try_external_selection(registry, registry->loader_config_default,
                               BOOT_DEFAULT_LOADER_CONFIG, 0)) return;

    if (registry->default_id == 0 || registry->default_id[0] == '\0') {
        for (UINTN i = 0; i < registry->count; i++) {
            const BootTarget *entry = &registry->entries[i];
            if (!fallback_target_eligible(entry) || entry->identity_ambiguous ||
                registry->sticky_ambiguity_overflow ||
                boot_target_counter_exhausted(entry))
                continue;
            select_default_index(registry, i, BOOT_DEFAULT_FALLBACK);
            if (registry->timeout_seconds == 0 && !registry->force_menu &&
                !registry->menu_disabled) {
                registry->timeout_seconds = 10;
                registry->automatic_boot = 0;
            }
            return;
        }
        if (registry->count != 0 && registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "No unambiguous, non-exhausted automatic target is available");
        return;
    }
    for (UINTN i = 0; i < registry->count; i++) {
        if (text_equal(registry->entries[i].id, registry->default_id)) {
            match_count++;
            match_index = i;
            ambiguous |= registry->entries[i].identity_ambiguous;
        }
    }
    if (match_count == 1 && !ambiguous && !registry->sticky_ambiguity_overflow) {
        select_default_index(registry, match_index, BOOT_DEFAULT_LEGACY_CONFIG);
        return;
    }
    if (match_count > 1 || ambiguous || sticky_identity_ambiguous(registry, registry->default_id) ||
        registry->sticky_ambiguity_overflow) {
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Configured persistent target identity is ambiguous; automatic boot disabled");
        return;
    }
    if (registry->last_diagnostic[0] == '\0')
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                  "Configured persistent default is unavailable; automatic boot disabled");
}

EFI_STATUS registry_scan(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                         BootRegistry *registry) {
    EFI_STATUS status;
    EFI_STATUS first_operation_status = EFI_SUCCESS;
    EFI_HANDLE *handles = 0;
    UINTN handle_count = 0;
    UINTN volume_count = 0;
    FilesystemVolume *volumes = 0;
    EFI_HANDLE manager_device_handle = 0;
    UINT8 *manager_device_path = 0;
    void *origin_uri_storage = 0;
    UINTN origin_uri_length = 0;
    UINTN manager_device_path_size = 0;
    INTN manager_index = -1;
    BOOLEAN filesystem_inventory_complete = 1;
    BOOLEAN prior_auto_boot_blocked;
    char config_error[BOOT_CONFIG_DIAGNOSTIC_SIZE] = {0};
    if (image_handle == 0 || system_table == 0 || system_table->BootServices == 0 || registry == 0)
        return EFI_INVALID_PARAMETER;
    registry->scan_cleanup_status = EFI_SUCCESS;
    registry->sysfail_occurred = 0;
    registry->sysfail_detection_uncertain = 0;
    registry->sysfail_reason_write_failed = 0;
    registry->sysfail_reason_query_attempted = 0;
    registry->os_handoff_blocked = 1;
    registry->sysfail_reason_state = SYSFAIL_REASON_STATE_UNCHECKED;
    registry->sysfail_reason_publish_status = EFI_SUCCESS;
    registry->sysfail_reason_clear_status = EFI_SUCCESS;
    registry->sysfail_reason_query_status = EFI_UNSUPPORTED;
    registry->sysfail_detection_status = EFI_NOT_READY;
    status = registry_destroy_targets(system_table, registry);
    if (EFI_ERROR(status)) return status;
    status = release_transient_pool(system_table, registry,
        (void **)&registry->bls_diagnostic_details);
    if (EFI_ERROR(status)) return status;
    status = release_bls_diagnostic_batches(system_table, registry);
    if (EFI_ERROR(status)) return status;
    registry->bls_diagnostic_details_length = 0;
    registry->bls_diagnostic_details_capacity = 0;
    registry->bls_diagnostic_details_status = EFI_SUCCESS;
    registry->bls_diagnostic_details_incomplete = 0;
    registry->last_diagnostic[0] = '\0';
    registry->diagnostic_kinds = 0;
    registry->remote_http_available = 0;
    registry->remote_https_available = 0;
    registry->remote_http_query_attempted = 0;
    registry->remote_https_query_attempted = 0;
    registry->remote_http_query_status = EFI_SUCCESS;
    registry->remote_https_query_status = EFI_SUCCESS;
    registry->remote_query_failure_status = EFI_SUCCESS;
    registry->default_source = BOOT_DEFAULT_NONE;
    registry->default_uses_saved = 0;
    registry->loader_device_part_uuid_matches_origin = 0;
    registry->skipped_count = 0;
    registry->duplicate_count = 0;
    registry->conflict_count = 0;
    registry->ambiguous_identity_count = 0;
    registry->ignored_extension_count = 0;
    registry->partition_info_volume_count = 0;
    registry->raw_gpt_volume_count = 0;
    prior_auto_boot_blocked = registry->auto_boot_blocked;
    status = config_load(image_handle, system_table, registry, config_error, sizeof(config_error));
    if (status != EFI_SUCCESS || registry->resource_ownership_uncertain) {
        EFI_STATUS config_status = normalize_service_status(status);
        EFI_STATUS cleanup_status = EFI_SUCCESS;
        BOOLEAN ownership_uncertain = registry->resource_ownership_uncertain;
        if (!ownership_uncertain) {
            cleanup_status = normalize_service_status(
                registry_destroy_targets(system_table, registry));
            if (cleanup_status != EFI_SUCCESS) {
                registry_record_scan_cleanup_status(registry, cleanup_status);
                ownership_uncertain = 1;
                registry->resource_ownership_uncertain = 1;
            }
        }
        if (config_error[0] == '\0') {
            if (registry->last_diagnostic[0] != '\0')
                copy_text(config_error, sizeof(config_error), registry->last_diagnostic);
            else
                copy_text(config_error, sizeof(config_error), ownership_uncertain
                    ? "Configuration processing left firmware resource ownership uncertain"
                    : "Configuration file was rejected; partial settings were discarded");
        }
        EFI_STATUS reset_status = config_reset(system_table, registry);
        registry->remote_uki_enabled = 0;
        registry->remote_http_enabled = 0;
        if (EFI_ERROR(reset_status)) {
            registry_record_scan_cleanup_status(registry, reset_status);
            ownership_uncertain = 1;
            registry->resource_ownership_uncertain = 1;
        }
        registry->skipped_count = 0;
        registry->duplicate_count = 0;
        registry->conflict_count = 0;
        registry->ambiguous_identity_count = 0;
        if (ownership_uncertain) {
            mark_registry_unusable(registry);
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      config_error);
            if (config_status != EFI_SUCCESS) return config_status;
            return registry->scan_cleanup_status != EFI_SUCCESS
                ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
        }
        registry->auto_boot_blocked = prior_auto_boot_blocked;
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic), config_error);
    }
    status = bli_publish_device_part_uuid(image_handle, system_table, registry);
    if (registry->resource_ownership_uncertain) {
        mark_registry_unusable(registry);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
    if (EFI_ERROR(status))
        note_warning(registry, "LoaderDevicePartUUID could not be derived from the VesperBoot boot source");
    BOOLEAN device_part_uuid_matches_origin = 0;
    status = bli_device_part_uuid_matches_image(image_handle, system_table,
                                                 registry,
                                                 &device_part_uuid_matches_origin);
    if (registry->resource_ownership_uncertain) {
        mark_registry_unusable(registry);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
    registry->loader_device_part_uuid_matches_origin =
        !EFI_ERROR(status) && device_part_uuid_matches_origin;
    if (!registry->loader_device_part_uuid_matches_origin)
        note_warning(registry,
            "LoaderDevicePartUUID does not identify this manager origin; boot assessment is suppressed");
    status = bli_publish_image_identifier(image_handle, system_table, registry);
    if (registry->resource_ownership_uncertain) {
        mark_registry_unusable(registry);
        return EFI_ERROR(status) ? status : EFI_ACCESS_DENIED;
    }
    if (EFI_ERROR(status))
        note_warning(registry, "LoaderImageIdentifier could not be derived from the VesperBoot executable path");
    (void)bli_load_selection(system_table, registry);
    registry->sysfail_detection_status = firmware_process_sysfail(system_table, registry);
    if (registry->sysfail_detection_uncertain || registry->os_handoff_blocked)
        registry->auto_boot_blocked = 1;
    reconnect_firmware_controllers(system_table, registry);
    if (registry->resource_ownership_uncertain) {
        mark_registry_unusable(registry);
        return EFI_ACCESS_DENIED;
    }
    EFI_LOADED_IMAGE_PROTOCOL *manager_image = 0;
    void *manager_image_interface = 0;
    BOOLEAN manager_image_open = 0;
    status = system_table->BootServices->OpenProtocol == 0 ||
             system_table->BootServices->CloseProtocol == 0
        ? EFI_UNSUPPORTED
        : normalize_service_status(system_table->BootServices->OpenProtocol(
              image_handle, &loaded_image_guid, &manager_image_interface,
              image_handle, 0, EFI_OPEN_PROTOCOL_GET_PROTOCOL));
    if (status == EFI_SUCCESS) {
        manager_image_open = 1;
        manager_image = manager_image_interface;
    }
    if (status == EFI_SUCCESS && manager_image != 0) {
        if (manager_image->DeviceHandle != 0)
            manager_device_handle = manager_image->DeviceHandle;
        if (registry->remote_uki_enabled && manager_image->FilePath != 0) {
            const char *origin_uri = 0;
            UINTN origin_length = 0;
            EFI_STATUS origin_status = boot_uri_extract_origin(
                manager_image->FilePath, &origin_uri, &origin_length);
            if (origin_status == EFI_SUCCESS && origin_length < UINTPTR_MAX) {
                EFI_STATUS allocation_status;
                origin_uri_storage = alloc_pool(system_table, registry,
                    origin_length + 1, &allocation_status);
                if (allocation_status == EFI_SUCCESS && origin_uri_storage != 0) {
                    for (UINTN i = 0; i < origin_length; i++)
                        ((char *)origin_uri_storage)[i] = origin_uri[i];
                    ((char *)origin_uri_storage)[origin_length] = '\0';
                    origin_uri_length = origin_length;
                } else if (registry->last_diagnostic[0] == '\0') {
                    copy_text(registry->last_diagnostic,
                              sizeof(registry->last_diagnostic),
                              "Network boot origin could not be retained; relative remote UKIs are hidden");
                }
            }
        }
    }
    EFI_STATUS manager_image_close_status = close_registry_protocol(
        system_table, registry, image_handle, &loaded_image_guid, image_handle,
        &manager_image_open);
    manager_image = 0;
    manager_image_interface = 0;
    if (manager_image_close_status != EFI_SUCCESS) {
        (void)release_transient_pool(system_table, registry, &origin_uri_storage);
        mark_registry_unusable(registry);
        return registry->scan_cleanup_status != EFI_SUCCESS
            ? registry->scan_cleanup_status : manager_image_close_status;
    }
    if (registry->resource_ownership_uncertain) {
        (void)release_transient_pool(system_table, registry, &origin_uri_storage);
        mark_registry_unusable(registry);
        return registry->scan_cleanup_status != EFI_SUCCESS
            ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
    }
    if (status == EFI_SUCCESS && manager_device_handle != 0) {
        status = get_device_path(image_handle, system_table, registry,
                                 manager_device_handle,
                                 &manager_device_path, &manager_device_path_size);
        if (status != EFI_SUCCESS) {
            manager_device_path = 0;
            manager_device_path_size = 0;
            if (registry->resource_ownership_uncertain) {
                (void)release_transient_pool(system_table, registry,
                                             &origin_uri_storage);
                mark_registry_unusable(registry);
                return status;
            }
            note_warning(registry,
                "Originating boot-manager device path could not be used for ESP/XBOOTLDR association");
        }
    } else {
        note_warning(registry,
            "Originating loaded-image device is unavailable; ESP/XBOOTLDR association is unknown");
    }
    status = scan_boot_order(image_handle, system_table, registry);
    if (EFI_ERROR(status) && status != EFI_NOT_FOUND && status != EFI_UNSUPPORTED &&
        first_operation_status == EFI_SUCCESS)
        first_operation_status = status;
    if (registry->resource_ownership_uncertain) {
        BOOLEAN transferred;
        (void)release_pool(system_table, registry,
                           manager_device_path, &transferred);
        if (transferred) manager_device_path = 0;
        (void)release_transient_pool(system_table, registry, &origin_uri_storage);
        mark_registry_unusable(registry);
        if (first_operation_status != EFI_SUCCESS)
            return first_operation_status;
        return registry->scan_cleanup_status != EFI_SUCCESS
            ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
    }
    if (EFI_ERROR(status) && status != EFI_NOT_FOUND && status != EFI_UNSUPPORTED) {
        block_auto_boot_for_incomplete_inventory(registry);
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "BootOrder could not be read completely; automatic boot is blocked");
    }
    status = system_table->BootServices->LocateHandleBuffer == 0
        ? EFI_UNSUPPORTED
        : normalize_service_status(system_table->BootServices->LocateHandleBuffer(
              EFI_LOCATE_BY_PROTOCOL, &simple_file_system_guid, 0,
              &handle_count, &handles));
    if (EFI_ERROR(status) && status != EFI_NOT_FOUND && status != EFI_UNSUPPORTED &&
        first_operation_status == EFI_SUCCESS)
        first_operation_status = status;
    if (status != EFI_SUCCESS || handles == 0) {
        registry->boot_filesystem_inventory_complete = 0;
        block_auto_boot_for_incomplete_inventory(registry);
        note_skipped(registry, "UEFI SimpleFileSystem handles could not be enumerated");
        BOOLEAN transferred;
        (void)release_pool(system_table, registry, handles, &transferred);
        (void)release_pool(system_table, registry, manager_device_path,
                           &transferred);
        (void)release_transient_pool(system_table, registry, &origin_uri_storage);
        if (registry->resource_ownership_uncertain) {
            mark_registry_unusable(registry);
            if (first_operation_status != EFI_SUCCESS)
                return first_operation_status;
            return registry->scan_cleanup_status != EFI_SUCCESS
                ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
        }
        resolve_default(registry);
        status = bli_publish_entries(system_table, registry);
        if (EFI_ERROR(status)) {
            registry->auto_boot_blocked = 1;
            registry->automatic_boot = 0;
            registry->force_menu = 1;
            registry->menu_disabled = 0;
        }
        if (EFI_ERROR(status) && registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Boot Loader Interface publication failed; automatic boot blocked");
        if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
            first_operation_status = status;
        if (registry->scan_cleanup_status != EFI_SUCCESS) {
            block_auto_boot_for_incomplete_inventory(registry);
            return first_operation_status != EFI_SUCCESS
                ? first_operation_status : registry->scan_cleanup_status;
        }
        if (first_operation_status != EFI_SUCCESS) return first_operation_status;
        return registry->count != 0 ? EFI_SUCCESS : EFI_NOT_FOUND;
    }
    if (handle_count > UINT64_MAX / sizeof(FilesystemVolume)) {
        if (first_operation_status == EFI_SUCCESS)
            first_operation_status = EFI_BAD_BUFFER_SIZE;
        filesystem_inventory_complete = 0;
        note_skipped(registry, "Filesystem descriptor size exceeds the addressable allocation range");
    } else if (handle_count != 0) {
        volumes = alloc_pool(system_table, registry,
                             handle_count * sizeof(FilesystemVolume), &status);
        if (EFI_ERROR(status)) {
            if (first_operation_status == EFI_SUCCESS)
                first_operation_status = status;
            filesystem_inventory_complete = 0;
            note_skipped(registry, "Filesystem discovery descriptor allocation failed");
        } else {
            for (UINTN i = 0; i < handle_count; i++) {
                FilesystemVolume volume = {0};
                volume.handle = handles[i];
                status = get_device_path(image_handle, system_table, registry,
                                         handles[i],
                                         &volume.device_path, &volume.device_path_size);
                if (EFI_ERROR(status)) {
                    if (status != EFI_NOT_FOUND && status != EFI_UNSUPPORTED &&
                        first_operation_status == EFI_SUCCESS)
                        first_operation_status = status;
                    filesystem_inventory_complete = 0;
                    note_skipped(registry, "Filesystem device path unavailable");
                    if (registry->resource_ownership_uncertain)
                        goto scan_cleanup;
                    continue;
                }
                BOOLEAN unsupported_partition = 0;
                volume.role = classify_volume(image_handle, system_table,
                                               handles[i],
                                               volume.device_path, volume.device_path_size,
                                               registry, &volume.identity_validated,
                                               &unsupported_partition);
                if (registry->resource_ownership_uncertain) {
                    volumes[volume_count++] = volume;
                    goto scan_cleanup;
                }
                if (unsupported_partition) {
                    BOOLEAN transferred = 0;
                    status = release_pool(system_table, registry, volume.device_path,
                                          &transferred);
                    if (transferred) volume.device_path = 0;
                    if (EFI_ERROR(status)) {
                        volumes[volume_count++] = volume;
                        goto scan_cleanup;
                    }
                    continue;
                }
                make_volume_id(volume.device_path, volume.device_path_size,
                               volume.volume_id, sizeof(volume.volume_id));
                volume.disk_path_size = disk_path_prefix_size(volume.device_path,
                                                               volume.device_path_size);
                make_disk_id(volume.device_path, volume.disk_path_size,
                             volume.disk_id, sizeof(volume.disk_id));
                if (volume.role == BOOT_VOLUME_UNCLASSIFIED ||
                    volume.volume_id[0] == '\0' || volume.disk_id[0] == '\0')
                    filesystem_inventory_complete = 0;
                volume.order = volume_count;
                volumes[volume_count++] = volume;
            }
            sort_volume_array(volumes, volume_count);
            manager_index = manager_volume_index(volumes, volume_count,
                manager_device_handle, manager_device_path, manager_device_path_size);
            if (manager_index < 0 && manager_device_handle != 0)
                note_warning(registry,
                    "Originating boot-manager filesystem was not uniquely present in the exposed volume inventory");
        }
    }
    mark_ambiguous_volume_identities(system_table, registry, volumes, volume_count);
    assign_volume_precedence(volumes, volume_count, manager_index);
    UINTN boot_filesystem_count = 0;
    for (UINTN i = 0; i < volume_count; i++)
        if (volumes[i].role == BOOT_VOLUME_ESP ||
            volumes[i].role == BOOT_VOLUME_XBOOTLDR) boot_filesystem_count++;
    if (boot_filesystem_count != 0) {
        if (boot_filesystem_count > UINT64_MAX / sizeof(BootFilesystem)) {
            if (first_operation_status == EFI_SUCCESS)
                first_operation_status = EFI_BAD_BUFFER_SIZE;
            filesystem_inventory_complete = 0;
        } else {
            registry->boot_filesystems = alloc_pool(system_table, registry,
                boot_filesystem_count * sizeof(BootFilesystem), &status);
            if (EFI_ERROR(status)) {
                if (first_operation_status == EFI_SUCCESS)
                    first_operation_status = status;
                filesystem_inventory_complete = 0;
                note_skipped(registry, "Boot filesystem ownership inventory allocation failed");
            } else {
                UINTN destination = 0;
                for (UINTN i = 0; i < volume_count; i++) {
                    if (volumes[i].role != BOOT_VOLUME_ESP &&
                        volumes[i].role != BOOT_VOLUME_XBOOTLDR) continue;
                    BootFilesystem *saved = &registry->boot_filesystems[destination++];
                    saved->handle = volumes[i].handle;
                    saved->role = volumes[i].role;
                    saved->identity_ambiguous = volumes[i].identity_ambiguous;
                    copy_text(saved->volume_id, sizeof(saved->volume_id), volumes[i].volume_id);
                    copy_text(saved->disk_id, sizeof(saved->disk_id), volumes[i].disk_id);
                }
                registry->boot_filesystem_count = destination;
            }
        }
    }
    registry->boot_filesystem_inventory_complete = filesystem_inventory_complete;
    if (!registry->boot_filesystem_inventory_complete)
        block_auto_boot_for_incomplete_inventory(registry);
    for (UINTN i = 0; i < volume_count; i++) {
        FilesystemVolume *volume = &volumes[i];
        status = scan_directory(image_handle, system_table, registry, volume,
                                (const char *)origin_uri_storage,
                                origin_uri_length, bls_entries_path, 0);
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            status != EFI_UNSUPPORTED && status != EFI_COMPROMISED_DATA &&
            first_operation_status == EFI_SUCCESS)
            first_operation_status = status;
        if (EFI_ERROR(registry->remote_query_failure_status) &&
            first_operation_status == EFI_SUCCESS)
            first_operation_status = registry->remote_query_failure_status;
        if (registry->resource_ownership_uncertain) break;
        status = scan_directory(image_handle, system_table, registry, volume,
                                (const char *)origin_uri_storage, origin_uri_length,
                                uki_path, 1);
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            status != EFI_UNSUPPORTED && status != EFI_COMPROMISED_DATA &&
            first_operation_status == EFI_SUCCESS)
            first_operation_status = status;
        if (EFI_ERROR(registry->remote_query_failure_status) &&
            first_operation_status == EFI_SUCCESS)
            first_operation_status = registry->remote_query_failure_status;
        if (registry->resource_ownership_uncertain) break;
        UINT64 removable_size = 0;
        status = check_target_file_sized(image_handle, system_table, registry,
                                         volume->handle,
                                         "\\EFI\\BOOT\\BOOTX64.EFI",
                                         &removable_size, 0);
        if (EFI_ERROR(status) && status != EFI_NOT_FOUND &&
            first_operation_status == EFI_SUCCESS)
            first_operation_status = status;
        if (status == EFI_SUCCESS) {
            BOOLEAN self_target = 0;
            status = is_self_path(image_handle, volume->handle,
                                  "\\EFI\\BOOT\\BOOTX64.EFI", system_table,
                                  registry, &self_target);
            if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
                first_operation_status = status;
            if (status == EFI_SUCCESS && !self_target) {
                BootTarget target = {0};
                static const char removable_path[] = "\\EFI\\BOOT\\BOOTX64.EFI";
                static const char removable_title[] = "EFI removable-media application";
                target.source = TARGET_SOURCE_REMOVABLE;
                target.category = TARGET_CATEGORY_REMOVABLE_APPLICATION;
                target.device_handle = volume->handle;
                target.volume_role = volume->role;
                target.volume_order = volume->order;
                target.assessment_origin_associated =
                    volume->assessment_origin_associated;
                copy_text(target.volume_id, sizeof(target.volume_id), volume->volume_id);
                copy_text(target.disk_id, sizeof(target.disk_id), volume->disk_id);
                TargetIdentitySpec target_identity = {
                    .external_id = "BOOTX64",
                    .external_base_id = "",
                    .id_prefix = "REMOVABLE",
                    .volume_id = volume->volume_id,
                    .stable_stem = "BOOTX64"
                };
                status = set_target_text_identity(system_table, registry, &target,
                    &target_identity, removable_title, removable_path, "", "");
                if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
                    first_operation_status = status;
                if (EFI_ERROR(status)) {
                    registry->boot_filesystem_inventory_complete = 0;
                    block_auto_boot_for_incomplete_inventory(registry);
                    note_skipped(registry, "Removable target text allocation failed");
                    (void)free_target(system_table, registry, &target);
                } else {
                    status = append_file_device_path(image_handle, system_table,
                        registry,
                        volume->handle, removable_path, &target.device_path,
                        &target.device_path_size);
                    if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
                        first_operation_status = status;
                    if (EFI_ERROR(status)) {
                        registry->boot_filesystem_inventory_complete = 0;
                        block_auto_boot_for_incomplete_inventory(registry);
                        note_skipped(registry, "Removable target device path unavailable");
                        (void)free_target(system_table, registry, &target);
                    } else {
                        status = registry_add(system_table, registry, &target);
                        if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
                            first_operation_status = status;
                        if (EFI_ERROR(status)) {
                            registry->boot_filesystem_inventory_complete = 0;
                            block_auto_boot_for_incomplete_inventory(registry);
                        }
                    }
                }
            } else if (status != EFI_SUCCESS) {
                registry->boot_filesystem_inventory_complete = 0;
                block_auto_boot_for_incomplete_inventory(registry);
                note_skipped(registry, "Removable-media self-target identity could not be verified");
            } else if (self_target) {
                note_skipped(registry, "VesperBoot removable-media self-target excluded");
            }
        } else if (status != EFI_NOT_FOUND) {
            registry->boot_filesystem_inventory_complete = 0;
            block_auto_boot_for_incomplete_inventory(registry);
            note_skipped(registry, "Removable-media target availability could not be determined");
        }
        if (registry->resource_ownership_uncertain) break;
    }
scan_cleanup:
    {
        EFI_STATUS operation_status = status;
        BOOLEAN transferred;
        EFI_STATUS release_status = EFI_SUCCESS;
        if (!registry->resource_ownership_uncertain) {
            for (UINTN i = 0; i < volume_count; i++) {
                if (volumes[i].device_path == 0) continue;
                release_status = release_pool(system_table, registry,
                                               volumes[i].device_path, &transferred);
                if (transferred) volumes[i].device_path = 0;
                if (EFI_ERROR(release_status)) break;
            }
        }
        (void)release_pool(system_table, registry, volumes, &transferred);
        (void)release_pool(system_table, registry, handles, &transferred);
        (void)release_pool(system_table, registry, manager_device_path, &transferred);
        (void)release_transient_pool(system_table, registry, &origin_uri_storage);
        if (registry->resource_ownership_uncertain) {
            mark_registry_unusable(registry);
            if (first_operation_status != EFI_SUCCESS)
                return first_operation_status;
            if (operation_status != EFI_SUCCESS && operation_status != EFI_NOT_FOUND &&
                operation_status != EFI_UNSUPPORTED)
                return operation_status;
            return registry->scan_cleanup_status != EFI_SUCCESS
                ? registry->scan_cleanup_status : EFI_ACCESS_DENIED;
        }
    }
    if (registry->scan_cleanup_status != EFI_SUCCESS)
        block_auto_boot_for_incomplete_inventory(registry);
    if (!registry->boot_filesystem_inventory_complete)
        block_auto_boot_for_incomplete_inventory(registry);
    status = sort_registry(system_table, registry);
    if (EFI_ERROR(status)) {
        registry->auto_boot_blocked = 1;
        registry->automatic_boot = 0;
        registry->force_menu = 1;
        registry->menu_disabled = 0;
        if (registry->last_diagnostic[0] == '\0')
            copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                      "Target ordering failed; automatic boot blocked");
        return first_operation_status != EFI_SUCCESS
            ? first_operation_status : status;
    }
    status = bli_publish_entries(system_table, registry);
    if (EFI_ERROR(status)) {
        registry->auto_boot_blocked = 1;
        registry->automatic_boot = 0;
        registry->force_menu = 1;
        registry->menu_disabled = 0;
    }
    if (EFI_ERROR(status) && registry->last_diagnostic[0] == '\0')
        copy_text(registry->last_diagnostic, sizeof(registry->last_diagnostic),
                  "Boot Loader Interface publication failed; automatic boot blocked");
    if (EFI_ERROR(status) && first_operation_status == EFI_SUCCESS)
        first_operation_status = status;
    resolve_default(registry);
    if (first_operation_status != EFI_SUCCESS) return first_operation_status;
    if (registry->scan_cleanup_status != EFI_SUCCESS)
        return registry->scan_cleanup_status;
    return registry->count != 0 ? EFI_SUCCESS : EFI_NOT_FOUND;
}
