#include "boot_manager.h"

#define RANDOM_SEED_BYTES 32U
#define RANDOM_SEED_PAGE_COUNT 1U

static EFI_GUID rng_protocol_guid = EFI_RNG_PROTOCOL_GUID;
static EFI_GUID random_seed_table_guid = LINUX_EFI_RANDOM_SEED_TABLE_GUID;
static EFI_PHYSICAL_ADDRESS owned_seed_page;
static EFI_PHYSICAL_ADDRESS uncertain_table_page;
static EFI_PHYSICAL_ADDRESS retired_page;
static EFI_PHYSICAL_ADDRESS detached_page;
static BOOLEAN ownership_uncertain;
/* Prevent re-entry while the one-page publication transaction is in progress. */
static BOOLEAN processing;
static EFI_STATUS ownership_failure_status = EFI_SUCCESS;

static void erase_memory(void *memory, UINTN size) {
    volatile UINT8 *bytes = (volatile UINT8 *)memory;
    while (size-- != 0) *bytes++ = 0;
}

static EFI_STATUS normalize_status(EFI_STATUS status) {
    return status == EFI_SUCCESS ? EFI_SUCCESS
        : (EFI_ERROR(status) ? status : EFI_DEVICE_ERROR);
}

static void mark_ownership_uncertain(EFI_STATUS status) {
    ownership_uncertain = 1;
    if (ownership_failure_status == EFI_SUCCESS)
        ownership_failure_status = normalize_status(status);
}

static BOOLEAN guid_equal(const EFI_GUID *left, const EFI_GUID *right) {
    const UINT8 *a = (const UINT8 *)left;
    const UINT8 *b = (const UINT8 *)right;
    if (left == 0 || right == 0) return 0;
    for (UINTN i = 0; i < sizeof(EFI_GUID); i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void write_u32_le(UINT8 bytes[sizeof(UINT32)], UINT32 value) {
    for (UINTN i = 0; i < sizeof(UINT32); i++)
        bytes[i] = (UINT8)(value >> (i * 8));
}

static EFI_STATUS get_configuration_tables(
    EFI_SYSTEM_TABLE *system_table, EFI_CONFIGURATION_TABLE **tables_out) {
    UINTN entries, base, bytes;
    if (system_table == 0 || tables_out == 0) return EFI_INVALID_PARAMETER;
    entries = system_table->NumberOfTableEntries;
    *tables_out = (EFI_CONFIGURATION_TABLE *)system_table->ConfigurationTable;
    if (entries != 0 && *tables_out == 0) return EFI_COMPROMISED_DATA;
    if (entries != 0 &&
        (UINTN)*tables_out % _Alignof(EFI_CONFIGURATION_TABLE) != 0)
        return EFI_COMPROMISED_DATA;
    if (entries > UINT64_MAX / sizeof(**tables_out)) return EFI_COMPROMISED_DATA;
    bytes = entries * sizeof(**tables_out);
    base = (UINTN)*tables_out;
    if (bytes > UINT64_MAX - base) return EFI_COMPROMISED_DATA;
    return EFI_SUCCESS;
}

static EFI_STATUS find_random_seed_table(EFI_SYSTEM_TABLE *system_table,
                                         void **table_out) {
    EFI_CONFIGURATION_TABLE *tables;
    void *found = 0;
    if (system_table == 0 || table_out == 0) return EFI_INVALID_PARAMETER;
    *table_out = 0;
    EFI_STATUS status = get_configuration_tables(system_table, &tables);
    if (status != EFI_SUCCESS) return status;
    for (UINTN i = 0; i < system_table->NumberOfTableEntries; i++) {
        if (!guid_equal(&tables[i].VendorGuid, &random_seed_table_guid)) continue;
        if (found != 0 || tables[i].VendorTable == 0) return EFI_COMPROMISED_DATA;
        found = tables[i].VendorTable;
    }
    *table_out = found;
    return EFI_SUCCESS;
}

static BOOLEAN random_seed_table_is_active(EFI_SYSTEM_TABLE *system_table,
                                           void *expected) {
    EFI_CONFIGURATION_TABLE *tables;
    UINTN found = 0;
    if (get_configuration_tables(system_table, &tables) != EFI_SUCCESS) return 0;
    for (UINTN i = 0; i < system_table->NumberOfTableEntries; i++) {
        if (!guid_equal(&tables[i].VendorGuid, &random_seed_table_guid)) continue;
        if (tables[i].VendorTable != expected) return 0;
        found++;
    }
    return found == 1;
}

static EFI_STATUS acquire_firmware_rng(EFI_SYSTEM_TABLE *system_table,
                                       UINT8 output[RANDOM_SEED_BYTES]) {
    EFI_RNG_PROTOCOL *rng = 0;
    void *interface = 0;
    EFI_STATUS status;
    if (system_table == 0 || system_table->BootServices == 0 ||
        system_table->BootServices->LocateProtocol == 0)
        return EFI_UNSUPPORTED;
    erase_memory(output, RANDOM_SEED_BYTES);
    status = system_table->BootServices->LocateProtocol(
        &rng_protocol_guid, 0, &interface);
    if (status != EFI_SUCCESS) return normalize_status(status);
    rng = interface;
    if (rng == 0 || rng->GetRNG == 0) return EFI_UNSUPPORTED;
    status = rng->GetRNG(rng, 0, RANDOM_SEED_BYTES, output);
    if (status != EFI_SUCCESS) {
        erase_memory(output, RANDOM_SEED_BYTES);
        return normalize_status(status);
    }
    return EFI_SUCCESS;
}

static void retain_page(EFI_PHYSICAL_ADDRESS *slot,
                        EFI_PHYSICAL_ADDRESS address, EFI_STATUS status) {
    if (*slot != 0 && *slot != address) {
        mark_ownership_uncertain(EFI_OUT_OF_RESOURCES);
        return;
    }
    *slot = address;
    mark_ownership_uncertain(status);
}

static EFI_STATUS release_seed_page(EFI_SYSTEM_TABLE *system_table,
                                    EFI_PHYSICAL_ADDRESS address) {
    EFI_STATUS status;
    if (address == 0) return EFI_SUCCESS;
    erase_memory((void *)(UINTN)address, RANDOM_SEED_PAGE_COUNT * EFI_PAGE_SIZE);
    status = system_table->BootServices->FreePages(address, RANDOM_SEED_PAGE_COUNT);
    if (status != EFI_SUCCESS) {
        retain_page(&retired_page, address, status);
        return normalize_status(status);
    }
    return EFI_SUCCESS;
}

static EFI_STATUS install_seed_table(EFI_SYSTEM_TABLE *system_table,
                                     EFI_PHYSICAL_ADDRESS new_page,
                                     void *previous_table,
                                     EFI_STATUS *cleanup_status_out) {
    EFI_STATUS status;
    void *new_table = (void *)(UINTN)new_page;
    status = system_table->BootServices->InstallConfigurationTable(
        &random_seed_table_guid, new_table);
    if (status != EFI_SUCCESS) {
        retain_page(&uncertain_table_page, new_page, status);
        return normalize_status(status);
    }
    if (!random_seed_table_is_active(system_table, new_table)) {
        retain_page(&uncertain_table_page, new_page, EFI_COMPROMISED_DATA);
        return EFI_COMPROMISED_DATA;
    }

    EFI_PHYSICAL_ADDRESS old_owned_page = owned_seed_page;
    owned_seed_page = new_page;
    if (old_owned_page != 0 && old_owned_page != new_page) {
        if (previous_table == (void *)(UINTN)old_owned_page) {
            status = release_seed_page(system_table, old_owned_page);
            if (status != EFI_SUCCESS) *cleanup_status_out = status;
            return status;
        }
        retain_page(&detached_page, old_owned_page, EFI_COMPROMISED_DATA);
    }
    return EFI_SUCCESS;
}

EFI_STATUS random_seed_process(EFI_SYSTEM_TABLE *system_table,
                               EFI_STATUS *cleanup_status_out) {
    UINT8 random_bytes[RANDOM_SEED_BYTES] = {0};
    EFI_PHYSICAL_ADDRESS table_page = 0;
    void *previous_table = 0;
    BOOLEAN table_allocated = 0;
    EFI_STATUS status;

    if (cleanup_status_out == 0) return EFI_INVALID_PARAMETER;
    *cleanup_status_out = EFI_SUCCESS;
    if (system_table == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->BootServices->LocateProtocol == 0 ||
        system_table->BootServices->AllocatePages == 0 ||
        system_table->BootServices->FreePages == 0 ||
        system_table->BootServices->InstallConfigurationTable == 0)
        return EFI_UNSUPPORTED;

    status = random_seed_launch_state();
    if (EFI_ERROR(status)) return status;
    processing = 1;
    status = acquire_firmware_rng(system_table, random_bytes);
    if (status != EFI_SUCCESS) goto finish;
    status = find_random_seed_table(system_table, &previous_table);
    if (status != EFI_SUCCESS) goto finish;

    status = system_table->BootServices->AllocatePages(
        EFI_ALLOCATE_ANY_PAGES, EFI_MEMORY_ACPI_RECLAIM,
        RANDOM_SEED_PAGE_COUNT, &table_page);
    if (status != EFI_SUCCESS) {
        if (table_page != 0)
            retain_page(&uncertain_table_page, table_page, status);
        status = normalize_status(status);
        goto finish;
    }
    if (table_page == 0) {
        status = EFI_OUT_OF_RESOURCES;
        goto finish;
    }
    table_allocated = 1;
    erase_memory((void *)(UINTN)table_page, EFI_PAGE_SIZE);
    write_u32_le((UINT8 *)(UINTN)table_page, RANDOM_SEED_BYTES);
    for (UINTN i = 0; i < RANDOM_SEED_BYTES; i++)
        ((UINT8 *)(UINTN)table_page)[sizeof(UINT32) + i] = random_bytes[i];

    status = install_seed_table(system_table, table_page, previous_table,
                                cleanup_status_out);
    if (status == EFI_SUCCESS ||
        uncertain_table_page == table_page ||
        owned_seed_page == table_page) {
        table_allocated = 0;
        table_page = 0;
    }

finish:
    erase_memory(random_bytes, sizeof(random_bytes));
    if (table_allocated) {
        EFI_STATUS cleanup_status = release_seed_page(
            system_table, table_page);
        if (cleanup_status != EFI_SUCCESS) {
            *cleanup_status_out = cleanup_status;
            if (status == EFI_SUCCESS) status = cleanup_status;
        }
    }
    processing = 0;
    return status;
}

EFI_STATUS random_seed_launch_state(void) {
    if (processing) return EFI_ALREADY_STARTED;
    BOOLEAN retained = ownership_uncertain || uncertain_table_page != 0 ||
        retired_page != 0 || detached_page != 0;
    if (!retained) return EFI_SUCCESS;
    return ownership_failure_status != EFI_SUCCESS
        ? ownership_failure_status : EFI_COMPROMISED_DATA;
}

BOOLEAN random_seed_firmware_return_safe(void) {
    return !EFI_ERROR(random_seed_launch_state());
}
