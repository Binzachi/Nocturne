#include "boot_manager.h"

#define EFI_FILE_INFO_GUID_DATA1 UINT32_C(0x09576E92)
#define EFI_FILE_INFO_GUID_DATA2 UINT16_C(0x6D3F)
#define EFI_FILE_INFO_GUID_DATA3 UINT16_C(0x11D2)

typedef struct {
    EFI_LOAD_FILE2_PROTOCOL protocol;
    UINT8 *payload;
    UINTN payload_size;
} InitrdProvider;

typedef struct {
    InitrdProvider *allocation;
    void *retained_workspace;
    EFI_HANDLE handle;
    EFI_LOAD_FILE2_PROTOCOL *load_interface;
    void *device_path_interface;
    BOOLEAN load_installed;
    BOOLEAN path_installed;
    BOOLEAN load_uncertain;
    BOOLEAN path_uncertain;
    BOOLEAN release_uncertain;
} InitrdProviderOwnership;

typedef struct {
    UINT64 allocation_size;
    UINT64 payload_size;
    UINTN last_nonempty;
} InitrdPayloadLayout;

typedef struct {
    EFI_FILE_PROTOCOL *root;
    EFI_HANDLE volume_handle;
    BOOLEAN volume_protocol_open;
    void *retained_path_allocation;
    EFI_FILE_PROTOCOL **files;
    UINTN *initrd_indices;
    UINT64 *segment_sizes;
    UINT8 *file_info;
    UINTN file_info_capacity;
} InitrdReadWorkspace;

typedef EFI_STATUS (*InitrdReadResource)(void *context, UINTN index,
                                         UINT8 *destination, UINTN size);

static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static EFI_GUID file_info_guid = {
    EFI_FILE_INFO_GUID_DATA1, EFI_FILE_INFO_GUID_DATA2, EFI_FILE_INFO_GUID_DATA3,
    {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}
};
static EFI_GUID device_path_guid = EFI_DEVICE_PATH_PROTOCOL_GUID;
static EFI_GUID load_file2_guid = EFI_LOAD_FILE2_PROTOCOL_GUID;
static const UINT8 initrd_device_path[24] = {
    0x04, 0x03, 0x14, 0x00,
    0x27, 0xE4, 0x68, 0x55, 0xFC, 0x68, 0x3D, 0x4F,
    0xAC, 0x74, 0xCA, 0x55, 0x52, 0x31, 0xCC, 0x68,
    0x7F, 0xFF, 0x04, 0x00
};
static BOOLEAN provider_state_uncertain;
static BOOLEAN provider_return_unsafe;
static BOOLEAN provider_cleanup_uncertain;
static InitrdProviderOwnership provider_ownership;

_Static_assert(sizeof(initrd_device_path) == 24, "Nocturne initrd device path layout");

static UINT16 read_u16_le(const UINT8 *bytes) {
    return (UINT16)((UINT16)bytes[0] | ((UINT16)bytes[1] << 8));
}

static UINT64 read_u64_le(const UINT8 *bytes) {
    return (UINT64)bytes[0] | ((UINT64)bytes[1] << 8) |
           ((UINT64)bytes[2] << 16) | ((UINT64)bytes[3] << 24) |
           ((UINT64)bytes[4] << 32) | ((UINT64)bytes[5] << 40) |
           ((UINT64)bytes[6] << 48) | ((UINT64)bytes[7] << 56);
}

static EFI_STATUS remember_initrd_cleanup(EFI_STATUS status) {
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        provider_state_uncertain = 1;
        provider_cleanup_uncertain = 1;
        provider_return_unsafe = 1;
    }
    return status;
}

static void remember_first_cleanup_status(EFI_STATUS status,
                                          EFI_STATUS *cleanup_status) {
    if (status != EFI_SUCCESS && *cleanup_status == EFI_SUCCESS)
        *cleanup_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
}

static EFI_STATUS retain_temporary_pool(void **owner, void **allocation) {
    if (owner == 0 || allocation == 0) return EFI_INVALID_PARAMETER;
    if (*allocation == 0) return EFI_SUCCESS;
    if (*owner != 0 && *owner != *allocation)
        return EFI_OUT_OF_RESOURCES;
    *owner = *allocation;
    *allocation = 0;
    provider_state_uncertain = 1;
    provider_cleanup_uncertain = 1;
    provider_return_unsafe = 1;
    return EFI_SUCCESS;
}

static EFI_STATUS release_temporary_pool(EFI_SYSTEM_TABLE *system_table,
                                         void **allocation, void **owner) {
    EFI_STATUS status;
    if (allocation == 0) return EFI_INVALID_PARAMETER;
    if (*allocation == 0) return EFI_SUCCESS;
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
    EFI_STATUS retain_status = retain_temporary_pool(owner, allocation);
    if (EFI_ERROR(retain_status)) {
        provider_state_uncertain = 1;
        provider_cleanup_uncertain = 1;
        provider_return_unsafe = 1;
        return retain_status;
    }
    return remember_initrd_cleanup(status);
}

static EFI_STATUS free_unpublished_provider(EFI_SYSTEM_TABLE *system_table,
                                            InitrdProvider *provider) {
    EFI_STATUS payload_status = EFI_SUCCESS, provider_status = EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0 || provider == 0)
        return EFI_INVALID_PARAMETER;
    if (provider_ownership.allocation == provider && provider_ownership.release_uncertain)
        return EFI_ACCESS_DENIED;
    if (provider->payload != 0) {
        payload_status = system_table->BootServices->FreePool == 0
            ? EFI_UNSUPPORTED
            : system_table->BootServices->FreePool(provider->payload);
        if (!EFI_ERROR(payload_status) && payload_status != EFI_SUCCESS)
            payload_status = EFI_DEVICE_ERROR;
        payload_status = remember_initrd_cleanup(payload_status);
        if (payload_status == EFI_SUCCESS) {
            provider->payload = 0;
        } else if (provider_ownership.allocation == provider) {
            /* FreePool failure is ambiguous: do not retry or free the owner record. */
            provider_ownership.release_uncertain = 1;
        }
    }
    if (payload_status == EFI_SUCCESS) {
        provider_status = system_table->BootServices->FreePool == 0
            ? EFI_UNSUPPORTED
            : system_table->BootServices->FreePool(provider);
        if (!EFI_ERROR(provider_status) && provider_status != EFI_SUCCESS)
            provider_status = EFI_DEVICE_ERROR;
        provider_status = remember_initrd_cleanup(provider_status);
        if (provider_status == EFI_SUCCESS && provider_ownership.allocation == provider)
            provider_ownership.allocation = 0;
        else if (EFI_ERROR(provider_status) && provider_ownership.allocation == provider)
            provider_ownership.release_uncertain = 1;
    }
    if (EFI_ERROR(payload_status)) return payload_status;
    if (EFI_ERROR(provider_status)) return provider_status;
    if (provider_ownership.allocation == 0 &&
        provider_ownership.retained_workspace == 0 &&
        !provider_ownership.load_installed &&
        !provider_ownership.path_installed && !provider_ownership.load_uncertain &&
        !provider_ownership.path_uncertain)
        provider_ownership = (InitrdProviderOwnership){0};
    return provider_status;
}

EFI_STATUS initrd_launch_state(void) {
    return provider_state_uncertain ? EFI_ACCESS_DENIED : EFI_SUCCESS;
}

BOOLEAN initrd_firmware_return_safe(void) {
    return !provider_state_uncertain && !provider_return_unsafe &&
        !provider_cleanup_uncertain &&
        provider_ownership.retained_workspace == 0;
}

static EFI_STATUS initrd_payload_layout(const UINT64 *sizes, UINTN count,
                                        InitrdPayloadLayout *layout) {
    UINT64 last_padding = 0;
    if (layout == 0 || (count != 0 && sizes == 0))
        return EFI_INVALID_PARAMETER;
    *layout = (InitrdPayloadLayout){.last_nonempty = count};
    for (UINTN i = 0; i < count; i++) {
        UINT64 aligned;
        if (sizes[i] == 0 || sizes[i] > UINT64_MAX - 3)
            return EFI_BAD_BUFFER_SIZE;
        layout->last_nonempty = i;
        aligned = (sizes[i] + 3) & ~UINT64_C(3);
        if (aligned > UINT64_MAX - layout->allocation_size)
            return EFI_BAD_BUFFER_SIZE;
        layout->allocation_size += aligned;
        if (aligned > UINT64_MAX - layout->payload_size)
            return EFI_BAD_BUFFER_SIZE;
        layout->payload_size += aligned;
        last_padding = aligned - sizes[i];
    }
    layout->payload_size -= last_padding;
    return EFI_SUCCESS;
}

static BOOLEAN valid_initrd_load_path(const EFI_DEVICE_PATH_PROTOCOL *file_path) {
    const UINT8 *path = (const UINT8 *)file_path;
    if (path == 0 || path[0] != 0x04 || path[1] != 0x03 ||
        ((UINT16)path[2] | ((UINT16)path[3] << 8)) != 20)
        return 0;
    for (UINTN i = 0; i < 20; i++)
        if (path[i] != initrd_device_path[i]) return 0;
    const UINT8 *end = path + 20;
    return end[0] == 0x7F && end[1] == 0xFF && end[2] == 4 && end[3] == 0;
}

static EFI_STATUS compose_initrd_payload(const UINT64 *sizes, UINTN count,
                                         const InitrdPayloadLayout *layout,
                                         UINT8 *destination, UINTN capacity,
                                         InitrdReadResource read_resource,
                                         void *context, UINTN *written) {
    UINTN offset = 0;
    if (layout == 0 || written == 0 || (count != 0 && sizes == 0) ||
        read_resource == 0 ||
        layout->allocation_size > capacity ||
        (layout->allocation_size != 0 && destination == 0))
        return EFI_INVALID_PARAMETER;
    *written = 0;
    for (UINTN i = 0; i < count; i++) {
        UINTN file_size, aligned_size, padding;
        EFI_STATUS status;
        if (sizes[i] > UINTPTR_MAX || sizes[i] > UINTPTR_MAX - 3)
            return EFI_BAD_BUFFER_SIZE;
        file_size = (UINTN)sizes[i];
        aligned_size = (file_size + 3) & ~(UINTN)3;
        padding = i == layout->last_nonempty ? 0 : aligned_size - file_size;
        if (file_size > capacity - offset || padding > capacity - offset - file_size)
            return EFI_BAD_BUFFER_SIZE;
        status = read_resource(context, i, destination + offset, file_size);
        if (status != EFI_SUCCESS)
            return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        offset += file_size;
        for (UINTN pad = 0; pad < padding; pad++) destination[offset + pad] = 0;
        offset += padding;
    }
    if (offset != layout->payload_size) return EFI_COMPROMISED_DATA;
    *written = offset;
    return EFI_SUCCESS;
}

static EFI_STATUS close_initrd_file(EFI_FILE_PROTOCOL **file) {
    EFI_STATUS status;
    if (file == 0 || *file == 0) return EFI_SUCCESS;
    if ((*file)->Close == 0) return EFI_UNSUPPORTED;
    status = (*file)->Close(*file);
    *file = 0;
    return status == EFI_SUCCESS ? EFI_SUCCESS
        : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
}

static EFI_STATUS EFIAPI initrd_load_file(EFI_LOAD_FILE2_PROTOCOL *protocol_context,
                                          EFI_DEVICE_PATH_PROTOCOL *file_path,
                                          BOOLEAN boot_policy, UINTN *buffer_size,
                                          void *buffer) {
    InitrdProvider *provider;
    if (protocol_context == 0 || file_path == 0 || buffer_size == 0) return EFI_INVALID_PARAMETER;
    if (boot_policy) return EFI_UNSUPPORTED;
    if (!valid_initrd_load_path(file_path)) return EFI_INVALID_PARAMETER;
    provider = (InitrdProvider *)protocol_context;
    if (provider_ownership.allocation != provider ||
        provider_ownership.load_interface != &provider->protocol)
        return EFI_NOT_FOUND;
    if (provider->payload == 0 || provider->payload_size == 0) return EFI_NOT_FOUND;
    if (buffer == 0 || *buffer_size < provider->payload_size) {
        *buffer_size = provider->payload_size;
        return EFI_BUFFER_TOO_SMALL;
    }
    for (UINTN i = 0; i < provider->payload_size; i++)
        ((UINT8 *)buffer)[i] = provider->payload[i];
    *buffer_size = provider->payload_size;
    return EFI_SUCCESS;
}

static EFI_STATUS initrd_existing_provider(EFI_SYSTEM_TABLE *system_table) {
    void *remaining_path = (void *)initrd_device_path;
    EFI_HANDLE handle = 0;
    EFI_STATUS status;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->LocateDevicePath == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->LocateDevicePath(
        &load_file2_guid, &remaining_path, &handle);
    if (status == EFI_NOT_FOUND) return EFI_SUCCESS;
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (handle == 0 || (remaining_path != initrd_device_path + 20 &&
                        remaining_path != initrd_device_path + sizeof(initrd_device_path)))
        return EFI_COMPROMISED_DATA;
    return EFI_ALREADY_STARTED;
}

static BOOLEAN initrd_provider_ownership_clear(void) {
    return !provider_state_uncertain &&
        provider_ownership.handle == 0 &&
        provider_ownership.load_interface == 0 &&
        provider_ownership.device_path_interface == 0 &&
        provider_ownership.retained_workspace == 0 &&
        provider_ownership.allocation == 0 &&
        !provider_ownership.load_installed &&
        !provider_ownership.path_installed &&
        !provider_ownership.load_uncertain &&
        !provider_ownership.path_uncertain &&
        !provider_ownership.release_uncertain;
}

EFI_STATUS initrd_require_provider_absence(EFI_SYSTEM_TABLE *system_table) {
    if (!initrd_provider_ownership_clear()) return EFI_ACCESS_DENIED;
    return initrd_existing_provider(system_table);
}

/* The sole caller validates this retained path before opening resources. */
static EFI_STATUS open_initrd_file(EFI_SYSTEM_TABLE *system_table,
                                   EFI_FILE_PROTOCOL *root, const char *path,
                                   EFI_FILE_PROTOCOL **file,
                                   void **retained_path_allocation,
                                   EFI_STATUS *cleanup_status_out) {
    void *wide_allocation = 0;
    UINTN length, units = 0;
    EFI_STATUS status, path_release_status, operation_status;
    if (cleanup_status_out != 0) *cleanup_status_out = EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0 || root == 0 ||
        path == 0 || file == 0 || retained_path_allocation == 0 ||
        cleanup_status_out == 0)
        return EFI_INVALID_PARAMETER;
    *file = 0;
    length = 0;
    while (length < UINTPTR_MAX && path[length] != '\0') length++;
    if (length == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
    if (length == 0) return EFI_INVALID_PARAMETER;
    if (root->Open == 0) return EFI_UNSUPPORTED;
    status = boot_utf8_to_utf16(path, length, 0, 0, &units);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (units >= UINTPTR_MAX / sizeof(CHAR16)) return EFI_BAD_BUFFER_SIZE;
    UINTN allocation_size = (units + 1) * sizeof(CHAR16);
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
        allocation_size, &wide_allocation);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (wide_allocation == 0) return EFI_COMPROMISED_DATA;
    status = boot_utf8_to_utf16(path, length, (UINT8 *)wide_allocation,
                                units + 1, &units);
    if (status != EFI_SUCCESS) {
        EFI_STATUS operation_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        EFI_STATUS cleanup_status = release_temporary_pool(system_table,
            &wide_allocation, retained_path_allocation);
        remember_first_cleanup_status(cleanup_status, cleanup_status_out);
        return operation_status;
    }
    operation_status = root->Open(root, file, (CHAR16 *)wide_allocation,
                                  EFI_FILE_MODE_READ, 0);
    path_release_status = release_temporary_pool(system_table,
        &wide_allocation, retained_path_allocation);
    remember_first_cleanup_status(path_release_status, cleanup_status_out);
    if (operation_status != EFI_SUCCESS)
        return EFI_ERROR(operation_status) ? operation_status : EFI_DEVICE_ERROR;
    if (path_release_status != EFI_SUCCESS) return path_release_status;
    if (*file == 0) return EFI_COMPROMISED_DATA;
    return EFI_SUCCESS;
}

static EFI_STATUS initrd_file_size(EFI_FILE_PROTOCOL *file, UINT64 *file_size,
                                   UINT8 *info, UINTN info_capacity) {
    UINTN info_size = 0;
    EFI_STATUS status;
    if (file == 0 || file_size == 0 || info == 0 || info_capacity == 0)
        return EFI_INVALID_PARAMETER;
    *file_size = 0;
    if (file->GetInfo == 0) return EFI_UNSUPPORTED;
    status = file->GetInfo(file, &file_info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL) {
        if (!EFI_ERROR(status)) status = EFI_COMPROMISED_DATA;
        return status;
    }
    if (info_size < offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16))
        return EFI_COMPROMISED_DATA;
    if (info_size > info_capacity)
        return EFI_BAD_BUFFER_SIZE;
    status = file->GetInfo(file, &file_info_guid, &info_size, info);
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        return status;
    }
    const UINTN name_offset = offsetof(EFI_FILE_INFO, FileName);
    if (info_size > info_capacity || info_size < name_offset + sizeof(CHAR16))
        return EFI_COMPROMISED_DATA;
    UINT64 record_size = read_u64_le(info + offsetof(EFI_FILE_INFO, Size));
    if (record_size != info_size || record_size < name_offset + sizeof(CHAR16) ||
        ((record_size - name_offset) % sizeof(CHAR16)) != 0)
        return EFI_COMPROMISED_DATA;
    UINTN name_units = (UINTN)(record_size - name_offset) / sizeof(CHAR16);
    if (read_u16_le(info + name_offset + (name_units - 1) * sizeof(CHAR16)) != 0)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i + 1 < name_units; i++)
        if (read_u16_le(info + name_offset + i * sizeof(CHAR16)) == 0)
            return EFI_COMPROMISED_DATA;
    UINT64 attributes = read_u64_le(info + offsetof(EFI_FILE_INFO, Attribute));
    UINT64 size = read_u64_le(info + offsetof(EFI_FILE_INFO, FileSize));
    if ((attributes & EFI_FILE_DIRECTORY) != 0 || size > UINTPTR_MAX)
        return EFI_BAD_BUFFER_SIZE;
    *file_size = size;
    return EFI_SUCCESS;
}

static EFI_STATUS read_initrd_file(EFI_FILE_PROTOCOL *file, UINT8 *destination,
                                   UINTN expected_size) {
    EFI_STATUS status;
    UINTN offset = 0;
    if (file == 0 || (expected_size != 0 && destination == 0))
        return EFI_INVALID_PARAMETER;
    if (file->Read == 0) status = EFI_UNSUPPORTED;
    else status = EFI_SUCCESS;
    while (!EFI_ERROR(status) && offset < expected_size) {
        UINTN amount = expected_size - offset;
        status = file->Read(file, &amount, destination + offset);
        if (status != EFI_SUCCESS) {
            if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
            break;
        }
        if (amount == 0 || amount > expected_size - offset) {
            status = EFI_COMPROMISED_DATA;
            break;
        }
        offset += amount;
    }
    if (status == EFI_SUCCESS && offset != expected_size) status = EFI_COMPROMISED_DATA;
    /* Detect growth after sizing, and detect an empty file becoming nonempty.
     * The caller keeps this same open handle from GetInfo through consumption. */
    if (status == EFI_SUCCESS) {
        UINT8 extra_byte = 0;
        UINTN extra_size = sizeof(extra_byte);
        status = file->Read(file, &extra_size, &extra_byte);
        if (status != EFI_SUCCESS && !EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        if (status == EFI_SUCCESS && extra_size != 0)
            status = EFI_COMPROMISED_DATA;
    }
    return status;
}

typedef struct {
    const BootTarget *target;
    EFI_FILE_PROTOCOL *const *files;
    const UINTN *initrd_indices;
    UINTN initrd_count;
    const UINTN *archive_sizes;
    UINTN archive_count;
    UINT32 next_inode;
} InitrdFileReadContext;

static BOOLEAN checked_add_size(UINTN left, UINTN right, UINTN *result) {
    if (result == 0 || right > UINTPTR_MAX - left) return 0;
    *result = left + right;
    return 1;
}

static BOOLEAN cpio_name_size(const char *prefix, const char *basename,
                              UINTN basename_length,
                              UINTN *prefix_size, UINTN *name_size) {
    UINTN prefix_length = 0, total;
    if (prefix == 0 || name_size == 0) return 0;
    if ((basename == 0) != (basename_length == 0)) return 0;
    while (prefix[prefix_length] != '\0') {
        if (prefix_length == UINTPTR_MAX) return 0;
        prefix_length++;
    }
    total = prefix_length;
    if (basename != 0) {
        if (basename_length == 0 || !checked_add_size(total, 1, &total) ||
            !checked_add_size(total, basename_length, &total)) return 0;
    }
    if (total == 0) return 0;
    if (prefix_size != 0) *prefix_size = prefix_length;
    *name_size = total;
    return 1;
}

static BOOLEAN cpio_record_size(const char *name, const char *basename,
                               UINTN basename_size, UINTN data_size,
                               UINTN *result) {
    UINTN name_size, header_end, data_end;
    if (result == 0 || !cpio_name_size(name, basename, basename_size,
                                       0, &name_size) ||
        name_size >= UINT32_MAX || data_size > UINT32_MAX ||
        !checked_add_size(110, name_size + 1, &header_end) ||
        header_end > UINTPTR_MAX - 3) return 0;
    header_end = (header_end + 3) & ~(UINTN)3;
    if (header_end < 110 || !checked_add_size(header_end, data_size, &data_end) ||
        data_end > UINTPTR_MAX - 3) return 0;
    data_end = (data_end + 3) & ~(UINTN)3;
    if (data_end < header_end) return 0;
    *result = data_end;
    return 1;
}

static void cpio_write_hex(UINT8 **cursor, UINT32 value) {
    static const char digits[] = "0123456789abcdef";
    for (UINTN i = 0; i < 8; i++)
        (*cursor)[i] = (UINT8)digits[(value >> ((7 - i) * 4)) & 0xFU];
    *cursor += 8;
}

static EFI_STATUS cpio_write_record_header(UINT8 *buffer, UINTN capacity,
                                           UINTN *offset, const char *name,
                                           const char *basename,
                                           UINTN basename_size,
                                           UINT32 mode, UINT32 links,
                                           UINTN data_size, UINT32 inode,
                                           UINTN *data_offset, UINTN *record_end) {
    UINTN prefix_size, name_size, end, padded_name_end;
    UINT8 *cursor;
    if (buffer == 0 || offset == 0 || name == 0 || data_offset == 0 || record_end == 0)
        return EFI_INVALID_PARAMETER;
    if (!cpio_name_size(name, basename, basename_size, &prefix_size, &name_size))
        return EFI_BAD_BUFFER_SIZE;
    if (name_size > UINT32_MAX - 1 || data_size > UINT32_MAX ||
        !checked_add_size(*offset, 110, &end) ||
        !checked_add_size(end, name_size + 1, &end) || end > UINTPTR_MAX - 3)
        return EFI_BAD_BUFFER_SIZE;
    padded_name_end = (end + 3) & ~(UINTN)3;
    if (!checked_add_size(padded_name_end, data_size, &end) || end > UINTPTR_MAX - 3)
        return EFI_BAD_BUFFER_SIZE;
    end = (end + 3) & ~(UINTN)3;
    if (end > capacity || *offset > capacity || end < *offset) return EFI_BAD_BUFFER_SIZE;
    cursor = buffer + *offset;
    for (UINTN i = 0; i < 6; i++) cursor[i] = (UINT8)"070701"[i];
    cursor += 6;
    cpio_write_hex(&cursor, inode);
    cpio_write_hex(&cursor, mode);
    cpio_write_hex(&cursor, 0);                 /* uid */
    cpio_write_hex(&cursor, 0);                 /* gid */
    cpio_write_hex(&cursor, links);
    cpio_write_hex(&cursor, 0);                 /* mtime */
    cpio_write_hex(&cursor, (UINT32)data_size);
    cpio_write_hex(&cursor, 0);                 /* devmajor */
    cpio_write_hex(&cursor, 0);                 /* devminor */
    cpio_write_hex(&cursor, 0);                 /* rdevmajor */
    cpio_write_hex(&cursor, 0);                 /* rdevminor */
    cpio_write_hex(&cursor, (UINT32)(name_size + 1));
    cpio_write_hex(&cursor, 0);                 /* check */
    for (UINTN i = 0; i < prefix_size; i++) cursor[i] = (UINT8)name[i];
    if (basename != 0) {
        cursor[prefix_size] = '/';
        for (UINTN i = 0; i < basename_size; i++)
            cursor[prefix_size + 1 + i] = (UINT8)basename[i];
    }
    cursor[name_size] = 0;
    UINTN name_end = (UINTN)(cursor - buffer) + name_size + 1;
    for (UINTN padding = name_end; padding < padded_name_end; padding++) buffer[padding] = 0;
    *data_offset = padded_name_end;
    *record_end = end;
    return EFI_SUCCESS;
}

static const char *extra_kind_directory(BootExtraKind kind) {
    if (kind == BOOT_EXTRA_CREDENTIAL) return ".extra/credentials";
    if (kind == BOOT_EXTRA_SYSEXT) return ".extra/sysext";
    if (kind == BOOT_EXTRA_CONFEXT) return ".extra/confext";
    return 0;
}

static UINT32 extra_kind_directory_mode(BootExtraKind kind) {
    return kind == BOOT_EXTRA_CREDENTIAL ? UINT32_C(0500) : UINT32_C(0555);
}

static UINT32 extra_kind_file_mode(BootExtraKind kind) {
    return kind == BOOT_EXTRA_CREDENTIAL ? UINT32_C(0400) : UINT32_C(0444);
}

static const char *resource_basename(const char *path, UINTN *basename_size) {
    const char *base = path;
    UINTN length = 0;
    if (path == 0 || basename_size == 0) return 0;
    for (; path[length] != '\0'; length++)
        if (path[length] == '\\' || path[length] == '/') base = path + length + 1;
    *basename_size = length - (UINTN)(base - path);
    return base;
}

static EFI_STATUS cpio_write_directory(UINT8 *buffer, UINTN capacity, UINTN *offset,
                                       const char *name, UINT32 mode, UINT32 links,
                                       UINT32 *inode) {
    UINTN data_offset, record_end;
    EFI_STATUS status = cpio_write_record_header(buffer, capacity, offset, name, 0, 0,
        UINT32_C(0040000) | mode, links, 0, (*inode)++, &data_offset, &record_end);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    *offset = data_offset;
    while (*offset < record_end) buffer[(*offset)++] = 0;
    return EFI_SUCCESS;
}

static EFI_STATUS cpio_write_extra_archive(UINT8 *buffer, UINTN capacity, UINTN *offset,
                                           const BootTarget *target, BootExtraKind kind,
                                           UINTN expected_size,
                                           EFI_FILE_PROTOCOL *const *files,
                                           UINT32 *inode) {
    const char *directory = extra_kind_directory(kind);
    EFI_STATUS status;
    if (offset == 0 || target == 0 || files == 0 || inode == 0 ||
        directory == 0 || expected_size == 0)
        return EFI_INVALID_PARAMETER;
    UINTN start = *offset;
    /* Each archive contains exactly one category subdirectory below .extra. */
    status = cpio_write_directory(buffer, capacity, offset, ".extra",
                                  UINT32_C(0555), 3, inode);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    status = cpio_write_directory(buffer, capacity, offset, directory,
                                  extra_kind_directory_mode(kind), 2, inode);
    if (EFI_ERROR(status)) return status;
    for (UINTN i = 0; i < target->resource_count; i++) {
        const BootTargetResource *resource = &target->resources[i];
        if (resource->type != BOOT_TARGET_RESOURCE_EXTRA || resource->kind != kind) continue;
        UINTN basename_size;
        const char *base = resource_basename(resource->path, &basename_size);
        UINTN data_offset, record_end;
        if (base == 0 || basename_size == 0 ||
            resource->discovered_size > UINT32_MAX || files[i] == 0)
            return EFI_COMPROMISED_DATA;
        status = cpio_write_record_header(buffer, capacity, offset, directory, base,
            basename_size,
            UINT32_C(0100000) | extra_kind_file_mode(kind), 1,
            (UINTN)resource->discovered_size,
            (*inode)++, &data_offset, &record_end);
        if (EFI_ERROR(status)) return status;
        status = read_initrd_file(files[i], buffer + data_offset,
                                  (UINTN)resource->discovered_size);
        if (EFI_ERROR(status)) return status;
        *offset = data_offset + (UINTN)resource->discovered_size;
        while (*offset < record_end) buffer[(*offset)++] = 0;
    }
    UINTN trailer_data, trailer_end;
    status = cpio_write_record_header(buffer, capacity, offset, "TRAILER!!!", 0, 0,
        0, 1, 0, (*inode)++, &trailer_data, &trailer_end);
    if (EFI_ERROR(status)) return status;
    *offset = trailer_data;
    while (*offset < trailer_end) buffer[(*offset)++] = 0;
    if (*offset - start != expected_size)
        return EFI_COMPROMISED_DATA;
    return EFI_SUCCESS;
}

static EFI_STATUS read_initrd_resource(void *opaque, UINTN index,
                                       UINT8 *destination, UINTN size) {
    InitrdFileReadContext *context = opaque;
    if (context == 0 || context->target == 0 ||
        context->files == 0 ||
        (context->archive_count != 0 && context->archive_sizes == 0) ||
        (context->initrd_count != 0 && context->initrd_indices == 0))
        return EFI_INVALID_PARAMETER;
    if (index < context->initrd_count) {
        UINTN resource_index = context->initrd_indices[index];
        if (resource_index >= context->target->resource_count ||
            context->files[resource_index] == 0)
            return EFI_INVALID_PARAMETER;
        return read_initrd_file(context->files[resource_index],
                                destination, size);
    }
    UINTN archive_index = index - context->initrd_count;
    if (archive_index >= context->archive_count) return EFI_INVALID_PARAMETER;
    UINTN kind_index = 0;
    for (; kind_index < 3; kind_index++) {
        if (context->archive_sizes[kind_index] == 0) continue;
        if (archive_index == 0) break;
        archive_index--;
    }
    if (kind_index == 3) return EFI_INVALID_PARAMETER;
    if (destination == 0 || size != context->archive_sizes[kind_index])
        return EFI_COMPROMISED_DATA;
    UINTN offset = 0;
    return cpio_write_extra_archive(destination, size, &offset, context->target,
                                    (BootExtraKind)kind_index,
                                    context->archive_sizes[kind_index],
                                    context->files,
                                    &context->next_inode);
}

static EFI_STATUS read_initrd_payload(EFI_HANDLE image_handle,
                                     EFI_SYSTEM_TABLE *system_table,
                                     const BootTarget *target, UINT8 **payload,
                                     UINTN *payload_size,
                                     void **retained_workspace,
                                     EFI_STATUS *cleanup_status_out) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    void *file_system_interface = 0;
    InitrdReadWorkspace *workspace = 0;
    void *workspace_allocation = 0;
    UINTN resource_bytes, index_bytes, segment_count, segment_bytes;
    UINTN info_capacity = 0, maximum_name_units = 0;
    UINTN workspace_size = sizeof(InitrdReadWorkspace);
    UINTN initrd_index = 0, observed_initrds = 0, observed_extras = 0;
    UINTN archive_sizes[3] = {0};
    UINTN archive_count = 0;
    InitrdPayloadLayout layout = {0};
    InitrdFileReadContext context = {0};
    EFI_STATUS status = EFI_SUCCESS, close_status, cleanup_status = EFI_SUCCESS;
    UINTN written = 0;
    void *payload_allocation = 0;
    BOOLEAN open_handles_remain = 0;
    BOOLEAN volume_protocol_close_attempted = 0;
    if (cleanup_status_out != 0) *cleanup_status_out = EFI_SUCCESS;
    if (payload != 0) *payload = 0;
    if (payload_size != 0) *payload_size = 0;
    if (image_handle == 0 || system_table == 0 || target == 0 ||
        payload == 0 || payload_size == 0 ||
        system_table->BootServices == 0 || target->device_handle == 0 ||
        retained_workspace == 0 || cleanup_status_out == 0 ||
        target->resource_count == 0 || target->resources == 0 ||
        (target->initrd_count == 0 && target->extra_count == 0))
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0 ||
        system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0)
        return EFI_UNSUPPORTED;
    if (target->resource_count > UINTPTR_MAX / sizeof(EFI_FILE_PROTOCOL *))
        return EFI_BAD_BUFFER_SIZE;
    for (UINTN i = 0; i < target->resource_count; i++) {
        const BootTargetResource *resource = &target->resources[i];
        if (resource->path == 0 ||
            (resource->type != BOOT_TARGET_RESOURCE_INITRD &&
             resource->type != BOOT_TARGET_RESOURCE_EXTRA))
            return EFI_COMPROMISED_DATA;
        UINTN path_length = 0;
        while (path_length < UINTPTR_MAX && resource->path[path_length] != '\0')
            path_length++;
        if (path_length == UINTPTR_MAX) return EFI_BAD_BUFFER_SIZE;
        status = boot_validate_efi_path(resource->path, path_length, 1);
        if (EFI_ERROR(status)) return status;
        UINTN name_units = 0, name_bytes;
        const char *name = resource_basename(resource->path, &name_bytes);
        if (name == 0 || name_bytes == 0) return EFI_COMPROMISED_DATA;
        status = boot_utf8_to_utf16(name, name_bytes, 0, 0, &name_units);
        if (EFI_ERROR(status)) return status;
        if (name_units > maximum_name_units) maximum_name_units = name_units;
        if (resource->type == BOOT_TARGET_RESOURCE_EXTRA) {
            UINTN kind = (UINTN)resource->kind;
            if (kind != (UINTN)BOOT_EXTRA_UKI_ADDON) {
                UINTN record_size;
                if (kind > (UINTN)BOOT_EXTRA_CONFEXT)
                    return EFI_COMPROMISED_DATA;
                if (resource->discovered_size == 0 ||
                    resource->discovered_size > UINTPTR_MAX ||
                    !cpio_record_size(extra_kind_directory(resource->kind),
                        name, name_bytes, (UINTN)resource->discovered_size,
                        &record_size) ||
                    !checked_add_size(archive_sizes[kind], record_size,
                                      &archive_sizes[kind]))
                    return EFI_BAD_BUFFER_SIZE;
            }
        }
    }
    for (UINTN i = 0; i < 3; i++) {
        if (archive_sizes[i] == 0) continue;
        UINTN record_size;
        if (!cpio_record_size(".extra", 0, 0, 0, &record_size) ||
            !checked_add_size(archive_sizes[i], record_size, &archive_sizes[i]) ||
            !cpio_record_size(extra_kind_directory((BootExtraKind)i), 0, 0, 0,
                              &record_size) ||
            !checked_add_size(archive_sizes[i], record_size, &archive_sizes[i]) ||
            !cpio_record_size("TRAILER!!!", 0, 0, 0, &record_size) ||
            !checked_add_size(archive_sizes[i], record_size, &archive_sizes[i]))
            return EFI_BAD_BUFFER_SIZE;
        archive_count++;
    }
    if (!checked_add_size(target->initrd_count, archive_count, &segment_count))
        return EFI_BAD_BUFFER_SIZE;
    if (maximum_name_units >= UINTPTR_MAX / sizeof(CHAR16) ||
        maximum_name_units + 1 >
            (UINTPTR_MAX - offsetof(EFI_FILE_INFO, FileName)) / sizeof(CHAR16))
        return EFI_BAD_BUFFER_SIZE;
    info_capacity = offsetof(EFI_FILE_INFO, FileName) +
                    (maximum_name_units + 1) * sizeof(CHAR16);
    resource_bytes = target->resource_count * sizeof(EFI_FILE_PROTOCOL *);
    if (target->initrd_count > UINTPTR_MAX / sizeof(UINTN) ||
        segment_count > UINTPTR_MAX / sizeof(UINT64))
        return EFI_BAD_BUFFER_SIZE;
    index_bytes = (UINTN)target->initrd_count * sizeof(UINTN);
    segment_bytes = segment_count * sizeof(UINT64);
    if (!checked_add_size(workspace_size, resource_bytes, &workspace_size) ||
        !checked_add_size(workspace_size, index_bytes, &workspace_size) ||
        !checked_add_size(workspace_size, segment_bytes, &workspace_size) ||
        !checked_add_size(workspace_size, info_capacity, &workspace_size))
        return EFI_BAD_BUFFER_SIZE;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, workspace_size,
                                                       &workspace_allocation);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (workspace_allocation == 0) return EFI_COMPROMISED_DATA;
    workspace = workspace_allocation;
    *workspace = (InitrdReadWorkspace){0};
    UINT8 *cursor = (UINT8 *)(workspace + 1);
    workspace->files = (EFI_FILE_PROTOCOL **)cursor;
    cursor += resource_bytes;
    workspace->initrd_indices = (UINTN *)cursor;
    cursor += index_bytes;
    workspace->segment_sizes = (UINT64 *)cursor;
    cursor += segment_bytes;
    workspace->file_info = cursor;
    workspace->file_info_capacity = info_capacity;
    for (UINTN i = 0; i < target->resource_count; i++)
        workspace->files[i] = 0;

    status = system_table->BootServices->OpenProtocol(target->device_handle,
        &simple_file_system_guid, &file_system_interface, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) {
        status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        goto done;
    }
    workspace->volume_handle = target->device_handle;
    workspace->volume_protocol_open = 1;
    if (file_system_interface == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    file_system = file_system_interface;
    if (file_system->OpenVolume == 0) { status = EFI_UNSUPPORTED; goto done; }
    status = file_system->OpenVolume(file_system, &workspace->root);
    /* OpenVolume returns the independent file handles used for volume I/O. */
    if (status != EFI_SUCCESS)
        status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    volume_protocol_close_attempted = 1;
    close_status = system_table->BootServices->CloseProtocol(
        workspace->volume_handle, &simple_file_system_guid, image_handle, 0);
    if (close_status == EFI_SUCCESS) {
        workspace->volume_protocol_open = 0;
    } else {
        close_status = remember_initrd_cleanup(close_status);
        remember_first_cleanup_status(close_status, &cleanup_status);
        if (status == EFI_SUCCESS) status = close_status;
    }
    if (status != EFI_SUCCESS) goto done;
    if (workspace->root == 0) { status = EFI_COMPROMISED_DATA; goto done; }
    if (workspace->root->Open == 0) { status = EFI_UNSUPPORTED; goto done; }

    for (UINTN i = 0; i < target->resource_count; i++) {
        const BootTargetResource *resource = &target->resources[i];
        EFI_FILE_PROTOCOL **file = &workspace->files[i];
        UINT64 resource_size = 0;
        EFI_STATUS open_cleanup_status = EFI_SUCCESS;
        if ((resource->type != BOOT_TARGET_RESOURCE_INITRD &&
             resource->type != BOOT_TARGET_RESOURCE_EXTRA) ||
            resource->path == 0 || resource->path[0] == '\0') {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        status = open_initrd_file(system_table, workspace->root, resource->path,
            file, &workspace->retained_path_allocation, &open_cleanup_status);
        remember_first_cleanup_status(open_cleanup_status, &cleanup_status);
        if (status != EFI_SUCCESS) goto done;
        status = initrd_file_size(*file, &resource_size, workspace->file_info,
                                  workspace->file_info_capacity);
        if (status != EFI_SUCCESS) goto done;
        if (resource_size == 0) {
            status = EFI_BAD_BUFFER_SIZE;
            goto done;
        }
        if (resource->type == BOOT_TARGET_RESOURCE_INITRD) {
            if (resource_size != resource->discovered_size) {
                status = EFI_MEDIA_CHANGED;
                goto done;
            }
            if (initrd_index >= target->initrd_count) {
                status = EFI_COMPROMISED_DATA;
                goto done;
            }
            workspace->initrd_indices[initrd_index++] = i;
            observed_initrds++;
        } else {
            if (resource_size > UINTPTR_MAX) {
                status = EFI_BAD_BUFFER_SIZE;
                goto done;
            }
            if (resource_size != resource->discovered_size) {
                status = EFI_MEDIA_CHANGED;
                goto done;
            }
            observed_extras++;
        }
    }
    if (observed_initrds != target->initrd_count ||
        observed_extras != target->extra_count) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    for (UINTN i = 0; i < target->initrd_count; i++)
        workspace->segment_sizes[i] = target->resources[
            workspace->initrd_indices[i]].discovered_size;
    UINTN segment_index = target->initrd_count;
    for (UINTN i = 0; i < 3; i++)
        if (archive_sizes[i] != 0)
            workspace->segment_sizes[segment_index++] = archive_sizes[i];
    status = initrd_payload_layout(workspace->segment_sizes, segment_count, &layout);
    if (EFI_ERROR(status)) goto done;
    if (layout.allocation_size > UINTPTR_MAX) {
        status = EFI_BAD_BUFFER_SIZE;
        goto done;
    }
    if (layout.allocation_size != 0) {
        status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA,
            (UINTN)layout.allocation_size, &payload_allocation);
        if (status != EFI_SUCCESS) {
            status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
            goto done;
        }
        if (payload_allocation == 0) {
            status = EFI_COMPROMISED_DATA;
            goto done;
        }
        *payload = payload_allocation;
    }
    context = (InitrdFileReadContext){
        .target = target,
        .files = workspace->files,
        .initrd_indices = workspace->initrd_indices,
        .initrd_count = target->initrd_count,
        .archive_sizes = archive_sizes,
        .archive_count = archive_count,
        .next_inode = 1
    };
    status = compose_initrd_payload(workspace->segment_sizes, segment_count, &layout,
                                    *payload, (UINTN)layout.allocation_size,
                                    read_initrd_resource, &context, &written);
    if (status != EFI_SUCCESS) {
        status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        goto done;
    }
    if (written != layout.payload_size) {
        status = EFI_COMPROMISED_DATA;
        goto done;
    }
    *payload_size = written;
    status = EFI_SUCCESS;
done:
    if (workspace != 0) {
        for (UINTN i = 0; i < target->resource_count; i++) {
            if (workspace->files[i] == 0) continue;
            close_status = close_initrd_file(&workspace->files[i]);
            remember_first_cleanup_status(close_status, &cleanup_status);
        }
        close_status = close_initrd_file(&workspace->root);
        remember_first_cleanup_status(close_status, &cleanup_status);
        if (workspace->volume_protocol_open &&
            !volume_protocol_close_attempted) {
            close_status = system_table->BootServices->CloseProtocol(
                workspace->volume_handle, &simple_file_system_guid, image_handle, 0);
            if (close_status == EFI_SUCCESS) {
                workspace->volume_protocol_open = 0;
            } else {
                close_status = remember_initrd_cleanup(close_status);
                remember_first_cleanup_status(close_status, &cleanup_status);
            }
        }
        open_handles_remain = workspace->root != 0 || workspace->volume_protocol_open;
        for (UINTN i = 0; i < target->resource_count; i++)
            if (workspace->files[i] != 0) open_handles_remain = 1;
        if (open_handles_remain || workspace->retained_path_allocation != 0) {
            close_status = retain_temporary_pool(retained_workspace,
                                                 &workspace_allocation);
            remember_first_cleanup_status(close_status, &cleanup_status);
            if (!EFI_ERROR(close_status)) workspace_allocation = 0;
        } else {
            close_status = release_temporary_pool(system_table,
                &workspace_allocation, retained_workspace);
            remember_first_cleanup_status(close_status, &cleanup_status);
        }
    }
    if (EFI_ERROR(cleanup_status)) {
        *cleanup_status_out = cleanup_status;
        if (status == EFI_SUCCESS) status = cleanup_status;
    }
    if (status != EFI_SUCCESS && *payload != 0) {
        /* The provider owns the partially composed allocation and releases it once. */
        *payload_size = 0;
    }
    return status;
}

static void update_provider_return_safety(void) {
    provider_return_unsafe = provider_state_uncertain || provider_cleanup_uncertain ||
        provider_ownership.retained_workspace != 0 ||
        provider_ownership.load_installed ||
        provider_ownership.path_installed || provider_ownership.load_uncertain ||
        provider_ownership.path_uncertain;
}

static EFI_STATUS uninstall_owned_protocol(EFI_SYSTEM_TABLE *system_table,
                                           EFI_HANDLE handle, EFI_GUID *guid,
                                           void *owned_interface, BOOLEAN *installed,
                                           BOOLEAN *uncertain) {
    EFI_STATUS status;
    if (!*installed && !*uncertain) return EFI_SUCCESS;
    if (*uncertain) return EFI_ACCESS_DENIED;
    if (handle == 0 || owned_interface == 0 ||
        system_table->BootServices->UninstallProtocolInterface == 0) {
        *uncertain = 1;
        provider_state_uncertain = 1;
        update_provider_return_safety();
        return EFI_COMPROMISED_DATA;
    }
    status = system_table->BootServices->UninstallProtocolInterface(
        handle, guid, owned_interface);
    if (status == EFI_NOT_FOUND) {
        *installed = 0;
        update_provider_return_safety();
        return EFI_SUCCESS;
    }
    if (status != EFI_SUCCESS) {
        *uncertain = 1;
        provider_state_uncertain = 1;
        update_provider_return_safety();
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    *installed = 0;
    update_provider_return_safety();
    return EFI_SUCCESS;
}

static EFI_STATUS release_owned_provider(EFI_SYSTEM_TABLE *system_table,
                                         EFI_HANDLE provider_handle) {
    EFI_STATUS load_status, path_status, free_status = EFI_SUCCESS;
    InitrdProvider *provider = provider_ownership.allocation;
    if (system_table == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    if ((provider_ownership.load_installed || provider_ownership.path_installed ||
         provider_ownership.load_uncertain || provider_ownership.path_uncertain) &&
        provider_handle != provider_ownership.handle) {
        provider_state_uncertain = 1;
        return EFI_COMPROMISED_DATA;
    }

    load_status = uninstall_owned_protocol(system_table, provider_ownership.handle,
        &load_file2_guid, provider_ownership.load_interface,
        &provider_ownership.load_installed, &provider_ownership.load_uncertain);
    if (EFI_ERROR(load_status)) return load_status;

    path_status = uninstall_owned_protocol(system_table, provider_ownership.handle,
        &device_path_guid, provider_ownership.device_path_interface,
        &provider_ownership.path_installed, &provider_ownership.path_uncertain);

    /* LoadFile2 is gone, so the backing buffers are no longer externally reachable. */
    if (provider != 0 && !provider_ownership.load_installed &&
        !provider_ownership.load_uncertain) {
        free_status = free_unpublished_provider(system_table, provider);
    }
    update_provider_return_safety();
    if (!provider_ownership.load_installed && !provider_ownership.load_uncertain &&
        provider_ownership.allocation == 0 && !provider_ownership.path_installed &&
        !provider_ownership.path_uncertain &&
        provider_ownership.retained_workspace == 0)
        provider_ownership = (InitrdProviderOwnership){0};
    if (EFI_ERROR(path_status)) return path_status;
    return free_status;
}

EFI_STATUS initrd_prepare(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                          const BootTarget *target,
                          EFI_HANDLE *provider_handle,
                          EFI_STATUS *cleanup_status_out) {
    InitrdProvider *provider = 0;
    void *provider_allocation = 0;
    EFI_HANDLE handle = 0;
    EFI_STATUS status, cleanup_status = EFI_SUCCESS;
    if (cleanup_status_out != 0) *cleanup_status_out = EFI_SUCCESS;
    if (provider_handle != 0) *provider_handle = 0;
    if (image_handle == 0 || system_table == 0 ||
        system_table->BootServices == 0 || target == 0 ||
        provider_handle == 0 || cleanup_status_out == 0 ||
        (target->initrd_count == 0 && target->extra_count == 0))
        return EFI_INVALID_PARAMETER;
    if (!initrd_provider_ownership_clear())
        return EFI_ACCESS_DENIED;
    if (system_table->BootServices->AllocatePool == 0 ||
        system_table->BootServices->FreePool == 0 ||
        system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->AllocatePool(EFI_LOADER_DATA, sizeof(*provider),
                                                      &provider_allocation);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (provider_allocation == 0) return EFI_COMPROMISED_DATA;
    provider = provider_allocation;
    *provider = (InitrdProvider){0};
    provider_ownership.allocation = provider;
    status = read_initrd_payload(image_handle, system_table, target, &provider->payload,
        &provider->payload_size, &provider_ownership.retained_workspace,
        &cleanup_status);
    if (EFI_ERROR(status)) {
        EFI_STATUS free_status = free_unpublished_provider(system_table, provider);
        remember_first_cleanup_status(free_status, &cleanup_status);
        *cleanup_status_out = cleanup_status;
        return status;
    }
    if (provider->payload_size == 0) {
        status = free_unpublished_provider(system_table, provider);
        remember_first_cleanup_status(status, &cleanup_status);
        *cleanup_status_out = cleanup_status;
        return status;
    }
    if (system_table->BootServices->InstallProtocolInterface == 0 ||
        system_table->BootServices->UninstallProtocolInterface == 0 ||
        system_table->BootServices->LocateDevicePath == 0) {
        status = EFI_UNSUPPORTED;
        goto fail;
    }
    status = initrd_existing_provider(system_table);
    if (EFI_ERROR(status)) goto fail;
    provider->protocol.LoadFile = initrd_load_file;
    provider_ownership.load_interface = &provider->protocol;
    provider_ownership.device_path_interface = (void *)initrd_device_path;
    status = system_table->BootServices->InstallProtocolInterface(&handle,
        &device_path_guid, 0, (void *)initrd_device_path);
    if (status != EFI_SUCCESS) {
        EFI_STATUS install_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        if (handle != 0) {
            EFI_STATUS removal_status =
                system_table->BootServices->UninstallProtocolInterface(
                    handle, &device_path_guid, (void *)initrd_device_path);
            if (removal_status != EFI_SUCCESS && removal_status != EFI_NOT_FOUND) {
                provider_ownership.handle = handle;
                provider_ownership.path_uncertain = 1;
                provider_state_uncertain = 1;
                update_provider_return_safety();
                remember_first_cleanup_status(removal_status, &cleanup_status);
                EFI_STATUS free_status = free_unpublished_provider(system_table, provider);
                remember_first_cleanup_status(free_status, &cleanup_status);
                *cleanup_status_out = cleanup_status;
                return install_status;
            }
        }
        status = install_status;
        goto fail;
    }
    if (handle == 0) {
        provider_ownership.path_uncertain = 1;
        provider_state_uncertain = 1;
        update_provider_return_safety();
        status = EFI_COMPROMISED_DATA;
        goto fail;
    }
    provider_ownership.handle = handle;
    provider_ownership.path_installed = 1;
    update_provider_return_safety();
    status = system_table->BootServices->InstallProtocolInterface(&handle,
        &load_file2_guid, 0, &provider->protocol);
    if (status == EFI_SUCCESS && handle != provider_ownership.handle) {
        provider_ownership.load_uncertain = 1;
        provider_state_uncertain = 1;
        update_provider_return_safety();
        return EFI_COMPROMISED_DATA;
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS install_status = EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        if (handle != provider_ownership.handle) {
            provider_ownership.load_uncertain = 1;
            provider_state_uncertain = 1;
            update_provider_return_safety();
            remember_first_cleanup_status(EFI_COMPROMISED_DATA,
                                          cleanup_status_out);
            return install_status;
        }
        EFI_STATUS removal_status =
            system_table->BootServices->UninstallProtocolInterface(
                provider_ownership.handle, &load_file2_guid, &provider->protocol);
        if (removal_status != EFI_SUCCESS && removal_status != EFI_NOT_FOUND) {
            provider_ownership.load_uncertain = 1;
            provider_state_uncertain = 1;
            update_provider_return_safety();
            remember_first_cleanup_status(removal_status, cleanup_status_out);
            return install_status;
        }
        provider_ownership.load_installed = 0;
        cleanup_status = release_owned_provider(system_table,
                                                 provider_ownership.handle);
        remember_first_cleanup_status(cleanup_status, cleanup_status_out);
        return install_status;
    }
    provider_ownership.load_installed = 1;
    update_provider_return_safety();
    *provider_handle = handle;
    return EFI_SUCCESS;
fail:
    {
        EFI_STATUS free_status = free_unpublished_provider(system_table, provider);
        remember_first_cleanup_status(free_status, &cleanup_status);
        *cleanup_status_out = cleanup_status;
    }
    return status;
}

EFI_STATUS initrd_release(EFI_SYSTEM_TABLE *system_table, EFI_HANDLE provider_handle) {
    if (provider_ownership.retained_workspace != 0) return EFI_ACCESS_DENIED;
    if (provider_handle == 0) {
        if (provider_state_uncertain || provider_ownership.load_uncertain ||
            provider_ownership.path_uncertain)
            return EFI_ACCESS_DENIED;
        return provider_ownership.allocation == 0 &&
            !provider_ownership.load_installed && !provider_ownership.path_installed
            ? EFI_SUCCESS : EFI_COMPROMISED_DATA;
    }
    if (system_table == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    if (provider_ownership.allocation == 0 &&
        !provider_ownership.path_installed &&
        !provider_ownership.load_installed && !provider_ownership.path_uncertain &&
        !provider_ownership.load_uncertain)
        return EFI_NOT_FOUND;
    return release_owned_provider(system_table, provider_handle);
}
