#include "boot_manager.h"
#include "crypto_sha256.h"

#define ENROLL_AUTH2_FIXED_SIZE ((UINTN)40)
#define ENROLL_WIN_CERT_HEADER_SIZE ((UINTN)24)
#define ENROLL_VARIABLE_ATTRIBUTES UINT32_C(0x00000027)
/* Small names stay on the stack; larger records grow dynamically without a cap. */
#define ENROLL_DIRECTORY_INLINE_NAME_UNITS 64U
#define ENROLL_DIRECTORY_INLINE_RECORD_SIZE \
    (offsetof(EFI_FILE_INFO, FileName) + \
     ENROLL_DIRECTORY_INLINE_NAME_UNITS * sizeof(CHAR16))
#define ENROLL_KNOWN_FILE_INFO_SIZE \
    (offsetof(EFI_FILE_INFO, FileName) + sizeof("KEK.auth") * sizeof(CHAR16))

typedef struct {
    UINT8 record[ENROLL_DIRECTORY_INLINE_RECORD_SIZE];
    UINT8 previous[ENROLL_DIRECTORY_INLINE_NAME_UNITS * sizeof(CHAR16)];
    UINTN previous_length;
    BOOLEAN previous_valid;
} EnrollmentDirectoryCursor;

static EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID simple_file_system_guid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
static EFI_GUID global_variable_guid = EFI_GLOBAL_VARIABLE_GUID;
static const EFI_GUID image_security_database_guid = {
    0xD719B2CB, 0x3D3A, 0x4596, {0xA3,0xBC,0xDA,0xD0,0x0E,0x67,0x65,0x6F}
};
static const EFI_GUID cert_x509_guid = {
    0xA5C059A1, 0x94E4, 0x4AA7, {0x87,0xB5,0xAB,0x15,0x5C,0x2B,0xF0,0x72}
};
static const EFI_GUID cert_pkcs7_guid = {
    0x4AAFD29D, 0x68DF, 0x49EE, {0x8A,0xA9,0x34,0x7D,0x37,0x56,0x65,0xA7}
};
static const CHAR16 keys_directory_path[] = {
    '\\','l','o','a','d','e','r','\\','k','e','y','s',0
};
static const CHAR16 variable_names[SECURE_BOOT_ENROLL_VARIABLE_COUNT][5] = {
    {'d','b',0}, {'K','E','K',0}, {'P','K',0}, {'d','b','x',0}
};
static const EFI_GUID *variable_guids[SECURE_BOOT_ENROLL_VARIABLE_COUNT] = {
    &image_security_database_guid, &global_variable_guid,
    &global_variable_guid, &image_security_database_guid
};
static UINT16 read_u16(const UINT8 *data) {
    return (UINT16)data[0] | ((UINT16)data[1] << 8);
}

static UINT32 read_u32(const UINT8 *data) {
    return (UINT32)data[0] | ((UINT32)data[1] << 8) |
           ((UINT32)data[2] << 16) | ((UINT32)data[3] << 24);
}

static UINT64 read_u64(const UINT8 *data) {
    return (UINT64)read_u32(data) | ((UINT64)read_u32(data + 4) << 32);
}

static void write_u16(UINT8 *data, UINT16 value) {
    data[0] = (UINT8)value;
    data[1] = (UINT8)(value >> 8);
}

static BOOLEAN checked_add_units(UINTN left, UINTN right, UINTN *result) {
    if (result == 0 || left > ~(UINTN)0 - right) return 0;
    *result = left + right;
    return 1;
}

static BOOLEAN bytes_equal(const UINT8 *left, const UINT8 *right, UINTN size) {
    for (UINTN i = 0; i < size; i++)
        if (left[i] != right[i]) return 0;
    return 1;
}

static BOOLEAN guid_equal(const UINT8 *bytes, const EFI_GUID *guid) {
    return bytes_equal(bytes, (const UINT8 *)guid, sizeof(*guid));
}

static BOOLEAN valid_der_sequence(const UINT8 *data, UINTN size);

static EFI_STATUS release_pool(EFI_SYSTEM_TABLE *system_table, void **allocation) {
    EFI_STATUS status;
    if (allocation == 0) return EFI_INVALID_PARAMETER;
    if (*allocation == 0) return EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->FreePool == 0)
        return EFI_UNSUPPORTED;
    status = system_table->BootServices->FreePool(*allocation);
    if (status == EFI_SUCCESS) *allocation = 0;
    else if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    return status;
}

static EFI_STATUS allocate_pool(EFI_SYSTEM_TABLE *system_table, UINTN size,
                                void **allocation) {
    EFI_STATUS status;
    void *buffer = 0;
    if (allocation == 0) return EFI_INVALID_PARAMETER;
    *allocation = 0;
    if (size == 0 || system_table == 0 ||
        system_table->BootServices == 0 ||
        system_table->BootServices->AllocatePool == 0)
        return EFI_INVALID_PARAMETER;
    status = system_table->BootServices->AllocatePool(
        EFI_LOADER_DATA, size, &buffer);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (buffer == 0) return EFI_COMPROMISED_DATA;
    *allocation = buffer;
    return EFI_SUCCESS;
}

static EFI_STATUS close_protocol(EFI_SYSTEM_TABLE *system_table,
                                 SecureBootEnrollmentSession *session,
                                 EFI_HANDLE handle, EFI_GUID *guid,
                                 EFI_HANDLE image_handle, BOOLEAN *opened) {
    EFI_STATUS status;
    if (opened == 0) return EFI_INVALID_PARAMETER;
    if (!*opened) return EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0 || handle == 0 ||
        guid == 0 || image_handle == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        status = EFI_UNSUPPORTED;
    else
        status = system_table->BootServices->CloseProtocol(handle, guid,
                                                            image_handle, 0);
    if (status == EFI_SUCCESS) {
        *opened = 0;
        return EFI_SUCCESS;
    }
    if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    if (session != 0) {
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
    }
    efi_mark_launch_resource_uncertain();
    return status;
}

static UINT8 *directory_record_storage(SecureBootEnrollmentSession *session,
                                       EnrollmentDirectoryCursor *cursor,
                                       UINTN *capacity) {
    if (session == 0 || cursor == 0 || capacity == 0) return 0;
    if (session->directory_buffer != 0) {
        *capacity = session->directory_record_capacity;
        return session->directory_buffer;
    }
    *capacity = sizeof(cursor->record);
    return cursor->record;
}

static UINT8 *directory_previous_storage(SecureBootEnrollmentSession *session,
                                         EnrollmentDirectoryCursor *cursor) {
    if (session == 0 || cursor == 0) return 0;
    if (session->directory_buffer != 0)
        return (UINT8 *)session->directory_buffer +
               session->directory_record_capacity;
    return cursor->previous;
}

static UINTN grown_capacity(UINTN current, UINTN required) {
    if (required <= current) return current;
    if (current <= (~(UINTN)0) / 2 && current * 2 >= required)
        return current * 2;
    return required;
}

static EFI_STATUS grow_directory_storage(EFI_SYSTEM_TABLE *system_table,
                                         SecureBootEnrollmentSession *session,
                                         EnrollmentDirectoryCursor *cursor,
                                         UINTN required_record_capacity,
                                         UINTN required_previous_capacity) {
    UINTN old_record_capacity, old_previous_capacity, record_capacity;
    UINTN previous_capacity, previous_bytes, allocation_size;
    UINT8 *old_previous, *new_previous;
    void *new_allocation = 0;
    EFI_STATUS status;
    if (system_table == 0 || session == 0 || cursor == 0)
        return EFI_INVALID_PARAMETER;
    if ((session->directory_buffer == 0) !=
        (session->directory_record_capacity == 0) ||
        (session->directory_buffer == 0) !=
        (session->directory_previous_capacity == 0) ||
        cursor->previous_length >
            (session->directory_buffer != 0
                ? session->directory_previous_capacity
                : ENROLL_DIRECTORY_INLINE_NAME_UNITS))
        return EFI_COMPROMISED_DATA;
    old_record_capacity = session->directory_buffer != 0
        ? session->directory_record_capacity : sizeof(cursor->record);
    old_previous_capacity = session->directory_buffer != 0
        ? session->directory_previous_capacity
        : ENROLL_DIRECTORY_INLINE_NAME_UNITS;
    if (required_record_capacity <= old_record_capacity &&
        required_previous_capacity <= old_previous_capacity)
        return EFI_SUCCESS;
    if (session->ownership_uncertain || session->pending_pool_release != 0)
        return EFI_ACCESS_DENIED;
    record_capacity = grown_capacity(old_record_capacity,
                                     required_record_capacity);
    previous_capacity = grown_capacity(old_previous_capacity,
                                       required_previous_capacity);
    if (previous_capacity > ~(UINTN)0 / sizeof(CHAR16))
        return EFI_BAD_BUFFER_SIZE;
    previous_bytes = previous_capacity * sizeof(CHAR16);
    if (!checked_add_units(record_capacity, previous_bytes, &allocation_size))
        return EFI_BAD_BUFFER_SIZE;
    UINTN minimum_record_capacity;
    if (!checked_add_units(offsetof(EFI_FILE_INFO, FileName), previous_bytes,
                           &minimum_record_capacity) ||
        record_capacity < minimum_record_capacity)
        return EFI_BAD_BUFFER_SIZE;
    status = allocate_pool(system_table, allocation_size, &new_allocation);
    if (status == EFI_OUT_OF_RESOURCES &&
        (record_capacity != required_record_capacity ||
         previous_capacity != required_previous_capacity)) {
        record_capacity = required_record_capacity;
        previous_capacity = required_previous_capacity;
        if (previous_capacity > ~(UINTN)0 / sizeof(CHAR16))
            return EFI_BAD_BUFFER_SIZE;
        previous_bytes = previous_capacity * sizeof(CHAR16);
        if (!checked_add_units(record_capacity, previous_bytes,
                               &allocation_size))
            return EFI_BAD_BUFFER_SIZE;
        if (!checked_add_units(offsetof(EFI_FILE_INFO, FileName),
                               previous_bytes, &minimum_record_capacity) ||
            record_capacity < minimum_record_capacity)
            return EFI_BAD_BUFFER_SIZE;
        status = allocate_pool(system_table, allocation_size, &new_allocation);
    }
    if (status != EFI_SUCCESS) return status;
    old_previous = directory_previous_storage(session, cursor);
    new_previous = (UINT8 *)new_allocation + record_capacity;
    for (UINTN i = 0; i < cursor->previous_length; i++)
        write_u16(new_previous + i * sizeof(CHAR16),
                  read_u16(old_previous + i * sizeof(CHAR16)));
    void *old_allocation = session->directory_buffer;
    session->directory_buffer = new_allocation;
    session->directory_record_capacity = record_capacity;
    session->directory_previous_capacity = previous_capacity;
    if (old_allocation != 0) {
        session->pending_pool_release = old_allocation;
        status = release_pool(system_table, &session->pending_pool_release);
        if (status != EFI_SUCCESS) {
            session->ownership_uncertain = 1;
            session->cleanup_status = status;
            return status;
        }
    }
    return EFI_SUCCESS;
}

static EFI_STATUS release_directory_storage(EFI_SYSTEM_TABLE *system_table,
                                            SecureBootEnrollmentSession *session) {
    EFI_STATUS status;
    if (session == 0) return EFI_INVALID_PARAMETER;
    BOOLEAN metadata_inconsistent =
        (session->directory_buffer == 0) !=
            (session->directory_record_capacity == 0) ||
        (session->directory_buffer == 0) !=
            (session->directory_previous_capacity == 0);
    if (session->directory_buffer == 0 && metadata_inconsistent) {
        session->ownership_uncertain = 1;
        session->cleanup_status = EFI_COMPROMISED_DATA;
        return EFI_COMPROMISED_DATA;
    }
    status = release_pool(system_table, &session->directory_buffer);
    if (status != EFI_SUCCESS) {
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
        return status;
    }
    session->directory_record_capacity = 0;
    session->directory_previous_capacity = 0;
    return metadata_inconsistent ? EFI_COMPROMISED_DATA : EFI_SUCCESS;
}

static EFI_STATUS release_key_sets(EFI_SYSTEM_TABLE *system_table,
                                   SecureBootEnrollmentSession *session) {
    EFI_STATUS status;
    BOOLEAN metadata_inconsistent;
    if (session == 0) return EFI_INVALID_PARAMETER;
    if (session->key_set_storage == 0) {
        if (session->key_set_count != 0 || session->key_set_capacity != 0 ||
            session->key_set_name_units != 0 ||
            session->key_set_name_capacity != 0) {
            session->ownership_uncertain = 1;
            session->cleanup_status = EFI_COMPROMISED_DATA;
            return EFI_COMPROMISED_DATA;
        }
        session->selected_key_set = 0;
        session->selected_name_page_offset = 0;
        session->selected_name_review_complete = 0;
        return EFI_SUCCESS;
    }
    metadata_inconsistent = session->key_set_capacity == 0 ||
        session->key_set_name_capacity == 0 ||
        session->key_set_count > session->key_set_capacity ||
        session->key_set_name_units > session->key_set_name_capacity;
    status = release_pool(system_table, &session->key_set_storage);
    if (status != EFI_SUCCESS) {
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
        return status;
    }
    session->key_set_count = 0;
    session->key_set_capacity = 0;
    session->key_set_name_units = 0;
    session->key_set_name_capacity = 0;
    session->selected_key_set = 0;
    session->selected_name_page_offset = 0;
    session->selected_name_review_complete = 0;
    return metadata_inconsistent ? EFI_COMPROMISED_DATA : EFI_SUCCESS;
}

static EFI_STATUS release_input(EFI_SYSTEM_TABLE *system_table,
                                SecureBootEnrollmentSession *session,
                                SecureBootEnrollInput *input) {
    EFI_STATUS status;
    void *allocation;
    if (session == 0 || input == 0) return EFI_INVALID_PARAMETER;
    if (input->authenticated_data == 0 &&
        (input->authenticated_size != 0 || input->payload_offset != 0 ||
         input->payload_size != 0 || input->sha256[0] != '\0')) {
        session->ownership_uncertain = 1;
        session->cleanup_status = EFI_COMPROMISED_DATA;
        return EFI_COMPROMISED_DATA;
    }
    allocation = input->authenticated_data;
    status = release_pool(system_table, &allocation);
    if (status != EFI_SUCCESS) {
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
        return status;
    }
    input->authenticated_data = allocation;
    input->authenticated_size = 0;
    input->payload_offset = 0;
    input->payload_size = 0;
    input->sha256[0] = '\0';
    return EFI_SUCCESS;
}

static BOOLEAN retain_file_reference(SecureBootEnrollmentSession *session,
                                     EFI_FILE_PROTOCOL *file) {
    if (session == 0 || file == 0) return 0;
    for (UINTN i = 0; i < sizeof(session->pending_file_close) /
                              sizeof(session->pending_file_close[0]); i++)
        if (session->pending_file_close[i] == file) return 1;
    if (session->overflow_pending_file_close == file) return 1;
    for (UINTN i = 0; i < sizeof(session->pending_file_close) /
                              sizeof(session->pending_file_close[0]); i++) {
        if (session->pending_file_close[i] != 0) continue;
        session->pending_file_close[i] = file;
        return 1;
    }
    if (session->overflow_pending_file_close == 0) {
        session->overflow_pending_file_close = file;
        return 1;
    }
    return 0;
}

static void close_file(SecureBootEnrollmentSession *session,
                       EFI_FILE_PROTOCOL **file, EFI_STATUS *status_out) {
    EFI_FILE_PROTOCOL *owned;
    EFI_FILE_CLOSE close_method;
    EFI_STATUS status;
    if (status_out != 0) *status_out = EFI_SUCCESS;
    if (file == 0 || *file == 0) return;
    if (session == 0) {
        if (status_out != 0) *status_out = EFI_INVALID_PARAMETER;
        return;
    }
    owned = *file;
    close_method = owned->Close;
    if (close_method == 0) {
        status = EFI_COMPROMISED_DATA;
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
        if (retain_file_reference(session, owned)) *file = 0;
        else {
            status = EFI_OUT_OF_RESOURCES;
            session->cleanup_status = status;
        }
        if (status_out != 0) *status_out = status;
        return;
    }
    status = close_method(owned);
    *file = 0;
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        session->cleanup_status = status;
    }
    if (status_out != 0) *status_out = status;
}

static EFI_STATUS release_pending_file_handles(
        SecureBootEnrollmentSession *session) {
    EFI_STATUS first_error = EFI_SUCCESS;
    if (session == 0) return EFI_INVALID_PARAMETER;
    for (UINTN i = 0; i <= sizeof(session->pending_file_close) /
                              sizeof(session->pending_file_close[0]); i++) {
        EFI_FILE_PROTOCOL **slot = i < sizeof(session->pending_file_close) /
                                        sizeof(session->pending_file_close[0])
            ? &session->pending_file_close[i] : &session->overflow_pending_file_close;
        EFI_FILE_PROTOCOL *file = *slot;
        EFI_STATUS status;
        BOOLEAN handle_remains_open = 0;
        if (file == 0) continue;
        if (file->Close == 0) {
            status = EFI_COMPROMISED_DATA;
            handle_remains_open = 1;
        } else {
            status = file->Close(file);
            *slot = 0;
            if (status != EFI_SUCCESS && !EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        }
        if (EFI_ERROR(status)) {
            if (handle_remains_open) session->ownership_uncertain = 1;
            session->cleanup_status = status;
            if (!EFI_ERROR(first_error)) first_error = status;
        }
    }
    return first_error;
}

static BOOLEAN has_prepared_resources(
        const SecureBootEnrollmentSession *session) {
    if (session == 0) return 0;
    if (session->pending_pool_release != 0 || session->directory_buffer != 0 ||
        session->directory_record_capacity != 0 ||
        session->directory_previous_capacity != 0)
        return 1;
    if (session->overflow_pending_file_close != 0) return 1;
    for (UINTN i = 0; i < 3; i++) {
        const SecureBootEnrollInput *input = &session->inputs[i];
        if (input->authenticated_data != 0 || input->authenticated_size != 0 ||
            input->payload_offset != 0 || input->payload_size != 0 ||
            input->sha256[0] != '\0')
            return 1;
    }
    for (UINTN i = 0; i < SECURE_BOOT_ENROLL_VARIABLE_COUNT; i++) {
        const SecureBootVariableSnapshot *snapshot = &session->before[i];
        if (snapshot->data != 0 || snapshot->size != 0 ||
            snapshot->attributes != 0)
            return 1;
    }
    if (session->current.data != 0 || session->current.size != 0 ||
        session->current.attributes != 0)
        return 1;
    for (UINTN i = 0; i < sizeof(session->pending_file_close) /
                              sizeof(session->pending_file_close[0]); i++)
        if (session->pending_file_close[i] != 0) return 1;
    return 0;
}

static BOOLEAN has_retained_resources(
        const SecureBootEnrollmentSession *session) {
    return session != 0 &&
        (session->key_set_storage != 0 || session->key_set_count != 0 ||
         session->key_set_capacity != 0 || session->key_set_name_units != 0 ||
         session->key_set_name_capacity != 0 || session->directory_buffer != 0 ||
         session->directory_record_capacity != 0 ||
         session->directory_previous_capacity != 0 ||
         has_prepared_resources(session));
}

static EFI_STATUS parse_signature_database(const UINT8 *data, UINTN size,
                                           BOOLEAN platform_key) {
    UINTN offset = 0, list_count = 0, signature_count = 0;
    if (data == 0 || size == 0 || size > SECURE_BOOT_ENROLL_FILE_MAX_BYTES)
        return EFI_BAD_BUFFER_SIZE;
    while (offset < size) {
        UINT32 list_size, header_size, signature_size;
        UINTN body_size, count;
        if (size - offset < 28) return EFI_COMPROMISED_DATA;
        list_size = read_u32(data + offset + 16);
        header_size = read_u32(data + offset + 20);
        signature_size = read_u32(data + offset + 24);
        if (list_size < 28 || list_size > size - offset || signature_size < 17)
            return EFI_COMPROMISED_DATA;
        if (header_size > list_size - 28) return EFI_COMPROMISED_DATA;
        body_size = (UINTN)list_size - 28 - header_size;
        if (body_size == 0 || body_size % signature_size != 0)
            return EFI_COMPROMISED_DATA;
        count = body_size / signature_size;
        if (count == 0 || signature_count > UINT64_MAX - count)
            return EFI_COMPROMISED_DATA;
        if (guid_equal(data + offset, &cert_x509_guid) && header_size != 0)
            return EFI_COMPROMISED_DATA;
        if (platform_key &&
            (!guid_equal(data + offset, &cert_x509_guid) || header_size != 0))
            return EFI_COMPROMISED_DATA;
        if (platform_key) {
            UINTN signatures_offset = offset + 28 + header_size;
            if (signature_size < 18) return EFI_COMPROMISED_DATA;
            for (UINTN i = 0; i < count; i++) {
                const UINT8 *certificate = data + signatures_offset +
                    i * (UINTN)signature_size + 16;
                if (!valid_der_sequence(certificate, signature_size - 16))
                    return EFI_COMPROMISED_DATA;
            }
        }
        signature_count += count;
        list_count++;
        offset += list_size;
    }
    if (offset != size || list_count == 0 || signature_count == 0)
        return EFI_COMPROMISED_DATA;
    if (platform_key && (list_count != 1 || signature_count != 1))
        return EFI_COMPROMISED_DATA;
    return EFI_SUCCESS;
}

static BOOLEAN leap_year(UINT16 year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

static BOOLEAN valid_auth_time(const UINT8 *data) {
    UINT16 year = read_u16(data);
    UINT8 month = data[2], day = data[3], hour = data[4];
    UINT8 minute = data[5], second = data[6], pad1 = data[7];
    UINT32 nanosecond = read_u32(data + 8);
    INT16 timezone = (INT16)read_u16(data + 12);
    UINT8 daylight = data[14], pad2 = data[15];
    static const UINT8 month_days[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    UINT8 maximum_day;
    if (year < 1900 || year > 9999 || month == 0 || month > 12 ||
        hour > 23 || minute > 59 || second > 59 || pad1 != 0 || pad2 != 0 ||
        nanosecond > 999999999 || (daylight & (UINT8)~UINT8_C(3)) != 0 ||
        !((timezone >= -1440 && timezone <= 1440) || timezone == 2047))
        return 0;
    maximum_day = month_days[month - 1];
    if (month == 2 && leap_year(year)) maximum_day++;
    return day != 0 && day <= maximum_day;
}

static BOOLEAN valid_der_sequence(const UINT8 *data, UINTN size) {
    UINTN header_size = 2, content_size = 0, length_bytes;
    if (data == 0 || size < 2 || data[0] != 0x30) return 0;
    if ((data[1] & 0x80) == 0) {
        content_size = data[1];
    } else {
        length_bytes = data[1] & 0x7F;
        if (length_bytes == 0 || length_bytes > sizeof(UINTN) ||
            length_bytes > size - 2 || data[2] == 0)
            return 0;
        header_size += length_bytes;
        for (UINTN i = 0; i < length_bytes; i++) {
            if (content_size > (UINT64_MAX - data[2 + i]) / 256) return 0;
            content_size = content_size * 256 + data[2 + i];
        }
        if (content_size < 128) return 0;
    }
    return header_size <= size && content_size == size - header_size;
}

EFI_STATUS secure_boot_enrollment_validate_auth2(const UINT8 *data, UINTN size,
                                                  BOOLEAN platform_key,
                                                  UINTN *payload_offset,
                                                  UINTN *payload_size) {
    UINT32 certificate_size;
    UINTN certificate_data_size, payload_start;
    if (data == 0 || payload_offset == 0 || payload_size == 0)
        return EFI_INVALID_PARAMETER;
    *payload_offset = 0;
    *payload_size = 0;
    if (size <= ENROLL_AUTH2_FIXED_SIZE || size > SECURE_BOOT_ENROLL_FILE_MAX_BYTES ||
        !valid_auth_time(data))
        return EFI_COMPROMISED_DATA;
    certificate_size = read_u32(data + 16);
    if (certificate_size < ENROLL_WIN_CERT_HEADER_SIZE ||
        certificate_size > size - 16 || read_u16(data + 20) != UINT16_C(0x0200) ||
        read_u16(data + 22) != UINT16_C(0x0EF1) ||
        !guid_equal(data + 24, &cert_pkcs7_guid))
        return EFI_COMPROMISED_DATA;
    certificate_data_size = certificate_size - ENROLL_WIN_CERT_HEADER_SIZE;
    if (certificate_data_size == 0 ||
        !valid_der_sequence(data + ENROLL_AUTH2_FIXED_SIZE, certificate_data_size))
        return EFI_COMPROMISED_DATA;
    payload_start = 16 + certificate_size;
    if (payload_start >= size) return EFI_COMPROMISED_DATA;
    if (EFI_ERROR(parse_signature_database(data + payload_start,
                                           size - payload_start, platform_key)))
        return EFI_COMPROMISED_DATA;
    *payload_offset = payload_start;
    *payload_size = size - payload_start;
    return EFI_SUCCESS;
}

static void hash_hex(const UINT8 *data, UINTN size, char output[65]) {
    static const char hex[] = "0123456789abcdef";
    UINT8 digest[32];
    VbSha256Context context;
    vb_sha256_init(&context);
    vb_sha256_update(&context, data, size);
    vb_sha256_final(&context, digest);
    for (UINTN i = 0; i < sizeof(digest); i++) {
        output[i * 2] = hex[digest[i] >> 4];
        output[i * 2 + 1] = hex[digest[i] & 0xF];
    }
    output[64] = '\0';
}

static EFI_STATUS snapshot_release(EFI_SYSTEM_TABLE *system_table,
                                   SecureBootVariableSnapshot *snapshot) {
    EFI_STATUS status;
    void *allocation;
    if (snapshot == 0) return EFI_INVALID_PARAMETER;
    if (snapshot->data == 0 &&
        (snapshot->size != 0 || snapshot->attributes != 0))
        return EFI_COMPROMISED_DATA;
    allocation = snapshot->data;
    status = release_pool(system_table, &allocation);
    if (EFI_ERROR(status)) return status;
    snapshot->data = allocation;
    snapshot->size = 0;
    snapshot->attributes = 0;
    snapshot->status = EFI_NOT_FOUND;
    return EFI_SUCCESS;
}

static EFI_STATUS snapshot_read(EFI_SYSTEM_TABLE *system_table,
                                SecureBootEnrollmentSession *session,
                                SecureBootEnrollVariable variable,
                                SecureBootVariableSnapshot *snapshot) {
    EFI_STATUS status;
    void *allocation = 0;
    UINTN size = 0;
    UINT32 attributes = 0;
    if (session == 0 || snapshot == 0 || variable >= SECURE_BOOT_ENROLL_VARIABLE_COUNT ||
        system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->GetVariable == 0)
        return EFI_INVALID_PARAMETER;
    status = snapshot_release(system_table, snapshot);
    if (EFI_ERROR(status)) {
        session->ownership_uncertain = 1;
        session->cleanup_status = status;
        return status;
    }
    status = system_table->RuntimeServices->GetVariable(
        (CHAR16 *)variable_names[variable], (EFI_GUID *)variable_guids[variable],
        &attributes, &size, 0);
    if (status == EFI_NOT_FOUND) {
        snapshot->status = EFI_NOT_FOUND;
        return EFI_SUCCESS;
    }
    if (status != EFI_BUFFER_TOO_SMALL || size == 0 ||
        size > SECURE_BOOT_ENROLL_VARIABLE_MAX_BYTES)
        return status == EFI_SUCCESS || !EFI_ERROR(status)
            ? EFI_COMPROMISED_DATA : status;
    status = allocate_pool(system_table, size, &allocation);
    if (status != EFI_SUCCESS) return status;
    snapshot->data = allocation;
    UINTN observed_size = size;
    status = system_table->RuntimeServices->GetVariable(
        (CHAR16 *)variable_names[variable], (EFI_GUID *)variable_guids[variable],
        &attributes, &observed_size, snapshot->data);
    if (status != EFI_SUCCESS || observed_size != size) {
        EFI_STATUS read_status = status != EFI_SUCCESS
            ? (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR) : EFI_MEDIA_CHANGED;
        EFI_STATUS release_status = snapshot_release(system_table, snapshot);
        if (release_status != EFI_SUCCESS) {
            session->ownership_uncertain = 1;
            session->cleanup_status = release_status;
        }
        return read_status;
    }
    snapshot->status = EFI_SUCCESS;
    snapshot->attributes = attributes;
    snapshot->size = size;
    return EFI_SUCCESS;
}

static BOOLEAN snapshot_equal(const SecureBootVariableSnapshot *left,
                             const SecureBootVariableSnapshot *right) {
    if (left->status != right->status || left->attributes != right->attributes ||
        left->size != right->size)
        return 0;
    if (left->status == EFI_NOT_FOUND) return 1;
    return left->data != 0 && right->data != 0 &&
           bytes_equal(left->data, right->data, left->size);
}

static BOOLEAN snapshot_matches_payload(const SecureBootVariableSnapshot *snapshot,
                                        const SecureBootEnrollInput *input) {
    return snapshot->status == EFI_SUCCESS && snapshot->data != 0 &&
           snapshot->attributes == ENROLL_VARIABLE_ATTRIBUTES &&
           snapshot->size == input->payload_size &&
           bytes_equal(snapshot->data,
                       input->authenticated_data + input->payload_offset,
                       input->payload_size);
}

static char ascii_lower(char value) {
    return value >= 'A' && value <= 'Z' ? (char)(value - 'A' + 'a') : value;
}

static BOOLEAN text_equal_fold(const char *left, const char *right) {
    UINTN i = 0;
    while (left[i] != '\0' && right[i] != '\0') {
        if (ascii_lower(left[i]) != ascii_lower(right[i])) return 0;
        i++;
    }
    return left[i] == right[i];
}

static SecureBootEnrollNameEntry *key_set_entries(
    const SecureBootEnrollmentSession *session) {
    if (session == 0 || session->key_set_storage == 0 ||
        session->key_set_capacity >
            (~(UINTN)0) / sizeof(SecureBootEnrollNameEntry))
        return 0;
    return session->key_set_storage;
}

static UINT8 *key_set_name_bytes(const SecureBootEnrollmentSession *session) {
    SecureBootEnrollNameEntry *entries = key_set_entries(session);
    if (entries == 0) return 0;
    return (UINT8 *)entries +
           session->key_set_capacity * sizeof(SecureBootEnrollNameEntry);
}

const CHAR16 *secure_boot_enrollment_key_set_name(
    const SecureBootEnrollmentSession *session, UINTN index, UINTN *length) {
    SecureBootEnrollNameEntry *entries;
    UINT8 *names;
    UINTN used;
    if (length != 0) *length = 0;
    if (session == 0 || !session->discovery_complete ||
        session->ownership_uncertain || length == 0)
        return 0;
    entries = key_set_entries(session);
    names = key_set_name_bytes(session);
    if (entries == 0 || names == 0 ||
        index >= session->key_set_count ||
        session->key_set_count > session->key_set_capacity ||
        session->key_set_name_units > session->key_set_name_capacity ||
        session->key_set_name_units > (~(UINTN)0) / sizeof(CHAR16))
        return 0;
    used = session->key_set_name_units;
    SecureBootEnrollNameEntry entry = entries[index];
    if (entry.length == 0 || entry.offset > used ||
        entry.length >= used - entry.offset ||
        read_u16(names + (entry.offset + entry.length) * sizeof(CHAR16)) != 0)
        return 0;
    *length = entry.length;
    return (const CHAR16 *)(names + entry.offset * sizeof(CHAR16));
}

EFI_STATUS secure_boot_enrollment_select_key_set(
    SecureBootEnrollmentSession *session, UINTN index) {
    UINTN name_length = 0;
    if (session == 0) return EFI_INVALID_PARAMETER;
    if (!session->discovery_complete || session->ownership_uncertain)
        return EFI_ACCESS_DENIED;
    if (secure_boot_enrollment_key_set_name(session, index, &name_length) == 0)
        return EFI_INVALID_PARAMETER;
    if (session->selected_key_set != index) {
        session->selected_key_set = index;
        session->selected_name_page_offset = 0;
        session->selected_name_review_complete =
            name_length <= SECURE_BOOT_ENROLL_NAME_PAGE_UNITS;
    } else if (session->selected_name_page_offset == 0 &&
               name_length <= SECURE_BOOT_ENROLL_NAME_PAGE_UNITS) {
        session->selected_name_review_complete = 1;
    }
    return EFI_SUCCESS;
}

BOOLEAN secure_boot_enrollment_move_name_page(
    SecureBootEnrollmentSession *session, BOOLEAN next) {
    UINTN name_length = 0;
    if (session == 0 || secure_boot_enrollment_key_set_name(
            session, session->selected_key_set, &name_length) == 0 ||
        session->selected_name_page_offset > name_length)
        return 0;
    if (next) {
        if (name_length - session->selected_name_page_offset <=
            SECURE_BOOT_ENROLL_NAME_PAGE_UNITS)
            return 0;
        session->selected_name_page_offset += SECURE_BOOT_ENROLL_NAME_PAGE_UNITS;
        if (name_length - session->selected_name_page_offset <=
            SECURE_BOOT_ENROLL_NAME_PAGE_UNITS)
            session->selected_name_review_complete = 1;
        return 1;
    }
    if (session->selected_name_page_offset <
        SECURE_BOOT_ENROLL_NAME_PAGE_UNITS)
        return 0;
    session->selected_name_page_offset -= SECURE_BOOT_ENROLL_NAME_PAGE_UNITS;
    return 1;
}

static int compare_key_set_names(const SecureBootEnrollmentSession *session,
                                 UINTN left_index, UINTN right_index) {
    UINTN left_length = 0, right_length = 0;
    const CHAR16 *left = secure_boot_enrollment_key_set_name(
        session, left_index, &left_length);
    const CHAR16 *right = secure_boot_enrollment_key_set_name(
        session, right_index, &right_length);
    if (left == 0 || right == 0) return left == right ? 0 : left == 0 ? 1 : -1;
    UINTN common = left_length < right_length ? left_length : right_length;
    for (UINTN i = 0; i < common; i++) {
        if ((UINT16)left[i] < (UINT16)right[i]) return -1;
        if ((UINT16)left[i] > (UINT16)right[i]) return 1;
    }
    return left_length < right_length ? -1 : left_length > right_length ? 1 : 0;
}

static BOOLEAN valid_ucs2_component(const UINT8 *name_bytes, UINTN name_units) {
    if (name_bytes == 0 || name_units == 0) return 0;
    for (UINTN i = 0; i < name_units; i++) {
        UINT16 value = read_u16(name_bytes + i * sizeof(CHAR16));
        if (value == 0 || value == '\\' ||
            (value >= UINT16_C(0xD800) && value <= UINT16_C(0xDFFF)))
            return 0;
    }
    return 1;
}

static BOOLEAN is_dot_component(const UINT8 *name_bytes, UINTN name_units) {
    return name_bytes != 0 &&
        ((name_units == 1 && read_u16(name_bytes) == '.') ||
         (name_units == 2 && read_u16(name_bytes) == '.' &&
          read_u16(name_bytes + sizeof(CHAR16)) == '.'));
}

static BOOLEAN name_matches_ascii_fold(const UINT8 *name_bytes,
                                       UINTN name_units, const char *ascii) {
    UINTN ascii_length = 0;
    if (name_bytes == 0 || ascii == 0) return 0;
    while (ascii[ascii_length] != '\0') ascii_length++;
    if (name_units != ascii_length) return 0;
    for (UINTN i = 0; i < name_units; i++) {
        UINT16 value = read_u16(name_bytes + i * sizeof(CHAR16));
        if (value > UINT8_MAX || ascii_lower((char)value) != ascii_lower(ascii[i]))
            return 0;
    }
    return 1;
}

static EFI_STATUS append_key_set(EFI_SYSTEM_TABLE *system_table,
                                 SecureBootEnrollmentSession *session,
                                 const UINT8 *name_bytes, UINTN name_length) {
    UINTN required_count, required_name_units, entry_capacity, name_capacity;
    UINTN entry_bytes, name_bytes_capacity, allocation_size;
    UINTN max_units = (~(UINTN)0) / sizeof(CHAR16);
    void *new_storage = 0;
    EFI_STATUS status;
    if (system_table == 0 || session == 0 || name_bytes == 0 || name_length == 0)
        return EFI_INVALID_PARAMETER;
    if (!valid_ucs2_component(name_bytes, name_length))
        return EFI_COMPROMISED_DATA;
    if ((session->key_set_storage == 0) != (session->key_set_capacity == 0) ||
        (session->key_set_name_capacity == 0) !=
            (session->key_set_storage == 0) ||
        session->key_set_count > session->key_set_capacity ||
        session->key_set_name_units > session->key_set_name_capacity ||
        session->ownership_uncertain || session->pending_pool_release != 0)
        return EFI_COMPROMISED_DATA;
    if (!checked_add_units(session->key_set_count, 1, &required_count) ||
        !checked_add_units(session->key_set_name_units, name_length,
                           &required_name_units) ||
        !checked_add_units(required_name_units, 1, &required_name_units) ||
        required_name_units > max_units ||
        required_count > (~(UINTN)0) / sizeof(SecureBootEnrollNameEntry))
        return EFI_BAD_BUFFER_SIZE;
    entry_capacity = session->key_set_capacity;
    if (entry_capacity < required_count) {
        if (entry_capacity == 0) entry_capacity = required_count;
        else if (entry_capacity <= (~(UINTN)0) / 2 &&
                 entry_capacity * 2 >= required_count)
            entry_capacity *= 2;
        else
            entry_capacity = required_count;
    }
    name_capacity = session->key_set_name_capacity;
    if (name_capacity < required_name_units) {
        if (name_capacity == 0) name_capacity = required_name_units;
        else if (name_capacity <= max_units / 2 &&
                 name_capacity * 2 >= required_name_units)
            name_capacity *= 2;
        else
            name_capacity = required_name_units;
    }
    if (entry_capacity == session->key_set_capacity &&
        name_capacity == session->key_set_name_capacity) {
        SecureBootEnrollNameEntry *entries = key_set_entries(session);
        UINT8 *names = key_set_name_bytes(session);
        if (entries == 0 || names == 0) return EFI_COMPROMISED_DATA;
        entries[session->key_set_count] = (SecureBootEnrollNameEntry){
            .offset = session->key_set_name_units,
            .length = name_length
        };
        for (UINTN i = 0; i < name_length; i++)
            write_u16(names + (session->key_set_name_units + i) * sizeof(CHAR16),
                      read_u16(name_bytes + i * sizeof(CHAR16)));
        write_u16(names + required_name_units - 1, 0);
        session->key_set_count = required_count;
        session->key_set_name_units = required_name_units;
        return EFI_SUCCESS;
    }
    if (entry_capacity > (~(UINTN)0) / sizeof(SecureBootEnrollNameEntry) ||
        name_capacity > max_units)
        return EFI_BAD_BUFFER_SIZE;
    entry_bytes = entry_capacity * sizeof(SecureBootEnrollNameEntry);
    name_bytes_capacity = name_capacity * sizeof(CHAR16);
    if (!checked_add_units(entry_bytes, name_bytes_capacity, &allocation_size))
        return EFI_BAD_BUFFER_SIZE;
    status = allocate_pool(system_table, allocation_size, &new_storage);
    if (status == EFI_OUT_OF_RESOURCES &&
        (entry_capacity != required_count || name_capacity != required_name_units)) {
        entry_capacity = required_count;
        name_capacity = required_name_units;
        entry_bytes = entry_capacity * sizeof(SecureBootEnrollNameEntry);
        name_bytes_capacity = name_capacity * sizeof(CHAR16);
        if (!checked_add_units(entry_bytes, name_bytes_capacity, &allocation_size))
            return EFI_BAD_BUFFER_SIZE;
        status = allocate_pool(system_table, allocation_size, &new_storage);
    }
    if (status != EFI_SUCCESS) return status;
    SecureBootEnrollNameEntry *new_entries = new_storage;
    UINT8 *new_names = (UINT8 *)new_storage + entry_bytes;
    SecureBootEnrollNameEntry *old_entries = key_set_entries(session);
    UINT8 *old_names = key_set_name_bytes(session);
    for (UINTN i = 0; i < session->key_set_count; i++)
        new_entries[i] = old_entries[i];
    for (UINTN i = 0; i < session->key_set_name_units; i++)
        write_u16(new_names + i * sizeof(CHAR16),
                  read_u16(old_names + i * sizeof(CHAR16)));
    new_entries[session->key_set_count] = (SecureBootEnrollNameEntry){
        .offset = session->key_set_name_units,
        .length = name_length
    };
    for (UINTN i = 0; i < name_length; i++)
        write_u16(new_names + (session->key_set_name_units + i) * sizeof(CHAR16),
                  read_u16(name_bytes + i * sizeof(CHAR16)));
    write_u16(new_names + (required_name_units - 1) * sizeof(CHAR16), 0);
    void *old_storage = session->key_set_storage;
    session->key_set_storage = new_storage;
    session->key_set_capacity = entry_capacity;
    session->key_set_name_capacity = name_capacity;
    session->key_set_count = required_count;
    session->key_set_name_units = required_name_units;
    if (old_storage != 0) {
        session->pending_pool_release = old_storage;
        status = release_pool(system_table, &session->pending_pool_release);
        if (status != EFI_SUCCESS) {
            session->ownership_uncertain = 1;
            session->cleanup_status = status;
            return status;
        }
    }
    return EFI_SUCCESS;
}

static EFI_STATUS open_manager_origin_root(EFI_HANDLE image_handle,
                                            EFI_SYSTEM_TABLE *system_table,
                                            const BootRegistry *registry,
                                           SecureBootEnrollmentSession *session,
                                            EFI_FILE_PROTOCOL **root,
                                            char *volume_id,
                                            UINTN volume_id_capacity,
                                            BOOLEAN *ambiguous) {
    EFI_STATUS status;
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = 0;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *file_system = 0;
    void *protocol = 0;
    EFI_HANDLE device_handle = 0;
    BOOLEAN loaded_open = 0;
    BOOLEAN file_system_open = 0;
    UINTN matches = 0;
    const BootFilesystem *origin = 0;
    if (root == 0 || volume_id == 0 || volume_id_capacity == 0 ||
        ambiguous == 0 || registry == 0 || system_table == 0 ||
        session == 0 || image_handle == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->OpenProtocol == 0 ||
        system_table->BootServices->CloseProtocol == 0)
        return EFI_UNSUPPORTED;
    *root = 0;
    *ambiguous = 0;
    volume_id[0] = '\0';
    status = system_table->BootServices->OpenProtocol(image_handle,
        &loaded_image_guid, &protocol, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    loaded_open = 1;
    loaded_image = protocol;
    status = loaded_image == 0 || loaded_image->DeviceHandle == 0
        ? EFI_COMPROMISED_DATA : EFI_SUCCESS;
    if (status == EFI_SUCCESS) device_handle = loaded_image->DeviceHandle;
    EFI_STATUS close_status = close_protocol(system_table, session,
        image_handle, &loaded_image_guid, image_handle, &loaded_open);
    loaded_image = 0;
    protocol = 0;
    if (close_status != EFI_SUCCESS) return close_status;
    if (status != EFI_SUCCESS) return status;
    for (UINTN i = 0; i < registry->boot_filesystem_count; i++) {
        const BootFilesystem *candidate = &registry->boot_filesystems[i];
        if (candidate->handle != device_handle) continue;
        matches++;
        origin = candidate;
    }
    if (matches != 1 || origin == 0 || origin->identity_ambiguous ||
        (origin->role != BOOT_VOLUME_ESP && origin->role != BOOT_VOLUME_XBOOTLDR) ||
        origin->volume_id[0] == '\0') {
        *ambiguous = 1;
        return matches == 0 ? EFI_NOT_FOUND : EFI_COMPROMISED_DATA;
    }
    UINTN i = 0;
    while (origin->volume_id[i] != '\0' && i + 1 < volume_id_capacity) {
        volume_id[i] = origin->volume_id[i];
        i++;
    }
    if (origin->volume_id[i] != '\0') {
        volume_id[0] = '\0';
        return EFI_BAD_BUFFER_SIZE;
    }
    volume_id[i] = '\0';
    protocol = 0;
    status = system_table->BootServices->OpenProtocol(device_handle,
        &simple_file_system_guid, &protocol, image_handle, 0,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL);
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    file_system_open = 1;
    file_system = protocol;
    if (file_system == 0) status = EFI_COMPROMISED_DATA;
    else if (file_system->OpenVolume == 0) status = EFI_UNSUPPORTED;
    else status = file_system->OpenVolume(file_system, root);
    if (status == EFI_SUCCESS && *root == 0) status = EFI_COMPROMISED_DATA;
    close_status = close_protocol(system_table, session, device_handle,
        &simple_file_system_guid, image_handle, &file_system_open);
    file_system = 0;
    protocol = 0;
    if (close_status != EFI_SUCCESS) {
        EFI_STATUS root_close_status = EFI_SUCCESS;
        close_file(session, root, &root_close_status);
        return EFI_ERROR(root_close_status) ? root_close_status : close_status;
    }
    if (status != EFI_SUCCESS) {
        EFI_STATUS root_close_status = EFI_SUCCESS;
        close_file(session, root, &root_close_status);
        if (EFI_ERROR(root_close_status)) return root_close_status;
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS directory_next(EFI_SYSTEM_TABLE *system_table,
                                 SecureBootEnrollmentSession *session,
                                 EFI_FILE_PROTOCOL *directory,
                                 EnrollmentDirectoryCursor *cursor,
                                 UINT64 *attributes, BOOLEAN *end,
                                 const UINT8 **name_bytes, UINTN *name_length) {
    EFI_STATUS status;
    UINTN capacity, bytes;
    UINT8 *buffer;
    const UINTN name_offset = offsetof(EFI_FILE_INFO, FileName);
    if (system_table == 0 || session == 0 || directory == 0 || cursor == 0 ||
        directory->Read == 0 || attributes == 0 || end == 0 ||
        name_bytes == 0 || name_length == 0)
        return EFI_INVALID_PARAMETER;
    *attributes = 0;
    *end = 0;
    *name_bytes = 0;
    *name_length = 0;
    buffer = directory_record_storage(session, cursor, &capacity);
    if (buffer == 0 || capacity < name_offset + sizeof(CHAR16))
        return EFI_COMPROMISED_DATA;
    bytes = capacity;
    status = directory->Read(directory, &bytes, buffer);
    if (status == EFI_BUFFER_TOO_SMALL) {
        UINTN required = bytes;
        if (required <= capacity ||
            required < name_offset + sizeof(CHAR16) ||
            ((required - name_offset) % sizeof(CHAR16)) != 0)
            return EFI_COMPROMISED_DATA;
        UINTN previous_capacity = (required - name_offset) / sizeof(CHAR16);
        status = grow_directory_storage(system_table, session, cursor, required,
                                        previous_capacity);
        if (status != EFI_SUCCESS) return status;
        buffer = directory_record_storage(session, cursor, &capacity);
        if (buffer == 0 || capacity < required) return EFI_COMPROMISED_DATA;
        bytes = capacity;
        status = directory->Read(directory, &bytes, buffer);
        if (status == EFI_BUFFER_TOO_SMALL) return EFI_COMPROMISED_DATA;
    }
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (bytes > capacity) return EFI_COMPROMISED_DATA;
    if (bytes == 0) {
        *end = 1;
        return EFI_SUCCESS;
    }
    if (bytes < name_offset + sizeof(CHAR16)) return EFI_COMPROMISED_DATA;
    UINT64 record_size = read_u64(buffer + offsetof(EFI_FILE_INFO, Size));
    if (record_size != bytes || record_size < name_offset + sizeof(CHAR16) ||
        ((record_size - name_offset) % sizeof(CHAR16)) != 0)
        return EFI_COMPROMISED_DATA;
    UINTN name_units_with_nul =
        (UINTN)(record_size - name_offset) / sizeof(CHAR16);
    if (read_u16(buffer + name_offset +
                 (name_units_with_nul - 1) * sizeof(CHAR16)) != 0)
        return EFI_COMPROMISED_DATA;
    UINTN length = name_units_with_nul - 1;
    const UINT8 *current_name = buffer + name_offset;
    if (!valid_ucs2_component(current_name, length))
        return EFI_COMPROMISED_DATA;
    if (cursor->previous_valid) {
        UINT8 *previous = directory_previous_storage(session, cursor);
        if (previous == 0 || cursor->previous_length >
                (session->directory_buffer != 0
                    ? session->directory_previous_capacity
                    : ENROLL_DIRECTORY_INLINE_NAME_UNITS))
            return EFI_COMPROMISED_DATA;
        if (cursor->previous_length == length) {
            BOOLEAN repeated = 1;
            for (UINTN i = 0; i < length; i++)
                if (read_u16(previous + i * sizeof(CHAR16)) !=
                    read_u16(current_name + i * sizeof(CHAR16))) {
                    repeated = 0;
                    break;
                }
            if (repeated) return EFI_COMPROMISED_DATA;
        }
    }
    UINTN previous_capacity = session->directory_buffer != 0
        ? session->directory_previous_capacity
        : ENROLL_DIRECTORY_INLINE_NAME_UNITS;
    if (length > previous_capacity) return EFI_COMPROMISED_DATA;
    UINT8 *previous = directory_previous_storage(session, cursor);
    if (previous == 0) return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < length; i++)
        write_u16(previous + i * sizeof(CHAR16),
                  read_u16(current_name + i * sizeof(CHAR16)));
    cursor->previous_length = length;
    cursor->previous_valid = 1;
    *name_bytes = current_name;
    *name_length = length;
    *attributes = read_u64(buffer + offsetof(EFI_FILE_INFO, Attribute));
    return EFI_SUCCESS;
}

static void swap_key_sets(SecureBootEnrollNameEntry *entries,
                          UINTN left, UINTN right) {
    SecureBootEnrollNameEntry value = entries[left];
    entries[left] = entries[right];
    entries[right] = value;
}

static void sift_key_sets(SecureBootEnrollmentSession *session,
                          SecureBootEnrollNameEntry *entries,
                          UINTN root, UINTN count) {
    while (root < count / 2) {
        UINTN child = root * 2 + 1;
        if (child + 1 < count &&
            compare_key_set_names(session, child, child + 1) < 0)
            child++;
        if (compare_key_set_names(session, root, child) >= 0) return;
        swap_key_sets(entries, root, child);
        root = child;
    }
}

static EFI_STATUS sort_key_sets(SecureBootEnrollmentSession *session) {
    if (session == 0) return EFI_INVALID_PARAMETER;
    if ((session->key_set_storage == 0) !=
            (session->key_set_capacity == 0) ||
        (session->key_set_storage == 0) !=
            (session->key_set_name_capacity == 0) ||
        session->key_set_count > session->key_set_capacity ||
        session->key_set_name_units > session->key_set_name_capacity)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < session->key_set_count; i++) {
        UINTN name_length = 0;
        if (secure_boot_enrollment_key_set_name(session, i, &name_length) == 0 ||
            name_length == 0)
            return EFI_COMPROMISED_DATA;
    }
    if (session->key_set_count < 2) return EFI_SUCCESS;
    SecureBootEnrollNameEntry *entries = key_set_entries(session);
    if (entries == 0) return EFI_COMPROMISED_DATA;
    for (UINTN start = session->key_set_count / 2; start > 0;) {
        start--;
        sift_key_sets(session, entries, start, session->key_set_count);
    }
    for (UINTN end = session->key_set_count; end > 1;) {
        end--;
        swap_key_sets(entries, 0, end);
        sift_key_sets(session, entries, 0, end);
    }
    for (UINTN i = 1; i < session->key_set_count; i++)
        if (compare_key_set_names(session, i - 1, i) == 0)
            return EFI_COMPROMISED_DATA;
    return EFI_SUCCESS;
}

static void set_status_text(SecureBootEnrollmentSession *session,
                            const char *message) {
    UINTN i = 0;
    while (message[i] != '\0' && i + 1 < sizeof(session->status_text)) {
        session->status_text[i] = message[i];
        i++;
    }
    session->status_text[i] = '\0';
}

static void set_eligibility_text(SecureBootEnrollmentSession *session,
                                 const char *message) {
    UINTN i = 0;
    while (message[i] != '\0' && i + 1 < sizeof(session->eligibility_text)) {
        session->eligibility_text[i] = message[i];
        i++;
    }
    session->eligibility_text[i] = '\0';
}

EFI_STATUS secure_boot_enrollment_release(EFI_SYSTEM_TABLE *system_table,
                                          SecureBootEnrollmentSession *session,
                                          BOOLEAN preserve_result) {
    SecureBootEnrollResult result = {0};
    EFI_STATUS status, first_error = EFI_SUCCESS;
    if (session == 0) return EFI_INVALID_PARAMETER;
    if (preserve_result) result = session->result;
    for (UINTN i = 0; i < 3; i++) {
        status = release_input(system_table, session, &session->inputs[i]);
        if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    }
    for (UINTN i = 0; i < SECURE_BOOT_ENROLL_VARIABLE_COUNT; i++) {
        status = snapshot_release(system_table, &session->before[i]);
        if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    }
    status = snapshot_release(system_table, &session->current);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_key_sets(system_table, session);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_directory_storage(system_table, session);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_pool(system_table, &session->pending_pool_release);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_pending_file_handles(session);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    if (EFI_ERROR(first_error)) {
        session->ownership_uncertain = has_retained_resources(session);
        session->cleanup_status = first_error;
        session->prepared = 0;
        session->eligible = 0;
        session->discovery_complete = 0;
        session->selected_name_page_offset = 0;
        session->selected_name_review_complete = 0;
        if (session->ownership_uncertain) {
            session->result = preserve_result ? result : (SecureBootEnrollResult){0};
            set_status_text(session, "Cleanup failed; retained resources require another release attempt");
        } else {
            *session = (SecureBootEnrollmentSession){0};
            if (preserve_result) session->result = result;
            session->cleanup_status = first_error;
            set_status_text(session, "A firmware close operation reported failure after consuming its handle");
        }
        return first_error;
    }
    *session = (SecureBootEnrollmentSession){0};
    if (preserve_result) session->result = result;
    return EFI_SUCCESS;
}

EFI_STATUS secure_boot_enrollment_discover(EFI_HANDLE image_handle,
                                           EFI_SYSTEM_TABLE *system_table,
                                           const BootRegistry *registry,
                                           SecureBootEnrollmentSession *session) {
    EFI_STATUS status, root_close_status = EFI_SUCCESS, directory_close_status = EFI_SUCCESS;
    EFI_FILE_PROTOCOL *root = 0, *directory = 0;
    char volume_id[BOOT_VOLUME_ID_SIZE];
    BOOLEAN ambiguous = 0;
    EnrollmentDirectoryCursor cursor = {0};
    if (session == 0) return EFI_INVALID_PARAMETER;
    status = secure_boot_enrollment_release(system_table, session, 0);
    if (EFI_ERROR(status)) return status;
    status = open_manager_origin_root(image_handle, system_table, registry, session,
        &root, volume_id, sizeof(volume_id), &ambiguous);
    session->source_ambiguous = ambiguous;
    if (EFI_ERROR(status)) {
        set_status_text(session, ambiguous
            ? "Manager-origin filesystem ownership is ambiguous; enrollment is unavailable"
            : "Manager-origin EFI filesystem is unavailable; no other volume will be searched");
        return status;
    }
    for (UINTN i = 0; volume_id[i] != '\0'; i++)
        session->source_volume_id[i] = volume_id[i];
    if (root->Open == 0)
        status = EFI_UNSUPPORTED;
    else
        status = root->Open(root, &directory, (CHAR16 *)keys_directory_path,
                            EFI_FILE_MODE_READ, 0);
    if (status == EFI_NOT_FOUND) {
        EFI_STATUS directory_cleanup_status = EFI_SUCCESS;
        close_file(session, &directory, &directory_cleanup_status);
        close_file(session, &root, &root_close_status);
        if (EFI_ERROR(directory_cleanup_status) || EFI_ERROR(root_close_status)) {
            set_status_text(session, "Partial key-directory filesystem cleanup reported failure");
            return EFI_ERROR(directory_cleanup_status)
                ? directory_cleanup_status : root_close_status;
        }
        session->discovery_complete = 1;
        set_status_text(session, "No key-set directories found on the manager-origin filesystem");
        return EFI_SUCCESS;
    }
    if (status != EFI_SUCCESS || directory == 0) {
        EFI_STATUS directory_cleanup_status = EFI_SUCCESS;
        close_file(session, &directory, &directory_cleanup_status);
        close_file(session, &root, &root_close_status);
        set_status_text(session, "Cannot open /loader/keys on the manager-origin filesystem");
        if (EFI_ERROR(directory_cleanup_status)) return directory_cleanup_status;
        if (EFI_ERROR(root_close_status)) return root_close_status;
        if (status != EFI_SUCCESS)
            return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
        return EFI_COMPROMISED_DATA;
    }
    for (;;) {
        UINT64 attributes = 0;
        BOOLEAN end = 0;
        const UINT8 *name_bytes = 0;
        UINTN name_units = 0;
        status = directory_next(system_table, session, directory, &cursor,
                                &attributes, &end, &name_bytes, &name_units);
        if (EFI_ERROR(status)) break;
        if (end) {
            session->discovery_complete = 1;
            status = EFI_SUCCESS;
            break;
        }
        if (is_dot_component(name_bytes, name_units) ||
            (attributes & EFI_FILE_DIRECTORY) == 0)
            continue;
        status = append_key_set(system_table, session, name_bytes, name_units);
        if (status != EFI_SUCCESS) break;
    }
    close_file(session, &directory, &directory_close_status);
    close_file(session, &root, &root_close_status);
    if (EFI_ERROR(directory_close_status)) status = directory_close_status;
    else if (EFI_ERROR(root_close_status)) status = root_close_status;
    EFI_STATUS directory_storage_status = release_directory_storage(
        system_table, session);
    if (directory_storage_status != EFI_SUCCESS) status = directory_storage_status;
    if (!EFI_ERROR(status)) status = sort_key_sets(session);
    if (EFI_ERROR(status)) {
        EFI_STATUS discovery_status = status;
        EFI_STATUS key_set_release_status = release_key_sets(system_table, session);
        if (key_set_release_status != EFI_SUCCESS) {
            session->ownership_uncertain = 1;
            session->cleanup_status = key_set_release_status;
        }
        session->discovery_complete = 0;
        set_status_text(session, session->ownership_uncertain
            ? "Key-set discovery failed; retained resource ownership is uncertain"
            : "Prepared key-set discovery was incomplete or ambiguous; enrollment is unavailable");
        return discovery_status;
    }
    if (session->key_set_count == 0)
        set_status_text(session, "No key-set directories found on the manager-origin filesystem");
    else
        set_status_text(session, "Directories discovered; contents uninspected; no firmware variables were written");
    return EFI_SUCCESS;
}

static EFI_STATUS clear_prepared(EFI_SYSTEM_TABLE *system_table,
                                 SecureBootEnrollmentSession *session) {
    EFI_STATUS status, first_error = EFI_SUCCESS;
    for (UINTN i = 0; i < 3; i++) {
        status = release_input(system_table, session, &session->inputs[i]);
        if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    }
    for (UINTN i = 0; i < SECURE_BOOT_ENROLL_VARIABLE_COUNT; i++) {
        status = snapshot_release(system_table, &session->before[i]);
        if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    }
    status = snapshot_release(system_table, &session->current);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_pool(system_table, &session->pending_pool_release);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_directory_storage(system_table, session);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    status = release_pending_file_handles(session);
    if (EFI_ERROR(status) && !EFI_ERROR(first_error)) first_error = status;
    session->prepared = 0;
    session->eligible = 0;
    session->blocked_by_dbx_file = 0;
    session->eligibility_text[0] = '\0';
    session->ownership_uncertain = has_prepared_resources(session);
    session->cleanup_status = first_error;
    if (EFI_ERROR(first_error))
        set_status_text(session, session->ownership_uncertain
            ? "Cleanup failed; retained resources require another release attempt"
            : "A firmware close operation reported failure after consuming its handle");
    return first_error;
}

static EFI_STATUS open_key_item(EFI_SYSTEM_TABLE *system_table,
                                SecureBootEnrollmentSession *session,
                                EFI_FILE_PROTOCOL *root,
                                const UINT8 *set_name_bytes,
                                UINTN set_name_units,
                                const UINT8 *file_name_bytes,
                                UINTN file_name_units,
                                EFI_FILE_PROTOCOL **item) {
    static const char prefix[] = "\\loader\\keys\\";
    EFI_STATUS status, path_release_status;
    UINTN prefix_units = sizeof(prefix) - 1;
    UINTN path_units, path_bytes, cursor = 0;
    void *path_allocation = 0;
    if (item == 0) return EFI_INVALID_PARAMETER;
    *item = 0;
    if (system_table == 0 || session == 0 || root == 0 || set_name_bytes == 0 ||
        (file_name_units != 0 &&
         file_name_bytes == 0))
        return EFI_INVALID_PARAMETER;
    if (root->Open == 0) return EFI_UNSUPPORTED;
    if (!valid_ucs2_component(set_name_bytes, set_name_units) ||
        (file_name_units != 0 &&
         !valid_ucs2_component(file_name_bytes, file_name_units)))
        return EFI_COMPROMISED_DATA;
    if (session->ownership_uncertain || session->pending_pool_release != 0)
        return EFI_ACCESS_DENIED;
    if (!checked_add_units(prefix_units, set_name_units, &path_units) ||
        (file_name_units != 0 &&
         (!checked_add_units(path_units, 1, &path_units) ||
          !checked_add_units(path_units, file_name_units, &path_units))) ||
        !checked_add_units(path_units, 1, &path_units) ||
        path_units > (~(UINTN)0) / sizeof(CHAR16))
        return EFI_BAD_BUFFER_SIZE;
    path_bytes = path_units * sizeof(CHAR16);
    status = allocate_pool(system_table, path_bytes, &path_allocation);
    if (status != EFI_SUCCESS) return status;
    session->pending_pool_release = path_allocation;
    CHAR16 *path = path_allocation;
    for (UINTN i = 0; i < prefix_units; i++)
        path[cursor++] = (CHAR16)(UINT8)prefix[i];
    for (UINTN i = 0; i < set_name_units; i++)
        path[cursor++] = (CHAR16)read_u16(set_name_bytes + i * sizeof(CHAR16));
    if (file_name_units != 0) {
        path[cursor++] = '\\';
        for (UINTN i = 0; i < file_name_units; i++)
            path[cursor++] = (CHAR16)read_u16(file_name_bytes + i * sizeof(CHAR16));
    }
    path[cursor] = 0;
    status = root->Open(root, item, path, EFI_FILE_MODE_READ, 0);
    if (status != EFI_SUCCESS && !EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
    path_release_status = release_pool(system_table, &session->pending_pool_release);
    if (path_release_status != EFI_SUCCESS) {
        EFI_STATUS close_status = EFI_SUCCESS;
        session->ownership_uncertain = 1;
        session->cleanup_status = path_release_status;
        close_file(session, item, &close_status);
        session->cleanup_status = path_release_status;
        return path_release_status;
    }
    if (status != EFI_SUCCESS || *item == 0) {
        EFI_STATUS close_status = EFI_SUCCESS;
        close_file(session, item, &close_status);
        if (EFI_ERROR(close_status)) return close_status;
        if (status != EFI_SUCCESS) return status;
        return EFI_COMPROMISED_DATA;
    }
    return EFI_SUCCESS;
}

static EFI_STATUS inspect_keyset(EFI_SYSTEM_TABLE *system_table,
                                 SecureBootEnrollmentSession *session,
                                 EFI_FILE_PROTOCOL *root,
                                 const UINT8 *set_name_bytes,
                                 UINTN set_name_units,
                                 BOOLEAN present[4],
                                 CHAR16 file_names[4][9],
                                 UINTN file_name_units[4],
                                 BOOLEAN *unsupported_contents) {
    EFI_STATUS status, directory_close_status = EFI_SUCCESS;
    EFI_FILE_PROTOCOL *directory = 0;
    EnrollmentDirectoryCursor cursor = {0};
    static const char *const known_names[4] = {
        "db.auth", "KEK.auth", "PK.auth", "dbx.auth"
    };
    BOOLEAN duplicate[4] = {0};
    if (present == 0 || file_names == 0 || file_name_units == 0 ||
        unsupported_contents == 0)
        return EFI_INVALID_PARAMETER;
    *unsupported_contents = 0;
    for (UINTN i = 0; i < 4; i++) {
        present[i] = 0;
        file_name_units[i] = 0;
        for (UINTN j = 0; j < 9; j++) file_names[i][j] = 0;
    }
    status = open_key_item(system_table, session, root, set_name_bytes,
                           set_name_units, 0, 0, &directory);
    if (EFI_ERROR(status) || directory == 0)
        return EFI_ERROR(status) ? status : EFI_NOT_FOUND;
    for (;;) {
        UINT64 attributes = 0;
        BOOLEAN end = 0;
        const UINT8 *name_bytes = 0;
        UINTN name_units = 0;
        status = directory_next(system_table, session, directory, &cursor,
                                &attributes, &end, &name_bytes, &name_units);
        if (EFI_ERROR(status)) break;
        if (end) {
            status = EFI_SUCCESS;
            break;
        }
        if (is_dot_component(name_bytes, name_units)) continue;
        if ((attributes & EFI_FILE_DIRECTORY) != 0) {
            *unsupported_contents = 1;
            continue;
        }
        BOOLEAN recognized = 0;
        for (UINTN i = 0; i < 4; i++) {
            if (!name_matches_ascii_fold(name_bytes, name_units, known_names[i]))
                continue;
            recognized = 1;
            if (present[i]) {
                duplicate[i] = 1;
                break;
            }
            if (name_units >= 9) {
                status = EFI_COMPROMISED_DATA;
                break;
            }
            present[i] = 1;
            file_name_units[i] = name_units;
            for (UINTN j = 0; j < name_units; j++)
                file_names[i][j] = (CHAR16)read_u16(
                    name_bytes + j * sizeof(CHAR16));
            file_names[i][name_units] = 0;
            break;
        }
        if (EFI_ERROR(status)) break;
        if (!recognized) *unsupported_contents = 1;
    }
    close_file(session, &directory, &directory_close_status);
    if (EFI_ERROR(directory_close_status)) status = directory_close_status;
    EFI_STATUS storage_status = release_directory_storage(system_table, session);
    if (storage_status != EFI_SUCCESS) status = storage_status;
    if (EFI_ERROR(status)) return status;
    for (UINTN i = 0; i < 4; i++)
        if (duplicate[i]) return EFI_COMPROMISED_DATA;
    return *unsupported_contents ? EFI_UNSUPPORTED : EFI_SUCCESS;
}

static EFI_STATUS get_file_size(EFI_FILE_PROTOCOL *file, UINT64 *size_out) {
    EFI_STATUS status;
    EFI_GUID info_guid = EFI_FILE_INFO_GUID;
    UINTN info_size = 0, capacity;
    UINT8 storage[ENROLL_KNOWN_FILE_INFO_SIZE];
    if (file == 0 || file->GetInfo == 0 || size_out == 0)
        return EFI_INVALID_PARAMETER;
    *size_out = 0;
    status = file->GetInfo(file, &info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL)
        return EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
    if (info_size < offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16))
        return EFI_COMPROMISED_DATA;
    if (info_size > sizeof(storage))
        return EFI_BAD_BUFFER_SIZE;
    capacity = info_size;
    status = file->GetInfo(file, &info_guid, &info_size, storage);
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (info_size < offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16) ||
        info_size > capacity)
        return EFI_COMPROMISED_DATA;
    UINT64 record_size = read_u64(storage + offsetof(EFI_FILE_INFO, Size));
    if (record_size < offsetof(EFI_FILE_INFO, FileName) + sizeof(CHAR16) ||
        record_size != info_size ||
        ((record_size - offsetof(EFI_FILE_INFO, FileName)) % sizeof(CHAR16)) != 0 ||
        (read_u64(storage + offsetof(EFI_FILE_INFO, Attribute)) & EFI_FILE_DIRECTORY) != 0)
        return EFI_COMPROMISED_DATA;
    UINTN name_units = (UINTN)(record_size - offsetof(EFI_FILE_INFO, FileName)) /
                       sizeof(CHAR16);
    if (read_u16(storage + offsetof(EFI_FILE_INFO, FileName) +
                 (name_units - 1) * sizeof(CHAR16)) != 0)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i + 1 < name_units; i++)
        if (read_u16(storage + offsetof(EFI_FILE_INFO, FileName) +
                     i * sizeof(CHAR16)) == 0)
            return EFI_COMPROMISED_DATA;
    *size_out = read_u64(storage + offsetof(EFI_FILE_INFO, FileSize));
    return EFI_SUCCESS;
}

static EFI_STATUS read_authenticated_file(EFI_SYSTEM_TABLE *system_table,
                                          SecureBootEnrollmentSession *session,
                                          EFI_FILE_PROTOCOL *root,
                                          const UINT8 *set_name_bytes,
                                          UINTN set_name_units,
                                          const CHAR16 *file_name,
                                          UINTN file_name_units,
                                          BOOLEAN platform_key,
                                          SecureBootEnrollInput *input) {
    EFI_STATUS status, close_status = EFI_SUCCESS;
    EFI_FILE_PROTOCOL *file = 0;
    void *allocation = 0;
    UINT64 file_size = 0, second_file_size = 0;
    UINT8 extra_byte = 0;
    UINTN payload_offset = 0, payload_size = 0;
    if (session == 0 || input == 0 || root == 0 || file_name == 0 ||
        file_name_units == 0)
        return EFI_INVALID_PARAMETER;
    status = open_key_item(system_table, session, root, set_name_bytes,
                           set_name_units, (const UINT8 *)file_name,
                           file_name_units, &file);
    if (EFI_ERROR(status)) return status;
    if (file->Read == 0 || file->GetInfo == 0) {
        status = EFI_UNSUPPORTED;
        goto finish;
    }
    status = get_file_size(file, &file_size);
    if (EFI_ERROR(status)) goto finish;
    if (file_size == 0 || file_size > SECURE_BOOT_ENROLL_FILE_MAX_BYTES) {
        status = EFI_BAD_BUFFER_SIZE;
        goto finish;
    }
    status = allocate_pool(system_table, (UINTN)file_size, &allocation);
    if (status != EFI_SUCCESS) goto finish;
    input->authenticated_data = allocation;
    input->authenticated_size = (UINTN)file_size;
    UINTN offset = 0;
    while (offset < input->authenticated_size) {
        UINTN remaining = input->authenticated_size - offset;
        UINTN bytes = remaining;
        status = file->Read(file, &bytes, input->authenticated_data + offset);
        if (status != EFI_SUCCESS) {
            if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
            goto finish;
        }
        if (bytes == 0 || bytes > remaining) {
            status = EFI_MEDIA_CHANGED;
            goto finish;
        }
        offset += bytes;
    }
    UINTN extra_size = sizeof(extra_byte);
    status = file->Read(file, &extra_size, &extra_byte);
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        goto finish;
    }
    if (extra_size != 0) {
        status = EFI_MEDIA_CHANGED;
        goto finish;
    }
    status = get_file_size(file, &second_file_size);
    if (EFI_ERROR(status)) goto finish;
    if (second_file_size != file_size) {
        status = EFI_MEDIA_CHANGED;
        goto finish;
    }
    status = secure_boot_enrollment_validate_auth2(input->authenticated_data,
        input->authenticated_size, platform_key, &payload_offset, &payload_size);
    if (EFI_ERROR(status)) goto finish;
    input->payload_offset = payload_offset;
    input->payload_size = payload_size;
    hash_hex(input->authenticated_data, input->authenticated_size, input->sha256);
finish:
    close_file(session, &file, &close_status);
    if (EFI_ERROR(close_status)) {
        session->cleanup_status = close_status;
        if (!EFI_ERROR(status)) status = close_status;
    }
    if (EFI_ERROR(status)) {
        EFI_STATUS release_status = release_input(system_table, session, input);
        if (EFI_ERROR(release_status)) status = release_status;
    }
    return status;
}

static BOOLEAN optional_mode_observation_ok(EFI_STATUS status,
                                           BOOLEAN valid, UINT8 value) {
    if (status == EFI_NOT_FOUND) return !valid;
    return status == EFI_SUCCESS && valid && value == 0;
}

static BOOLEAN eligible_setup_observations(const FirmwareSecureBootState *state) {
    if (state == 0 || state->inconsistent ||
        state->secure_boot_status != EFI_SUCCESS || !state->secure_boot_valid ||
        state->secure_boot != 0 || state->setup_mode_status != EFI_SUCCESS ||
        !state->setup_mode_valid || state->setup_mode != 1)
        return 0;
    return optional_mode_observation_ok(state->audit_mode_status,
                                        state->audit_mode_valid, state->audit_mode) &&
           optional_mode_observation_ok(state->deployed_mode_status,
                                        state->deployed_mode_valid, state->deployed_mode);
}

EFI_STATUS secure_boot_enrollment_prepare(EFI_HANDLE image_handle,
                                          EFI_SYSTEM_TABLE *system_table,
                                          const BootRegistry *registry,
                                          SecureBootEnrollmentSession *session,
                                          UINTN selected_key_set) {
    EFI_STATUS status, root_close_status = EFI_SUCCESS;
    EFI_FILE_PROTOCOL *root = 0;
    BOOLEAN ambiguous = 0, file_present[4] = {0};
    BOOLEAN unsupported_contents = 0;
    CHAR16 file_names[4][9] = {{0}};
    UINTN file_name_units[4] = {0};
    char volume_id[BOOT_VOLUME_ID_SIZE];
    FirmwareSecureBootState state = {0};
    UINTN selected_name_units = 0;
    const CHAR16 *selected_name = 0;
    if (session == 0) return EFI_INVALID_PARAMETER;
    if (session->ownership_uncertain || !session->discovery_complete) {
        set_status_text(session, session->ownership_uncertain
            ? "Enrollment resource ownership is uncertain; discovery and preparation are blocked"
            : "Enrollment discovery is incomplete; preparation is blocked");
        return EFI_ACCESS_DENIED;
    }
    selected_name = secure_boot_enrollment_key_set_name(
        session, selected_key_set, &selected_name_units);
    if (session->key_set_storage == 0 ||
        session->key_set_count > session->key_set_capacity ||
        selected_key_set >= session->key_set_count || selected_name == 0 ||
        selected_name_units == 0 ||
        session->selected_name_page_offset > selected_name_units)
        return EFI_INVALID_PARAMETER;
    if (!session->selected_name_review_complete ||
        session->selected_key_set != selected_key_set) {
        set_status_text(session,
            "Review every exact filename code-unit page before preparing this key set");
        return EFI_NOT_READY;
    }
    status = clear_prepared(system_table, session);
    if (EFI_ERROR(status)) return status;
    session->selected_key_set = selected_key_set;
    status = open_manager_origin_root(image_handle, system_table, registry, session,
        &root, volume_id, sizeof(volume_id), &ambiguous);
    if (EFI_ERROR(status)) {
        session->source_ambiguous = ambiguous;
        set_status_text(session, ambiguous
            ? "Manager-origin ownership changed or is ambiguous; no keys were read"
            : "Manager-origin filesystem is unavailable; no other volume will be searched");
        return status;
    }
    if (!text_equal_fold(volume_id, session->source_volume_id)) {
        close_file(session, &root, &root_close_status);
        if (EFI_ERROR(root_close_status)) {
            set_status_text(session, "Manager-origin identity changed and filesystem cleanup reported failure");
            return root_close_status;
        }
        set_status_text(session, "Manager-origin volume identity changed during discovery");
        return EFI_MEDIA_CHANGED;
    }
    status = inspect_keyset(system_table, session, root,
        (const UINT8 *)selected_name, selected_name_units, file_present,
        file_names, file_name_units, &unsupported_contents);
    if (EFI_ERROR(status)) {
        close_file(session, &root, &root_close_status);
        if (EFI_ERROR(root_close_status)) {
            set_status_text(session, unsupported_contents
                ? "Unsupported directory contents found; filesystem cleanup also failed"
                : "Key-set inspection failed and filesystem cleanup reported failure");
            return root_close_status;
        }
        if (status == EFI_NOT_FOUND) {
            set_status_text(session,
                "Selected key-set directory is missing or no longer available; no enrollment is eligible");
            return status;
        }
        BOOLEAN incomplete = !file_present[0] || !file_present[1] ||
                             !file_present[2];
        set_status_text(session, unsupported_contents
            ? incomplete
                ? "Selected directory is incomplete and contains unsupported entries; no enrollment is eligible"
                : "Selected directory contains unsupported entries; no enrollment is eligible"
            : status == EFI_UNSUPPORTED
                ? "Selected key set cannot be inspected by this firmware"
                : "Prepared key set is inaccessible, duplicated, or malformed");
        return status;
    }
    if (file_present[3]) {
        session->blocked_by_dbx_file = 1;
        close_file(session, &root, &root_close_status);
        if (EFI_ERROR(root_close_status)) {
            set_status_text(session, "dbx.auth remains unapplied; filesystem cleanup reported failure");
            return root_close_status;
        }
        set_status_text(session, "dbx.auth is a separate revocation-policy operation and is not applied here");
        return EFI_UNSUPPORTED;
    }
    if (!file_present[0] || !file_present[1] || !file_present[2]) {
        close_file(session, &root, &root_close_status);
        if (EFI_ERROR(root_close_status)) {
            set_status_text(session, "Key set is incomplete and filesystem cleanup reported failure");
            return root_close_status;
        }
        set_status_text(session, "Complete key set required: db.auth, KEK.auth, and PK.auth");
        return EFI_NOT_FOUND;
    }
    status = read_authenticated_file(system_table, session, root,
        (const UINT8 *)selected_name, selected_name_units,
        file_names[0], file_name_units[0], 0,
        &session->inputs[SECURE_BOOT_ENROLL_VARIABLE_DB]);
    if (!EFI_ERROR(status))
        status = read_authenticated_file(system_table, session, root,
            (const UINT8 *)selected_name, selected_name_units,
            file_names[1], file_name_units[1], 0,
            &session->inputs[SECURE_BOOT_ENROLL_VARIABLE_KEK]);
    if (!EFI_ERROR(status))
        status = read_authenticated_file(system_table, session, root,
            (const UINT8 *)selected_name, selected_name_units,
            file_names[2], file_name_units[2], 1,
            &session->inputs[SECURE_BOOT_ENROLL_VARIABLE_PK]);
    close_file(session, &root, &root_close_status);
    if (EFI_ERROR(root_close_status)) status = root_close_status;
    if (EFI_ERROR(status)) {
        EFI_STATUS cleanup_status = clear_prepared(system_table, session);
        if (EFI_ERROR(cleanup_status)) {
            set_status_text(session, "Prepared key input failed and cleanup could not release every allocation");
            return cleanup_status;
        }
        if (status == EFI_NOT_FOUND) {
            set_status_text(session,
                "A required authenticated key file is missing or no longer available; no enrollment is eligible");
            return status;
        }
        set_status_text(session, "Prepared key input is empty, oversized, unstable, inaccessible, or malformed");
        return status;
    }
    session->prepared = 1;

    (void)firmware_read_secure_boot_state(system_table, &state);
    if (!eligible_setup_observations(&state)) {
        session->eligible = 0;
        set_eligibility_text(session, "Required consistent SetupMode=1 and SecureBoot=0 observations are absent");
        set_status_text(session, "Ineligible firmware state; require consistent SetupMode=1 and SecureBoot=0 observations");
        return EFI_ACCESS_DENIED;
    }
    status = snapshot_read(system_table, session, SECURE_BOOT_ENROLL_VARIABLE_PK,
                           &session->before[SECURE_BOOT_ENROLL_VARIABLE_PK]);
    if (!EFI_ERROR(status))
        status = snapshot_read(system_table, session, SECURE_BOOT_ENROLL_VARIABLE_DB,
                               &session->before[SECURE_BOOT_ENROLL_VARIABLE_DB]);
    if (!EFI_ERROR(status))
        status = snapshot_read(system_table, session, SECURE_BOOT_ENROLL_VARIABLE_KEK,
                               &session->before[SECURE_BOOT_ENROLL_VARIABLE_KEK]);
    if (!EFI_ERROR(status))
        status = snapshot_read(system_table, session, SECURE_BOOT_ENROLL_VARIABLE_DBX,
                               &session->before[SECURE_BOOT_ENROLL_VARIABLE_DBX]);
    if (EFI_ERROR(status)) {
        set_status_text(session, "Required current trust-database state is unavailable; no update is eligible");
        return status;
    }
    if (session->before[SECURE_BOOT_ENROLL_VARIABLE_PK].status != EFI_NOT_FOUND) {
        set_eligibility_text(session, "PK is present or its absence cannot be established");
        set_status_text(session, "PK is present or unreadable; initial Setup Mode enrollment is not eligible");
        return EFI_ACCESS_DENIED;
    }
    if (session->before[SECURE_BOOT_ENROLL_VARIABLE_DBX].status == EFI_SUCCESS &&
        EFI_ERROR(parse_signature_database(
            session->before[SECURE_BOOT_ENROLL_VARIABLE_DBX].data,
            session->before[SECURE_BOOT_ENROLL_VARIABLE_DBX].size, 0))) {
        set_status_text(session, "Existing dbx is malformed; preserving it cannot be verified");
        set_eligibility_text(session, "Existing dbx is not structurally readable and was left untouched");
        return EFI_COMPROMISED_DATA;
    }
    session->eligible = 1;
    set_eligibility_text(session,
        "SetupMode=1; SecureBoot=0; optional AuditMode/DeployedMode absent or 0; PK absent; dbx readable");
    set_status_text(session, "Eligible Setup Mode proposal; explicit owner confirmation is still required");
    return EFI_SUCCESS;
}

static BOOLEAN post_enrollment_state_observed(const FirmwareSecureBootState *state) {
    if (state == 0 || state->inconsistent ||
        state->secure_boot_status != EFI_SUCCESS || !state->secure_boot_valid ||
        state->setup_mode_status != EFI_SUCCESS || !state->setup_mode_valid ||
        state->setup_mode != 0)
        return 0;
    return optional_mode_observation_ok(state->audit_mode_status,
                                        state->audit_mode_valid, state->audit_mode) &&
           optional_mode_observation_ok(state->deployed_mode_status,
                                        state->deployed_mode_valid, state->deployed_mode);
}

static EFI_STATUS compare_current_snapshot(EFI_SYSTEM_TABLE *system_table,
                                           SecureBootEnrollmentSession *session,
                                           SecureBootEnrollVariable variable,
                                           const SecureBootVariableSnapshot *expected,
                                           BOOLEAN *matches) {
    EFI_STATUS status, release_status;
    if (session == 0 || matches == 0) return EFI_INVALID_PARAMETER;
    *matches = 0;
    status = snapshot_read(system_table, session, variable, &session->current);
    if (EFI_ERROR(status)) return status;
    *matches = snapshot_equal(&session->current, expected);
    release_status = snapshot_release(system_table, &session->current);
    if (EFI_ERROR(release_status)) {
        session->ownership_uncertain = 1;
        session->cleanup_status = release_status;
        return release_status;
    }
    return status;
}

static EFI_STATUS verify_prepared_bytes(SecureBootEnrollmentSession *session) {
    for (UINTN i = 0; i < 3; i++) {
        SecureBootEnrollInput *input = &session->inputs[i];
        UINTN payload_offset = 0, payload_size = 0;
        char digest[65];
        EFI_STATUS status;
        if (input->authenticated_data == 0 || input->authenticated_size == 0)
            return EFI_COMPROMISED_DATA;
        status = secure_boot_enrollment_validate_auth2(input->authenticated_data,
            input->authenticated_size, i == SECURE_BOOT_ENROLL_VARIABLE_PK,
            &payload_offset, &payload_size);
        if (EFI_ERROR(status) || payload_offset != input->payload_offset ||
            payload_size != input->payload_size)
            return EFI_COMPROMISED_DATA;
        hash_hex(input->authenticated_data, input->authenticated_size, digest);
        if (!text_equal_fold(digest, input->sha256)) return EFI_COMPROMISED_DATA;
    }
    return EFI_SUCCESS;
}

static BOOLEAN database_unchanged(EFI_SYSTEM_TABLE *system_table,
                                  SecureBootEnrollmentSession *session,
                                  SecureBootEnrollResult *result) {
    EFI_STATUS status, release_status;
    BOOLEAN matches;
    result->dbx_readback_attempted = 1;
    result->dbx_unchanged_verified = 0;
    result->dbx_changed = 0;
    status = snapshot_read(system_table, session, SECURE_BOOT_ENROLL_VARIABLE_DBX,
                           &session->current);
    if (EFI_ERROR(status)) {
        result->dbx_readback_status = status;
        result->resulting_state_uncertain = 1;
        result->status = status;
        return 0;
    }
    result->dbx_readback_status = session->current.status;
    matches = snapshot_equal(&session->current,
        &session->before[SECURE_BOOT_ENROLL_VARIABLE_DBX]);
    result->dbx_unchanged_verified = matches;
    result->dbx_changed = !matches;
    release_status = snapshot_release(system_table, &session->current);
    if (EFI_ERROR(release_status)) {
        session->ownership_uncertain = 1;
        session->cleanup_status = release_status;
        result->resulting_state_uncertain = 1;
        result->status = release_status;
        return 0;
    }
    if (!matches) {
        result->resulting_state_uncertain = 1;
        result->status = EFI_MEDIA_CHANGED;
        return 0;
    }
    return 1;
}

static EFI_STATUS record_variable_outcome(EFI_SYSTEM_TABLE *system_table,
                                         SecureBootEnrollmentSession *session,
                                         SecureBootEnrollVariable variable,
                                         UINTN input_index,
                                         SecureBootEnrollResult *result,
                                         BOOLEAN *expected_value,
                                         BOOLEAN *old_value) {
    EFI_STATUS status, release_status;
    if (expected_value == 0 || old_value == 0) return EFI_INVALID_PARAMETER;
    *expected_value = 0;
    *old_value = 0;
    result->readback_attempted[input_index] = 1;
    status = snapshot_read(system_table, session, variable, &session->current);
    if (EFI_ERROR(status)) {
        result->readback_status[input_index] = status;
        return status;
    }
    result->readback_status[input_index] = session->current.status;
    *expected_value = snapshot_matches_payload(&session->current,
                                                &session->inputs[input_index]);
    *old_value = snapshot_equal(&session->current, &session->before[variable]);
    result->readback_matches_expected[input_index] = *expected_value;
    result->readback_matches_previous[input_index] = *old_value;
    release_status = snapshot_release(system_table, &session->current);
    if (EFI_ERROR(release_status)) {
        session->ownership_uncertain = 1;
        session->cleanup_status = release_status;
        result->resulting_state_uncertain = 1;
        result->status = release_status;
        return release_status;
    }
    return EFI_SUCCESS;
}

static void finish_no_change(SecureBootEnrollmentSession *session,
                             SecureBootEnrollResult *result) {
    result->outcome = SECURE_BOOT_ENROLL_OUTCOME_NO_CHANGE;
    result->persistent_changes = 0;
    session->persistent_changes = 0;
    session->eligible = 0;
    set_status_text(session, "No trust-database changes were observed");
}

static void finish_partial(SecureBootEnrollmentSession *session,
                           SecureBootEnrollResult *result) {
    result->outcome = SECURE_BOOT_ENROLL_OUTCOME_PARTIAL;
    result->persistent_changes = 1;
    session->persistent_changes = 1;
    session->eligible = 0;
    set_status_text(session, "PARTIAL ENROLLMENT: persistent changes occurred; boot is blocked pending owner recovery");
}

static void finish_uncertain(SecureBootEnrollmentSession *session,
                             SecureBootEnrollResult *result) {
    result->outcome = SECURE_BOOT_ENROLL_OUTCOME_UNCERTAIN;
    result->persistent_changes = 1;
    result->resulting_state_uncertain = 1;
    session->persistent_changes = 1;
    session->ownership_uncertain = 1;
    session->eligible = 0;
    set_status_text(session, "ENROLLMENT STATE UNCERTAIN: persistent trust changes may have occurred; boot is blocked");
}

EFI_STATUS secure_boot_enrollment_execute(EFI_SYSTEM_TABLE *system_table,
                                          SecureBootEnrollmentSession *session,
                                          SecureBootEnrollPolicy policy,
                                          SecureBootEnrollAction action,
                                          BOOLEAN block_cold_restart,
                                          BOOLEAN owner_confirmed) {
    static const SecureBootEnrollVariable update_order[3] = {
        SECURE_BOOT_ENROLL_VARIABLE_DB,
        SECURE_BOOT_ENROLL_VARIABLE_KEK,
        SECURE_BOOT_ENROLL_VARIABLE_PK
    };
    SecureBootEnrollResult *result;
    FirmwareSecureBootState fresh_state = {0};
    EFI_STATUS status;
    BOOLEAN changed_before = 0;
    if (session == 0 || system_table == 0 || system_table->RuntimeServices == 0)
        return EFI_INVALID_PARAMETER;
    result = &session->result;
    *result = (SecureBootEnrollResult){0};
    result->status = EFI_SUCCESS;
    result->outcome = SECURE_BOOT_ENROLL_OUTCOME_NONE;
    for (UINTN i = 0; i < 3; i++) {
        result->set_status[i] = EFI_NOT_READY;
        result->readback_status[i] = EFI_NOT_READY;
    }
    result->dbx_readback_status = EFI_NOT_READY;
    if (!owner_confirmed) {
        result->status = EFI_ACCESS_DENIED;
        set_status_text(session, "Enrollment was not authorized; no trust-database writes were issued");
        return result->status;
    }
    if (policy != SECURE_BOOT_ENROLL_POLICY_MANUAL ||
        session->blocked_by_dbx_file || !session->prepared || !session->eligible ||
        session->ownership_uncertain || session->current.data != 0 ||
        session->pending_pool_release != 0) {
        result->status = EFI_ACCESS_DENIED;
        set_status_text(session, "Enrollment policy or prepared input is not eligible; no writes were issued");
        return result->status;
    }
    if (action != SECURE_BOOT_ENROLL_ACTION_REBOOT &&
        action != SECURE_BOOT_ENROLL_ACTION_SHUTDOWN) {
        result->status = EFI_INVALID_PARAMETER;
        set_status_text(session, "Invalid post-enrollment action; no writes were issued");
        return result->status;
    }
    if (action == SECURE_BOOT_ENROLL_ACTION_REBOOT && block_cold_restart) {
        result->status = EFI_ACCESS_DENIED;
        set_status_text(session,
            "System-failure handoff state blocks cold restart; no trust-database writes were issued");
        return result->status;
    }
    if (system_table->RuntimeServices->GetVariable == 0 ||
        system_table->RuntimeServices->SetVariable == 0 ||
        system_table->RuntimeServices->ResetSystem == 0) {
        result->status = EFI_UNSUPPORTED;
        set_status_text(session, "Required firmware variable or reset service is unavailable; no writes were issued");
        return result->status;
    }
    status = verify_prepared_bytes(session);
    if (EFI_ERROR(status)) {
        result->status = status;
        set_status_text(session, "Approved bytes failed their integrity recheck; no writes were issued");
        return status;
    }
    (void)firmware_read_secure_boot_state(system_table, &fresh_state);
    if (!eligible_setup_observations(&fresh_state)) {
        result->status = EFI_ACCESS_DENIED;
        set_status_text(session, "Firmware eligibility changed before execution; no writes were issued");
        return result->status;
    }
    for (UINTN i = 0; i < SECURE_BOOT_ENROLL_VARIABLE_COUNT; i++) {
        BOOLEAN matches = 0;
        status = compare_current_snapshot(system_table, session,
            (SecureBootEnrollVariable)i, &session->before[i], &matches);
        if (EFI_ERROR(status)) {
            result->status = status;
            set_status_text(session, "Trust-database state could not be rechecked; no writes were issued");
            return status;
        }
        if (!matches) {
            result->status = EFI_MEDIA_CHANGED;
            set_status_text(session, "Trust-database state changed after review; no writes were issued");
            return result->status;
        }
    }
    if (session->before[SECURE_BOOT_ENROLL_VARIABLE_PK].status != EFI_NOT_FOUND) {
        result->status = EFI_ACCESS_DENIED;
        set_status_text(session, "PK is no longer absent; no writes were issued");
        return result->status;
    }
    (void)firmware_read_secure_boot_state(system_table, &fresh_state);
    if (!eligible_setup_observations(&fresh_state)) {
        result->status = EFI_MEDIA_CHANGED;
        set_status_text(session, "Setup Mode eligibility changed during preflight; no writes were issued");
        return result->status;
    }

    for (UINTN step = 0; step < 3; step++) {
        SecureBootEnrollVariable variable = update_order[step];
        SecureBootEnrollInput *input = &session->inputs[step];
        BOOLEAN expected = 0, old_value = 0;
        result->set_attempted[step] = 1;
        EFI_STATUS set_status = system_table->RuntimeServices->SetVariable(
            (CHAR16 *)variable_names[variable], (EFI_GUID *)variable_guids[variable],
            ENROLL_VARIABLE_ATTRIBUTES, input->authenticated_size,
            input->authenticated_data);
        result->set_status[step] = set_status;
        status = record_variable_outcome(system_table, session, variable, step,
                                          result, &expected, &old_value);
        if (EFI_ERROR(status)) {
            EFI_STATUS readback_status = status;
            (void)database_unchanged(system_table, session, result);
            finish_uncertain(session, result);
            result->status = readback_status;
            return readback_status;
        }
        if (!database_unchanged(system_table, session, result)) {
            finish_uncertain(session, result);
            return result->status;
        }
        if (expected && set_status == EFI_SUCCESS) {
            if (!old_value) changed_before = 1;
            result->persistent_changes = changed_before;
            continue;
        }
        if (expected && set_status != EFI_SUCCESS) {
            if (!old_value) changed_before = 1;
            result->status = set_status;
            if (changed_before) finish_partial(session, result);
            else finish_no_change(session, result);
            return result->status;
        }
        if (old_value) {
            result->status = set_status == EFI_SUCCESS ? EFI_COMPROMISED_DATA : set_status;
            if (changed_before) finish_partial(session, result);
            else finish_no_change(session, result);
            return result->status;
        }
        result->status = set_status == EFI_SUCCESS ? EFI_COMPROMISED_DATA : set_status;
        finish_uncertain(session, result);
        return result->status;
    }

    (void)firmware_read_secure_boot_state(system_table, &fresh_state);
    if (!post_enrollment_state_observed(&fresh_state)) {
        result->status = EFI_COMPROMISED_DATA;
        finish_uncertain(session, result);
        return result->status;
    }
    for (UINTN step = 0; step < 3; step++) {
        BOOLEAN matches = 0;
        SecureBootEnrollVariable variable = update_order[step];
        status = compare_current_snapshot(system_table, session, variable,
            &(SecureBootVariableSnapshot){
                .status = EFI_SUCCESS,
                .attributes = ENROLL_VARIABLE_ATTRIBUTES,
                .size = session->inputs[step].payload_size,
                .data = session->inputs[step].authenticated_data +
                        session->inputs[step].payload_offset
            }, &matches);
        if (EFI_ERROR(status) || !matches) {
            result->status = EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
            finish_uncertain(session, result);
            if (EFI_ERROR(status))
                set_status_text(session, "Trust-variable write occurred but its readback could not be completed");
            return result->status;
        }
    }
    if (!database_unchanged(system_table, session, result)) {
        finish_uncertain(session, result);
        return result->status;
    }
    result->outcome = SECURE_BOOT_ENROLL_OUTCOME_COMPLETE;
    result->persistent_changes = 1;
    session->persistent_changes = 1;
    session->eligible = 0;
    result->requested_reset = action == SECURE_BOOT_ENROLL_ACTION_SHUTDOWN
        ? EfiResetShutdown : EfiResetCold;
    set_status_text(session, "Trust variables changed and verified; requesting the configured firmware reset now");
    result->reset_invoked = 1;
    system_table->RuntimeServices->ResetSystem(result->requested_reset,
                                                EFI_SUCCESS, 0, 0);
    result->reset_returned = 1;
    result->status = EFI_ABORTED;
    (void)firmware_read_secure_boot_state(system_table, &fresh_state);
    if (!post_enrollment_state_observed(&fresh_state)) {
        result->status = EFI_COMPROMISED_DATA;
        finish_uncertain(session, result);
        return result->status;
    }
    for (UINTN step = 0; step < 3; step++) {
        BOOLEAN matches = 0;
        SecureBootEnrollVariable variable = update_order[step];
        status = compare_current_snapshot(system_table, session, variable,
            &(SecureBootVariableSnapshot){
                .status = EFI_SUCCESS,
                .attributes = ENROLL_VARIABLE_ATTRIBUTES,
                .size = session->inputs[step].payload_size,
                .data = session->inputs[step].authenticated_data +
                        session->inputs[step].payload_offset
            }, &matches);
        if (EFI_ERROR(status) || !matches) {
            result->status = EFI_ERROR(status) ? status : EFI_COMPROMISED_DATA;
            finish_uncertain(session, result);
            if (EFI_ERROR(status))
                set_status_text(session, "ResetSystem returned and trust-variable readback could not be completed");
            return result->status;
        }
    }
    if (!database_unchanged(system_table, session, result)) {
        finish_uncertain(session, result);
        return result->status;
    }
    set_status_text(session, "ResetSystem returned unexpectedly; verified trust changes remain; boot is blocked for recovery");
    return result->status;
}
