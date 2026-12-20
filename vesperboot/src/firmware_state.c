#include "boot_manager.h"

#define EFI_VARIABLE_BOOT_SERVICE_RUNTIME \
    (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

typedef struct {
    UINT32 FwResourceCount;
    UINT32 FwResourceCountMax;
    UINT64 FwResourceVersion;
} EFI_SYSTEM_RESOURCE_TABLE_HEADER;

typedef struct {
    EFI_GUID FwClass;
    UINT32 FwType;
    UINT32 FwVersion;
    UINT32 LowestSupportedFwVersion;
    UINT32 CapsuleFlags;
    UINT32 LastAttemptVersion;
    UINT32 LastAttemptStatus;
} EFI_SYSTEM_RESOURCE_ENTRY;

typedef struct {
    EFI_GUID FwClass;
    UINT32 FwType;
    UINT32 LastAttemptStatus;
} FirmwareSysfailEvidence;

static EFI_GUID esrt_table_guid = {
    0xB122A263, 0x3661, 0x4F68, {0x99,0x29,0x78,0xF8,0xB0,0xD6,0x21,0x80}
};
static EFI_GUID loader_variable_guid = EFI_LOADER_VARIABLE_GUID;
static CHAR16 sysfail_reason_name[] = {
    'L','o','a','d','e','r','S','y','s','F','a','i','l','R','e','a','s','o','n',0
};
static CHAR16 firmware_update_failure_reason[] = {
    'f','i','r','m','w','a','r','e','-','u','p','d','a','r','e','-',
    'f','a','i','l','u','r','e',0
};
static const char sysfail_class_label[] = "; FwClass=";
static const char sysfail_status_label[] = "; LastAttemptStatus=0x";
static const CHAR16 sysfail_hex_digits[] = {
    '0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f'
};

static BOOLEAN guid_equal(const EFI_GUID *left, const EFI_GUID *right) {
    const UINT8 *a = (const UINT8 *)left;
    const UINT8 *b = (const UINT8 *)right;
    if (left == 0 || right == 0) return 0;
    for (UINTN i = 0; i < sizeof(EFI_GUID); i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int guid_compare(const EFI_GUID *left, const EFI_GUID *right) {
    if (left->Data1 < right->Data1) return -1;
    if (left->Data1 > right->Data1) return 1;
    if (left->Data2 < right->Data2) return -1;
    if (left->Data2 > right->Data2) return 1;
    if (left->Data3 < right->Data3) return -1;
    if (left->Data3 > right->Data3) return 1;
    for (UINTN i = 0; i < sizeof(left->Data4); i++) {
        if (left->Data4[i] < right->Data4[i]) return -1;
        if (left->Data4[i] > right->Data4[i]) return 1;
    }
    return 0;
}

static int sysfail_evidence_compare(const FirmwareSysfailEvidence *left,
                                   const FirmwareSysfailEvidence *right) {
    return guid_compare(&left->FwClass, &right->FwClass);
}

static void sysfail_heap_sift_down(FirmwareSysfailEvidence *values,
                                   UINTN root, UINTN count) {
    while (count > 1 && root <= (count - 2) / 2) {
        UINTN child = root * 2 + 1;
        if (child + 1 < count &&
            sysfail_evidence_compare(&values[child], &values[child + 1]) < 0)
            child++;
        if (sysfail_evidence_compare(&values[root], &values[child]) >= 0) return;
        FirmwareSysfailEvidence temporary = values[root];
        values[root] = values[child];
        values[child] = temporary;
        root = child;
    }
}

static void sysfail_evidence_heap_sort(FirmwareSysfailEvidence *values, UINTN count) {
    for (UINTN start = count / 2; start != 0;)
        sysfail_heap_sift_down(values, --start, count);
    for (UINTN end = count; end > 1;) {
        --end;
        FirmwareSysfailEvidence temporary = values[0];
        values[0] = values[end];
        values[end] = temporary;
        sysfail_heap_sift_down(values, 0, end);
    }
}

static void append_ascii16(CHAR16 *destination, UINTN *offset,
                           const char *source, UINTN size) {
    for (UINTN i = 0; i < size; i++)
        destination[(*offset)++] = (UINT8)source[i];
}

static void append_hex16(CHAR16 *destination, UINTN *offset,
                         UINT64 value, UINTN digits) {
    for (UINTN i = digits; i != 0; i--)
        destination[(*offset)++] = sysfail_hex_digits[(value >> ((i - 1) * 4)) & 0xF];
}

static void append_guid16(CHAR16 *destination, UINTN *offset, const EFI_GUID *guid) {
    append_hex16(destination, offset, guid->Data1, 8);
    destination[(*offset)++] = '-';
    append_hex16(destination, offset, guid->Data2, 4);
    destination[(*offset)++] = '-';
    append_hex16(destination, offset, guid->Data3, 4);
    destination[(*offset)++] = '-';
    append_hex16(destination, offset, guid->Data4[0], 2);
    append_hex16(destination, offset, guid->Data4[1], 2);
    destination[(*offset)++] = '-';
    for (UINTN i = 2; i < sizeof(guid->Data4); i++)
        append_hex16(destination, offset, guid->Data4[i], 2);
}

static EFI_STATUS clear_sysfail_reason(EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry,
                                       BOOLEAN require_absence) {
    EFI_STATUS status = EFI_UNSUPPORTED;
    EFI_STATUS query_status = EFI_UNSUPPORTED;
    if (registry == 0) return EFI_INVALID_PARAMETER;
    registry->sysfail_reason_query_attempted = 0;
    registry->sysfail_reason_query_status = EFI_UNSUPPORTED;
    if (system_table != 0 && system_table->RuntimeServices != 0 &&
        system_table->RuntimeServices->SetVariable != 0) {
        status = system_table->RuntimeServices->SetVariable(
            sysfail_reason_name, &loader_variable_guid, 0, 0, 0);
    }
    registry->sysfail_reason_clear_status = status;
    if (status == EFI_SUCCESS) {
        registry->sysfail_reason_state = SYSFAIL_REASON_STATE_DELETED;
        return EFI_SUCCESS;
    }
    if (status == EFI_NOT_FOUND) {
        registry->sysfail_reason_state = SYSFAIL_REASON_STATE_ABSENT;
        return EFI_SUCCESS;
    }

    registry->sysfail_reason_write_failed = 1;
    if (system_table != 0 && system_table->RuntimeServices != 0 &&
        system_table->RuntimeServices->GetVariable != 0) {
        UINTN data_size = 0;
        registry->sysfail_reason_query_attempted = 1;
        query_status = system_table->RuntimeServices->GetVariable(
            sysfail_reason_name, &loader_variable_guid, 0, &data_size, 0);
        registry->sysfail_reason_query_status = query_status;
        if (query_status == EFI_NOT_FOUND) {
            registry->sysfail_reason_state = SYSFAIL_REASON_STATE_ABSENT;
        } else if (query_status == EFI_SUCCESS ||
                   query_status == EFI_BUFFER_TOO_SMALL) {
            registry->sysfail_reason_state = SYSFAIL_REASON_STATE_PRESENT;
        } else {
            registry->sysfail_reason_state = SYSFAIL_REASON_STATE_UNKNOWN;
        }
    } else {
        registry->sysfail_reason_state = SYSFAIL_REASON_STATE_UNKNOWN;
    }

    if (require_absence &&
        registry->sysfail_reason_state != SYSFAIL_REASON_STATE_ABSENT) {
        registry->os_handoff_blocked = 1;
        registry->auto_boot_blocked = 1;
        registry->automatic_boot = 0;
        registry->force_menu = 1;
        registry->menu_disabled = 0;
    }
    return status;
}

static void note_diagnostic(BootRegistry *registry, const char *message) {
    UINTN i = 0;
    while (registry->last_diagnostic[i] != '\0' &&
           i + 1 < sizeof(registry->last_diagnostic)) i++;
    if (i != 0 && i + 2 < sizeof(registry->last_diagnostic)) {
        registry->last_diagnostic[i++] = ';';
        registry->last_diagnostic[i++] = ' ';
    }
    UINTN offset = i;
    UINTN source = 0;
    while (message[source] != '\0' && offset + 1 < sizeof(registry->last_diagnostic))
        registry->last_diagnostic[offset++] = message[source++];
    registry->last_diagnostic[offset] = '\0';
}

static UINT32 read_u32(const UINT8 *bytes) {
    return (UINT32)bytes[0] | ((UINT32)bytes[1] << 8) |
           ((UINT32)bytes[2] << 16) | ((UINT32)bytes[3] << 24);
}

static EFI_STATUS locate_esrt(EFI_SYSTEM_TABLE *system_table,
                              EFI_SYSTEM_RESOURCE_TABLE_HEADER **table_out) {
    EFI_CONFIGURATION_TABLE *tables;
    EFI_SYSTEM_RESOURCE_TABLE_HEADER *match = 0;
    UINTN table_count, table_bytes, table_address;
    if (system_table == 0 || table_out == 0) return EFI_INVALID_PARAMETER;
    *table_out = 0;
    table_count = system_table->NumberOfTableEntries;
    if (table_count > UINTPTR_MAX / sizeof(EFI_CONFIGURATION_TABLE) ||
        (table_count != 0 && system_table->ConfigurationTable == 0))
        return EFI_COMPROMISED_DATA;
    table_bytes = table_count * sizeof(EFI_CONFIGURATION_TABLE);
    table_address = (UINTN)system_table->ConfigurationTable;
    if ((table_count != 0 && table_address % _Alignof(EFI_CONFIGURATION_TABLE) != 0) ||
        table_bytes > UINTPTR_MAX - table_address)
        return EFI_COMPROMISED_DATA;
    tables = (EFI_CONFIGURATION_TABLE *)system_table->ConfigurationTable;
    for (UINTN i = 0; i < table_count; i++) {
        if (!guid_equal(&tables[i].VendorGuid, &esrt_table_guid)) continue;
        if (match != 0 || tables[i].VendorTable == 0)
            return EFI_COMPROMISED_DATA;
        match = (EFI_SYSTEM_RESOURCE_TABLE_HEADER *)tables[i].VendorTable;
    }
    if (match == 0) return EFI_NOT_FOUND;
    *table_out = match;
    return EFI_SUCCESS;
}

EFI_STATUS firmware_process_sysfail(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry) {
    EFI_SYSTEM_RESOURCE_TABLE_HEADER *table = 0;
    EFI_SYSTEM_RESOURCE_ENTRY *entries;
    FirmwareSysfailEvidence *evidence;
    void *evidence_allocation = 0, *reason_allocation = 0;
    UINTN entries_address, evidence_bytes;
    UINT32 resource_count, resource_count_max;
    UINT64 resource_version;
    EFI_STATUS status;
    UINTN failed_count = 0;
    if (registry == 0) return EFI_INVALID_PARAMETER;
    registry->sysfail_occurred = 0;
    registry->sysfail_detection_uncertain = 0;
    registry->sysfail_reason_write_failed = 0;
    registry->sysfail_reason_query_attempted = 0;
    registry->os_handoff_blocked = 0;
    registry->sysfail_reason_state = SYSFAIL_REASON_STATE_UNCHECKED;
    registry->sysfail_reason_publish_status = EFI_SUCCESS;
    registry->sysfail_reason_clear_status = EFI_SUCCESS;
    registry->sysfail_reason_query_status = EFI_UNSUPPORTED;
    registry->sysfail_detection_status = EFI_SUCCESS;
    status = locate_esrt(system_table, &table);
    if (status == EFI_NOT_FOUND) {
        status = clear_sysfail_reason(system_table, registry, 1);
        return status;
    }
    if (EFI_ERROR(status)) goto uncertain;
    UINTN table_address = (UINTN)table;
    if (table_address % _Alignof(EFI_SYSTEM_RESOURCE_TABLE_HEADER) != 0 ||
        table_address > UINTPTR_MAX - sizeof(*table))
        goto malformed;
    resource_count = table->FwResourceCount;
    resource_count_max = table->FwResourceCountMax;
    resource_version = table->FwResourceVersion;
    if (resource_count == 0 || resource_count_max == 0 ||
        resource_count > resource_count_max || resource_version != UINT64_C(1) ||
        resource_count > UINTPTR_MAX / sizeof(FirmwareSysfailEvidence) ||
        resource_count_max > UINTPTR_MAX / sizeof(EFI_SYSTEM_RESOURCE_ENTRY))
        goto malformed;
    entries_address = table_address + sizeof(*table);
    UINTN entry_capacity_bytes =
        (UINTN)resource_count_max * sizeof(EFI_SYSTEM_RESOURCE_ENTRY);
    if (entries_address % _Alignof(EFI_SYSTEM_RESOURCE_ENTRY) != 0 ||
        entry_capacity_bytes > UINTPTR_MAX - entries_address)
        goto malformed;
    entries = (EFI_SYSTEM_RESOURCE_ENTRY *)entries_address;
    evidence_bytes = (UINTN)resource_count * sizeof(FirmwareSysfailEvidence);
    evidence_allocation = alloc_pool(system_table, registry, evidence_bytes, &status);
    if (evidence_allocation == 0) goto uncertain;
    evidence = (FirmwareSysfailEvidence *)evidence_allocation;
    for (UINTN i = 0; i < resource_count; i++) {
        evidence[i].FwClass = entries[i].FwClass;
        evidence[i].FwType = entries[i].FwType;
        evidence[i].LastAttemptStatus = entries[i].LastAttemptStatus;
        if (evidence[i].FwType == 1 && evidence[i].LastAttemptStatus != 0)
            failed_count++;
    }
    if (table->FwResourceCount != resource_count ||
        table->FwResourceCountMax != resource_count_max ||
        table->FwResourceVersion != resource_version) {
        status = EFI_MEDIA_CHANGED;
        goto uncertain;
    }
    for (UINTN i = 0; i < resource_count; i++) {
        if (!guid_equal(&entries[i].FwClass, &evidence[i].FwClass) ||
            entries[i].FwType != evidence[i].FwType ||
            entries[i].LastAttemptStatus != evidence[i].LastAttemptStatus) {
            status = EFI_MEDIA_CHANGED;
            goto uncertain;
        }
    }
    sysfail_evidence_heap_sort(evidence, resource_count);
    BOOLEAN duplicate_class = 0;
    for (UINTN i = 1; i < resource_count; i++) {
        if (sysfail_evidence_compare(&evidence[i - 1], &evidence[i]) == 0) {
            duplicate_class = 1;
            break;
        }
    }
    if (duplicate_class) goto malformed;
    if (failed_count == 0) {
        EFI_STATUS clear_status = clear_sysfail_reason(system_table, registry, 1);
        EFI_STATUS cleanup_status = release_transient_pool(
            system_table, registry, &evidence_allocation);
        if (EFI_ERROR(cleanup_status)) {
            note_diagnostic(registry,
                "ESRT inspection completed without a system-firmware failure; evidence cleanup failed");
            return cleanup_status;
        }
        return clear_status;
    }
    registry->sysfail_occurred = 1;
    note_diagnostic(registry, "ESRT firmware update failure detected; applying LoaderEntrySysFail");
    if (system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->SetVariable == 0) {
        registry->sysfail_reason_write_failed = 1;
        registry->sysfail_reason_publish_status = EFI_UNSUPPORTED;
        note_diagnostic(registry, "Firmware update failure detected; SysFail reason could not be published");
        status = EFI_UNSUPPORTED;
        goto reason_publication_failed;
    }
    UINTN generic_characters = sizeof(firmware_update_failure_reason) / sizeof(CHAR16) - 1;
    UINTN entry_characters = sizeof(sysfail_class_label) - 1 + 36 +
                             sizeof(sysfail_status_label) - 1 + 8;
    UINTN maximum_characters = UINTPTR_MAX / sizeof(CHAR16);
    if (generic_characters >= maximum_characters ||
        failed_count > (maximum_characters - generic_characters - 1) / entry_characters) {
        registry->sysfail_reason_write_failed = 1;
        note_diagnostic(registry,
            "Firmware update failure detected; SysFail reason size is not representable");
        status = EFI_BAD_BUFFER_SIZE;
        goto reason_publication_failed;
    }
    UINTN reason_characters = generic_characters + failed_count * entry_characters + 1;
    UINTN reason_bytes = reason_characters * sizeof(CHAR16);
    reason_allocation = alloc_pool(system_table, registry, reason_bytes, &status);
    if (reason_allocation == 0) {
        registry->sysfail_reason_write_failed = 1;
        note_diagnostic(registry,
            "Firmware update failure detected; SysFail reason storage could not be allocated");
        goto reason_publication_failed;
    }
    CHAR16 *reason = (CHAR16 *)reason_allocation;
    UINTN cursor = 0;
    for (UINTN i = 0; i < generic_characters; i++)
        reason[cursor++] = firmware_update_failure_reason[i];
    for (UINTN i = 0; i < resource_count; i++) {
        if (evidence[i].FwType != 1 || evidence[i].LastAttemptStatus == 0) continue;
        append_ascii16(reason, &cursor, sysfail_class_label,
                       sizeof(sysfail_class_label) - 1);
        append_guid16(reason, &cursor, &evidence[i].FwClass);
        append_ascii16(reason, &cursor, sysfail_status_label,
                       sizeof(sysfail_status_label) - 1);
        append_hex16(reason, &cursor, evidence[i].LastAttemptStatus, 8);
    }
    if (cursor + 1 != reason_characters) {
        registry->sysfail_reason_write_failed = 1;
        note_diagnostic(registry,
            "Firmware update failure detected; SysFail reason size accounting failed");
        status = EFI_COMPROMISED_DATA;
        goto reason_publication_failed;
    }
    reason[cursor] = 0;
    status = system_table->RuntimeServices->SetVariable(
        sysfail_reason_name, &loader_variable_guid, EFI_VARIABLE_BOOT_SERVICE_RUNTIME,
        reason_bytes, reason);
    registry->sysfail_reason_publish_status = status;
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        registry->sysfail_reason_write_failed = 1;
        note_diagnostic(registry, "Firmware update failure detected; SysFail reason write failed");
        goto reason_publication_failed;
    }
    registry->sysfail_reason_write_failed = 0;
    registry->sysfail_reason_state = SYSFAIL_REASON_STATE_PRESENT;
    EFI_STATUS evidence_release_status = release_transient_pool(
        system_table, registry, &evidence_allocation);
    EFI_STATUS reason_release_status = release_transient_pool(
        system_table, registry, &reason_allocation);
    if (EFI_ERROR(evidence_release_status) || EFI_ERROR(reason_release_status)) {
        note_diagnostic(registry,
            "SysFail reason was published; serialization resource cleanup failed");
        return EFI_ERROR(evidence_release_status)
            ? evidence_release_status : reason_release_status;
    }
    return status;

reason_publication_failed: {
    EFI_STATUS publication_status = status;
    registry->os_handoff_blocked = 1;
    registry->auto_boot_blocked = 1;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
    if (registry->sysfail_reason_publish_status == EFI_SUCCESS)
        registry->sysfail_reason_publish_status = publication_status;
    EFI_STATUS clear_status = clear_sysfail_reason(system_table, registry, 0);
    if (EFI_ERROR(clear_status)) registry->sysfail_reason_write_failed = 1;
    EFI_STATUS evidence_release_status = release_transient_pool(
        system_table, registry, &evidence_allocation);
    EFI_STATUS reason_release_status = release_transient_pool(
        system_table, registry, &reason_allocation);
    if (EFI_ERROR(evidence_release_status) || EFI_ERROR(reason_release_status)) {
        note_diagnostic(registry,
            "SysFail reason publication failed; serialization resource cleanup also failed");
        if (!EFI_ERROR(publication_status))
            publication_status = EFI_ERROR(evidence_release_status)
                ? evidence_release_status : reason_release_status;
    }
    return publication_status;
}

malformed:
    status = EFI_COMPROMISED_DATA;
uncertain:
    registry->sysfail_detection_uncertain = 1;
    registry->os_handoff_blocked = 1;
    registry->auto_boot_blocked = 1;
    registry->automatic_boot = 0;
    registry->force_menu = 1;
    registry->menu_disabled = 0;
    registry->sysfail_reason_state = SYSFAIL_REASON_STATE_UNKNOWN;
    note_diagnostic(registry, "System failure state could not be safely determined; automatic boot disabled");
    if (evidence_allocation != 0) {
        EFI_STATUS cleanup_status = release_transient_pool(
            system_table, registry, &evidence_allocation);
        if (EFI_ERROR(cleanup_status))
            note_diagnostic(registry, "Uncertain ESRT evidence cleanup failed");
    }
    note_diagnostic(registry,
        "System failure assessment is uncertain; LoaderSysFailReason was preserved; OS handoff blocked");
    return status;
}
