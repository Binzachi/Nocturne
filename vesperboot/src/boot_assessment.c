#include "boot_manager.h"

#define DP_TYPE_MEDIA 0x04
#define DP_SUBTYPE_FILE_PATH 0x04
#define DP_TYPE_END 0x7F
#define DP_SUBTYPE_END_ENTIRE 0xFF
#define BOOT_COUNT_PATH_ATTRIBUTES (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static EFI_GUID loader_variable_guid = EFI_LOADER_VARIABLE_GUID;
static CHAR16 loader_boot_count_path_name[] = {
    'L','o','a','d','e','r','B','o','o','t','C','o','u','n','t','P','a','t','h',0
};
/* The update transaction can simultaneously own old/new device paths and file info. */
static void *retained_assessment_pools[3];
static UINTN retained_assessment_pool_count;
static EFI_FILE_PROTOCOL *retained_assessment_files[2];
static UINTN retained_assessment_file_count;

static EFI_STATUS normalize_status(EFI_STATUS status) {
    return status == EFI_SUCCESS ? status
        : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
}

static EFI_STATUS retain_assessment_pool(void **allocation) {
    if (allocation == 0 || *allocation == 0) return EFI_SUCCESS;
    for (UINTN i = 0; i < retained_assessment_pool_count; i++) {
        if (retained_assessment_pools[i] == *allocation) {
            *allocation = 0;
            efi_mark_launch_resource_uncertain();
            return EFI_SUCCESS;
        }
    }
    if (retained_assessment_pool_count >=
        sizeof(retained_assessment_pools) / sizeof(retained_assessment_pools[0])) {
        efi_mark_launch_resource_uncertain();
        return EFI_OUT_OF_RESOURCES;
    }
    retained_assessment_pools[retained_assessment_pool_count++] = *allocation;
    *allocation = 0;
    efi_mark_launch_resource_uncertain();
    return EFI_SUCCESS;
}

static EFI_STATUS release_assessment_pool(EFI_SYSTEM_TABLE *system_table,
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
    EFI_STATUS retain_status = retain_assessment_pool(allocation);
    return EFI_ERROR(retain_status) ? retain_status : status;
}

static EFI_STATUS retain_assessment_file(EFI_FILE_PROTOCOL **file) {
    if (file == 0 || *file == 0) return EFI_SUCCESS;
    for (UINTN i = 0; i < retained_assessment_file_count; i++) {
        if (retained_assessment_files[i] == *file) {
            *file = 0;
            efi_mark_launch_resource_uncertain();
            return EFI_SUCCESS;
        }
    }
    if (retained_assessment_file_count >=
        sizeof(retained_assessment_files) / sizeof(retained_assessment_files[0])) {
        efi_mark_launch_resource_uncertain();
        return EFI_OUT_OF_RESOURCES;
    }
    retained_assessment_files[retained_assessment_file_count++] = *file;
    *file = 0;
    efi_mark_launch_resource_uncertain();
    return EFI_SUCCESS;
}

static EFI_STATUS close_assessment_file(EFI_FILE_PROTOCOL **file) {
    EFI_STATUS status;
    if (file == 0 || *file == 0) return EFI_SUCCESS;
    if ((*file)->Close == 0) {
        status = EFI_UNSUPPORTED;
        EFI_STATUS retain_status = retain_assessment_file(file);
        return EFI_ERROR(retain_status) ? retain_status : status;
    }
    status = (*file)->Close(*file);
    *file = 0;
    return normalize_status(status);
}

static EFI_STATUS close_assessment_protocol(EFI_SYSTEM_TABLE *system_table,
                                            EFI_HANDLE handle, EFI_GUID *guid,
                                            EFI_HANDLE image_handle,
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
    efi_mark_launch_resource_uncertain();
    return normalize_status(status);
}

static BOOLEAN text_equal(const char *left, const char *right) {
    UINTN i = 0;
    if (left == 0 || right == 0) return 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (left[i] != right[i]) return 0;
        i++;
    }
    return left[i] == right[i];
}

static char ascii_fold(char value) {
    return value >= 'A' && value <= 'Z' ? (char)(value + ('a' - 'A')) : value;
}

static UINT16 read_u16(const UINT8 *data) {
    return (UINT16)((UINT16)data[0] | ((UINT16)data[1] << 8));
}

static UINT64 read_u64(const UINT8 *data) {
    return (UINT64)data[0] | ((UINT64)data[1] << 8) |
           ((UINT64)data[2] << 16) | ((UINT64)data[3] << 24) |
           ((UINT64)data[4] << 32) | ((UINT64)data[5] << 40) |
           ((UINT64)data[6] << 48) | ((UINT64)data[7] << 56);
}

static void write_u16(UINT8 *data, UINT16 value) {
    data[0] = (UINT8)value;
    data[1] = (UINT8)(value >> 8);
}

static void write_u64(UINT8 *data, UINT64 value) {
    for (UINTN i = 0; i < sizeof(value); i++) data[i] = (UINT8)(value >> (i * 8));
}

static EFI_STATUS clear_boot_count_path(EFI_SYSTEM_TABLE *system_table) {
    EFI_STATUS status;
    if (system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->SetVariable == 0)
        return EFI_UNSUPPORTED;
    status = system_table->RuntimeServices->SetVariable(
        loader_boot_count_path_name, &loader_variable_guid,
        BOOT_COUNT_PATH_ATTRIBUTES, 0, 0);
    return status == EFI_NOT_FOUND ? EFI_SUCCESS : normalize_status(status);
}

static BOOLEAN countable_linux_target(const BootTarget *target) {
    const char *path;
    return target != 0 && target->has_boot_count &&
           target->category == TARGET_CATEGORY_OPERATING_SYSTEM &&
           (target->source == TARGET_SOURCE_BLS_TYPE1 ||
            target->source == TARGET_SOURCE_BLS_TYPE2) &&
           (target->volume_role == BOOT_VOLUME_ESP ||
            target->volume_role == BOOT_VOLUME_XBOOTLDR) &&
           (path = boot_target_text(target, target->boot_count_path)) != 0 &&
           target->boot_count_path.length != 0 && path[0] != '\0';
}

typedef struct {
    const char *value;
    UINTN length;
} AssessmentPath;

typedef struct {
    void *storage;
    AssessmentPath next;
    AssessmentPath good;
    AssessmentPath bad;
    UINTN filename_offset;
    UINTN filename_length;
    UINTN left_offset;
    UINTN left_width;
    UINTN done_offset;
    UINTN done_width;
} CounterPaths;

static EFI_STATUS allocate_ascii_path(EFI_SYSTEM_TABLE *system_table,
                                      AssessmentPath path,
                                      CHAR16 **wide_path_out) {
    void *allocation = 0;
    UINTN bytes;
    EFI_STATUS status;
    if (wide_path_out != 0) *wide_path_out = 0;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0 || wide_path_out == 0 ||
        path.value == 0 || path.length == 0 || path.value[0] != '\\' ||
        path.length >= UINTPTR_MAX / sizeof(CHAR16))
        return EFI_INVALID_PARAMETER;
    if (path.value[path.length] != '\0') return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < path.length; i++)
        if ((UINT8)path.value[i] == 0 || (UINT8)path.value[i] > 0x7f)
            return EFI_UNSUPPORTED;
    bytes = (path.length + 1) * sizeof(CHAR16);
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, bytes,
                                                       &allocation);
    if (status != EFI_SUCCESS) return normalize_status(status);
    if (allocation == 0) return EFI_COMPROMISED_DATA;
    CHAR16 *wide_path = allocation;
    for (UINTN i = 0; i < path.length; i++) wide_path[i] = (UINT8)path.value[i];
    wide_path[path.length] = 0;
    *wide_path_out = wide_path;
    return EFI_SUCCESS;
}

static BOOLEAN assessment_path_equal_fold(AssessmentPath left,
                                          AssessmentPath right) {
    if (left.value == 0 || right.value == 0 || left.length != right.length)
        return 0;
    for (UINTN i = 0; i < left.length; i++)
        if (ascii_fold(left.value[i]) != ascii_fold(right.value[i])) return 0;
    return 1;
}

static BOOLEAN checked_add_n(UINTN left, UINTN right, UINTN *result) {
    if (result == 0 || left > UINTPTR_MAX - right) return 0;
    *result = left + right;
    return 1;
}

static EFI_STATUS boot_path_exists(EFI_HANDLE image_handle,
                                   EFI_SYSTEM_TABLE *system_table,
                                   EFI_HANDLE handle,
                                   AssessmentPath path, BOOLEAN *exists) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    void *file_system_interface = 0;
    EFI_FILE_PROTOCOL *root = 0, *file = 0;
    EFI_GUID file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    CHAR16 *wide_path = 0;
    EFI_STATUS status, close_status;
    BOOLEAN file_system_open = 0, file_system_close_attempted = 0;
    if (exists != 0) *exists = 0;
    if (system_table == 0 || system_table->BootServices == 0 || handle == 0 ||
        path.value == 0 || path.length == 0 || exists == 0)
        return EFI_INVALID_PARAMETER;
    if (image_handle == 0 || system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = allocate_ascii_path(system_table, path, &wide_path);
    if (status != EFI_SUCCESS) return status;
    status = system_table->BootServices->OpenProtocol(handle, &file_system_guid,
        &file_system_interface, image_handle, 0, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) {
        status = normalize_status(status);
        goto done;
    }
    file_system_open = 1;
    if (file_system_interface == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    file_system = file_system_interface;
    if (file_system->OpenVolume == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = file_system->OpenVolume(file_system, &root);
    file_system_close_attempted = 1;
    close_status = close_assessment_protocol(system_table, handle,
        &file_system_guid, image_handle, &file_system_open);
    if (close_status != EFI_SUCCESS) {
        if (root != 0) {
            (void)retain_assessment_file(&root);
        }
        status = status != EFI_SUCCESS ? normalize_status(status) : close_status;
        goto done;
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS primary_status = normalize_status(status);
        if (root != 0) (void)retain_assessment_file(&root);
        status = primary_status;
        goto done;
    }
    if (root == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    if (root->Open == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = root->Open(root, &file, wide_path, EFI_FILE_MODE_READ, 0);
    if (status == EFI_SUCCESS && file != 0) {
        *exists = 1;
        close_status = close_assessment_file(&file);
        if (status == EFI_SUCCESS && EFI_ERROR(close_status)) status = close_status;
    } else if (status == EFI_NOT_FOUND && file == 0) {
        status = EFI_SUCCESS;
    } else {
        EFI_STATUS primary = status == EFI_SUCCESS ? EFI_COMPROMISED_DATA
            : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
        if (file != 0) (void)retain_assessment_file(&file);
        status = primary;
    }
done:
    close_status = close_assessment_file(&root);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    if (file_system_open && !file_system_close_attempted) {
        close_status = close_assessment_protocol(system_table, handle,
            &file_system_guid, image_handle, &file_system_open);
        if (status == EFI_SUCCESS && close_status != EFI_SUCCESS)
            status = close_status;
    }
    void *wide_allocation = wide_path;
    close_status = release_assessment_pool(system_table, &wide_allocation);
    if (status == EFI_SUCCESS && close_status != EFI_SUCCESS) status = close_status;
    return status;
}

static BOOLEAN same_boot_filesystem(const BootTarget *target, const BootFilesystem *filesystem) {
    if (target->device_handle == filesystem->handle) return 1;
    return !target->volume_identity_ambiguous && !filesystem->identity_ambiguous &&
           target->volume_id[0] != '\0' && filesystem->volume_id[0] != '\0' &&
           target->disk_id[0] != '\0' && filesystem->disk_id[0] != '\0' &&
           text_equal(target->volume_id, filesystem->volume_id) &&
           text_equal(target->disk_id, filesystem->disk_id);
}

static EFI_STATUS make_counter_paths(EFI_SYSTEM_TABLE *system_table,
                                     const BootTarget *target,
                                     CounterPaths *paths) {
    const char *source;
    UINTN length, slash, plus, dot, suffix_length, left_offset, left_width;
    UINTN done_offset, done_width, new_done_width, new_name_length;
    UINTN next_length, good_length, bad_length, storage_size = 0;
    UINTN cursor, new_dot, bad_cursor;
    BOOLEAN left_nonzero = 0;
    void *allocation = 0;
    EFI_STATUS status;
    if (paths != 0) *paths = (CounterPaths){0};
    if (system_table == 0 || system_table->BootServices == 0 || target == 0 ||
        paths == 0 || !target->has_boot_count ||
        system_table->BootServices->AllocatePool == 0)
        return EFI_INVALID_PARAMETER;
    source = boot_target_text(target, target->boot_count_path);
    length = target->boot_count_path.length;
    if (source == 0 || length == 0 || source[length] != '\0' ||
        source[0] != '\\')
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < length; i++)
        if (source[i] == '\0') return EFI_COMPROMISED_DATA;
    slash = plus = dot = length;
    while (slash > 0 && source[slash - 1] != '\\') slash--;
    for (UINTN i = slash; i < length; i++) {
        if (source[i] == '+') plus = i;
        if (source[i] == '.') dot = i;
    }
    if (slash == 0 || plus == length || dot <= plus || dot == length ||
        plus + 1 >= dot)
        return EFI_COMPROMISED_DATA;
    left_offset = target->boot_count_left_offset;
    left_width = target->boot_count_left_width;
    done_offset = target->boot_count_done_offset;
    done_width = target->boot_count_done_width;
    if (left_offset != plus + 1 || left_width == 0 ||
        left_width > dot - left_offset)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = left_offset; i < left_offset + left_width; i++) {
        if (source[i] < '0' || source[i] > '9') return EFI_COMPROMISED_DATA;
        if (source[i] != '0') left_nonzero = 1;
    }
    if (done_width == 0) {
        if (done_offset != 0 || left_offset + left_width != dot)
            return EFI_COMPROMISED_DATA;
    } else if (done_offset != left_offset + left_width + 1 ||
               done_offset > dot || done_width != dot - done_offset ||
               source[left_offset + left_width] != '-') {
        return EFI_COMPROMISED_DATA;
    }
    if (done_width != 0)
        for (UINTN i = done_offset; i < done_offset + done_width; i++)
            if (source[i] < '0' || source[i] > '9')
                return EFI_COMPROMISED_DATA;

    new_done_width = done_width == 0 ? 1 : done_width;
    suffix_length = length - dot;
    new_name_length = plus - slash;
    if (!checked_add_n(new_name_length, 1, &new_name_length) ||
        !checked_add_n(new_name_length, left_width, &new_name_length) ||
        !checked_add_n(new_name_length, 1, &new_name_length) ||
        !checked_add_n(new_name_length, new_done_width, &new_name_length) ||
        !checked_add_n(new_name_length, suffix_length, &new_name_length) ||
        !checked_add_n(slash, new_name_length, &next_length))
        return EFI_BAD_BUFFER_SIZE;
    good_length = plus;
    if (!checked_add_n(good_length, suffix_length, &good_length))
        return EFI_BAD_BUFFER_SIZE;
    bad_length = plus;
    if (!checked_add_n(bad_length, 1, &bad_length) ||
        !checked_add_n(bad_length, left_width, &bad_length) ||
        !checked_add_n(bad_length, 1, &bad_length) ||
        !checked_add_n(bad_length, new_done_width, &bad_length) ||
        !checked_add_n(bad_length, suffix_length, &bad_length))
        return EFI_BAD_BUFFER_SIZE;
    storage_size = next_length;
    if (!checked_add_n(storage_size, good_length, &storage_size) ||
        !checked_add_n(storage_size, bad_length, &storage_size) ||
        !checked_add_n(storage_size, 3, &storage_size))
        return EFI_BAD_BUFFER_SIZE;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
                                                       storage_size, &allocation);
    if (status != EFI_SUCCESS) return normalize_status(status);
    if (allocation == 0) return EFI_COMPROMISED_DATA;

    char *next = allocation;
    char *good = next + next_length + 1;
    char *bad = good + good_length + 1;
    for (UINTN i = 0; i < plus; i++) next[i] = source[i];
    cursor = plus;
    next[cursor++] = '+';
    for (UINTN i = 0; i < left_width; i++)
        next[cursor++] = source[left_offset + i];
    if (left_nonzero) {
        for (UINTN i = left_width; i > 0; i--) {
            char *digit = &next[cursor - left_width + i - 1];
            if (*digit != '0') { (*digit)--; break; }
            *digit = '9';
        }
    }
    next[cursor++] = '-';
    if (done_width == 0) {
        next[cursor++] = '1';
    } else {
        for (UINTN i = 0; i < done_width; i++) next[cursor++] = source[done_offset + i];
        BOOLEAN carry = 1;
        for (UINTN i = done_width; i > 0 && carry; i--) {
            char *digit = &next[cursor - done_width + i - 1];
            if (*digit == '9') *digit = '0';
            else { (*digit)++; carry = 0; }
        }
        if (carry)
            for (UINTN i = 0; i < done_width; i++)
                next[cursor - done_width + i] = '9';
    }
    for (UINTN i = dot; i < length; i++) next[cursor++] = source[i];
    if (cursor != next_length) { status = EFI_COMPROMISED_DATA; goto invalid; }
    next[cursor] = '\0';

    new_dot = plus + 1 + left_width + 1 + new_done_width;
    cursor = plus;
    for (UINTN i = new_dot; i < next_length; i++) good[cursor++] = next[i];
    if (cursor != good_length) { status = EFI_COMPROMISED_DATA; goto invalid; }
    good[cursor] = '\0';

    bad_cursor = 0;
    for (UINTN i = 0; i < plus; i++) bad[bad_cursor++] = next[i];
    bad[bad_cursor++] = '+';
    for (UINTN i = 0; i < left_width; i++) bad[bad_cursor++] = '0';
    bad[bad_cursor++] = '-';
    for (UINTN i = 0; i < new_done_width; i++)
        bad[bad_cursor++] = next[plus + 1 + left_width + 1 + i];
    for (UINTN i = new_dot; i < next_length; i++) bad[bad_cursor++] = next[i];
    if (bad_cursor != bad_length) { status = EFI_COMPROMISED_DATA; goto invalid; }
    bad[bad_cursor] = '\0';

    paths->storage = allocation;
    paths->next = (AssessmentPath){next, next_length};
    paths->good = (AssessmentPath){good, good_length};
    paths->bad = (AssessmentPath){bad, bad_length};
    paths->filename_offset = slash;
    paths->filename_length = new_name_length;
    paths->left_offset = plus + 1;
    paths->left_width = left_width;
    paths->done_offset = plus + left_width + 2;
    paths->done_width = new_done_width;
    return EFI_SUCCESS;
invalid:
    {
        void *failed_allocation = allocation;
        EFI_STATUS release_status = release_assessment_pool(system_table,
                                                             &failed_allocation);
        return status != EFI_SUCCESS ? status : release_status;
    }
}

static EFI_STATUS boot_count_paths_unambiguous(EFI_HANDLE image_handle,
                                                EFI_SYSTEM_TABLE *system_table,
                                                const BootRegistry *registry,
                                                const BootTarget *target,
                                                const CounterPaths *paths,
                                                BOOLEAN include_target_filesystem,
                                                BOOLEAN *unambiguous) {
    const AssessmentPath candidate_paths[3] = {
        paths == 0 ? (AssessmentPath){0} : paths->next,
        paths == 0 ? (AssessmentPath){0} : paths->good,
        paths == 0 ? (AssessmentPath){0} : paths->bad
    };
    BOOLEAN target_filesystem_found = 0;
    if (unambiguous != 0) *unambiguous = 0;
    if (system_table == 0 || registry == 0 || target == 0 || paths == 0 ||
        candidate_paths[0].value == 0 || candidate_paths[1].value == 0 ||
        candidate_paths[2].value == 0 || unambiguous == 0)
        return EFI_INVALID_PARAMETER;
    if (!registry->boot_filesystem_inventory_complete)
        return EFI_NOT_READY;
    if (registry->boot_filesystem_count != 0 && registry->boot_filesystems == 0)
        return EFI_COMPROMISED_DATA;
    if (!registry->controller_reconnection_complete)
        return EFI_NOT_READY;
    /* A manually selected entry may remain launchable when its persistent or
     * physical-volume identity is ambiguous. Assessment mutation is stricter:
     * neither the selected file nor the boot-count path can identify one
     * physical installation safely until discovery has established ownership. */
    if (registry->sticky_ambiguity_overflow || target->identity_ambiguous ||
        target->volume_identity_ambiguous)
        return EFI_ACCESS_DENIED;
    if (target->volume_role != BOOT_VOLUME_ESP && target->volume_role != BOOT_VOLUME_XBOOTLDR)
        return EFI_UNSUPPORTED;
    for (UINTN i = 0; i < registry->boot_filesystem_count; i++) {
        const BootFilesystem *filesystem = &registry->boot_filesystems[i];
        EFI_STATUS status;
        if (filesystem->role != BOOT_VOLUME_ESP && filesystem->role != BOOT_VOLUME_XBOOTLDR)
            continue;
        BOOLEAN is_target_filesystem = same_boot_filesystem(target, filesystem);
        if (is_target_filesystem) target_filesystem_found = 1;
        if (is_target_filesystem && !include_target_filesystem) continue;
        for (UINTN path_index = 0; path_index < 3; path_index++) {
            BOOLEAN exists = 0, duplicate_path = 0;
            for (UINTN previous = 0; previous < path_index; previous++)
                if (assessment_path_equal_fold(candidate_paths[path_index],
                                               candidate_paths[previous]))
                    duplicate_path = 1;
            if (duplicate_path) continue;
            status = boot_path_exists(image_handle, system_table,
                                      filesystem->handle,
                                      candidate_paths[path_index], &exists);
            if (EFI_ERROR(status)) return status;
            if (exists) return EFI_ACCESS_DENIED;
        }
    }
    if (!target_filesystem_found) return EFI_NOT_READY;
    *unambiguous = 1;
    return EFI_SUCCESS;
}

static EFI_STATUS boot_count_target_path_conflict(EFI_HANDLE image_handle,
                                                   EFI_SYSTEM_TABLE *system_table,
                                                   const BootTarget *target,
                                                   const CounterPaths *paths,
                                                   BOOLEAN *conflict) {
    const AssessmentPath candidate_paths[3] = {
        paths == 0 ? (AssessmentPath){0} : paths->next,
        paths == 0 ? (AssessmentPath){0} : paths->good,
        paths == 0 ? (AssessmentPath){0} : paths->bad
    };
    AssessmentPath current_path = {
        target == 0 ? 0 : boot_target_text(target, target->boot_count_path),
        target == 0 ? 0 : target->boot_count_path.length
    };
    if (conflict != 0) *conflict = 0;
    if (system_table == 0 || target == 0 || paths == 0 ||
        candidate_paths[0].value == 0 || candidate_paths[1].value == 0 ||
        candidate_paths[2].value == 0 || conflict == 0 || target->device_handle == 0)
        return EFI_INVALID_PARAMETER;
    for (UINTN path_index = 0; path_index < 3; path_index++) {
        BOOLEAN duplicate_path = 0, exists = 0;
        for (UINTN previous = 0; previous < path_index; previous++)
            if (assessment_path_equal_fold(candidate_paths[path_index],
                                           candidate_paths[previous]))
                duplicate_path = 1;
        if (duplicate_path) continue;
        /* At saturation, the generated path can equal the selected file. */
        if (path_index == 0 && assessment_path_equal_fold(candidate_paths[path_index],
                                                          current_path))
            continue;
        EFI_STATUS status = boot_path_exists(image_handle, system_table,
                                              target->device_handle,
                                              candidate_paths[path_index], &exists);
        if (EFI_ERROR(status)) return status;
        if (exists) {
            *conflict = 1;
            return EFI_SUCCESS;
        }
    }
    return EFI_SUCCESS;
}

static EFI_STATUS build_updated_device_path(EFI_SYSTEM_TABLE *system_table,
                                           const BootTarget *target,
                                           AssessmentPath new_path,
                                           UINT8 **result_out,
                                           UINTN *result_size_out) {
    UINTN offset = 0, file_offset = UINTPTR_MAX, node_bytes = 0, total_size;
    UINTN result_offset, encoded_size = 0;
    UINT8 *result = 0;
    void *allocation_result = 0;
    EFI_STATUS status;
    BOOLEAN found_end = 0, after_file_path = 0;
    if (result_out == 0 || result_size_out == 0) return EFI_INVALID_PARAMETER;
    *result_out = 0;
    *result_size_out = 0;
    if (system_table == 0 || system_table->BootServices == 0 || target == 0 ||
        new_path.value == 0 || new_path.length == 0 ||
        target->device_path == 0 || target->device_path_size < 4)
        return EFI_INVALID_PARAMETER;
    if (new_path.value[new_path.length] != '\0' || new_path.value[0] != '\\')
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < new_path.length; i++)
        if ((UINT8)new_path.value[i] == 0 || (UINT8)new_path.value[i] > 0x7f)
            return EFI_UNSUPPORTED;
    while (target->device_path_size - offset >= 4) {
        UINT8 type = target->device_path[offset];
        UINT8 subtype = target->device_path[offset + 1];
        UINT16 length = read_u16(target->device_path + offset + 2);
        if (length < 4 || length > target->device_path_size - offset)
            return EFI_COMPROMISED_DATA;
        if (type == DP_TYPE_END &&
            (length != 4 || (subtype != DP_SUBTYPE_END_INSTANCE &&
                             subtype != DP_SUBTYPE_END_ENTIRE)))
            return EFI_COMPROMISED_DATA;
        if (type == DP_TYPE_MEDIA && subtype == DP_SUBTYPE_FILE_PATH) {
            if (length < 6 || ((length - 4) % sizeof(CHAR16)) != 0)
                return EFI_COMPROMISED_DATA;
            UINTN units = (length - 4) / sizeof(CHAR16);
            if (read_u16(target->device_path + offset + 4 +
                         (units - 1) * sizeof(CHAR16)) != 0)
                return EFI_COMPROMISED_DATA;
            for (UINTN i = 0; i + 1 < units; i++) {
                UINT16 character = read_u16(target->device_path + offset + 4 +
                                            i * sizeof(CHAR16));
                if (character == 0) return EFI_COMPROMISED_DATA;
                if (character >= 0xD800 && character <= 0xDBFF) {
                    if (i + 2 >= units) return EFI_COMPROMISED_DATA;
                    UINT16 low = read_u16(target->device_path + offset + 4 +
                                          (i + 1) * sizeof(CHAR16));
                    if (low < 0xDC00 || low > 0xDFFF)
                        return EFI_COMPROMISED_DATA;
                    i++;
                } else if (character >= 0xDC00 && character <= 0xDFFF) {
                    return EFI_COMPROMISED_DATA;
                }
            }
            if (file_offset == UINTPTR_MAX) file_offset = offset;
            after_file_path = 1;
        } else if (after_file_path &&
                   !(type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE)) {
            return EFI_COMPROMISED_DATA;
        }
        if (type == DP_TYPE_END && subtype == DP_SUBTYPE_END_ENTIRE) {
            if (length != 4 || offset + length != target->device_path_size ||
                file_offset == UINTPTR_MAX)
                return EFI_COMPROMISED_DATA;
            found_end = 1;
            break;
        }
        offset += length;
    }
    if (!found_end) return EFI_COMPROMISED_DATA;
    status = boot_encode_file_path_nodes(new_path.value, new_path.length,
                                         0, 0, &node_bytes);
    if (EFI_ERROR(status)) return status;
    if (node_bytes > UINTPTR_MAX - 4 ||
        file_offset > UINTPTR_MAX - node_bytes - 4)
        return EFI_BAD_BUFFER_SIZE;
    total_size = file_offset + node_bytes + 4;
    if (system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, total_size,
                                                       &allocation_result);
    if (status != EFI_SUCCESS) {
        return normalize_status(status);
    }
    if (allocation_result == 0) return EFI_COMPROMISED_DATA;
    result = allocation_result;
    for (UINTN i = 0; i < file_offset; i++) result[i] = target->device_path[i];
    status = boot_encode_file_path_nodes(new_path.value, new_path.length,
        result + file_offset, node_bytes, &encoded_size);
    if (EFI_ERROR(status) || encoded_size != node_bytes) {
        EFI_STATUS failure = EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
        EFI_STATUS free_status = normalize_status(
            system_table->BootServices->FreePool(result));
        if (free_status != EFI_SUCCESS) {
            *result_out = result;
            *result_size_out = total_size;
            efi_mark_launch_resource_uncertain();
            return free_status;
        }
        return failure;
    }
    result_offset = file_offset + node_bytes;
    result[result_offset] = DP_TYPE_END;
    result[result_offset + 1] = DP_SUBTYPE_END_ENTIRE;
    write_u16(result + result_offset + 2, 4);
    *result_out = result;
    *result_size_out = total_size;
    return EFI_SUCCESS;
}

static EFI_STATUS publish_boot_count_path(EFI_SYSTEM_TABLE *system_table,
                                          AssessmentPath path) {
    void *allocation = 0;
    UINTN data_size;
    EFI_STATUS status, release_status;
    if (path.value == 0 || path.length == 0 || system_table == 0 ||
        system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0 ||
        system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->SetVariable == 0 ||
        path.length >= UINTPTR_MAX / sizeof(CHAR16) ||
        path.value[path.length] != '\0')
        return EFI_INVALID_PARAMETER;
    for (UINTN i = 0; i < path.length; i++)
        if ((UINT8)path.value[i] == 0 || (UINT8)path.value[i] > 0x7f)
            return EFI_COMPROMISED_DATA;
    data_size = (path.length + 1) * sizeof(CHAR16);
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, data_size,
                                                       &allocation);
    if (status != EFI_SUCCESS) return normalize_status(status);
    if (allocation == 0) return EFI_COMPROMISED_DATA;
    UINT8 *data = allocation;
    for (UINTN i = 0; i < path.length; i++)
        write_u16(data + i * sizeof(CHAR16), (UINT8)path.value[i]);
    write_u16(data + path.length * sizeof(CHAR16), 0);
    status = normalize_status(system_table->RuntimeServices->SetVariable(
        loader_boot_count_path_name, &loader_variable_guid,
        BOOT_COUNT_PATH_ATTRIBUTES, data_size, data));
    release_status = release_assessment_pool(system_table, &allocation);
    return status != EFI_SUCCESS ? status : release_status;
}

static EFI_STATUS update_boot_counter(EFI_HANDLE image_handle,
                                      EFI_SYSTEM_TABLE *system_table,
                                      const BootRegistry *registry,
                                      BootTarget *target,
                                      BOOLEAN *assessment_path_unresolved,
                                      BOOLEAN *launch_safe,
                                      LaunchOperation *operation) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    EFI_FILE_PROTOCOL *root = 0, *file = 0;
    void *file_system_interface = 0, *allocation_result = 0;
    void *old_device_path = 0;
    CHAR16 *wide_path = 0;
    CounterPaths paths = {0};
    UINT8 *info = 0;
    EFI_GUID info_guid = EFI_FILE_INFO_GUID;
    UINTN info_size = 0, info_capacity = 0, set_info_size;
    UINT8 *updated_device_path = 0;
    UINTN updated_device_path_size = 0;
    EFI_STATUS status, close_status;
    BOOLEAN file_system_open = 0, file_system_close_attempted = 0;
    BOOLEAN association_unambiguous = 0, target_path_conflict = 0;
    BOOLEAN counter_name_unchanged = 0;
    BOOLEAN assessment_path_published = 0, cleanup_failed = 0;
    if (assessment_path_unresolved != 0) *assessment_path_unresolved = 0;
    if (operation != 0) *operation = LAUNCH_OPERATION_UPDATE_BOOT_COUNTER;
    if (target == 0 || registry == 0 || launch_safe == 0 || operation == 0) {
        status = EFI_INVALID_PARAMETER;
        goto cleanup_paths;
    }
    if (image_handle == 0 || system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0 || target->device_handle == 0) {
        status = EFI_UNSUPPORTED;
        goto cleanup_paths;
    }
    status = make_counter_paths(system_table, target, &paths);
    if (status != EFI_SUCCESS) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        goto cleanup_paths;
    }
    if (target->source == TARGET_SOURCE_BLS_TYPE1 &&
        paths.filename_length > BOOT_BLS_TYPE1_FILENAME_MAX) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        status = EFI_BAD_BUFFER_SIZE;
        goto cleanup_paths;
    }
    /* This variable carries a filesystem-relative path. It cannot distinguish
       multiple independently discovered volumes with the same relative path. */
    if (!target->assessment_origin_associated) {
        /* Keep this distinct from a destination-name collision. An unassociated
         * counted target is safe for an explicit manual launch without assessment,
         * but must never pass the automatic-launch readiness gate. */
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        status = EFI_ACCESS_DENIED;
        goto cleanup_paths;
    }
    AssessmentPath current_path = {
        boot_target_text(target, target->boot_count_path),
        target->boot_count_path.length
    };
    if (current_path.value == 0) {
        status = EFI_COMPROMISED_DATA;
        goto cleanup_paths;
    }
    counter_name_unchanged = assessment_path_equal_fold(paths.next, current_path);
    /* Preflight the attempted, successful, and exhausted names on every
     * associated boot filesystem before changing the selected entry. */
    status = boot_count_target_path_conflict(image_handle, system_table,
                                             target, &paths,
                                             &target_path_conflict);
    if (status != EFI_SUCCESS) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        goto cleanup_paths;
    }
    if (target_path_conflict) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        status = EFI_ACCESS_DENIED;
        goto cleanup_paths;
    }
    status = boot_count_paths_unambiguous(image_handle, system_table, registry,
                                          target, &paths, 0,
                                          &association_unambiguous);
    if (status != EFI_SUCCESS) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        goto cleanup_paths;
    }
    if (!association_unambiguous) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
        status = EFI_ACCESS_DENIED;
        goto cleanup_paths;
    }
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0) {
        status = EFI_UNSUPPORTED;
        goto cleanup_paths;
    }
    status = system_table->BootServices->OpenProtocol(target->device_handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) { status = normalize_status(status); goto cleanup_paths; }
    file_system_open = 1;
    if (file_system_interface == 0) { status = EFI_COMPROMISED_DATA; goto cleanup_paths; }
    file_system = file_system_interface;
    if (file_system->OpenVolume == 0) { status = EFI_UNSUPPORTED; goto cleanup_paths; }
    status = file_system->OpenVolume(file_system, &root);
    file_system_close_attempted = 1;
    close_status = close_assessment_protocol(system_table, target->device_handle,
        &simple_file_system_guid, image_handle, &file_system_open);
    if (close_status != EFI_SUCCESS) {
        cleanup_failed = 1;
        if (launch_safe != 0) *launch_safe = 0;
        status = status != EFI_SUCCESS ? normalize_status(status) : close_status;
        goto done;
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS primary = normalize_status(status);
        if (root != 0) (void)retain_assessment_file(&root);
        status = primary;
        goto done;
    }
    if (root == 0) { status = EFI_COMPROMISED_DATA; goto cleanup_paths; }
    if (root->Open == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    current_path.value = boot_target_text(target, target->boot_count_path);
    if (current_path.value == 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    status = allocate_ascii_path(system_table, current_path, &wide_path);
    if (status != EFI_SUCCESS) goto done;
    status = root->Open(root, &file, wide_path,
                        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    void *wide_allocation = wide_path;
    close_status = release_assessment_pool(system_table, &wide_allocation);
    wide_path = 0;
    if (close_status != EFI_SUCCESS) {
        if (status == EFI_SUCCESS) status = close_status;
        goto done;
    }
    if ((status == EFI_WRITE_PROTECTED || status == EFI_ACCESS_DENIED) && file == 0) {
        status = normalize_status(status);
        goto done;
    }
    if (status != EFI_SUCCESS || file == 0) {
        EFI_STATUS primary = status == EFI_SUCCESS ? EFI_COMPROMISED_DATA
            : normalize_status(status);
        if (file != 0) {
            EFI_STATUS retain_status = retain_assessment_file(&file);
            if (EFI_ERROR(retain_status)) primary = retain_status;
        }
        status = primary;
        goto done;
    }
    if (file->GetInfo == 0 || file->SetInfo == 0 || file->Flush == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    info_size = 0;
    status = file->GetInfo(file, &info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL ||
        info_size < offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16)) {
        status = status == EFI_SUCCESS || status == EFI_BUFFER_TOO_SMALL
            ? EFI_COMPROMISED_DATA : normalize_status(status);
        goto done;
    }
    if (paths.filename_length >
        (UINTPTR_MAX - offsetof(EFI_FILE_INFO, FileName)) / sizeof(CHAR16) - 1) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    set_info_size = offsetof(EFI_FILE_INFO, FileName) +
                    (paths.filename_length + 1) * sizeof(CHAR16);
    info_capacity = info_size > set_info_size ? info_size : set_info_size;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, info_capacity,
                                                       &allocation_result);
    if (status != EFI_SUCCESS) {
        status = normalize_status(status);
        goto done;
    }
    if (allocation_result == 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    info = allocation_result;
    allocation_result = 0;
    info_size = info_capacity;
    status = file->GetInfo(file, &info_guid, &info_size, info);
    if (status != EFI_SUCCESS) {
        status = normalize_status(status);
        goto done;
    }
    const UINTN name_offset = offsetof(EFI_FILE_INFO, FileName);
    if (info_size > info_capacity || info_size < name_offset + sizeof(CHAR16)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 record_size = read_u64(info + offsetof(EFI_FILE_INFO, Size));
    if (record_size != info_size || record_size < name_offset + sizeof(CHAR16) ||
        ((record_size - name_offset) % sizeof(CHAR16)) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 attributes = read_u64(info + offsetof(EFI_FILE_INFO, Attribute));
    if ((attributes & EFI_FILE_DIRECTORY) != 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    if ((attributes & EFI_FILE_READ_ONLY) != 0) {
        status = EFI_WRITE_PROTECTED;
        goto done;
    }
    UINTN name_capacity = (UINTN)(record_size - name_offset) / sizeof(CHAR16);
    BOOLEAN invalid_name =
        read_u16(info + name_offset + (name_capacity - 1) * sizeof(CHAR16)) != 0;
    for (UINTN i = 0; i + 1 < name_capacity; i++)
        if (read_u16(info + name_offset + i * sizeof(CHAR16)) == 0)
            invalid_name = 1;
    if (invalid_name || set_info_size > info_capacity) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (target->source == TARGET_SOURCE_BLS_TYPE2 && !counter_name_unchanged) {
        status = build_updated_device_path(system_table, target, paths.next,
                                           &updated_device_path,
                                           &updated_device_path_size);
        if (status != EFI_SUCCESS) {
            status = normalize_status(status);
            if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
            if (launch_safe != 0) *launch_safe = 0;
            goto done;
        }
    }
    if (!counter_name_unchanged) {
        const char *new_name = paths.next.value + paths.filename_offset;
        for (UINTN i = 0; i < paths.filename_length; i++)
            write_u16(info + name_offset + i * sizeof(CHAR16), (UINT8)new_name[i]);
        write_u16(info + name_offset + paths.filename_length * sizeof(CHAR16), 0);
        write_u64(info + offsetof(EFI_FILE_INFO, Size), set_info_size);
        status = file->SetInfo(file, &info_guid, set_info_size, info);
        if (status != EFI_SUCCESS) {
            status = normalize_status(status);
            efi_mark_launch_resource_uncertain();
            if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
            if (launch_safe != 0) *launch_safe = 0;
            goto done;
        }
    }
    /* At saturation the next filename is identical; avoid a self-rename. */
    if (launch_safe != 0) *launch_safe = 0;
    BOOLEAN text_update_failed = 0;
    if (target->source == TARGET_SOURCE_BLS_TYPE2 && !counter_name_unchanged) {
        old_device_path = target->device_path;
        close_status = release_assessment_pool(system_table, &old_device_path);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
            if (old_device_path == 0) {
                /* The old path is now retained by the assessment owner. Keep
                 * the path that matches the renamed file for accurate display;
                 * launch_resource_state blocks execution. */
                target->device_path = updated_device_path;
                target->device_path_size = updated_device_path_size;
                updated_device_path = 0;
                EFI_STATUS text_status = registry_update_target_paths(
                    system_table, registry, target, paths.next.value,
                    paths.next.value, 0);
                if (text_status != EFI_SUCCESS) {
                    efi_mark_launch_resource_uncertain();
                    if (assessment_path_unresolved != 0)
                        *assessment_path_unresolved = 1;
                    if (status == EFI_SUCCESS) status = text_status;
                    text_update_failed = 1;
                } else {
                    target->boot_count_left_offset = paths.left_offset;
                    target->boot_count_left_width = paths.left_width;
                    target->boot_count_done_offset = paths.done_offset;
                    target->boot_count_done_width = paths.done_width;
                }
            }
        } else {
            target->device_path = updated_device_path;
            target->device_path_size = updated_device_path_size;
            updated_device_path = 0;
            EFI_STATUS text_status = registry_update_target_paths(
                system_table, registry, target, paths.next.value,
                paths.next.value, 0);
            if (text_status != EFI_SUCCESS) {
                efi_mark_launch_resource_uncertain();
                if (assessment_path_unresolved != 0)
                    *assessment_path_unresolved = 1;
                if (status == EFI_SUCCESS) status = text_status;
                text_update_failed = 1;
            } else {
                target->boot_count_left_offset = paths.left_offset;
                target->boot_count_left_width = paths.left_width;
                target->boot_count_done_offset = paths.done_offset;
                target->boot_count_done_width = paths.done_width;
            }
        }
    } else if (!counter_name_unchanged) {
        const char *launch_path = boot_target_text(target, target->path);
        EFI_STATUS text_status = launch_path == 0 ? EFI_COMPROMISED_DATA
            : registry_update_target_paths(system_table, registry, target,
                launch_path, paths.next.value, 0);
        if (text_status != EFI_SUCCESS) {
            efi_mark_launch_resource_uncertain();
            if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
            if (status == EFI_SUCCESS) status = text_status;
            text_update_failed = 1;
        } else {
            target->boot_count_left_offset = paths.left_offset;
            target->boot_count_left_width = paths.left_width;
            target->boot_count_done_offset = paths.done_offset;
            target->boot_count_done_width = paths.done_width;
        }
    }
    if (!counter_name_unchanged) {
        EFI_STATUS flush_status = normalize_status(file->Flush(file));
        if (flush_status != EFI_SUCCESS) {
            efi_mark_launch_resource_uncertain();
            if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
            if (status == EFI_SUCCESS) status = flush_status;
            goto done;
        }
    }
    if (text_update_failed) goto done;
    /* If the renamed Type 2 image's former device path could not be released,
     * keep the updated path for explicit manual recovery but do not publish an
     * assessment transaction or permit automatic execution. */
    if (cleanup_failed) goto done;
    if (operation != 0) *operation = LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH;
    status = boot_count_paths_unambiguous(image_handle, system_table, registry,
                                          target, &paths, 0,
                                          &association_unambiguous);
    if (status != EFI_SUCCESS || !association_unambiguous) {
        if (status == EFI_SUCCESS) status = EFI_ACCESS_DENIED;
        goto done;
    }
    status = publish_boot_count_path(system_table, paths.next);
    if (status == EFI_SUCCESS) assessment_path_published = 1;
done:
    if (wide_path != 0) {
        void *wide_allocation = wide_path;
        close_status = release_assessment_pool(system_table, &wide_allocation);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
        wide_path = 0;
    }
    if (updated_device_path != 0) {
        void *unpublished_path = updated_device_path;
        close_status = release_assessment_pool(system_table, &unpublished_path);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
        updated_device_path = 0;
    }
    if (info != 0) {
        void *info_allocation = info;
        close_status = release_assessment_pool(system_table, &info_allocation);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
        info = 0;
    }
    if (file != 0) {
        close_status = close_assessment_file(&file);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
    }
    if (root != 0) {
        close_status = close_assessment_file(&root);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
    }
cleanup_paths:
    if (file_system_open && !file_system_close_attempted) {
        close_status = close_assessment_protocol(system_table,
            target == 0 ? 0 : target->device_handle, &simple_file_system_guid,
            image_handle, &file_system_open);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
            if (launch_safe != 0) *launch_safe = 0;
        }
    }
    if (paths.storage != 0) {
        void *path_allocation = paths.storage;
        close_status = release_assessment_pool(system_table, &path_allocation);
        if (close_status != EFI_SUCCESS) {
            cleanup_failed = 1;
            if (status == EFI_SUCCESS) status = close_status;
        }
        paths.storage = 0;
    }
    if (status != EFI_SUCCESS) {
        if (assessment_path_unresolved != 0) *assessment_path_unresolved = 1;
        if (launch_safe != 0) *launch_safe = 0;
    }
    /* A published assessment path is launch-safe only if all resources from
     * the mutation transaction were released successfully. The caller clears
     * the volatile path on error and blocks automatic execution. */
    if (cleanup_failed && launch_safe != 0) *launch_safe = 0;
    else if (status == EFI_SUCCESS && assessment_path_published && launch_safe != 0)
        *launch_safe = 1;
    return status;
}

EFI_STATUS boot_assessment_prepare(EFI_HANDLE image_handle,
                                   EFI_SYSTEM_TABLE *system_table,
                                   BootTarget *target,
                                   BootRegistry *registry, BOOLEAN *launch_safe,
                                   BOOLEAN *assessment_path_unresolved,
                                   LaunchOperation *operation) {
    EFI_STATUS status;
    if (launch_safe != 0) *launch_safe = 0;
    if (assessment_path_unresolved != 0) *assessment_path_unresolved = 0;
    if (operation != 0) *operation = LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH;
    if (image_handle == 0 || system_table == 0 || target == 0 || registry == 0 ||
        launch_safe == 0 || assessment_path_unresolved == 0 || operation == 0)
        return EFI_INVALID_PARAMETER;
    if (retained_assessment_pool_count != 0 || retained_assessment_file_count != 0) {
        efi_mark_launch_resource_uncertain();
        return EFI_ACCESS_DENIED;
    }
    status = clear_boot_count_path(system_table);
    if (status != EFI_SUCCESS) return status;
    *launch_safe = 1;
    if (!countable_linux_target(target)) return EFI_SUCCESS;
    status = update_boot_counter(image_handle, system_table, registry, target,
                                 assessment_path_unresolved, launch_safe, operation);
    if (status != EFI_SUCCESS && *operation == LAUNCH_OPERATION_UPDATE_BOOT_COUNTER) {
        *launch_safe = 0;
        *assessment_path_unresolved = 1;
    }
    if (status != EFI_SUCCESS && *operation == LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH) {
        EFI_STATUS cleanup_status = clear_boot_count_path(system_table);
        if (cleanup_status != EFI_SUCCESS) {
            *launch_safe = 0;
            *operation = LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH;
            return cleanup_status;
        }
    }
    if (EFI_ERROR(launch_resource_state())) {
        *launch_safe = 0;
        *assessment_path_unresolved = 1;
        return EFI_ACCESS_DENIED;
    }
    return status;
}

EFI_STATUS boot_assessment_clear(EFI_SYSTEM_TABLE *system_table) {
    return clear_boot_count_path(system_table);
}
