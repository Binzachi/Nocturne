#ifndef NOCTURNE_BOOT_MANAGER_H
#define NOCTURNE_BOOT_MANAGER_H

#include "uefi.h"

#define BOOT_BLS_TYPE1_FILENAME_MAX 255
#define BOOT_BLS_TYPE1_DIRECTORY "\\loader\\entries"
#define BOOT_BLS_TYPE1_PATH_CAPACITY \
    (sizeof(BOOT_BLS_TYPE1_DIRECTORY) + BOOT_BLS_TYPE1_FILENAME_MAX + 1)
#define BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT \
    "Local PE add-on delivery for a remote UKI is unsupported; entry rejected"
#define BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT \
    "BLS duplicate detail-list update failed; automatic boot disabled"
#define BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT \
    "BLS duplicate identity could not be retained; inventory incomplete; automatic boot disabled"
#define BOOT_DIAGNOSTIC_SIZE \
    (sizeof("BLS duplicate key ") - 1 + \
     sizeof("devicetree-overlay") - 1 + sizeof(" in ") - 1 + \
     BOOT_BLS_TYPE1_FILENAME_MAX + sizeof("; ") - 1 + \
     sizeof(BOOT_REMOTE_ADDON_DIAGNOSTIC_TEXT) - 1 + \
     sizeof("; ") - 1 + \
     (sizeof(BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT) > \
              sizeof(BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT) \
          ? sizeof(BOOT_BLS_DIAGNOSTIC_RETENTION_FAILURE_TEXT) \
          : sizeof(BOOT_BLS_DIAGNOSTIC_FAILURE_TEXT)))
enum {
    BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE = 1U << 0,
    BOOT_DIAGNOSTIC_KIND_REMOTE_ADDON = 1U << 1
};
#define BOOT_DEVICE_PATH_FILE_NODE_MAX_CHARS \
    ((UINT16_MAX - 4U) / sizeof(CHAR16) - 1U)
#define BOOT_VOLUME_ID_SIZE 33 /* 32 hexadecimal digits plus terminator. */
#define BOOT_FEEDBACK_SIZE 128
/* Keep configuration-error workspace at its preexisting size. */
#define BOOT_CONFIG_DIAGNOSTIC_SIZE 128
#define BOOT_VISIBLE_TARGETS 6
/* Registry-scan unwind peak: six BLS-candidate, two directory, four scan owners. */
#define BOOT_RETAINED_POOL_LIMIT 12
#define BOOT_RETAINED_FILE_LIMIT 2
#define BOOT_POINTER_CURSOR_WIDTH 10U
#define BOOT_POINTER_CURSOR_HEIGHT 14U

#include "secure_boot_enrollment.h"

typedef enum {
    TARGET_SOURCE_BOOT_ORDER = 0,
    TARGET_SOURCE_BLS_TYPE1 = 1,
    TARGET_SOURCE_BLS_TYPE2 = 2,
    TARGET_SOURCE_REMOVABLE = 3,
    TARGET_SOURCE_VESPER_CONFIG = 4
} TargetSource;

typedef enum {
    TARGET_CATEGORY_UEFI_OPTION = 0,
    TARGET_CATEGORY_EFI_APPLICATION,
    TARGET_CATEGORY_OPERATING_SYSTEM,
    TARGET_CATEGORY_REMOVABLE_APPLICATION,
    TARGET_CATEGORY_BOOT_PROFILE,
    TARGET_CATEGORY_DIAGNOSTIC
} TargetCategory;

typedef enum {
    BOOT_EXTRA_CREDENTIAL = 0,
    BOOT_EXTRA_SYSEXT,
    BOOT_EXTRA_CONFEXT,
    BOOT_EXTRA_UKI_ADDON
} BootExtraKind;

typedef enum {
    BOOT_TARGET_RESOURCE_INITRD = 0,
    BOOT_TARGET_RESOURCE_EXTRA
} BootTargetResourceType;

typedef struct {
    char *path;
    UINT64 discovered_size;
    BootExtraKind kind;
    BootTargetResourceType type;
} BootTargetResource;

typedef struct {
    UINTN offset;
    UINTN length;
} BootText;

typedef enum {
    BOOT_VOLUME_UNCLASSIFIED = 0,
    BOOT_VOLUME_ESP,
    BOOT_VOLUME_XBOOTLDR,
    BOOT_VOLUME_OTHER
} BootVolumeRole;

typedef enum {
    UI_MODE_BOOT_MENU = 0,
    UI_MODE_SYSTEM_CONTROLS,
    UI_MODE_CONFIRM_RESTART,
    UI_MODE_CONFIRM_SHUTDOWN,
    UI_MODE_ENROLLMENT_LIST,
    UI_MODE_ENROLLMENT_CONFIRM,
    UI_MODE_ENROLLMENT_RESULT,
    UI_MODE_TARGET_INFORMATION
} UiMode;

typedef enum {
    UI_INFORMATION_NAME = 0,
    UI_INFORMATION_PATH,
    UI_INFORMATION_FEEDBACK,
    UI_INFORMATION_DISCOVERY,
    UI_INFORMATION_FIELD_COUNT
} UiInformationField;

typedef enum {
    BOOT_DEFAULT_NONE = 0,
    BOOT_DEFAULT_FALLBACK,
    BOOT_DEFAULT_LEGACY_CONFIG,
    BOOT_DEFAULT_LOADER_CONFIG,
    BOOT_DEFAULT_LOADER_CONFIG_PREFERRED,
    BOOT_DEFAULT_BLI,
    BOOT_DEFAULT_BLI_ONESHOT,
    BOOT_DEFAULT_BLI_PREFERRED,
    BOOT_DEFAULT_BLI_SYSFAIL
} BootDefaultSource;

typedef enum {
    SYSFAIL_REASON_STATE_UNCHECKED = 0,
    SYSFAIL_REASON_STATE_DELETED,
    SYSFAIL_REASON_STATE_ABSENT,
    SYSFAIL_REASON_STATE_PRESENT,
    SYSFAIL_REASON_STATE_UNKNOWN
} SysfailReasonState;

typedef struct {
    EFI_HANDLE handle;
    char volume_id[BOOT_VOLUME_ID_SIZE];
    char disk_id[BOOT_VOLUME_ID_SIZE];
    BootVolumeRole role;
    BOOLEAN identity_ambiguous;
} BootFilesystem;

typedef struct AmbiguousIdentityChunk AmbiguousIdentityChunk;

typedef struct {
    UINTN offset;
    UINTN length;
} BootBlsDiagnosticEntry;

typedef struct BootBlsDiagnosticBatch {
    struct BootBlsDiagnosticBatch *next;
    char *filename_storage;
    UINT8 *duplicate_key_ids;
    UINTN filename_storage_size;
    UINTN filename_count;
    UINTN filename_capacity;
    UINTN first_diagnostic_index;
    BootBlsDiagnosticEntry filenames[];
} BootBlsDiagnosticBatch;

typedef enum {
    LAUNCH_OPERATION_NONE = 0,
    LAUNCH_OPERATION_OPEN_VOLUME,
    LAUNCH_OPERATION_OPEN_TARGET,
    LAUNCH_OPERATION_QUERY_TARGET_INFO,
    LAUNCH_OPERATION_READ_TARGET_INFO,
    LAUNCH_OPERATION_ALLOCATE_TARGET_INFO,
    LAUNCH_OPERATION_BUILD_DEVICE_PATH,
    LAUNCH_OPERATION_CLOSE_TARGET,
    LAUNCH_OPERATION_LOAD_IMAGE,
    LAUNCH_OPERATION_START_IMAGE,
    LAUNCH_OPERATION_CHECK_IMAGE_HANDLE,
    LAUNCH_OPERATION_UNLOAD_IMAGE,
    LAUNCH_OPERATION_FREE_LOAD_OPTIONS,
    LAUNCH_OPERATION_FREE_EXIT_DATA,
    LAUNCH_OPERATION_PUBLISH_SELECTED,
    LAUNCH_OPERATION_PUBLISH_LAST_BOOTED,
    LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH,
    LAUNCH_OPERATION_UPDATE_BOOT_COUNTER,
    LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH,
    LAUNCH_OPERATION_PREPARE_INITRD,
    LAUNCH_OPERATION_CLEANUP_INITRD,
    LAUNCH_OPERATION_RANDOM_SEED,
    LAUNCH_OPERATION_RESOURCE_STATE,
    LAUNCH_OPERATION_WATCHDOG,
    LAUNCH_OPERATION_WAIT_FOR_EVENT,
    LAUNCH_OPERATION_READ_KEY,
    LAUNCH_OPERATION_STALL,
    LAUNCH_OPERATION_CREATE_EVENT,
    LAUNCH_OPERATION_SET_TIMER,
    LAUNCH_OPERATION_CLOSE_EVENT,
    LAUNCH_OPERATION_FREE_TARGET_BUFFER
} LaunchOperation;

typedef enum {
    FIRMWARE_SECURE_BOOT_MODE_UNKNOWN = 0,
    FIRMWARE_SECURE_BOOT_MODE_SETUP,
    FIRMWARE_SECURE_BOOT_MODE_USER,
    FIRMWARE_SECURE_BOOT_MODE_AUDIT,
    FIRMWARE_SECURE_BOOT_MODE_DEPLOYED
} FirmwareSecureBootMode;

typedef struct {
    EFI_STATUS secure_boot_status;
    EFI_STATUS setup_mode_status;
    EFI_STATUS audit_mode_status;
    EFI_STATUS deployed_mode_status;
    UINT8 secure_boot;
    UINT8 setup_mode;
    UINT8 audit_mode;
    UINT8 deployed_mode;
    BOOLEAN secure_boot_valid;
    BOOLEAN setup_mode_valid;
    BOOLEAN audit_mode_valid;
    BOOLEAN deployed_mode_valid;
    BOOLEAN inconsistent;
    FirmwareSecureBootMode mode;
} FirmwareSecureBootState;

typedef struct {
    const char *id;
    const char *external_id;
    const char *external_base_id;
    UINTN id_length;
    UINTN external_id_length;
    UINTN external_base_id_length;
    void *text_storage;
    UINTN text_storage_size;
    BootText title;
    BootText path;
    BootText sort_key;
    BootText version;
    BootText boot_count_path;
    BootText bls_filename;
    char machine_id[33];
    char volume_id[BOOT_VOLUME_ID_SIZE];
    char disk_id[BOOT_VOLUME_ID_SIZE];
    BootTargetResource *resources;
    UINTN resource_count;
    TargetSource source;
    TargetCategory category;
    BootVolumeRole volume_role;
    BOOLEAN has_sort_key;
    BOOLEAN has_boot_count;
    UINTN boot_count_left_offset;
    UINTN boot_count_left_width;
    UINTN boot_count_done_offset;
    UINTN boot_count_done_width;
    UINT32 profile_index;
    UINTN initrd_count;
    UINTN extra_count;
    BOOLEAN identity_ambiguous;
    BOOLEAN volume_identity_ambiguous;
    BOOLEAN assessment_origin_associated;
    BOOLEAN is_linux_kernel;
    BOOLEAN has_unmanaged_initrd_option;
    BOOLEAN is_uki;
    BOOLEAN is_remote_uki;
    BOOLEAN allow_remote_http;
    EFI_HANDLE device_handle;
    UINT8 *device_path;
    UINTN device_path_size;
    UINT8 *load_options;
    UINTN load_options_size;
    UINTN source_order;
    UINTN volume_order;
    UINT32 provenance_mask;
} BootTarget;

typedef struct {
    BootTarget *entries;
    UINTN count;
    UINTN capacity;
    BootFilesystem *boot_filesystems;
    UINTN boot_filesystem_count;
    BOOLEAN boot_filesystem_inventory_complete;
    BOOLEAN controller_reconnection_complete;
    UINTN default_index;
    BOOLEAN default_available;
    const char *default_id;
    const char *loader_config_default;
    const char *loader_config_preferred;
    const char *loader_variable_default;
    const char *loader_variable_preferred;
    const char *loader_variable_oneshot;
    const char *loader_variable_sysfail;
    const char *loader_saved_entry;
    void *selector_storage;
    UINTN selector_storage_size;
    BootDefaultSource default_source;
    BOOLEAN default_uses_saved;
    BOOLEAN sysfail_occurred;
    BOOLEAN sysfail_detection_uncertain;
    BOOLEAN sysfail_reason_write_failed;
    BOOLEAN sysfail_reason_query_attempted;
    BOOLEAN os_handoff_blocked;
    SysfailReasonState sysfail_reason_state;
    EFI_STATUS sysfail_reason_publish_status;
    EFI_STATUS sysfail_reason_clear_status;
    EFI_STATUS sysfail_reason_query_status;
    EFI_STATUS sysfail_detection_status;
    BOOLEAN loader_device_part_uuid_matches_origin;
    BOOLEAN force_menu;
    BOOLEAN automatic_boot;
    BOOLEAN auto_boot_blocked;
    BOOLEAN menu_disabled;
    BOOLEAN timeout_oneshot;
    BOOLEAN loader_timeout_oneshot_loaded;
    BOOLEAN loader_oneshot_loaded;
    BOOLEAN remote_uki_enabled;
    BOOLEAN remote_http_enabled;
    BOOLEAN remote_http_available;
    BOOLEAN remote_https_available;
    BOOLEAN remote_http_query_attempted;
    BOOLEAN remote_https_query_attempted;
    EFI_STATUS remote_http_query_status;
    EFI_STATUS remote_https_query_status;
    EFI_STATUS remote_query_failure_status;
    UINT64 timeout_seconds;
    SecureBootEnrollPolicy secure_boot_enroll_policy;
    SecureBootEnrollAction secure_boot_enroll_action;
    UINT64 secure_boot_enroll_timeout_sec;
    BOOLEAN secure_boot_enroll_timeout_hidden;
    UINTN skipped_count;
    UINTN duplicate_count;
    UINTN conflict_count;
    UINTN ambiguous_identity_count;
    UINTN ignored_extension_count;
    UINTN partition_info_volume_count;
    UINTN raw_gpt_volume_count;
    AmbiguousIdentityChunk *sticky_ambiguous_ids;
    AmbiguousIdentityChunk *sticky_ambiguous_ids_tail;
    AmbiguousIdentityChunk *sticky_ambiguous_volume_ids;
    AmbiguousIdentityChunk *sticky_ambiguous_volume_ids_tail;
    BOOLEAN sticky_ambiguity_overflow;
    void *retained_pool_allocations[BOOT_RETAINED_POOL_LIMIT];
    UINTN retained_pool_count;
    void *unreleased_registry_allocation;
    void *unreleased_temporary_allocation;
    EFI_FILE_PROTOCOL *retained_file_handles[BOOT_RETAINED_FILE_LIMIT];
    UINTN retained_file_count;
    BOOLEAN resource_ownership_uncertain;
    EFI_STATUS scan_cleanup_status;
    UINT8 diagnostic_kinds;
    char *bls_diagnostic_details;
    UINTN bls_diagnostic_details_length;
    UINTN bls_diagnostic_details_capacity;
    EFI_STATUS bls_diagnostic_details_status;
    BOOLEAN bls_diagnostic_details_incomplete;
    BootBlsDiagnosticBatch *bls_diagnostic_batches;
    UINTN bls_diagnostic_fallback_count;
    char last_diagnostic[BOOT_DIAGNOSTIC_SIZE];
} BootRegistry;

typedef struct {
    EFI_SYSTEM_TABLE *system_table;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *graphics;
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *render_buffer;
    UINTN render_buffer_bytes;
    BootRegistry registry;
    UINT32 width;
    UINT32 height;
    UINTN selected;
    UINTN view_start;
    UINTN system_control_selected;
    UiInformationField target_information_field;
    UINTN target_information_page;
    UINTN target_information_page_count;
    UINT64 remaining_ms;
    UiMode ui_mode;
    BOOLEAN countdown_active;
    BOOLEAN countdown_cancelled;
    BOOLEAN firmware_return_requested;
    BOOLEAN timer_event_close_uncertain;
    EFI_EVENT uncertain_timer_event;
    EFI_STATUS timer_event_close_status;
    BOOLEAN event_wait_degraded;
    EFI_STATUS input_service_failure_status;
    LaunchOperation input_service_failure_operation;
    BOOLEAN watchdog_state_uncertain;
    EFI_STATUS watchdog_state_status;
    BOOLEAN graphics_active;
    EFI_STATUS ui_output_status;
    EFI_STATUS ui_graphics_status;
    EFI_SIMPLE_POINTER_PROTOCOL *simple_pointer;
    EFI_ABSOLUTE_POINTER_PROTOCOL *absolute_pointer;
    BOOLEAN pointer_initialized;
    BOOLEAN simple_pointer_enabled;
    BOOLEAN absolute_pointer_enabled;
    BOOLEAN simple_pointer_left_down;
    BOOLEAN absolute_pointer_touch_active;
    BOOLEAN simple_pointer_button_state_valid;
    BOOLEAN absolute_pointer_button_state_valid;
    BOOLEAN pointer_position_valid;
    BOOLEAN pointer_cursor_drawn;
    BOOLEAN pointer_relative_remainder_negative_x;
    BOOLEAN pointer_relative_remainder_negative_y;
    BOOLEAN pointer_text_cursor_saved;
    BOOLEAN pointer_text_cursor_was_visible;
    UINT8 pointer_hover_action;
    UINT32 pointer_x;
    UINT32 pointer_y;
    UINT32 pointer_cursor_drawn_width;
    UINT32 pointer_cursor_drawn_height;
    UINTN pointer_text_columns;
    UINTN pointer_text_rows;
    UINTN pointer_text_original_column;
    UINTN pointer_text_original_row;
    UINTN pointer_text_item_count;
    UINTN pointer_text_item_first_index;
    UINTN pointer_text_item_rows[BOOT_VISIBLE_TARGETS];
    UINTN pointer_text_action_rows[4];
    UINTN pointer_text_action_starts[4];
    UINTN pointer_text_action_ends[4];
    UINT64 pointer_x_q8;
    UINT64 pointer_y_q8;
    UINT64 pointer_relative_resolution_x;
    UINT64 pointer_relative_resolution_y;
    UINT32 pointer_relative_surface_width;
    UINT32 pointer_relative_surface_height;
    UINT64 pointer_relative_remainder_x;
    UINT64 pointer_relative_remainder_y;
    EFI_STATUS pointer_failure_status;
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL pointer_underlay[
        BOOT_POINTER_CURSOR_WIDTH * BOOT_POINTER_CURSOR_HEIGHT];
    BOOLEAN trust_state_changed;
    char feedback[BOOT_FEEDBACK_SIZE];
    BOOLEAN feedback_error;
    LaunchOperation feedback_operation;
    EFI_STATUS feedback_status;
    BOOLEAN feedback_status_valid;
    EFI_STATUS feedback_secondary_status;
    LaunchOperation feedback_secondary_operation;
    BOOLEAN feedback_secondary_status_valid;
    EFI_STATUS feedback_tertiary_status;
    LaunchOperation feedback_tertiary_operation;
    BOOLEAN feedback_tertiary_status_valid;
    FirmwareSecureBootState firmware_secure_boot;
    SecureBootEnrollmentSession enrollment;
} BootManager;

/* Clears all settings sourced from the VesperBoot and secondary loader config files. */
EFI_STATUS config_reset(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry);
EFI_STATUS registry_pack_selectors(EFI_SYSTEM_TABLE *system_table,
                                   BootRegistry *registry);
/* error may be null only when error_size is zero; a zero-sized diagnostic is optional. */
/* On non-success, discard any added targets and call config_reset before reuse. */
EFI_STATUS config_load(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                       BootRegistry *registry, char *error, UINTN error_size);
EFI_STATUS bli_publish_device_part_uuid(EFI_HANDLE image_handle,
                                       EFI_SYSTEM_TABLE *system_table,
                                       BootRegistry *registry);
EFI_STATUS bli_device_part_uuid_matches_image(EFI_HANDLE image_handle,
                                               EFI_SYSTEM_TABLE *system_table,
                                               BootRegistry *registry,
                                               BOOLEAN *matches);
EFI_STATUS bli_publish_image_identifier(EFI_HANDLE image_handle,
                                        EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry);
EFI_STATUS bli_load_selection(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry);
EFI_STATUS bli_publish_entries(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry);
EFI_STATUS bli_publish_selected(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                                const BootTarget *target, BOOLEAN *published);
EFI_STATUS bli_clear_selected(EFI_SYSTEM_TABLE *system_table);
EFI_STATUS boot_assessment_prepare(EFI_HANDLE image_handle,
                                   EFI_SYSTEM_TABLE *system_table,
                                   BootTarget *target,
                                   BootRegistry *registry, BOOLEAN *launch_safe,
                                   BOOLEAN *assessment_path_unresolved,
                                   LaunchOperation *operation);
EFI_STATUS boot_assessment_clear(EFI_SYSTEM_TABLE *system_table);
EFI_STATUS firmware_process_sysfail(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry);
EFI_STATUS firmware_read_secure_boot_state(EFI_SYSTEM_TABLE *system_table,
                                           FirmwareSecureBootState *state);
EFI_STATUS secure_boot_enrollment_discover(EFI_HANDLE image_handle,
                                           EFI_SYSTEM_TABLE *system_table,
                                           const BootRegistry *registry,
                                           SecureBootEnrollmentSession *session);
EFI_STATUS secure_boot_enrollment_prepare(EFI_HANDLE image_handle,
                                          EFI_SYSTEM_TABLE *system_table,
                                          const BootRegistry *registry,
                                          SecureBootEnrollmentSession *session,
                                          UINTN selected_key_set);
const CHAR16 *secure_boot_enrollment_key_set_name(
    const SecureBootEnrollmentSession *session, UINTN index, UINTN *length);
EFI_STATUS secure_boot_enrollment_select_key_set(
    SecureBootEnrollmentSession *session, UINTN index);
BOOLEAN secure_boot_enrollment_move_name_page(
    SecureBootEnrollmentSession *session, BOOLEAN next);
EFI_STATUS secure_boot_enrollment_execute(EFI_SYSTEM_TABLE *system_table,
                                          SecureBootEnrollmentSession *session,
                                          SecureBootEnrollPolicy policy,
                                          SecureBootEnrollAction action,
                                          BOOLEAN block_cold_restart,
                                          BOOLEAN owner_confirmed);
EFI_STATUS secure_boot_enrollment_release(EFI_SYSTEM_TABLE *system_table,
                                          SecureBootEnrollmentSession *session,
                                          BOOLEAN preserve_result);
EFI_STATUS secure_boot_enrollment_validate_auth2(const UINT8 *data, UINTN size,
                                                  BOOLEAN platform_key,
                                                  UINTN *payload_offset,
                                                  UINTN *payload_size);
EFI_STATUS bli_publish_last_booted(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                                   const BootTarget *target);
BOOLEAN bli_is_oneshot_target(const BootRegistry *registry, const BootTarget *target);
BOOLEAN bli_selector_matches(const char *selector, const char *entry_id);
/* The caller validates selector grammar once before matching multiple entries. */
BOOLEAN bli_selector_matches_validated(const char *selector, const char *entry_id);
BOOLEAN bli_selector_valid(const char *selector);
/* Nonempty printable ASCII; validates value bytes without parsing glob syntax. */
BOOLEAN bli_selector_value_valid(const char *value);
EFI_STATUS registry_scan(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                         BootRegistry *registry);
const char *registry_bls_duplicate_key_name(UINT8 key_id);

EFI_STATUS boot_uri_resolve(EFI_SYSTEM_TABLE *system_table,
                            BootRegistry *registry,
                            const char *reference, UINTN reference_length,
                            const char *origin, UINTN origin_length,
                            BOOLEAN allow_http,
                            const char **resolved, UINTN *resolved_length,
                            char **owned_storage, BOOLEAN *is_http);
EFI_STATUS boot_uri_make_device_path(EFI_SYSTEM_TABLE *system_table,
                                     BootRegistry *registry,
                                     const char *uri, UINTN uri_length,
                                     BOOLEAN allow_http,
                                     UINT8 **device_path,
                                     UINTN *device_path_size);
EFI_STATUS boot_uri_device_path_status(const UINT8 *device_path,
                                      UINTN device_path_size,
                                      BOOLEAN allow_http,
                                      BOOLEAN *is_http);
EFI_STATUS boot_uri_extract_origin(const EFI_DEVICE_PATH_PROTOCOL *file_path,
                                   const char **uri, UINTN *uri_length);
EFI_STATUS boot_uri_network_protocol_available(EFI_SYSTEM_TABLE *system_table,
                                               BOOLEAN tls,
                                               BOOLEAN *available);
EFI_STATUS boot_uri_network_available(EFI_SYSTEM_TABLE *system_table,
                                      BOOLEAN is_http,
                                      BOOLEAN *available);
void efi_mark_launch_resource_uncertain(void);
void efi_mark_watchdog_state_uncertain(EFI_STATUS status);
EFI_STATUS efi_disable_watchdog(EFI_SYSTEM_TABLE *system_table,
                                BOOLEAN allow_unsupported);
EFI_STATUS launch_watchdog_state(void);
EFI_STATUS launch_resource_state(void);
BOOLEAN launch_firmware_return_safe(void);
EFI_STATUS registry_add_explicit(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                                 BootRegistry *registry, const char *id, const char *title,
                                 const char *category, const char *path, const char *options);
const char *boot_target_text(const BootTarget *target, BootText text);
/* Length-delimited UTF-8 to UTF-16LE. Source, destination, and output count do
   not overlap. destination_units excludes the terminator and is zero on error;
   discard any partial destination bytes when the status is an error. */
EFI_STATUS boot_utf8_to_utf16(const char *source, UINTN source_size,
                              UINT8 *destination_bytes, UINTN destination_capacity,
                              UINTN *destination_units);
/* Length-delimited UTF-16LE to UTF-8. Source, destination, and output count do
   not overlap. destination_size excludes the terminator and is zero on error;
   discard any partial destination bytes when the status is an error. */
EFI_STATUS boot_utf16le_to_utf8(const UINT8 *source_bytes, UINTN source_size,
                                UINT8 *destination_bytes,
                                UINTN destination_capacity,
                                UINTN *destination_size);
/* Validate path_length accessible UTF-8 bytes (excluding a terminator). The
   path must be absolute; embedded NUL, invalid UTF-8, repeated or trailing
   separators, dot components, and unsupported ASCII characters are rejected.
   ASCII spaces are accepted only when allow_spaces is nonzero. */
EFI_STATUS boot_validate_efi_path(const char *path, UINTN path_length,
                                  BOOLEAN allow_spaces);
/* Length-delimited, caller-validated UTF-8 file path. Query with a null
   destination and zero capacity; encoded_size is exact on success and
   EFI_BUFFER_TOO_SMALL. Path, destination, and output size do not overlap.
   Forward separators are emitted as UEFI backslash separators. */
EFI_STATUS boot_encode_file_path_nodes(const char *path, UINTN path_length,
                                       UINT8 *destination,
                                       UINTN destination_capacity,
                                       UINTN *encoded_size);
EFI_STATUS registry_update_target_paths(EFI_SYSTEM_TABLE *system_table,
                                        BootRegistry *registry, BootTarget *target,
                                        const char *path,
                                        const char *boot_count_path,
                                        const char *bls_filename);
EFI_STATUS registry_retain_file_handle(BootRegistry *registry,
                                       EFI_FILE_PROTOCOL *file);
/* Returns an allocated, size-delimited NUL-terminated snapshot; a non-null data
   result remains caller-owned even when the status reports failure. */
EFI_STATUS registry_read_open_file_contents(EFI_SYSTEM_TABLE *system_table,
                                            BootRegistry *registry,
                                            EFI_FILE_PROTOCOL *file,
                                            UINT8 **data, UINTN *size);
void *alloc_pool(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry,
                 UINTN size, EFI_STATUS *result_status);
EFI_STATUS release_transient_pool(EFI_SYSTEM_TABLE *system_table,
                                  BootRegistry *registry, void **allocation);
void registry_record_scan_cleanup_status(BootRegistry *registry,
                                         EFI_STATUS status);
EFI_STATUS registry_destroy(EFI_SYSTEM_TABLE *system_table, BootRegistry *registry);
UINTN boot_volume_role_rank(BootVolumeRole role);
int boot_target_compare(const BootTarget *left, const BootTarget *right);
BOOLEAN boot_target_counter_exhausted(const BootTarget *target);
/* Call only after successful preflight; assessment may rename entry->path before load. */
EFI_STATUS image_launch(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                        const BootTarget *entry, EFI_HANDLE initrd_provider_handle,
                        BOOLEAN *start_attempted,
                        LaunchOperation *operation,
                        EFI_STATUS *cleanup_status,
                        LaunchOperation *cleanup_operation);
EFI_STATUS image_launch_preflight(EFI_HANDLE image_handle,
                                  EFI_SYSTEM_TABLE *system_table,
                                  const BootTarget *entry,
                                  EFI_HANDLE *initrd_provider_handle,
                                  LaunchOperation *operation,
                                  EFI_STATUS *cleanup_status,
                                  LaunchOperation *cleanup_operation);
EFI_STATUS initrd_launch_state(void);
BOOLEAN initrd_firmware_return_safe(void);
EFI_STATUS initrd_require_provider_absence(EFI_SYSTEM_TABLE *system_table);
/* Returns the primary status and reports the first cleanup failure separately. */
EFI_STATUS initrd_prepare(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table,
                          const BootTarget *target,
                          EFI_HANDLE *provider_handle,
                          EFI_STATUS *cleanup_status_out);
EFI_STATUS initrd_release(EFI_SYSTEM_TABLE *system_table, EFI_HANDLE provider_handle);
/* Returns the primary operation status and reports the first cleanup failure separately. */
EFI_STATUS random_seed_process(EFI_SYSTEM_TABLE *system_table,
                               EFI_STATUS *cleanup_status_out);
EFI_STATUS random_seed_launch_state(void);
BOOLEAN random_seed_firmware_return_safe(void);
void ui_initialize(BootManager *manager);
void ui_draw(BootManager *manager);
void ui_draw_countdown(BootManager *manager);
EFI_STATUS ui_draw_text(BootManager *manager);
void ui_pointer_initialize(BootManager *manager);
void ui_pointer_disable(BootManager *manager, EFI_STATUS status);
EFI_STATUS ui_pointer_read(BootManager *manager, BOOLEAN absolute,
                           EFI_INPUT_KEY *activation_key, BOOLEAN *key_available);
void ui_set_feedback(BootManager *manager, const char *message, BOOLEAN is_error);
void ui_set_diagnostic(BootManager *manager, const char *message,
                       LaunchOperation operation, EFI_STATUS status, BOOLEAN is_error);
void ui_set_diagnostic_secondary(BootManager *manager, LaunchOperation operation,
                                 EFI_STATUS status);
void ui_set_diagnostic_tertiary(BootManager *manager, LaunchOperation operation,
                                EFI_STATUS status);
EFI_STATUS ui_shutdown(BootManager *manager);

#endif
