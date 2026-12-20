#ifndef NOCTURNE_SECURE_BOOT_ENROLLMENT_H
#define NOCTURNE_SECURE_BOOT_ENROLLMENT_H

#include "uefi.h"

#define SECURE_BOOT_ENROLL_NAME_PAGE_UNITS 8U
#define SECURE_BOOT_ENROLL_FILE_MAX_BYTES (UINTN)(1024 * 1024)
#define SECURE_BOOT_ENROLL_VARIABLE_MAX_BYTES (UINTN)(2 * 1024 * 1024)

typedef struct {
    UINTN offset;
    UINTN length;
} SecureBootEnrollNameEntry;

typedef enum {
    SECURE_BOOT_ENROLL_POLICY_OFF = 0,
    SECURE_BOOT_ENROLL_POLICY_MANUAL,
    SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_IF_SAFE,
    SECURE_BOOT_ENROLL_POLICY_UNSUPPORTED_FORCE
} SecureBootEnrollPolicy;

typedef enum {
    SECURE_BOOT_ENROLL_ACTION_REBOOT = 0,
    SECURE_BOOT_ENROLL_ACTION_SHUTDOWN
} SecureBootEnrollAction;

typedef enum {
    SECURE_BOOT_ENROLL_VARIABLE_DB = 0,
    SECURE_BOOT_ENROLL_VARIABLE_KEK,
    SECURE_BOOT_ENROLL_VARIABLE_PK,
    SECURE_BOOT_ENROLL_VARIABLE_DBX,
    SECURE_BOOT_ENROLL_VARIABLE_COUNT
} SecureBootEnrollVariable;

typedef enum {
    SECURE_BOOT_ENROLL_OUTCOME_NONE = 0,
    SECURE_BOOT_ENROLL_OUTCOME_NO_CHANGE,
    SECURE_BOOT_ENROLL_OUTCOME_COMPLETE,
    SECURE_BOOT_ENROLL_OUTCOME_PARTIAL,
    SECURE_BOOT_ENROLL_OUTCOME_UNCERTAIN
} SecureBootEnrollOutcome;

typedef struct {
    EFI_STATUS status;
    UINT32 attributes;
    UINTN size;
    UINT8 *data;
} SecureBootVariableSnapshot;

typedef struct {
    UINT8 *authenticated_data;
    UINTN authenticated_size;
    UINTN payload_offset;
    UINTN payload_size;
    char sha256[65];
} SecureBootEnrollInput;

typedef struct {
    EFI_STATUS status;
    EFI_STATUS set_status[3];
    EFI_STATUS readback_status[3];
    EFI_STATUS dbx_readback_status;
    BOOLEAN set_attempted[3];
    BOOLEAN readback_attempted[3];
    BOOLEAN readback_matches_expected[3];
    BOOLEAN readback_matches_previous[3];
    BOOLEAN dbx_readback_attempted;
    BOOLEAN dbx_unchanged_verified;
    BOOLEAN dbx_changed;
    SecureBootEnrollOutcome outcome;
    BOOLEAN persistent_changes;
    BOOLEAN resulting_state_uncertain;
    BOOLEAN reset_invoked;
    BOOLEAN reset_returned;
    EFI_RESET_TYPE requested_reset;
} SecureBootEnrollResult;

typedef struct {
    void *key_set_storage;
    UINTN key_set_count;
    UINTN key_set_capacity;
    UINTN key_set_name_units;
    UINTN key_set_name_capacity;
    UINTN selected_key_set;
    UINTN selected_name_page_offset;
    BOOLEAN selected_name_review_complete;
    char source_volume_id[BOOT_VOLUME_ID_SIZE];
    char status_text[BOOT_FEEDBACK_SIZE];
    BOOLEAN discovery_complete;
    BOOLEAN source_ambiguous;
    BOOLEAN prepared;
    BOOLEAN eligible;
    BOOLEAN blocked_by_dbx_file;
    BOOLEAN ownership_uncertain;
    BOOLEAN persistent_changes;
    char eligibility_text[BOOT_FEEDBACK_SIZE];
    SecureBootEnrollInput inputs[3];
    SecureBootVariableSnapshot before[SECURE_BOOT_ENROLL_VARIABLE_COUNT];
    SecureBootVariableSnapshot current;
    void *pending_pool_release;
    void *directory_buffer;
    UINTN directory_record_capacity;
    UINTN directory_previous_capacity;
    EFI_FILE_PROTOCOL *pending_file_close[2];
    EFI_FILE_PROTOCOL *overflow_pending_file_close;
    EFI_STATUS cleanup_status;
    SecureBootEnrollResult result;
} SecureBootEnrollmentSession;

#endif
