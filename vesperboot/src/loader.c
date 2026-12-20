#include "boot_manager.h"

#define DP_TYPE_END 0x7F
#define DP_SUBTYPE_END_INSTANCE 0x01
#define DP_SUBTYPE_END_ENTIRE 0xFF

static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID file_info_guid = EFI_FILE_INFO_GUID;
/* One returned image can leave ExitData and copied LoadOptions outstanding. */
static void *retained_launch_pools[2];
static UINTN retained_launch_pool_count;
static EFI_FILE_PROTOCOL *retained_launch_files[2];
static UINTN retained_launch_file_count;
static BOOLEAN launch_ownership_uncertain;
static EFI_HANDLE retained_launch_image;
static BOOLEAN launch_watchdog_uncertain;
static EFI_STATUS launch_watchdog_failure;

static EFI_STATUS normalize_status(EFI_STATUS status) {
    return status == EFI_SUCCESS ? status
        : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
}

static EFI_STATUS validate_unmanaged_initrd_handoff(
    EFI_SYSTEM_TABLE *system_table, const BootTarget *entry,
    EFI_HANDLE provider_handle) {
    if (entry == 0) return EFI_INVALID_PARAMETER;
    if (!entry->has_unmanaged_initrd_option) return EFI_SUCCESS;
    if (!entry->is_linux_kernel || entry->initrd_count != 0 ||
        entry->extra_count != 0 || provider_handle != 0)
        return EFI_COMPROMISED_DATA;
    return initrd_require_provider_absence(system_table);
}

static void mark_launch_ownership_uncertain(void) {
    efi_mark_launch_resource_uncertain();
}

void efi_mark_launch_resource_uncertain(void) {
    launch_ownership_uncertain = 1;
}

void efi_mark_watchdog_state_uncertain(EFI_STATUS status) {
    if (status == EFI_SUCCESS) status = EFI_DEVICE_ERROR;
    if (!launch_watchdog_uncertain) launch_watchdog_failure = status;
    launch_watchdog_uncertain = 1;
}

EFI_STATUS launch_watchdog_state(void) {
    return launch_watchdog_uncertain ? launch_watchdog_failure : EFI_SUCCESS;
}

EFI_STATUS efi_disable_watchdog(EFI_SYSTEM_TABLE *system_table,
                                BOOLEAN allow_unsupported) {
    EFI_SET_WATCHDOG_TIMER set_watchdog_timer;
    EFI_STATUS status;
    if (system_table == 0 || system_table->BootServices == 0) {
        efi_mark_watchdog_state_uncertain(EFI_INVALID_PARAMETER);
        return EFI_INVALID_PARAMETER;
    }
    set_watchdog_timer = system_table->BootServices->SetWatchdogTimer;
    if (set_watchdog_timer == 0) {
        efi_mark_watchdog_state_uncertain(EFI_COMPROMISED_DATA);
        return EFI_COMPROMISED_DATA;
    }
    status = set_watchdog_timer(0, 0, 0, 0);
    if (status == EFI_DEVICE_ERROR && system_table->BootServices->Stall != 0 &&
        system_table->BootServices->Stall((UINTN)100000) == EFI_SUCCESS)
        status = set_watchdog_timer(0, 0, 0, 0);
    if (status == EFI_SUCCESS || (status == EFI_UNSUPPORTED && allow_unsupported)) {
        launch_watchdog_uncertain = 0;
        launch_watchdog_failure = EFI_SUCCESS;
        return EFI_SUCCESS;
    }
    status = normalize_status(status);
    efi_mark_watchdog_state_uncertain(status);
    return status;
}

EFI_STATUS launch_resource_state(void) {
    return launch_ownership_uncertain || launch_watchdog_uncertain ||
        retained_launch_image != 0
        ? EFI_ACCESS_DENIED : EFI_SUCCESS;
}

BOOLEAN launch_firmware_return_safe(void) {
    return !launch_ownership_uncertain && !launch_watchdog_uncertain &&
        retained_launch_image == 0;
}

static void mark_launch_image_ownership_uncertain(EFI_HANDLE image) {
    if (image != 0) retained_launch_image = image;
    efi_mark_launch_resource_uncertain();
}

static EFI_STATUS retain_launch_pool(void **allocation) {
    if (allocation == 0 || *allocation == 0) return EFI_SUCCESS;
    for (UINTN i = 0; i < retained_launch_pool_count; i++) {
        if (retained_launch_pools[i] == *allocation) {
            *allocation = 0;
            mark_launch_ownership_uncertain();
            return EFI_SUCCESS;
        }
    }
    if (retained_launch_pool_count >=
        sizeof(retained_launch_pools) / sizeof(retained_launch_pools[0])) {
        mark_launch_ownership_uncertain();
        return EFI_OUT_OF_RESOURCES;
    }
    retained_launch_pools[retained_launch_pool_count++] = *allocation;
    *allocation = 0;
    mark_launch_ownership_uncertain();
    return EFI_SUCCESS;
}

static EFI_STATUS release_launch_pool(EFI_SYSTEM_TABLE *system_table,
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
    EFI_STATUS retain_status = retain_launch_pool(allocation);
    return EFI_ERROR(retain_status) ? retain_status : status;
}

static EFI_STATUS retain_launch_file(EFI_FILE_PROTOCOL **file) {
    if (file == 0 || *file == 0) return EFI_SUCCESS;
    for (UINTN i = 0; i < retained_launch_file_count; i++) {
        if (retained_launch_files[i] == *file) {
            *file = 0;
            mark_launch_ownership_uncertain();
            return EFI_SUCCESS;
        }
    }
    if (retained_launch_file_count >=
        sizeof(retained_launch_files) / sizeof(retained_launch_files[0])) {
        mark_launch_ownership_uncertain();
        return EFI_OUT_OF_RESOURCES;
    }
    retained_launch_files[retained_launch_file_count++] = *file;
    *file = 0;
    mark_launch_ownership_uncertain();
    return EFI_SUCCESS;
}

static EFI_STATUS close_launch_file(EFI_FILE_PROTOCOL **file) {
    EFI_STATUS status;
    if (file == 0 || *file == 0) return EFI_SUCCESS;
    if ((*file)->Close == 0) {
        status = EFI_UNSUPPORTED;
    } else {
        status = (*file)->Close(*file);
        *file = 0;
        return normalize_status(status);
    }
    EFI_STATUS retain_status = retain_launch_file(file);
    return EFI_ERROR(retain_status) ? retain_status : status;
}

static void remember_cleanup_error(EFI_STATUS status, LaunchOperation operation,
                                   EFI_STATUS *cleanup_status,
                                   LaunchOperation *cleanup_operation) {
    if (status != EFI_SUCCESS && *cleanup_status == EFI_SUCCESS) {
        *cleanup_status = normalize_status(status);
        *cleanup_operation = operation;
    }
}

static EFI_STATUS close_launch_protocol(EFI_SYSTEM_TABLE *system_table,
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
    mark_launch_ownership_uncertain();
    return normalize_status(status);
}

static UINT16 read_u16_le(const UINT8 *bytes) {
    return (UINT16)((UINT16)bytes[0] | ((UINT16)bytes[1] << 8));
}

static UINT32 read_u32_le(const UINT8 *bytes) {
    return (UINT32)bytes[0] | ((UINT32)bytes[1] << 8) |
           ((UINT32)bytes[2] << 16) | ((UINT32)bytes[3] << 24);
}

static UINT64 read_u64_le(const UINT8 *bytes) {
    return (UINT64)bytes[0] | ((UINT64)bytes[1] << 8) |
           ((UINT64)bytes[2] << 16) | ((UINT64)bytes[3] << 24) |
           ((UINT64)bytes[4] << 32) | ((UINT64)bytes[5] << 40) |
           ((UINT64)bytes[6] << 48) | ((UINT64)bytes[7] << 56);
}

static BOOLEAN image_span_valid(UINTN image_size, UINTN offset, UINTN length) {
    return offset <= image_size && length <= image_size - offset;
}

static BOOLEAN pe_section_is(const UINT8 *section, const char *name,
                             UINTN name_length) {
    for (UINTN i = 0; i < name_length; i++)
        if (section[i] != (UINT8)name[i]) return 0;
    for (UINTN i = name_length; i < 8; i++)
        if (section[i] != 0) return 0;
    return 1;
}

static EFI_STATUS validate_remote_uki_image(
    const EFI_LOADED_IMAGE_PROTOCOL *loaded, UINT32 requested_profile) {
    const UINT8 *base;
    UINTN image_size, pe_offset, optional_offset, section_offset;
    UINTN profile_count = 0, current_profile = 0;
    UINTN current_linux_count = 0, base_linux_count = 0;
    UINTN selected_linux_count = 0;
    UINT32 current_linux_va = 0, current_linux_raw_size = 0;
    UINT32 base_linux_va = 0, base_linux_raw_size = 0;
    UINT32 selected_linux_va = 0, selected_linux_raw_size = 0;
    UINT16 section_count, optional_size;
    UINT32 declared_image_size;
    BOOLEAN profile_started = 0;

    if (loaded == 0 || loaded->ImageBase == 0 ||
        loaded->ImageSize > UINTPTR_MAX)
        return EFI_COMPROMISED_DATA;
    image_size = (UINTN)loaded->ImageSize;
    UINTN base_address = (UINTN)loaded->ImageBase;
    if (image_size < 64 || base_address > UINTPTR_MAX - image_size)
        return EFI_COMPROMISED_DATA;
    base = loaded->ImageBase;
    if (base[0] != 'M' || base[1] != 'Z') return EFI_LOAD_ERROR;
    pe_offset = read_u32_le(base + 0x3C);
    if (!image_span_valid(image_size, pe_offset, 24))
        return EFI_COMPROMISED_DATA;
    const UINT8 *pe = base + pe_offset;
    if (pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0)
        return EFI_LOAD_ERROR;
    if (read_u16_le(pe + 4) != UINT16_C(0x8664))
        return EFI_UNSUPPORTED;
    section_count = read_u16_le(pe + 6);
    optional_size = read_u16_le(pe + 20);
    optional_offset = pe_offset + 24;
    if (section_count == 0 || optional_size < 70 ||
        !image_span_valid(image_size, optional_offset, optional_size))
        return EFI_COMPROMISED_DATA;
    const UINT8 *optional = base + optional_offset;
    if (read_u16_le(optional) != UINT16_C(0x20B))
        return EFI_UNSUPPORTED;
    if (read_u16_le(optional + 68) != 10)
        return EFI_UNSUPPORTED;
    declared_image_size = read_u32_le(optional + 56);
    if (declared_image_size == 0 || declared_image_size > image_size)
        return EFI_COMPROMISED_DATA;
    section_offset = optional_offset + optional_size;
    if (!image_span_valid(declared_image_size, section_offset,
                          (UINTN)section_count * 40))
        return EFI_COMPROMISED_DATA;

    for (UINTN i = 0; i < section_count; i++) {
        const UINT8 *section = base + section_offset + i * 40;
        UINT32 virtual_size = read_u32_le(section + 8);
        UINT32 virtual_address = read_u32_le(section + 12);
        UINT32 raw_size = read_u32_le(section + 16);
        UINTN mapped_size = virtual_size > raw_size ? virtual_size : raw_size;
        if (virtual_address > declared_image_size ||
            mapped_size > declared_image_size - virtual_address)
            return EFI_COMPROMISED_DATA;
        if (pe_section_is(section, ".profile", 8)) {
            if (profile_started) {
                if (current_linux_count > 1) return EFI_COMPROMISED_DATA;
                if (current_profile == requested_profile) {
                    selected_linux_count = current_linux_count;
                    selected_linux_va = current_linux_va;
                    selected_linux_raw_size = current_linux_raw_size;
                }
            } else {
                if (current_linux_count > 1) return EFI_COMPROMISED_DATA;
                base_linux_count = current_linux_count;
                base_linux_va = current_linux_va;
                base_linux_raw_size = current_linux_raw_size;
                profile_started = 1;
            }
            current_profile = profile_count++;
            current_linux_count = 0;
            current_linux_va = 0;
            current_linux_raw_size = 0;
        } else if (pe_section_is(section, ".linux", 6)) {
            if (mapped_size == 0) return EFI_COMPROMISED_DATA;
            current_linux_count++;
            current_linux_va = virtual_address;
            current_linux_raw_size = raw_size;
        }
    }
    if (profile_started) {
        if (current_linux_count > 1) return EFI_COMPROMISED_DATA;
        if (current_profile == requested_profile) {
            selected_linux_count = current_linux_count;
            selected_linux_va = current_linux_va;
            selected_linux_raw_size = current_linux_raw_size;
        }
    } else {
        if (current_linux_count > 1) return EFI_COMPROMISED_DATA;
        base_linux_count = current_linux_count;
        base_linux_va = current_linux_va;
        base_linux_raw_size = current_linux_raw_size;
    }
    UINTN available_profiles = profile_count == 0 ? 1 : profile_count;
    if (requested_profile >= available_profiles) return EFI_NOT_FOUND;
    UINT32 linux_va = selected_linux_count != 0
        ? selected_linux_va : base_linux_va;
    UINT32 linux_raw_size = selected_linux_count != 0
        ? selected_linux_raw_size : base_linux_raw_size;
    if (selected_linux_count == 0 && base_linux_count == 0)
        return EFI_UNSUPPORTED;
    if (linux_raw_size < 0x206) return EFI_UNSUPPORTED;
    const UINT8 *linux_header = base + linux_va + 0x1FE;
    if (linux_header[0] != 0x55 || linux_header[1] != 0xAA ||
        linux_header[4] != 'H' || linux_header[5] != 'd' ||
        linux_header[6] != 'r' || linux_header[7] != 'S')
        return EFI_UNSUPPORTED;
    return EFI_SUCCESS;
}

static BOOLEAN valid_device_path(const UINT8 *path, UINTN size) {
    UINTN offset = 0;
    BOOLEAN final_end = 0;
    if (path == 0 || size < 4) return 0;
    while (size - offset >= 4) {
        UINT8 type = path[offset], subtype = path[offset + 1];
        UINT16 length = read_u16_le(path + offset + 2);
        if (length < 4 || length > size - offset) return 0;
        offset += length;
        if (type == DP_TYPE_END) {
            if (length != 4 || (subtype != DP_SUBTYPE_END_INSTANCE && subtype != DP_SUBTYPE_END_ENTIRE)) return 0;
            if (subtype == DP_SUBTYPE_END_ENTIRE) {
                final_end = 1;
                break;
            }
        }
    }
    return final_end && offset == size;
}

static EFI_STATUS verify_target(EFI_HANDLE image_handle,
                                EFI_SYSTEM_TABLE *system_table,
                                const BootTarget *entry,
                                LaunchOperation *operation,
                                EFI_STATUS *cleanup_status_out,
                                LaunchOperation *cleanup_operation_out) {
    EFI_STATUS status, cleanup_status = EFI_SUCCESS;
    LaunchOperation cleanup_operation = LAUNCH_OPERATION_NONE;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    void *file_system_interface = 0;
    BOOLEAN file_system_open = 0, file_system_close_attempted = 0;
    EFI_FILE_PROTOCOL *root = 0, *file = 0;
    UINT8 *info = 0;
    void *info_allocation = 0, *allocation_result = 0;
    UINTN info_size = 0, path_length = 0, path_units = 0;
    const UINTN info_name_offset = offsetof(EFI_FILE_INFO, FileName);
    UINTN allocated_size = 0;
    void *path_allocation = 0;
    const char *target_path;

    if (operation != 0) *operation = LAUNCH_OPERATION_OPEN_VOLUME;
    if (cleanup_status_out != 0) *cleanup_status_out = EFI_SUCCESS;
    if (cleanup_operation_out != 0)
        *cleanup_operation_out = LAUNCH_OPERATION_NONE;
    if (image_handle == 0 || system_table == 0 ||
        system_table->BootServices == 0 || entry == 0 ||
        entry->device_handle == 0)
        return EFI_INVALID_PARAMETER;
    target_path = boot_target_text(entry, entry->path);
    if (target_path == 0 || target_path[0] == '\0') {
        if (operation != 0) *operation = LAUNCH_OPERATION_OPEN_TARGET;
        return EFI_INVALID_PARAMETER;
    }
    status = launch_resource_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_RESOURCE_STATE;
        return status;
    }
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->OpenProtocol(entry->device_handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    file_system_open = 1;
    if (file_system_interface == 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    file_system = file_system_interface;
    if (file_system->OpenVolume == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    status = file_system->OpenVolume(file_system, &root);
    file_system_close_attempted = 1;
    EFI_STATUS protocol_close_status = close_launch_protocol(system_table,
        entry->device_handle, &simple_file_system_guid, image_handle,
        &file_system_open);
    if (protocol_close_status != EFI_SUCCESS) {
        if (root != 0) {
            EFI_STATUS retain_status = retain_launch_file(&root);
            remember_cleanup_error(retain_status, LAUNCH_OPERATION_RESOURCE_STATE,
                                   &cleanup_status, &cleanup_operation);
        }
        remember_cleanup_error(protocol_close_status,
            LAUNCH_OPERATION_RESOURCE_STATE, &cleanup_status,
            &cleanup_operation);
        status = protocol_close_status;
        goto done;
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS primary_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        if (root != 0) {
            EFI_STATUS retain_status = retain_launch_file(&root);
            remember_cleanup_error(retain_status, LAUNCH_OPERATION_RESOURCE_STATE,
                                   &cleanup_status, &cleanup_operation);
        }
        if (cleanup_status_out != 0) *cleanup_status_out = cleanup_status;
        if (cleanup_operation_out != 0)
            *cleanup_operation_out = cleanup_operation;
        return primary_status;
    }
    if (root == 0) return EFI_COMPROMISED_DATA;
    if (operation != 0) *operation = LAUNCH_OPERATION_OPEN_TARGET;
    path_length = entry->path.length;
    status = boot_utf8_to_utf16(target_path, path_length, 0, 0, &path_units);
    if (EFI_ERROR(status) ||
        path_units >= (UINTPTR_MAX - info_name_offset) / sizeof(CHAR16)) {
        if (!EFI_ERROR(status)) status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    UINTN path_allocation_size = (path_units + 1) * sizeof(CHAR16);
    UINTN maximum_info_size = info_name_offset + path_allocation_size;
    if (system_table->BootServices->AllocatePool == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
        path_allocation_size, (void **)&path_allocation);
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        goto done;
    }
    if (path_allocation == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    status = boot_utf8_to_utf16(target_path, path_length,
                                (UINT8 *)path_allocation,
                                path_units + 1, &path_units);
    if (EFI_ERROR(status)) goto done;
    if (root->Open == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = root->Open(root, &file, (CHAR16 *)path_allocation,
                        EFI_FILE_MODE_READ, 0);
    if (status != EFI_SUCCESS && !EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    EFI_STATUS path_release_status = release_launch_pool(system_table,
                                                         &path_allocation);
    remember_cleanup_error(path_release_status, LAUNCH_OPERATION_FREE_TARGET_BUFFER,
                           &cleanup_status, &cleanup_operation);
    if (EFI_ERROR(path_release_status) && !EFI_ERROR(status)) {
        status = cleanup_status;
        if (operation != 0) *operation = cleanup_operation;
    }
    if (EFI_ERROR(path_release_status)) goto done;
    if (status != EFI_SUCCESS) {
        EFI_STATUS primary_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        if (file != 0) {
            EFI_STATUS retain_status = retain_launch_file(&file);
            remember_cleanup_error(retain_status, LAUNCH_OPERATION_RESOURCE_STATE,
                                   &cleanup_status, &cleanup_operation);
        }
        status = primary_status;
        goto done;
    }
    if (file == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    if (operation != 0) *operation = LAUNCH_OPERATION_QUERY_TARGET_INFO;
    if (file->GetInfo == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = file->GetInfo(file, &file_info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL) {
        status = status == EFI_SUCCESS ? EFI_COMPROMISED_DATA
                                       : normalize_status(status);
        goto done;
    }
    if (info_size < info_name_offset + sizeof(CHAR16)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    if (info_size > maximum_info_size) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    if (operation != 0) *operation = LAUNCH_OPERATION_ALLOCATE_TARGET_INFO;
    if (system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0) {
        status = EFI_UNSUPPORTED;
        goto done;
    }
    allocated_size = info_size;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, allocated_size,
                                                       &allocation_result);
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        goto done;
    }
    info_allocation = allocation_result;
    if (allocation_result == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    info = info_allocation;
    if (operation != 0) *operation = LAUNCH_OPERATION_READ_TARGET_INFO;
    status = file->GetInfo(file, &file_info_guid, &info_size, info);
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        goto done;
    }
    const UINTN name_offset = info_name_offset;
    if (info_size > allocated_size || info_size < name_offset + sizeof(CHAR16)) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINT64 record_size = read_u64_le(info + offsetof(EFI_FILE_INFO, Size));
    if (record_size != info_size || record_size < name_offset + sizeof(CHAR16) ||
        ((record_size - name_offset) % sizeof(CHAR16)) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    UINTN filename_units =
        (UINTN)(record_size - name_offset) / sizeof(CHAR16);
    if (read_u16_le(info + name_offset + (filename_units - 1) * sizeof(CHAR16)) != 0) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    for (UINTN i = 0; i + 1 < filename_units; i++)
        if (read_u16_le(info + name_offset + i * sizeof(CHAR16)) == 0) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
    if ((read_u64_le(info + offsetof(EFI_FILE_INFO, Attribute)) & EFI_FILE_DIRECTORY) != 0 ||
        read_u64_le(info + offsetof(EFI_FILE_INFO, FileSize)) == 0) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
done:
    if (path_allocation != 0) {
        EFI_STATUS release_status = release_launch_pool(system_table,
                                                        &path_allocation);
        remember_cleanup_error(release_status, LAUNCH_OPERATION_FREE_TARGET_BUFFER,
                               &cleanup_status, &cleanup_operation);
    }
    if (info_allocation != 0) {
        EFI_STATUS release_status = release_launch_pool(system_table, &info_allocation);
        remember_cleanup_error(release_status, LAUNCH_OPERATION_FREE_TARGET_BUFFER,
                               &cleanup_status, &cleanup_operation);
    }
    EFI_STATUS file_status = close_launch_file(&file);
    remember_cleanup_error(file_status, LAUNCH_OPERATION_CLOSE_TARGET,
                           &cleanup_status, &cleanup_operation);
    EFI_STATUS root_status = close_launch_file(&root);
    remember_cleanup_error(root_status, LAUNCH_OPERATION_CLOSE_TARGET,
                           &cleanup_status, &cleanup_operation);
    if (file_system_open && !file_system_close_attempted) {
        EFI_STATUS protocol_close_status = close_launch_protocol(system_table,
            entry->device_handle, &simple_file_system_guid, image_handle,
            &file_system_open);
        remember_cleanup_error(protocol_close_status,
            LAUNCH_OPERATION_RESOURCE_STATE, &cleanup_status,
            &cleanup_operation);
    }
    if (!EFI_ERROR(status) && EFI_ERROR(cleanup_status)) {
        status = cleanup_status;
        if (operation != 0) *operation = cleanup_operation;
    }
    if (cleanup_status_out != 0) *cleanup_status_out = cleanup_status;
    if (cleanup_operation_out != 0)
        *cleanup_operation_out = cleanup_operation;
    return status;
}

static void release_and_record(EFI_SYSTEM_TABLE *system_table, void **allocation,
                               LaunchOperation operation,
                               EFI_STATUS *cleanup_status,
                               LaunchOperation *cleanup_operation) {
    EFI_STATUS status = release_launch_pool(system_table, allocation);
    remember_cleanup_error(status, operation, cleanup_status, cleanup_operation);
}

static void remember_secondary_error(EFI_STATUS status, LaunchOperation operation,
                                     EFI_STATUS *secondary_status,
                                     LaunchOperation *secondary_operation) {
    if (status == EFI_SUCCESS) return;
    status = normalize_status(status);
    if (secondary_status != 0 && *secondary_status == EFI_SUCCESS)
        *secondary_status = status;
    if (secondary_operation != 0 && *secondary_operation == LAUNCH_OPERATION_NONE)
        *secondary_operation = operation;
}

EFI_STATUS image_launch_preflight(EFI_HANDLE image_handle,
                                  EFI_SYSTEM_TABLE *system_table,
                                  const BootTarget *entry,
                                  EFI_HANDLE *initrd_provider_handle,
                                  LaunchOperation *operation,
                                  EFI_STATUS *cleanup_status,
                                  LaunchOperation *cleanup_operation) {
    EFI_STATUS status;
    if (initrd_provider_handle != 0) *initrd_provider_handle = 0;
    if (operation != 0) *operation = LAUNCH_OPERATION_NONE;
    if (cleanup_status != 0) *cleanup_status = EFI_SUCCESS;
    if (cleanup_operation != 0)
        *cleanup_operation = LAUNCH_OPERATION_NONE;
    if (image_handle == 0 || system_table == 0 || system_table->BootServices == 0 ||
        entry == 0 || initrd_provider_handle == 0 ||
        !valid_device_path(entry->device_path, entry->device_path_size))
        return EFI_INVALID_PARAMETER;

    status = launch_watchdog_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_WATCHDOG;
        return status;
    }

    status = launch_resource_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_RESOURCE_STATE;
        return status;
    }

    status = random_seed_launch_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_RANDOM_SEED;
        return status;
    }

    status = initrd_launch_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_CLEANUP_INITRD;
        return status;
    }
    if (entry->is_remote_uki) {
        if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
        if (entry->source != TARGET_SOURCE_BLS_TYPE1 || !entry->is_uki ||
            entry->category != TARGET_CATEGORY_OPERATING_SYSTEM ||
            entry->device_handle == 0)
            return EFI_COMPROMISED_DATA;
    } else {
        if (operation != 0) *operation = LAUNCH_OPERATION_OPEN_VOLUME;
        status = verify_target(image_handle, system_table, entry, operation,
                               cleanup_status, cleanup_operation);
        if (EFI_ERROR(status)) return status;
    }
    status = validate_unmanaged_initrd_handoff(system_table, entry,
                                               *initrd_provider_handle);
    if (status != EFI_SUCCESS) {
        if (operation != 0) *operation = LAUNCH_OPERATION_PREPARE_INITRD;
        return status;
    }
    if (entry->initrd_count != 0 || entry->extra_count != 0) {
        EFI_STATUS initrd_cleanup_status = EFI_SUCCESS;
        if (operation != 0) *operation = LAUNCH_OPERATION_PREPARE_INITRD;
        status = initrd_prepare(image_handle, system_table, entry,
                                initrd_provider_handle,
                                &initrd_cleanup_status);
        if (initrd_cleanup_status != EFI_SUCCESS && cleanup_status != 0 &&
            *cleanup_status == EFI_SUCCESS) {
            *cleanup_status = EFI_ERROR(initrd_cleanup_status)
                ? initrd_cleanup_status : EFI_DEVICE_ERROR;
            if (cleanup_operation != 0)
                *cleanup_operation = LAUNCH_OPERATION_CLEANUP_INITRD;
        }
        if (EFI_ERROR(status)) {
            if (operation != 0 && EFI_ERROR(initrd_launch_state()))
                *operation = LAUNCH_OPERATION_CLEANUP_INITRD;
            return status;
        }
    }
    return EFI_SUCCESS;
}

EFI_STATUS image_launch(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                        const BootTarget *entry, EFI_HANDLE initrd_provider_handle,
                        BOOLEAN *start_attempted,
                        LaunchOperation *operation,
                        EFI_STATUS *secondary_status,
                        LaunchOperation *secondary_operation) {
    EFI_STATUS status;
    EFI_HANDLE child_image = 0;
    EFI_LOADED_IMAGE_PROTOCOL *child_loaded_image = 0;
    EFI_LOADED_IMAGE_PROTOCOL *remaining_loaded_image = 0;
    void *child_loaded_interface = 0, *remaining_loaded_interface = 0;
    void *allocation_result = 0;
    UINTN exit_data_size = 0;
    CHAR16 *exit_data = 0;
    void *copied_options = 0;
    EFI_SET_WATCHDOG_TIMER set_watchdog_timer = 0;
    BOOLEAN watchdog_armed = 0;
    BOOLEAN child_protocol_open = 0;
    BOOLEAN child_protocol_close_attempted = 0;
    BOOLEAN child_protocol_close_failed = 0;
    EFI_STATUS watchdog_return_status = EFI_SUCCESS;

    if (start_attempted != 0) *start_attempted = 0;
    if (operation != 0) *operation = LAUNCH_OPERATION_NONE;
    if (secondary_status != 0) *secondary_status = EFI_SUCCESS;
    if (secondary_operation != 0) *secondary_operation = LAUNCH_OPERATION_NONE;
    if (image_handle == 0 || system_table == 0 || system_table->BootServices == 0 ||
        entry == 0 || (!entry->is_remote_uki &&
        !valid_device_path(entry->device_path, entry->device_path_size)))
        return EFI_INVALID_PARAMETER;
    status = launch_watchdog_state();
    if (EFI_ERROR(status)) {
        if (operation != 0) *operation = LAUNCH_OPERATION_WATCHDOG;
        return status;
    }
    if (EFI_ERROR(launch_resource_state()))
        return EFI_ACCESS_DENIED;
    if (system_table->BootServices->LoadImage == 0 ||
        system_table->BootServices->StartImage == 0 ||
        system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;

    if (entry->is_remote_uki) {
        BOOLEAN is_http = 0;
        BOOLEAN network_available = 0;
        status = boot_uri_device_path_status(entry->device_path,
            entry->device_path_size, entry->allow_remote_http, &is_http);
        if (EFI_ERROR(status)) {
            if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
            return status;
        }
        status = boot_uri_network_available(system_table, is_http,
                                            &network_available);
        if (EFI_ERROR(status)) {
            if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
            return status;
        }
        if (!network_available) {
            if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
            return EFI_NOT_FOUND;
        }
    }

    status = initrd_launch_state();
    if (EFI_ERROR(status)) {
        EFI_STATUS cleanup_status = initrd_release(system_table, initrd_provider_handle);
        if (operation != 0) *operation = LAUNCH_OPERATION_CLEANUP_INITRD;
        if (EFI_ERROR(cleanup_status)) return cleanup_status;
        return status;
    }

    /* Preflight verified the target before assessment mutation. LoadImage below
     * consumes the current path, including any boot-counter rename. A second
     * open/GetInfo pass here duplicated I/O without pinning the image contents. */
    if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
    status = system_table->BootServices->LoadImage(entry->is_remote_uki,
                                                    image_handle, entry->device_path,
                                                    0, 0, &child_image);
    if (status != EFI_SUCCESS) {
        EFI_STATUS load_status = normalize_status(status);
        if (status == EFI_SECURITY_VIOLATION) {
            /* This status guarantees that the image was loaded and the handle
             * is valid, but platform policy forbids starting it. */
            if (child_image == 0) {
                mark_launch_image_ownership_uncertain(0);
                remember_secondary_error(EFI_COMPROMISED_DATA,
                    LAUNCH_OPERATION_CHECK_IMAGE_HANDLE, secondary_status,
                    secondary_operation);
            } else if (system_table->BootServices->UnloadImage == 0) {
                mark_launch_image_ownership_uncertain(child_image);
                remember_secondary_error(EFI_UNSUPPORTED,
                    LAUNCH_OPERATION_UNLOAD_IMAGE, secondary_status,
                    secondary_operation);
            } else {
                EFI_STATUS unload_status =
                    system_table->BootServices->UnloadImage(child_image);
                if (unload_status != EFI_SUCCESS) {
                    unload_status = normalize_status(unload_status);
                    mark_launch_image_ownership_uncertain(child_image);
                    remember_secondary_error(unload_status,
                        LAUNCH_OPERATION_UNLOAD_IMAGE, secondary_status,
                        secondary_operation);
                }
            }
        }
        /* For every other error, UEFI does not provide an image handle. The
         * output is undefined and must not be inspected or unloaded. */
        EFI_STATUS provider_status = initrd_release(system_table, initrd_provider_handle);
        remember_secondary_error(provider_status, LAUNCH_OPERATION_CLEANUP_INITRD,
                                 secondary_status, secondary_operation);
        return load_status;
    }
    if (child_image == 0) {
        status = EFI_COMPROMISED_DATA;
        mark_launch_image_ownership_uncertain(0);
        EFI_STATUS provider_status = initrd_release(system_table, initrd_provider_handle);
        remember_secondary_error(provider_status, LAUNCH_OPERATION_CLEANUP_INITRD,
                                 secondary_status, secondary_operation);
        return status;
    }

    if (entry->load_options_size != 0 || entry->is_remote_uki) {
        if (entry->load_options_size != 0 &&
            (entry->load_options == 0 || entry->load_options_size > UINT32_MAX)) {
            status = EFI_BAD_BUFFER_SIZE;
            goto cleanup_child;
        }
        status = system_table->BootServices->OpenProtocol(child_image,
            &loaded_image_guid, &child_loaded_interface, image_handle, 0,
            EFI_OPEN_PROTOCOL_GET_PROTOCOL);
        if (status != EFI_SUCCESS) {
            status = EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
            goto cleanup_child;
        }
        child_protocol_open = 1;
        if (child_loaded_interface == 0) {
            status = EFI_COMPROMISED_DATA;
            goto cleanup_child;
        }
        child_loaded_image = child_loaded_interface;
        if (entry->is_remote_uki) {
            status = validate_remote_uki_image(child_loaded_image,
                                               entry->profile_index);
            if (EFI_ERROR(status)) {
                if (operation != 0) *operation = LAUNCH_OPERATION_LOAD_IMAGE;
                goto cleanup_child;
            }
        }
        if (entry->load_options_size != 0) {
            if (system_table->BootServices->AllocatePool == 0) {
                status = EFI_UNSUPPORTED;
                goto cleanup_child;
            }
            status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
                entry->load_options_size, &allocation_result);
            if (status != EFI_SUCCESS) {
                if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
                goto cleanup_child;
            }
            copied_options = allocation_result;
            if (allocation_result == 0) {
                status = EFI_COMPROMISED_DATA;
                goto cleanup_child;
            }
            for (UINTN i = 0; i < entry->load_options_size; i++)
                ((UINT8 *)copied_options)[i] = entry->load_options[i];
            child_loaded_image->LoadOptionsSize = (UINT32)entry->load_options_size;
            child_loaded_image->LoadOptions = copied_options;
        }
        child_protocol_close_attempted = 1;
        status = close_launch_protocol(system_table, child_image,
            &loaded_image_guid, image_handle, &child_protocol_open);
        if (status != EFI_SUCCESS) {
            child_protocol_close_failed = 1;
            if (operation != 0) *operation = LAUNCH_OPERATION_RESOURCE_STATE;
            goto cleanup_child;
        }
        child_loaded_image = 0;
        child_loaded_interface = 0;
    }

    set_watchdog_timer = system_table->BootServices->SetWatchdogTimer;
    if (set_watchdog_timer == 0) {
        status = EFI_COMPROMISED_DATA;
        efi_mark_watchdog_state_uncertain(EFI_COMPROMISED_DATA);
        if (operation != 0) *operation = LAUNCH_OPERATION_WATCHDOG;
        goto cleanup_child;
    }
    /* UEFI boot managers arm five minutes before launching a boot option. */
    status = set_watchdog_timer(300, UINT64_C(0x10000), 0, 0);
    if (status == EFI_SUCCESS) {
        watchdog_armed = 1;
    } else if (status == EFI_UNSUPPORTED) {
        status = EFI_SUCCESS;
    } else {
        EFI_STATUS watchdog_error = normalize_status(status);
        EFI_STATUS disable_status = efi_disable_watchdog(system_table, 1);
        if (disable_status != EFI_SUCCESS && disable_status != EFI_UNSUPPORTED) {
            remember_secondary_error(disable_status, LAUNCH_OPERATION_WATCHDOG,
                                     secondary_status, secondary_operation);
        }
        status = watchdog_error;
        if (operation != 0) *operation = LAUNCH_OPERATION_WATCHDOG;
        goto cleanup_child;
    }

    if (entry->has_unmanaged_initrd_option) {
        status = validate_unmanaged_initrd_handoff(system_table, entry,
                                                   initrd_provider_handle);
        if (status != EFI_SUCCESS) {
            if (operation != 0) *operation = LAUNCH_OPERATION_PREPARE_INITRD;
            goto cleanup_child;
        }
    }

    if (start_attempted != 0) *start_attempted = 1;
    if (operation != 0) *operation = LAUNCH_OPERATION_START_IMAGE;
    status = system_table->BootServices->StartImage(child_image, &exit_data_size, &exit_data);
    if (set_watchdog_timer != 0) {
        watchdog_return_status = efi_disable_watchdog(system_table,
                                                       !watchdog_armed);
    }

    /* A returned EFI application may already be unloaded. Query its protocol
     * through the tracked interface before deciding whether its handle remains
     * ours to unload. */
    {
        EFI_STATUS cleanup_status = watchdog_return_status;
        LaunchOperation cleanup_operation = EFI_ERROR(watchdog_return_status)
            ? LAUNCH_OPERATION_WATCHDOG : LAUNCH_OPERATION_NONE;
        EFI_STATUS handle_status = system_table->BootServices->OpenProtocol(
            child_image, &loaded_image_guid, &remaining_loaded_interface,
            image_handle, 0, EFI_OPEN_PROTOCOL_GET_PROTOCOL);
        BOOLEAN remaining_open = handle_status == EFI_SUCCESS;
        BOOLEAN child_unloaded = 0;
        BOOLEAN child_uncertain = 0, options_cleared = 0;

        if (handle_status == EFI_SUCCESS) {
            if (remaining_loaded_interface == 0) {
                child_uncertain = 1;
                remember_cleanup_error(EFI_COMPROMISED_DATA,
                    LAUNCH_OPERATION_CHECK_IMAGE_HANDLE,
                    &cleanup_status, &cleanup_operation);
            } else {
                remaining_loaded_image = remaining_loaded_interface;
                if (remaining_loaded_image->ParentHandle == image_handle) {
                    if (copied_options != 0 &&
                        remaining_loaded_image->LoadOptions == copied_options) {
                        remaining_loaded_image->LoadOptions = 0;
                        remaining_loaded_image->LoadOptionsSize = 0;
                        options_cleared = 1;
                    } else if (copied_options != 0) {
                        child_uncertain = 1;
                        remember_cleanup_error(EFI_COMPROMISED_DATA,
                            LAUNCH_OPERATION_CHECK_IMAGE_HANDLE,
                            &cleanup_status, &cleanup_operation);
                    }
                } else {
                    child_uncertain = 1;
                    remember_cleanup_error(EFI_COMPROMISED_DATA,
                        LAUNCH_OPERATION_CHECK_IMAGE_HANDLE,
                        &cleanup_status, &cleanup_operation);
                }
            }
            EFI_STATUS protocol_close_status = close_launch_protocol(
                system_table, child_image, &loaded_image_guid, image_handle,
                &remaining_open);
            if (protocol_close_status != EFI_SUCCESS) {
                child_uncertain = 1;
                remember_cleanup_error(protocol_close_status,
                    LAUNCH_OPERATION_RESOURCE_STATE,
                    &cleanup_status, &cleanup_operation);
            }
            if (!child_uncertain && !remaining_open) {
                if (options_cleared)
                    release_and_record(system_table, &copied_options,
                        LAUNCH_OPERATION_FREE_LOAD_OPTIONS,
                        &cleanup_status, &cleanup_operation);
                EFI_STATUS unload_status = system_table->BootServices->UnloadImage == 0
                    ? EFI_UNSUPPORTED
                    : system_table->BootServices->UnloadImage(child_image);
                if (unload_status != EFI_SUCCESS) {
                    unload_status = normalize_status(unload_status);
                    child_uncertain = 1;
                    mark_launch_image_ownership_uncertain(child_image);
                } else {
                    child_unloaded = 1;
                }
                remember_cleanup_error(unload_status, LAUNCH_OPERATION_UNLOAD_IMAGE,
                                       &cleanup_status, &cleanup_operation);
            }
        } else if (handle_status == EFI_INVALID_PARAMETER ||
                   handle_status == EFI_UNSUPPORTED) {
            /* The image handle is invalid or no longer exposes LoadedImage. */
            child_unloaded = 1;
        } else {
            child_uncertain = 1;
            EFI_STATUS query_status = EFI_ERROR(handle_status)
                ? handle_status : EFI_DEVICE_ERROR;
            remember_cleanup_error(query_status,
                LAUNCH_OPERATION_CHECK_IMAGE_HANDLE,
                &cleanup_status, &cleanup_operation);
        }

        if (child_uncertain) {
            if (copied_options != 0) {
                EFI_STATUS retain_status = retain_launch_pool(&copied_options);
                remember_cleanup_error(retain_status,
                    LAUNCH_OPERATION_RESOURCE_STATE,
                    &cleanup_status, &cleanup_operation);
            }
            mark_launch_image_ownership_uncertain(child_image);
        }
        if (exit_data != 0) {
            void *exit_allocation = exit_data;
            release_and_record(system_table, &exit_allocation,
                               LAUNCH_OPERATION_FREE_EXIT_DATA,
                               &cleanup_status, &cleanup_operation);
            exit_data = 0;
        }
        if (child_unloaded) {
            if (copied_options != 0)
                release_and_record(system_table, &copied_options,
                    LAUNCH_OPERATION_FREE_LOAD_OPTIONS,
                    &cleanup_status, &cleanup_operation);
            EFI_STATUS provider_status = initrd_release(system_table,
                                                        initrd_provider_handle);
            remember_cleanup_error(provider_status,
                LAUNCH_OPERATION_CLEANUP_INITRD,
                &cleanup_status, &cleanup_operation);
        }
        if (EFI_ERROR(cleanup_status)) {
            if (status != EFI_SUCCESS)
                remember_secondary_error(status, LAUNCH_OPERATION_START_IMAGE,
                                         secondary_status, secondary_operation);
            if (operation != 0) *operation = cleanup_operation;
            return cleanup_status;
        }
    }
    return status;

cleanup_child:
    {
        EFI_STATUS primary_status = status;
        LaunchOperation primary_operation = operation != 0
            ? *operation : LAUNCH_OPERATION_NONE;
        EFI_STATUS cleanup_status = EFI_SUCCESS;
        LaunchOperation cleanup_operation = LAUNCH_OPERATION_NONE;
        if (watchdog_armed) {
            EFI_STATUS watchdog_status = efi_disable_watchdog(system_table, 0);
            remember_cleanup_error(watchdog_status, LAUNCH_OPERATION_WATCHDOG,
                                   &cleanup_status, &cleanup_operation);
        }
        if (child_protocol_open && !child_protocol_close_attempted) {
            child_protocol_close_attempted = 1;
            EFI_STATUS protocol_close_status = close_launch_protocol(system_table,
                child_image, &loaded_image_guid, image_handle,
                &child_protocol_open);
            if (protocol_close_status != EFI_SUCCESS)
                child_protocol_close_failed = 1;
            remember_cleanup_error(protocol_close_status,
                LAUNCH_OPERATION_RESOURCE_STATE, &cleanup_status,
                &cleanup_operation);
        }
        if (child_protocol_close_failed) {
            if (copied_options != 0) {
                EFI_STATUS retain_status = retain_launch_pool(&copied_options);
                remember_cleanup_error(retain_status,
                    LAUNCH_OPERATION_RESOURCE_STATE, &cleanup_status,
                    &cleanup_operation);
            }
            mark_launch_image_ownership_uncertain(child_image);
            remember_cleanup_error(status, primary_operation,
                                   &cleanup_status, &cleanup_operation);
            if (operation != 0) *operation = cleanup_operation;
            return EFI_ERROR(cleanup_status) ? cleanup_status : EFI_ACCESS_DENIED;
        }
        BOOLEAN child_unloaded = child_image == 0;
        if (child_image != 0) {
            EFI_STATUS unload_status = system_table->BootServices->UnloadImage == 0
                ? EFI_UNSUPPORTED
                : system_table->BootServices->UnloadImage(child_image);
            if (unload_status != EFI_SUCCESS) {
                unload_status = normalize_status(unload_status);
                mark_launch_image_ownership_uncertain(child_image);
            } else child_unloaded = 1;
            remember_cleanup_error(unload_status, LAUNCH_OPERATION_UNLOAD_IMAGE,
                                   &cleanup_status, &cleanup_operation);
        }
        if (copied_options != 0) {
            if (child_unloaded) {
                release_and_record(system_table, &copied_options,
                    LAUNCH_OPERATION_FREE_LOAD_OPTIONS,
                    &cleanup_status, &cleanup_operation);
            } else {
                EFI_STATUS retain_status = retain_launch_pool(&copied_options);
                remember_cleanup_error(retain_status,
                    LAUNCH_OPERATION_RESOURCE_STATE, &cleanup_status,
                    &cleanup_operation);
            }
        }
        if (child_unloaded) {
            EFI_STATUS provider_status = initrd_release(system_table,
                                                        initrd_provider_handle);
            remember_cleanup_error(provider_status,
                LAUNCH_OPERATION_CLEANUP_INITRD, &cleanup_status,
                &cleanup_operation);
        }
        if (EFI_ERROR(cleanup_status)) {
            if (primary_status != EFI_SUCCESS)
                remember_secondary_error(primary_status, primary_operation,
                                         secondary_status, secondary_operation);
            if (operation != 0) *operation = cleanup_operation;
            return cleanup_status;
        }
        status = primary_status;
    }
    return status;
}
