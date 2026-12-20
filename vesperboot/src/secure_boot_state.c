#include "boot_manager.h"

#define EFI_VARIABLE_STATE_ATTRIBUTES \
    (EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

static EFI_GUID global_variable_guid = EFI_GLOBAL_VARIABLE_GUID;
static CHAR16 secure_boot_name[] = {'S','e','c','u','r','e','B','o','o','t',0};
static CHAR16 setup_mode_name[] = {'S','e','t','u','p','M','o','d','e',0};
static CHAR16 audit_mode_name[] = {'A','u','d','i','t','M','o','d','e',0};
static CHAR16 deployed_mode_name[] = {'D','e','p','l','o','y','e','d','M','o','d','e',0};

static EFI_STATUS read_state_variable(EFI_SYSTEM_TABLE *system_table,
                                      const CHAR16 *name,
                                      UINT8 *value,
                                      BOOLEAN *valid) {
    UINT8 observed = 0xFF;
    UINT32 attributes = 0;
    UINTN size = sizeof(observed);
    EFI_STATUS status;

    if (system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->GetVariable == 0 || name == 0 ||
        value == 0 || valid == 0)
        return EFI_UNSUPPORTED;

    *value = 0;
    *valid = 0;
    status = system_table->RuntimeServices->GetVariable(
        (CHAR16 *)name, &global_variable_guid, &attributes, &size, &observed);
    if (EFI_ERROR(status))
        return status == EFI_BUFFER_TOO_SMALL ? EFI_COMPROMISED_DATA : status;
    if (size != sizeof(observed) || observed > 1 ||
        attributes != EFI_VARIABLE_STATE_ATTRIBUTES)
        return EFI_COMPROMISED_DATA;

    *value = observed;
    *valid = 1;
    return EFI_SUCCESS;
}

static void classify_state(FirmwareSecureBootState *state) {
    state->mode = FIRMWARE_SECURE_BOOT_MODE_UNKNOWN;
    state->inconsistent = 0;

    if (state->secure_boot_valid && state->secure_boot != 0 &&
        state->setup_mode_valid && state->setup_mode != 0)
        state->inconsistent = 1;
    if (state->secure_boot_valid && state->secure_boot != 0 &&
        state->audit_mode_valid && state->audit_mode != 0)
        state->inconsistent = 1;
    if (state->setup_mode_valid && state->audit_mode_valid &&
        state->audit_mode != 0 && state->setup_mode == 0)
        state->inconsistent = 1;
    if (state->setup_mode_valid && state->deployed_mode_valid &&
        state->deployed_mode != 0 && state->setup_mode != 0)
        state->inconsistent = 1;
    if (state->audit_mode_valid && state->deployed_mode_valid &&
        state->audit_mode != 0 && state->deployed_mode != 0)
        state->inconsistent = 1;

    /* Check all relationships supported by the observed variables before
     * treating missing optional mode variables as a partial state. */
    if (state->inconsistent || !state->setup_mode_valid ||
        !state->audit_mode_valid || !state->deployed_mode_valid)
        return;

    if (state->audit_mode != 0)
        state->mode = FIRMWARE_SECURE_BOOT_MODE_AUDIT;
    else if (state->deployed_mode != 0)
        state->mode = FIRMWARE_SECURE_BOOT_MODE_DEPLOYED;
    else if (state->setup_mode != 0)
        state->mode = FIRMWARE_SECURE_BOOT_MODE_SETUP;
    else
        state->mode = FIRMWARE_SECURE_BOOT_MODE_USER;
}

EFI_STATUS firmware_read_secure_boot_state(EFI_SYSTEM_TABLE *system_table,
                                           FirmwareSecureBootState *state) {
    EFI_STATUS first_error = EFI_SUCCESS;

    if (state == 0) return EFI_INVALID_PARAMETER;
    *state = (FirmwareSecureBootState){
        .secure_boot_status = EFI_UNSUPPORTED,
        .setup_mode_status = EFI_UNSUPPORTED,
        .audit_mode_status = EFI_UNSUPPORTED,
        .deployed_mode_status = EFI_UNSUPPORTED,
        .mode = FIRMWARE_SECURE_BOOT_MODE_UNKNOWN,
    };
    if (system_table == 0 || system_table->RuntimeServices == 0 ||
        system_table->RuntimeServices->GetVariable == 0)
        return EFI_UNSUPPORTED;

    state->secure_boot_status = read_state_variable(system_table, secure_boot_name,
        &state->secure_boot, &state->secure_boot_valid);
    state->setup_mode_status = read_state_variable(system_table, setup_mode_name,
        &state->setup_mode, &state->setup_mode_valid);
    state->audit_mode_status = read_state_variable(system_table, audit_mode_name,
        &state->audit_mode, &state->audit_mode_valid);
    state->deployed_mode_status = read_state_variable(system_table, deployed_mode_name,
        &state->deployed_mode, &state->deployed_mode_valid);

    classify_state(state);
    if (state->inconsistent) return EFI_COMPROMISED_DATA;

    if (EFI_ERROR(state->secure_boot_status)) first_error = state->secure_boot_status;
    else if (EFI_ERROR(state->setup_mode_status)) first_error = state->setup_mode_status;
    else if (EFI_ERROR(state->audit_mode_status)) first_error = state->audit_mode_status;
    else if (EFI_ERROR(state->deployed_mode_status)) first_error = state->deployed_mode_status;
    return first_error;
}
