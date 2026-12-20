#include "boot_manager.h"

#define TIMER_TICK_100MS UINT64_C(1000000)
/* Used only after input-event waiting fails; caps fallback keyboard sampling at 2 Hz. */
#define DEGRADED_INPUT_TIMER_PERIOD_500MS UINT64_C(5000000)
/* One delayed retry follows removal of the optional countdown event. */
#define EVENT_WAIT_RETRY_DELAY_US ((UINTN)100000)
#define EVENT_INDEX_NONE ((UINTN)~(UINTN)0)

static void report_sysfail_reason_state(BootManager *manager);
static BOOLEAN sysfail_handoff_blocked(const BootRegistry *registry);

static EFI_STATUS copy_selection_identity(BootManager *manager,
                                          const BootTarget *target,
                                          char **identity,
                                          UINTN *identity_length) {
    EFI_STATUS status;
    if (manager == 0 || target == 0 || identity == 0 || identity_length == 0)
        return EFI_INVALID_PARAMETER;
    *identity = 0;
    *identity_length = 0;
    if (target->id == 0 || target->id_length == 0 ||
        target->id_length == UINTPTR_MAX)
        return EFI_COMPROMISED_DATA;
    char *copy = alloc_pool(manager->system_table, &manager->registry,
                            target->id_length + 1, &status);
    if (EFI_ERROR(status)) return status;
    for (UINTN i = 0; i < target->id_length; i++) copy[i] = target->id[i];
    copy[target->id_length] = '\0';
    *identity = copy;
    *identity_length = target->id_length;
    return EFI_SUCCESS;
}

static EFI_STATUS restore_selection_identity(BootManager *manager,
                                             const char *identity,
                                             UINTN identity_length) {
    UINTN match = UINTPTR_MAX;
    if (manager == 0 || identity == 0 || identity_length == 0)
        return EFI_INVALID_PARAMETER;
    if (manager->registry.count != 0 && manager->registry.entries == 0)
        return EFI_COMPROMISED_DATA;
    for (UINTN i = 0; i < manager->registry.count; i++) {
        const BootTarget *entry = &manager->registry.entries[i];
        if (entry->id_length != identity_length || entry->id == 0) continue;
        UINTN j = 0;
        while (j < identity_length && entry->id[j] == identity[j]) j++;
        if (j != identity_length) continue;
        if (entry->identity_ambiguous || entry->volume_identity_ambiguous ||
            manager->registry.sticky_ambiguity_overflow || match != UINTPTR_MAX)
            return EFI_ACCESS_DENIED;
        match = i;
    }
    if (match == UINTPTR_MAX) return EFI_NOT_FOUND;
    manager->selected = match;
    return EFI_SUCCESS;
}

static BOOLEAN key_is_escape(EFI_INPUT_KEY key) {
    /* Firmware commonly reports Escape as scan code 0x17 with no UnicodeChar. */
    return key.UnicodeChar == 0x1B || key.ScanCode == EFI_SCAN_ESC;
}

static void clear_feedback(BootManager *manager) {
    manager->feedback[0] = '\0';
    manager->feedback_error = 0;
    manager->feedback_operation = LAUNCH_OPERATION_NONE;
    manager->feedback_status = EFI_SUCCESS;
    manager->feedback_status_valid = 0;
    manager->feedback_secondary_status = EFI_SUCCESS;
    manager->feedback_secondary_operation = LAUNCH_OPERATION_NONE;
    manager->feedback_secondary_status_valid = 0;
    manager->countdown_cancelled = 0;
    if (manager->registry.sysfail_reason_write_failed ||
        sysfail_handoff_blocked(&manager->registry))
        report_sysfail_reason_state(manager);
}

static void report_sysfail_reason_state(BootManager *manager) {
    const char *message;
    EFI_STATUS status;
    if (manager->registry.sysfail_detection_uncertain) {
        message = "System-failure assessment uncertain; OS handoff blocked";
        status = manager->registry.sysfail_detection_status;
    } else if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_UNCHECKED) {
        message = "SysFail reason state not assessed; OS handoff blocked";
        status = manager->registry.sysfail_detection_status;
    } else if (manager->registry.sysfail_occurred) {
        status = manager->registry.sysfail_reason_publish_status;
        if (status != EFI_SUCCESS) {
            message = manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_PRESENT
                ? "SysFail detected; reason publication failed; variable present; OS handoff blocked"
                : manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_ABSENT ||
                  manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_DELETED
                    ? "SysFail detected; reason publication failed; variable absent; OS handoff blocked"
                    : "SysFail detected; reason publication failed; variable state unknown; OS handoff blocked";
        } else {
            message = manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_PRESENT
                ? "SysFail detected; reason remains present; SysFail selection policy retained"
                : manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_UNKNOWN
                    ? "SysFail detected; reason state unknown; SysFail selection policy retained"
                    : "SysFail detected; reason is absent; SysFail selection policy retained";
        }
    } else if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_PRESENT) {
        message = "No system failure; reason remains present; OS handoff blocked";
        status = manager->registry.sysfail_reason_clear_status;
    } else if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_UNKNOWN) {
        message = "No system failure; reason state unknown; OS handoff blocked";
        status = manager->registry.sysfail_reason_clear_status;
    } else {
        message = "Reason deletion failed; absence confirmed";
        status = manager->registry.sysfail_reason_clear_status;
    }
    ui_set_diagnostic(manager, message, LAUNCH_OPERATION_NONE, status, 1);
    if (manager->registry.sysfail_reason_query_attempted) {
        ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_NONE,
            manager->registry.sysfail_reason_query_status);
    } else if (manager->registry.sysfail_occurred &&
               manager->registry.sysfail_reason_clear_status != EFI_SUCCESS) {
        ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_NONE,
            manager->registry.sysfail_reason_clear_status);
    }
}

static void report_blocked_shutdown(BootManager *manager,
                                    BOOLEAN shutdown_service_unavailable) {
    const char *message;
    if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_UNCHECKED) {
        message = shutdown_service_unavailable
            ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; SYSFAIL STATE NOT ASSESSED; OS HANDOFF BLOCKED"
            : "UEFI SHUTDOWN REQUEST RETURNED; SYSFAIL STATE NOT ASSESSED; OS HANDOFF BLOCKED";
    } else if (manager->registry.sysfail_detection_uncertain) {
        message = shutdown_service_unavailable
            ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; FAILURE STATE UNKNOWN; OS HANDOFF BLOCKED"
            : "UEFI SHUTDOWN REQUEST RETURNED; FAILURE STATE UNKNOWN; OS HANDOFF BLOCKED";
    } else if (manager->registry.sysfail_occurred &&
               manager->registry.sysfail_reason_publish_status != EFI_SUCCESS) {
        if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_PRESENT)
            message = shutdown_service_unavailable
                ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; SYSFAIL REASON PUBLICATION FAILED; VARIABLE PRESENT; OS HANDOFF BLOCKED"
                : "UEFI SHUTDOWN REQUEST RETURNED; SYSFAIL REASON PUBLICATION FAILED; VARIABLE PRESENT; OS HANDOFF BLOCKED";
        else if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_ABSENT ||
                 manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_DELETED)
            message = shutdown_service_unavailable
                ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; SYSFAIL REASON PUBLICATION FAILED; VARIABLE ABSENT; OS HANDOFF BLOCKED"
                : "UEFI SHUTDOWN REQUEST RETURNED; SYSFAIL REASON PUBLICATION FAILED; VARIABLE ABSENT; OS HANDOFF BLOCKED";
        else
            message = shutdown_service_unavailable
                ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; SYSFAIL REASON PUBLICATION FAILED; VARIABLE STATE UNKNOWN; OS HANDOFF BLOCKED"
                : "UEFI SHUTDOWN REQUEST RETURNED; SYSFAIL REASON PUBLICATION FAILED; VARIABLE STATE UNKNOWN; OS HANDOFF BLOCKED";
    } else if (manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_PRESENT) {
        message = shutdown_service_unavailable
            ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; REASON PRESENT; OS HANDOFF BLOCKED"
            : "UEFI SHUTDOWN REQUEST RETURNED; REASON PRESENT; OS HANDOFF BLOCKED";
    } else {
        message = shutdown_service_unavailable
            ? "UEFI SHUTDOWN SERVICE UNAVAILABLE; REASON UNKNOWN; OS HANDOFF BLOCKED"
            : "UEFI SHUTDOWN REQUEST RETURNED; REASON UNKNOWN; OS HANDOFF BLOCKED";
    }
    EFI_STATUS status = manager->registry.sysfail_detection_uncertain ||
                        manager->registry.sysfail_reason_state == SYSFAIL_REASON_STATE_UNCHECKED
        ? manager->registry.sysfail_detection_status
        : manager->registry.sysfail_occurred &&
          manager->registry.sysfail_reason_publish_status != EFI_SUCCESS
            ? manager->registry.sysfail_reason_publish_status
            : manager->registry.sysfail_reason_clear_status;
    ui_set_diagnostic(manager, message, LAUNCH_OPERATION_NONE, status, 1);
    if (manager->registry.sysfail_reason_query_attempted)
        ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_NONE,
            manager->registry.sysfail_reason_query_status);
}

static BOOLEAN sysfail_handoff_blocked(const BootRegistry *registry) {
    if (registry->os_handoff_blocked || registry->sysfail_detection_uncertain)
        return 1;
    if (registry->sysfail_occurred)
        return registry->sysfail_reason_state != SYSFAIL_REASON_STATE_PRESENT;
    return registry->sysfail_reason_state != SYSFAIL_REASON_STATE_ABSENT &&
           registry->sysfail_reason_state != SYSFAIL_REASON_STATE_DELETED;
}

static EFI_STATUS close_timer_event(BootManager *manager, EFI_EVENT *timer_event);
static BOOLEAN handle_degraded_key(BootManager *manager, EFI_EVENT *timer_event,
                                   EFI_INPUT_KEY key);

static EFI_STATUS normalize_event_wait_status(EFI_STATUS status, UINTN event_index,
                                              UINTN event_count) {
    if (status == EFI_SUCCESS)
        return event_index < event_count ? EFI_SUCCESS : EFI_DEVICE_ERROR;
    return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
}

static UINTN append_pointer_event(EFI_EVENT events[4], UINTN *event_count,
                                  UINTN first_pointer_index, EFI_EVENT pointer_event) {
    if (events == 0 || event_count == 0 || pointer_event == 0)
        return EVENT_INDEX_NONE;
    for (UINTN i = first_pointer_index; i < *event_count; i++)
        if (events[i] == pointer_event) return i;
    if (*event_count >= 4) return EVENT_INDEX_NONE;
    events[*event_count] = pointer_event;
    return (*event_count)++;
}

static void set_terminal_secondary_status(BootManager *manager,
                                          LaunchOperation primary_operation) {
    if (manager->timer_event_close_uncertain &&
        primary_operation != LAUNCH_OPERATION_CLOSE_EVENT)
        ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                    manager->timer_event_close_status);
    else if (manager->watchdog_state_uncertain &&
             primary_operation != LAUNCH_OPERATION_WATCHDOG)
        ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_WATCHDOG,
                                    manager->watchdog_state_status);
    else if (manager->input_service_failure_status != EFI_SUCCESS &&
             (manager->input_service_failure_operation != primary_operation ||
              manager->input_service_failure_status != manager->feedback_status))
        ui_set_diagnostic_secondary(manager, manager->input_service_failure_operation,
                                    manager->input_service_failure_status);
}

[[noreturn]] static void enter_terminal_failure_state(BootManager *manager,
                                                       EFI_EVENT *timer_event) {
    manager->registry.automatic_boot = 0;
    manager->registry.auto_boot_blocked = 1;
    manager->registry.force_menu = 1;
    manager->registry.menu_disabled = 0;
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    manager->event_wait_degraded = 1;
    manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
    manager->system_control_selected = 0;
    EFI_STATUS prior_watchdog_status = launch_watchdog_state();
    EFI_STATUS watchdog_status = efi_disable_watchdog(manager->system_table,
        !EFI_ERROR(prior_watchdog_status));
    if (EFI_ERROR(watchdog_status)) {
        manager->watchdog_state_uncertain = 1;
        manager->watchdog_state_status = watchdog_status;
        ui_set_diagnostic(manager,
            "UEFI WATCHDOG DISARM FAILED; AUTOMATIC RESET MAY REMAIN ACTIVE; SYSTEM HALTED",
            LAUNCH_OPERATION_WATCHDOG, watchdog_status, 1);
        set_terminal_secondary_status(manager, LAUNCH_OPERATION_WATCHDOG);
        ui_draw(manager);
    }

    EFI_STATUS close_status = timer_event != 0 && *timer_event != 0
        ? close_timer_event(manager, timer_event) : EFI_SUCCESS;
    if (EFI_ERROR(close_status)) {
        set_terminal_secondary_status(manager, manager->feedback_operation);
        ui_draw(manager);
    }
    for (;;) __asm__ volatile("cli; hlt" ::: "memory");
}

[[noreturn]] static void enter_ui_output_failure_state(BootManager *manager,
                                                       EFI_EVENT *timer_event) {
    EFI_STATUS status = manager->ui_output_status;
    ui_set_diagnostic(manager,
        "CONSOLE OUTPUT FAILED; TARGET LAUNCH AND FIRMWARE RETURN BLOCKED",
        LAUNCH_OPERATION_NONE, status, 1);
    enter_terminal_failure_state(manager, timer_event);
}

static EFI_STATUS create_degraded_input_timer(BootManager *manager,
                                              EFI_EVENT *timer_event,
                                              EFI_STATUS *cleanup_status_out,
                                              LaunchOperation *failure_operation) {
    EFI_STATUS status;
    EFI_EVENT created_event = 0;
    if (manager == 0 || timer_event == 0 || cleanup_status_out == 0 ||
        failure_operation == 0 ||
        manager->system_table == 0 || manager->system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    *timer_event = 0;
    *cleanup_status_out = EFI_SUCCESS;
    *failure_operation = LAUNCH_OPERATION_CREATE_EVENT;
    status = manager->system_table->BootServices->CreateEvent != 0
        ? manager->system_table->BootServices->CreateEvent(
            EVT_TIMER, TPL_APPLICATION, 0, 0, &created_event)
        : EFI_UNSUPPORTED;
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (created_event == 0) return EFI_DEVICE_ERROR;
    *timer_event = created_event;

    *failure_operation = LAUNCH_OPERATION_SET_TIMER;
    status = manager->system_table->BootServices->SetTimer != 0
        ? manager->system_table->BootServices->SetTimer(
            *timer_event, TIMER_PERIODIC, DEGRADED_INPUT_TIMER_PERIOD_500MS)
        : EFI_UNSUPPORTED;
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        *cleanup_status_out = close_timer_event(manager, timer_event);
    }
    return status;
}

static EFI_STATUS cancel_countdown(BootManager *manager, EFI_EVENT *timer_event) {
    EFI_STATUS status;
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    status = close_timer_event(manager, timer_event);
    if (EFI_ERROR(status)) return status;
    ui_set_feedback(manager, "AUTO-BOOT CANCELLED", 0);
    manager->countdown_cancelled = 1;
    return EFI_SUCCESS;
}

static EFI_STATUS block_automatic_boot(BootManager *manager, EFI_EVENT *timer_event) {
    manager->registry.auto_boot_blocked = 1;
    manager->registry.automatic_boot = 0;
    manager->registry.force_menu = 1;
    manager->registry.menu_disabled = 0;
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    EFI_STATUS status = timer_event != 0 && *timer_event != 0
        ? close_timer_event(manager, timer_event) : EFI_SUCCESS;
    if (status != EFI_SUCCESS)
        ui_set_diagnostic(manager, "COUNTDOWN TIMER CLOSURE IS UNCERTAIN; AUTO-BOOT BLOCKED",
                          LAUNCH_OPERATION_CLOSE_EVENT, status, 1);
    return status;
}

static EFI_STATUS close_timer_event(BootManager *manager, EFI_EVENT *timer_event) {
    EFI_STATUS status;
    EFI_EVENT closing;
    if (manager == 0 || timer_event == 0 || manager->system_table == 0 ||
        manager->system_table->BootServices == 0) return EFI_INVALID_PARAMETER;
    if (manager->timer_event_close_uncertain) return EFI_ACCESS_DENIED;
    if (*timer_event == 0) return EFI_SUCCESS;
    closing = *timer_event;
    status = manager->system_table->BootServices->CloseEvent != 0
        ? manager->system_table->BootServices->CloseEvent(closing)
        : EFI_UNSUPPORTED;
    /* Consume the live reference exactly once, even when firmware reports failure. */
    *timer_event = 0;
    if (status != EFI_SUCCESS) {
        if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
        manager->timer_event_close_uncertain = 1;
        manager->uncertain_timer_event = closing;
        manager->timer_event_close_status = status;
        manager->countdown_active = 0;
        manager->remaining_ms = 0;
        manager->registry.automatic_boot = 0;
        manager->registry.auto_boot_blocked = 1;
        manager->registry.force_menu = 1;
        manager->registry.menu_disabled = 0;
    }
    return status;
}

static BOOLEAN firmware_return_resources_safe(const BootManager *manager) {
    return manager != 0 && !manager->registry.resource_ownership_uncertain &&
           manager->registry.unreleased_registry_allocation == 0 &&
           !manager->timer_event_close_uncertain && !manager->trust_state_changed &&
           !manager->event_wait_degraded &&
           initrd_firmware_return_safe() &&
           random_seed_firmware_return_safe() &&
           launch_firmware_return_safe();
}

static void update_view(BootManager *manager) {
    UINTN count = manager->registry.count;
    if (count == 0) {
        manager->selected = 0;
        manager->view_start = 0;
    } else {
        if (manager->selected >= count) manager->selected = count - 1;
        if (manager->selected < manager->view_start) manager->view_start = manager->selected;
        if (manager->selected >= manager->view_start + BOOT_VISIBLE_TARGETS)
            manager->view_start = manager->selected - BOOT_VISIBLE_TARGETS + 1;
        if (manager->view_start + BOOT_VISIBLE_TARGETS > count && count > BOOT_VISIBLE_TARGETS)
            manager->view_start = count - BOOT_VISIBLE_TARGETS;
    }
}

static void move_boot_selection(BootManager *manager, BOOLEAN down) {
    if (manager->registry.count == 0) return;
    if (down) manager->selected = (manager->selected + 1) % manager->registry.count;
    else manager->selected = (manager->selected + manager->registry.count - 1) % manager->registry.count;
    update_view(manager);
    clear_feedback(manager);
}

static void move_control_selection(BootManager *manager, BOOLEAN down) {
    if (down) manager->system_control_selected = (manager->system_control_selected + 1) % 4;
    else manager->system_control_selected = (manager->system_control_selected + 3) % 4;
    clear_feedback(manager);
}

static void refresh_registry(BootManager *manager, EFI_HANDLE image_handle,
                             BOOLEAN allow_initial_countdown, BOOLEAN preserve_selection) {
    char *selected_identity = 0;
    UINTN selected_identity_length = 0;
    EFI_STATUS status;
    if (preserve_selection && manager->selected < manager->registry.count) {
        if (manager->registry.entries == 0) {
            status = EFI_COMPROMISED_DATA;
        } else {
            status = copy_selection_identity(manager,
                &manager->registry.entries[manager->selected],
                &selected_identity, &selected_identity_length);
        }
        if (EFI_ERROR(status)) {
            manager->registry.auto_boot_blocked = 1;
            manager->registry.automatic_boot = 0;
            manager->registry.force_menu = 1;
            manager->registry.menu_disabled = 0;
            manager->countdown_active = 0;
            manager->remaining_ms = 0;
            ui_set_diagnostic(manager,
                "SELECTION IDENTITY COULD NOT BE PRESERVED; RESCAN STOPPED",
                LAUNCH_OPERATION_NONE, status, 1);
            return;
        }
    }
    status = registry_scan(image_handle, manager->system_table, &manager->registry);
    BOOLEAN scan_failed = status != EFI_SUCCESS && status != EFI_NOT_FOUND;
    EFI_STATUS scan_cleanup_status = EFI_SUCCESS;
    BOOLEAN scan_cleanup_failed = 0;
    EFI_STATUS selection_status = EFI_NOT_FOUND;
    EFI_STATUS identity_release_status = EFI_SUCCESS;
    BOOLEAN sysfail_reason_diagnostic =
        manager->registry.sysfail_reason_write_failed ||
        sysfail_handoff_blocked(&manager->registry);
    manager->selected = manager->registry.default_available
        ? manager->registry.default_index : 0;
    if (selected_identity != 0) {
        selection_status = restore_selection_identity(manager, selected_identity,
                                                      selected_identity_length);
        identity_release_status = release_transient_pool(
            manager->system_table, &manager->registry,
            (void **)&selected_identity);
        if (EFI_ERROR(identity_release_status)) {
            if (!scan_failed) status = identity_release_status;
            scan_failed = 1;
        }
    }
    scan_cleanup_status = manager->registry.scan_cleanup_status;
    scan_cleanup_failed = scan_cleanup_status != EFI_SUCCESS;
    if (!scan_failed && scan_cleanup_failed) {
        status = scan_cleanup_status;
        scan_failed = 1;
    }
    if (scan_failed) {
        manager->registry.auto_boot_blocked = 1;
        manager->registry.automatic_boot = 0;
        manager->registry.force_menu = 1;
        manager->registry.menu_disabled = 0;
        ui_set_diagnostic(manager,
            manager->registry.last_diagnostic[0] != '\0'
                ? manager->registry.last_diagnostic
                : "TARGET REGISTRY SCAN FAILED; AUTOMATIC BOOT DISABLED",
            LAUNCH_OPERATION_NONE, status, 1);
        if (scan_cleanup_failed && scan_cleanup_status != status)
            ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_RESOURCE_STATE,
                                        scan_cleanup_status);
    }
    if (sysfail_reason_diagnostic) {
        report_sysfail_reason_state(manager);
        if (scan_cleanup_failed)
            ui_set_diagnostic_tertiary(manager, LAUNCH_OPERATION_RESOURCE_STATE,
                                       scan_cleanup_status);
        else if (scan_failed && !scan_cleanup_failed)
            ui_set_diagnostic_tertiary(manager, LAUNCH_OPERATION_NONE, status);
    }
    update_view(manager);
    manager->countdown_active = allow_initial_countdown && manager->registry.default_available &&
                                manager->registry.timeout_seconds != 0 &&
                                !manager->registry.auto_boot_blocked &&
                                (manager->registry.diagnostic_kinds &
                                 BOOT_DIAGNOSTIC_KIND_BLS_DUPLICATE) == 0;
    manager->remaining_ms = manager->countdown_active
        ? manager->registry.timeout_seconds * UINT64_C(1000) : 0;
    if (manager->registry.count == 0) {
        if (!scan_failed && !sysfail_reason_diagnostic) {
            if (manager->registry.last_diagnostic[0] != '\0')
                ui_set_feedback(manager, manager->registry.last_diagnostic, 1);
            else ui_set_feedback(manager, "NO SUPPORTED TARGETS; PRESS R TO RESCAN", 1);
        }
        return;
    }
    if (scan_failed || sysfail_reason_diagnostic) return;
    if (selection_status == EFI_ACCESS_DENIED ||
        selection_status == EFI_COMPROMISED_DATA) {
        ui_set_feedback(manager,
            "PREVIOUS TARGET IDENTITY IS AMBIGUOUS; SELECT AGAIN", 1);
        return;
    }
    if (!manager->registry.default_available) {
        if (manager->registry.last_diagnostic[0] != '\0')
            ui_set_feedback(manager, manager->registry.last_diagnostic, 1);
        else ui_set_feedback(manager, "NO AVAILABLE CONFIGURED DEFAULT; AUTO-BOOT DISABLED", 0);
    } else if (manager->registry.last_diagnostic[0] != '\0') {
        ui_set_feedback(manager, manager->registry.last_diagnostic, 1);
    } else if (!allow_initial_countdown) {
        ui_set_feedback(manager, "TARGET REGISTRY RESCANNED", 0);
    }
}

static void report_launch_result(BootManager *manager, LaunchOperation operation,
                                 EFI_STATUS status, BOOLEAN start_attempted,
                                 EFI_STATUS cleanup_status,
                                 LaunchOperation cleanup_operation) {
    const char *message = "EFI OPERATION FAILED";
    BOOLEAN error = 1;
    if (start_attempted && operation == LAUNCH_OPERATION_START_IMAGE) {
        if (status == EFI_SUCCESS) {
            message = "EFI APPLICATION RETURNED TO VESPERBOOT";
            error = 0;
        } else if (status == EFI_SECURITY_VIOLATION) {
            message = "STARTIMAGE SECURITY STATUS; EXECUTION CAUSE UNCONFIRMED";
        } else if (status == EFI_INVALID_PARAMETER) {
            message = "STARTIMAGE RETURNED INVALID PARAMETER";
        } else {
            message = "APPLICATION RETURNED AN ERROR STATUS";
        }
    } else if (operation == LAUNCH_OPERATION_CHECK_IMAGE_HANDLE) {
        message = "LOADED IMAGE STATE CHECK FAILED";
    } else if (operation == LAUNCH_OPERATION_UNLOAD_IMAGE) {
        message = "UNLOADIMAGE CLEANUP FAILED";
    } else if (operation == LAUNCH_OPERATION_CLOSE_TARGET) {
        message = "TARGET FILE OR VOLUME CLOSE FAILED";
    } else if (operation == LAUNCH_OPERATION_FREE_TARGET_BUFFER) {
        message = "TARGET PREFLIGHT BUFFER RELEASE FAILED";
    } else if (operation == LAUNCH_OPERATION_FREE_LOAD_OPTIONS) {
        message = "LOAD OPTIONS CLEANUP FAILED";
    } else if (operation == LAUNCH_OPERATION_FREE_EXIT_DATA) {
        message = "EXIT DATA CLEANUP FAILED";
    } else if (operation == LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH) {
        message = "STALE BOOT COUNT PATH COULD NOT BE CLEARED; TARGET NOT LAUNCHED";
    } else if (operation == LAUNCH_OPERATION_UPDATE_BOOT_COUNTER) {
        message = "BOOT COUNTER UPDATE FAILED";
    } else if (operation == LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH) {
        message = "BOOT COUNT PATH VARIABLE WRITE FAILED";
    } else if (operation == LAUNCH_OPERATION_PREPARE_INITRD) {
        message = status == EFI_ALREADY_STARTED
            ? "EFI INITRD DEVICE PATH IS ALREADY OWNED; TARGET NOT STARTED"
            : status == EFI_MEDIA_CHANGED
                ? "BOOT RESOURCE CHANGED SINCE DISCOVERY; TARGET NOT STARTED"
                : "BOOT RESOURCE PREPARATION FAILED; TARGET NOT STARTED";
    } else if (operation == LAUNCH_OPERATION_CLEANUP_INITRD) {
        message = "INITRD PROVIDER CLEANUP FAILED; ALL FURTHER EFI TARGET LAUNCHES DISABLED";
    } else if (operation == LAUNCH_OPERATION_OPEN_TARGET && status == EFI_NOT_FOUND) {
        message = "TARGET FILE NOT FOUND";
    } else if (operation == LAUNCH_OPERATION_LOAD_IMAGE) {
        if (status == EFI_LOAD_ERROR) message = "INVALID OR CORRUPT EFI IMAGE";
        else if (status == EFI_UNSUPPORTED) message = "UNSUPPORTED EFI IMAGE TYPE";
        else if (status == EFI_ACCESS_DENIED)
            message = "FIRMWARE POLICY DENIED IMAGE LOAD; IMAGE NOT LOADED";
        else if (status == EFI_SECURITY_VIOLATION)
            message = "FIRMWARE POLICY BLOCKED IMAGE START; IMAGE NOT STARTED";
        else message = "EFI IMAGE LOAD FAILED";
    } else if (operation == LAUNCH_OPERATION_OPEN_TARGET) {
        message = "TARGET FILE OPEN FAILED";
    } else if (operation == LAUNCH_OPERATION_OPEN_VOLUME) {
        message = "EFI SOURCE VOLUME UNAVAILABLE";
    } else if (operation == LAUNCH_OPERATION_START_IMAGE) {
        message = "EFI APPLICATION EXECUTION FAILED";
    } else if (operation == LAUNCH_OPERATION_WATCHDOG) {
        message = start_attempted
            ? "UEFI WATCHDOG STATE UNCERTAIN AFTER APPLICATION RETURN"
            : "UEFI WATCHDOG COULD NOT BE SET; TARGET NOT STARTED";
    }
    if (operation == LAUNCH_OPERATION_LOAD_IMAGE &&
        EFI_ERROR(launch_resource_state())) {
        message = status == EFI_ACCESS_DENIED || status == EFI_SECURITY_VIOLATION
            ? "FIRMWARE POLICY BLOCKED IMAGE; HANDLE UNCERTAIN; FUTURE LAUNCHES BLOCKED"
            : "IMAGE HANDLE OWNERSHIP UNCERTAIN; FUTURE LAUNCHES BLOCKED";
        manager->registry.auto_boot_blocked = 1;
        manager->registry.automatic_boot = 0;
        manager->registry.force_menu = 1;
        manager->registry.menu_disabled = 0;
        manager->countdown_active = 0;
        manager->remaining_ms = 0;
    }
    ui_set_diagnostic(manager, message, operation, status, error);
    if (EFI_ERROR(cleanup_status))
        ui_set_diagnostic_secondary(manager, cleanup_operation, cleanup_status);
}

static void launch_selected(EFI_HANDLE image_handle, BootManager *manager,
                            EFI_EVENT *timer_event, BOOLEAN automatic_launch) {
    EFI_STATUS status;
    EFI_STATUS selected_status = EFI_SUCCESS, selected_clear_status = EFI_SUCCESS;
    EFI_STATUS last_booted_status = EFI_SUCCESS;
    EFI_STATUS assessment_status;
    EFI_STATUS preclear_status;
    EFI_STATUS boot_count_clear_status = EFI_SUCCESS;
    EFI_HANDLE initrd_provider_handle = 0;
    BOOLEAN start_attempted = 0;
    BOOLEAN selected_published = 0;
    BOOLEAN launch_safe = 0;
    BOOLEAN assessment_path_unresolved = 0;
    BOOLEAN assessment_preflight_failed = 0;
    BOOLEAN resource_preflight_failed = 0;
    BOOLEAN random_seed_ownership_failed = 0;
    BOOLEAN manual_launch_blocked = 0;
    LaunchOperation bli_publication_failure_operation = LAUNCH_OPERATION_NONE;
    BOOLEAN initrd_ownership_safe;
    BOOLEAN seed_ownership_safe;
    BOOLEAN image_ownership_safe;
    LaunchOperation operation = LAUNCH_OPERATION_NONE;
    LaunchOperation cleanup_operation = LAUNCH_OPERATION_NONE;
    EFI_STATUS cleanup_status = EFI_SUCCESS;
    LaunchOperation assessment_operation = LAUNCH_OPERATION_NONE;
    EFI_STATUS timer_close_status = EFI_SUCCESS;
    BootTarget *entry;
    if (manager->ui_output_status != EFI_SUCCESS)
        enter_ui_output_failure_state(manager, timer_event);
    if (sysfail_handoff_blocked(&manager->registry)) {
        EFI_STATUS close_status = block_automatic_boot(manager, timer_event);
        report_sysfail_reason_state(manager);
        if (EFI_ERROR(close_status))
            ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                        close_status);
        ui_draw(manager);
        return;
    }
    if (manager->event_wait_degraded) {
        ui_set_diagnostic(manager,
            "TARGET LAUNCH BLOCKED IN DEGRADED EVENT-WAIT FAILURE STATE",
            manager->input_service_failure_operation,
            manager->input_service_failure_status, 1);
        ui_draw(manager);
        return;
    }
    if (manager->watchdog_state_uncertain) {
        ui_set_diagnostic(manager,
            "UEFI WATCHDOG STATE UNCERTAIN; TARGET LAUNCH BLOCKED",
            LAUNCH_OPERATION_WATCHDOG, manager->watchdog_state_status, 1);
        ui_draw(manager);
        return;
    }
    if (manager->registry.resource_ownership_uncertain) {
        EFI_STATUS close_status = block_automatic_boot(manager, timer_event);
        ui_set_diagnostic(manager,
            "REGISTRY RESOURCE OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED",
            LAUNCH_OPERATION_NONE, EFI_ACCESS_DENIED, 1);
        if (close_status != EFI_SUCCESS)
            ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_NONE, close_status);
        ui_draw(manager);
        return;
    }
    if (manager->timer_event_close_uncertain) {
        ui_set_diagnostic(manager,
            "TIMER EVENT OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED",
            LAUNCH_OPERATION_NONE, manager->timer_event_close_status, 1);
        ui_draw(manager);
        return;
    }
    initrd_ownership_safe = initrd_firmware_return_safe();
    seed_ownership_safe = random_seed_firmware_return_safe();
    image_ownership_safe = launch_firmware_return_safe();
    if (!initrd_ownership_safe || !seed_ownership_safe || !image_ownership_safe) {
        EFI_STATUS close_status = block_automatic_boot(manager, timer_event);
        const char *message = !initrd_ownership_safe
            ? "INITRD OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED"
            : !seed_ownership_safe
                ? "RANDOM-SEED OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED"
                : "IMAGE OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED";
        ui_set_diagnostic(manager, message, LAUNCH_OPERATION_NONE,
                          EFI_ACCESS_DENIED, 1);
        if (close_status != EFI_SUCCESS)
            ui_set_diagnostic_secondary(manager, LAUNCH_OPERATION_NONE,
                                      close_status);
        ui_draw(manager);
        return;
    }
    if (manager->trust_state_changed) {
        status = block_automatic_boot(manager, timer_event);
        if (EFI_ERROR(status)) {
            ui_set_diagnostic(manager, "TIMER EVENT CLOSURE IS UNCERTAIN; BOOT BLOCKED",
                              LAUNCH_OPERATION_NONE, status, 1);
            ui_draw(manager);
            return;
        }
        ui_set_feedback(manager,
            "FIRMWARE TRUST STATE CHANGED OR IS UNCERTAIN; BOOT IS BLOCKED; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (automatic_launch && manager->registry.auto_boot_blocked) {
        status = block_automatic_boot(manager, timer_event);
        if (EFI_ERROR(status)) {
            ui_set_diagnostic(manager, "TIMER EVENT CLOSURE IS UNCERTAIN; BOOT BLOCKED",
                              LAUNCH_OPERATION_NONE, status, 1);
            ui_draw(manager);
            return;
        }
        ui_set_feedback(manager,
            "AUTO-BOOT BLOCKED BY SAFETY CHECK; MANUAL SELECTION REMAINS AVAILABLE", 1);
        ui_draw(manager);
        return;
    }
    if (manager->registry.count == 0 || manager->selected >= manager->registry.count) {
        ui_set_feedback(manager, "NO BOOT TARGET IS AVAILABLE", 1);
        ui_draw(manager);
        return;
    }
    entry = &manager->registry.entries[manager->selected];
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    status = close_timer_event(manager, timer_event);
    if (EFI_ERROR(status)) {
        ui_set_diagnostic(manager,
            "COUNTDOWN TIMER CLOSURE IS UNCERTAIN; TARGET NOT LAUNCHED",
            LAUNCH_OPERATION_NONE, status, 1);
        ui_draw(manager);
        return;
    }
    /* Clear the previous volatile selection before counters or other target state
     * can change. If the new target has an ambiguous BLI ID, there will be no
     * replacement value, so retaining an older ID would misidentify this boot. */
    preclear_status = bli_clear_selected(manager->system_table);
    if (EFI_ERROR(preclear_status)) {
        launch_safe = 0;
        manager->registry.auto_boot_blocked = 1;
        manager->registry.automatic_boot = 0;
        manager->registry.force_menu = 1;
        manager->registry.menu_disabled = 0;
        assessment_status = preclear_status;
        assessment_operation = LAUNCH_OPERATION_PUBLISH_SELECTED;
        status = preclear_status;
        operation = LAUNCH_OPERATION_PUBLISH_SELECTED;
        selected_clear_status = preclear_status;
    } else {
        status = image_launch_preflight(image_handle, manager->system_table, entry,
                                        &initrd_provider_handle,
                                        &operation, &cleanup_status,
                                        &cleanup_operation);
        if (EFI_ERROR(status)) {
            resource_preflight_failed = 1;
            assessment_status = status;
            assessment_operation = operation;
            /* Uncertain launch resources block manual and automatic retries. */
            if (operation == LAUNCH_OPERATION_CLEANUP_INITRD ||
                operation == LAUNCH_OPERATION_RANDOM_SEED ||
                EFI_ERROR(initrd_launch_state()) ||
                EFI_ERROR(launch_resource_state()))
                manual_launch_blocked = 1;
        } else {
            operation = LAUNCH_OPERATION_NONE;
            assessment_status = boot_assessment_prepare(image_handle,
                                                        manager->system_table, entry,
                                                        &manager->registry, &launch_safe,
                                                        &assessment_path_unresolved,
                                                        &assessment_operation);
            assessment_preflight_failed = EFI_ERROR(assessment_status) && assessment_path_unresolved;
            manual_launch_blocked = !launch_safe &&
                assessment_operation == LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH;
            if (EFI_ERROR(launch_resource_state())) manual_launch_blocked = 1;
            if (!launch_safe && (automatic_launch || manual_launch_blocked)) {
                status = assessment_status;
                operation = assessment_operation;
                start_attempted = 0;
                selected_clear_status = EFI_SUCCESS;
            } else {
                selected_status = bli_publish_selected(manager->system_table, &manager->registry, entry,
                                                        &selected_published);
                EFI_STATUS bli_resource_status = launch_resource_state();
                if (!EFI_ERROR(bli_resource_status)) {
                    last_booted_status = bli_publish_last_booted(
                        manager->system_table, &manager->registry, entry);
                    bli_resource_status = launch_resource_state();
                }
                if (EFI_ERROR(bli_resource_status)) {
                    launch_safe = 0;
                    manual_launch_blocked = 1;
                    if (EFI_ERROR(selected_status)) {
                        bli_publication_failure_operation =
                            LAUNCH_OPERATION_PUBLISH_SELECTED;
                        assessment_status = selected_status;
                    } else if (EFI_ERROR(last_booted_status)) {
                        bli_publication_failure_operation =
                            LAUNCH_OPERATION_PUBLISH_LAST_BOOTED;
                        assessment_status = last_booted_status;
                    } else {
                        assessment_status = bli_resource_status;
                    }
                    assessment_operation =
                        bli_publication_failure_operation != LAUNCH_OPERATION_NONE
                            ? bli_publication_failure_operation
                            : LAUNCH_OPERATION_RESOURCE_STATE;
                    status = assessment_status;
                    operation = LAUNCH_OPERATION_RESOURCE_STATE;
                    start_attempted = 0;
                    selected_clear_status = bli_clear_selected(
                        manager->system_table);
                } else {
                    if (assessment_preflight_failed) {
                        ui_set_diagnostic(manager,
                            "MANUAL BOOT WILL CONTINUE WITHOUT COUNTER TRACKING; ASSESSMENT PATH IS NOT SAFE",
                            LAUNCH_OPERATION_UPDATE_BOOT_COUNTER, assessment_status, 1);
                        ui_draw(manager);
                    } else if (!launch_safe) {
                        ui_set_diagnostic(manager,
                            "MANUAL BOOT WILL CONTINUE WITHOUT COUNTER TRACKING AFTER A SAFETY FAILURE",
                            assessment_operation, assessment_status, 1);
                        ui_draw(manager);
                    } else if (EFI_ERROR(assessment_status)) {
                        ui_set_diagnostic(manager,
                            "COUNTER UPDATE FAILED BEFORE MUTATION; BOOT WILL CONTINUE WITHOUT ASSESSMENT",
                            assessment_operation, assessment_status, 1);
                        ui_draw(manager);
                    }
                    if (entry->is_linux_kernel || entry->is_uki) {
                        EFI_STATUS seed_cleanup_status = EFI_SUCCESS;
                        EFI_STATUS seed_status = random_seed_process(
                            manager->system_table, &seed_cleanup_status);
                        if (EFI_ERROR(seed_status)) {
                            ui_set_diagnostic(manager,
                                "EARLY ENTROPY UPDATE FAILED; RESOURCE CLEANUP STATUS SHOWN WHEN NEEDED",
                                LAUNCH_OPERATION_RANDOM_SEED, seed_status, 0);
                            if (EFI_ERROR(seed_cleanup_status))
                                ui_set_diagnostic_secondary(manager,
                                    LAUNCH_OPERATION_RESOURCE_STATE, seed_cleanup_status);
                            ui_draw(manager);
                        }
                        EFI_STATUS seed_state = random_seed_launch_state();
                        if (EFI_ERROR(seed_state)) {
                            /* Entropy unavailability is nonfatal, but uncertain
                             * seed-table ownership is not. Assessment may
                             * already have renamed and published this attempt. */
                            random_seed_ownership_failed = 1;
                            launch_safe = 0;
                            manual_launch_blocked = 1;
                            assessment_status = seed_state;
                            assessment_operation = LAUNCH_OPERATION_RANDOM_SEED;
                            status = seed_state;
                            operation = LAUNCH_OPERATION_RANDOM_SEED;
                        }
                    }
                    if (!random_seed_ownership_failed) {
                        status = image_launch(image_handle, manager->system_table, entry,
                                              initrd_provider_handle,
                                              &start_attempted, &operation,
                                              &cleanup_status, &cleanup_operation);
                        initrd_provider_handle = 0;
                        EFI_STATUS watchdog_state = launch_watchdog_state();
                        if (EFI_ERROR(watchdog_state)) {
                            manager->watchdog_state_uncertain = 1;
                            manager->watchdog_state_status = watchdog_state;
                        }
                        if (operation == LAUNCH_OPERATION_WATCHDOG ||
                            EFI_ERROR(launch_resource_state()) ||
                            (entry->has_unmanaged_initrd_option &&
                             operation == LAUNCH_OPERATION_PREPARE_INITRD)) {
                            manager->registry.auto_boot_blocked = 1;
                            manager->registry.automatic_boot = 0;
                            manager->registry.force_menu = 1;
                            manager->registry.menu_disabled = 0;
                        }
                        if (operation == LAUNCH_OPERATION_CLEANUP_INITRD) {
                            manager->registry.auto_boot_blocked = 1;
                            manager->registry.automatic_boot = 0;
                            manager->registry.force_menu = 1;
                            manager->registry.menu_disabled = 0;
                        }
                        /* Both BLI target values describe the current launch only. An EFI
                         * application that returns is not a successful OS boot, so never
                         * leave its boot-count path for a later, unrelated transition. */
                        boot_count_clear_status = boot_assessment_clear(manager->system_table);
                        selected_clear_status = bli_clear_selected(manager->system_table);
                    }
                }
            }
        }
    }
    if (!launch_safe && (automatic_launch || manual_launch_blocked)) {
        if (initrd_provider_handle != 0) {
            EFI_STATUS release_status = initrd_release(
                manager->system_table, initrd_provider_handle);
            initrd_provider_handle = 0;
            if (EFI_ERROR(release_status)) {
                status = release_status;
                operation = LAUNCH_OPERATION_CLEANUP_INITRD;
                manager->registry.auto_boot_blocked = 1;
                manager->registry.automatic_boot = 0;
                manager->registry.force_menu = 1;
                manager->registry.menu_disabled = 0;
            }
        }
        if (random_seed_ownership_failed) {
            boot_count_clear_status = boot_assessment_clear(manager->system_table);
            selected_clear_status = bli_clear_selected(manager->system_table);
            if (EFI_ERROR(boot_count_clear_status)) {
                status = boot_count_clear_status;
                operation = LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH;
            } else if (EFI_ERROR(selected_clear_status)) {
                status = selected_clear_status;
                operation = LAUNCH_OPERATION_PUBLISH_SELECTED;
            }
        }
        EFI_STATUS block_status = block_automatic_boot(manager, timer_event);
        if (timer_close_status == EFI_SUCCESS) timer_close_status = block_status;
        EFI_STATUS launch_state_status = launch_resource_state();
        BOOLEAN launch_state_uncertain = EFI_ERROR(launch_state_status);
        const char *message = random_seed_ownership_failed
            ? "RANDOM-SEED OWNERSHIP IS UNCERTAIN; TARGET NOT LAUNCHED; RESTART OR SHUTDOWN REQUIRED"
            : launch_state_uncertain
            ? "LAUNCH SAFETY STATE IS UNCERTAIN; TARGET NOT LAUNCHED; RESTART OR SHUTDOWN REQUIRED"
            : resource_preflight_failed
            ? "TARGET RESOURCE PREFLIGHT FAILED; NO COUNTER WAS CHANGED AND TARGET WAS NOT LAUNCHED"
            : assessment_path_unresolved
            ? "AUTO-BOOT PAUSED: ASSESSMENT PATH IS NOT SAFE; PRESS ENTER TO BOOT MANUALLY WITHOUT COUNTER TRACKING"
            : assessment_operation == LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH
                ? "STALE BOOT ASSESSMENT STATE COULD NOT BE CLEARED; TARGET NOT LAUNCHED"
                : assessment_operation == LAUNCH_OPERATION_PUBLISH_BOOT_COUNT_PATH
                    ? "AUTO-BOOT PAUSED: COUNTER WAS UPDATED BUT ASSESSMENT STATE IS INCOMPLETE; PRESS ENTER TO BOOT MANUALLY"
                    : "AUTO-BOOT PAUSED: BOOT ASSESSMENT FAILED AFTER A COUNTER CHANGE; PRESS ENTER TO BOOT MANUALLY";
        ui_set_diagnostic(manager, message,
            launch_state_uncertain && !random_seed_ownership_failed
                ? (bli_publication_failure_operation != LAUNCH_OPERATION_NONE
                    ? bli_publication_failure_operation
                    : LAUNCH_OPERATION_RESOURCE_STATE)
                : assessment_operation,
            launch_state_uncertain && !random_seed_ownership_failed
                ? (bli_publication_failure_operation != LAUNCH_OPERATION_NONE
                    ? assessment_status : launch_state_status)
                : assessment_status, 1);
        if (launch_state_uncertain && !random_seed_ownership_failed &&
            EFI_ERROR(manager->registry.scan_cleanup_status) &&
            manager->registry.scan_cleanup_status != manager->feedback_status)
            ui_set_diagnostic_secondary(manager,
                LAUNCH_OPERATION_RESOURCE_STATE,
                manager->registry.scan_cleanup_status);
        if (timer_close_status != EFI_SUCCESS) {
            EFI_STATUS original_status = assessment_status;
            LaunchOperation original_operation = assessment_operation;
            ui_set_diagnostic(manager,
                "COUNTDOWN TIMER CLOSURE IS UNCERTAIN; TARGET NOT LAUNCHED",
                LAUNCH_OPERATION_NONE, timer_close_status, 1);
            if (EFI_ERROR(original_status))
                ui_set_diagnostic_secondary(manager, original_operation, original_status);
        }
        if (EFI_ERROR(cleanup_status)) {
            if (timer_close_status != EFI_SUCCESS) {
                if (cleanup_status != assessment_status ||
                    cleanup_operation != assessment_operation)
                    ui_set_diagnostic_tertiary(manager, cleanup_operation,
                                               cleanup_status);
            } else if (launch_state_uncertain && !random_seed_ownership_failed &&
                       EFI_ERROR(assessment_status)) {
                ui_set_diagnostic_secondary(manager, assessment_operation,
                                            assessment_status);
                if (cleanup_status != assessment_status ||
                    cleanup_operation != assessment_operation)
                    ui_set_diagnostic_tertiary(manager, cleanup_operation,
                                               cleanup_status);
            } else if (cleanup_status != manager->feedback_status ||
                       cleanup_operation != manager->feedback_operation) {
                ui_set_diagnostic_secondary(manager, cleanup_operation,
                                            cleanup_status);
            }
        }
        if (EFI_ERROR(selected_clear_status) &&
            selected_clear_status != manager->feedback_status &&
            (!manager->feedback_secondary_status_valid ||
             selected_clear_status != manager->feedback_secondary_status)) {
            if (!manager->feedback_secondary_status_valid)
                ui_set_diagnostic_secondary(manager,
                    LAUNCH_OPERATION_PUBLISH_SELECTED, selected_clear_status);
            else if (!manager->feedback_tertiary_status_valid)
                ui_set_diagnostic_tertiary(manager,
                    LAUNCH_OPERATION_PUBLISH_SELECTED, selected_clear_status);
        }
        ui_draw(manager);
        return;
    }
    /* The one-shot was consumed for this menu run; retain no stale launch policy. */
    manager->registry.loader_variable_oneshot = "";
    refresh_registry(manager, image_handle, 0, 1);
    if (EFI_ERROR(boot_count_clear_status)) {
        EFI_STATUS block_status = block_automatic_boot(manager, timer_event);
        if (timer_close_status == EFI_SUCCESS) timer_close_status = block_status;
    }
    update_view(manager);
    ui_initialize(manager);
    report_launch_result(manager, operation, status, start_attempted,
                         cleanup_status, cleanup_operation);
    if (manager->registry.auto_boot_blocked) {
        EFI_STATUS block_status = block_automatic_boot(manager, timer_event);
        if (timer_close_status == EFI_SUCCESS) timer_close_status = block_status;
    }
    if (EFI_ERROR(preclear_status))
        ui_set_diagnostic(manager, "STALE LOADERENTRYSELECTED COULD NOT BE CLEARED; TARGET NOT LAUNCHED",
                          LAUNCH_OPERATION_PUBLISH_SELECTED, preclear_status, 1);
    else if (resource_preflight_failed)
        ui_set_diagnostic(manager,
            "TARGET RESOURCE PREFLIGHT FAILED; NO COUNTER WAS CHANGED AND TARGET WAS NOT LAUNCHED",
            operation, status, 1);
    else if (EFI_ERROR(boot_count_clear_status))
        ui_set_diagnostic(manager, "RETURNED TARGET; LOADERBOOTCOUNTPATH CLEAR FAILED; AUTO-BOOT BLOCKED",
                          LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH, boot_count_clear_status, 1);
    else if (EFI_ERROR(selected_status))
        ui_set_diagnostic(manager, "BOOT TARGET SELECTED; BLI STATE WRITE FAILED",
                          LAUNCH_OPERATION_PUBLISH_SELECTED, selected_status, 1);
    else if (EFI_ERROR(last_booted_status))
        ui_set_diagnostic(manager, "BOOT TARGET SELECTED; SAVED STATE WRITE FAILED",
                          LAUNCH_OPERATION_PUBLISH_LAST_BOOTED, last_booted_status, 1);
    else if (EFI_ERROR(selected_clear_status))
        ui_set_diagnostic(manager, "RETURNED TARGET; LOADERENTRYSELECTED CLEAR FAILED",
                          LAUNCH_OPERATION_PUBLISH_SELECTED, selected_clear_status, 1);
    else if (EFI_ERROR(assessment_status) && launch_safe && status == EFI_SUCCESS)
        ui_set_diagnostic(manager, "TARGET RETURNED; BOOT ASSESSMENT UPDATE FAILED",
                          assessment_operation, assessment_status, 1);
    else if (EFI_ERROR(assessment_status) && !launch_safe)
        ui_set_diagnostic(manager, "TARGET RETURNED AFTER MANUAL BOOT WITHOUT SAFE ASSESSMENT TRACKING",
                          assessment_operation, assessment_status, 1);
    else if (status == EFI_SUCCESS && selected_published)
        ui_set_feedback(manager,
                        "EFI APPLICATION RETURNED TO VESPERBOOT; CURRENT BLI SELECTION CLEARED", 0);
    else if (status == EFI_SUCCESS && !selected_published)
        ui_set_feedback(manager, "TARGET HAS NO UNIQUE BLI ID; STALE SELECTION STATE CLEARED", 1);
    if (timer_close_status != EFI_SUCCESS) {
        ui_set_diagnostic(manager,
            "COUNTDOWN TIMER CLOSURE IS UNCERTAIN; AUTO-BOOT BLOCKED",
            LAUNCH_OPERATION_NONE, timer_close_status, 1);
        if (EFI_ERROR(status))
            ui_set_diagnostic_secondary(manager, operation, status);
    }
    if (EFI_ERROR(cleanup_status)) {
        if (timer_close_status != EFI_SUCCESS) {
            if (cleanup_status != status || cleanup_operation != operation)
                ui_set_diagnostic_tertiary(manager, cleanup_operation,
                                           cleanup_status);
        } else if (cleanup_status != manager->feedback_status ||
                   cleanup_operation != manager->feedback_operation) {
            ui_set_diagnostic_secondary(manager, cleanup_operation,
                                        cleanup_status);
        }
    }
    ui_draw(manager);
}

static void return_to_firmware(BootManager *manager) {
    if (manager->watchdog_state_uncertain) {
        ui_set_diagnostic(manager,
            "FIRMWARE RETURN BLOCKED: UEFI WATCHDOG STATE IS UNCERTAIN; USE RESTART OR SHUTDOWN",
            LAUNCH_OPERATION_WATCHDOG, manager->watchdog_state_status, 1);
        ui_draw(manager);
        return;
    }
    if (manager->trust_state_changed) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED AFTER A TRUST-DATABASE OPERATION; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (manager->event_wait_degraded) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED IN DEGRADED EVENT-WAIT FAILURE STATE; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (manager->timer_event_close_uncertain) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: TIMER EVENT CLOSURE IS UNCERTAIN; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (manager->registry.resource_ownership_uncertain) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: REGISTRY OR RENDERING RESOURCE OWNERSHIP IS UNCERTAIN",
            1);
        ui_draw(manager);
        return;
    }
    if (!initrd_firmware_return_safe()) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: INITRD PROVIDER MAY STILL REFERENCE VESPERBOOT; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (!random_seed_firmware_return_safe()) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: RANDOM-SEED RESOURCE OWNERSHIP IS UNCERTAIN; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    if (!launch_firmware_return_safe()) {
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: IMAGE OR RESOURCE OWNERSHIP IS UNCERTAIN; USE RESTART OR SHUTDOWN",
            1);
        ui_draw(manager);
        return;
    }
    manager->firmware_return_requested = 1;
}

static void perform_reset(BootManager *manager, EFI_EVENT *timer_event,
                          BOOLEAN retain_timer_event) {
    EFI_RESET_TYPE reset_type;
    const char *operation;
    EFI_RESET_SYSTEM reset_system;
    EFI_STATUS timer_status;
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART) {
        reset_type = EfiResetCold;
        operation = "FIRMWARE RESTART REQUEST RETURNED";
    } else {
        reset_type = EfiResetShutdown;
        operation = "FIRMWARE SHUTDOWN REQUEST RETURNED";
    }
    if (reset_type == EfiResetCold && sysfail_handoff_blocked(&manager->registry)) {
        manager->ui_mode = UI_MODE_BOOT_MENU;
        manager->system_control_selected = 0;
        report_sysfail_reason_state(manager);
        ui_draw(manager);
        return;
    }
    manager->countdown_active = 0;
    manager->remaining_ms = 0;
    manager->countdown_cancelled = 0;
    timer_status = retain_timer_event ? EFI_SUCCESS :
        close_timer_event(manager, timer_event);
    reset_system = manager->system_table->RuntimeServices != 0
                       ? manager->system_table->RuntimeServices->ResetSystem : 0;
    if (reset_system == 0) {
        manager->ui_mode = sysfail_handoff_blocked(&manager->registry)
            ? UI_MODE_BOOT_MENU : UI_MODE_SYSTEM_CONTROLS;
        if (sysfail_handoff_blocked(&manager->registry) &&
            reset_type == EfiResetShutdown)
            report_blocked_shutdown(manager, 1);
        else if (manager->watchdog_state_uncertain)
            ui_set_diagnostic(manager,
                "UEFI RESET SERVICE UNAVAILABLE; WATCHDOG STATE IS UNCERTAIN",
                LAUNCH_OPERATION_WATCHDOG, manager->watchdog_state_status, 1);
        else if (manager->timer_event_close_uncertain)
            ui_set_diagnostic(manager, "UEFI RESET SERVICE UNAVAILABLE; TIMER EVENT OWNERSHIP IS UNCERTAIN",
                              LAUNCH_OPERATION_NONE, manager->timer_event_close_status, 1);
        else if (manager->event_wait_degraded)
            ui_set_diagnostic(manager, "UEFI RESET SERVICE UNAVAILABLE; SAFE FAILURE STATE REMAINS",
                              manager->input_service_failure_operation,
                              manager->input_service_failure_status, 1);
        else if (EFI_ERROR(timer_status))
            ui_set_diagnostic(manager, "TIMER CLOSURE AND UEFI RESET SERVICE FAILED",
                              LAUNCH_OPERATION_NONE, timer_status, 1);
        else
            ui_set_feedback(manager, "UEFI RESET SERVICE IS UNAVAILABLE", 1);
        ui_draw(manager);
        return;
    }
    reset_system(reset_type, EFI_SUCCESS, 0, 0);
    manager->ui_mode = sysfail_handoff_blocked(&manager->registry)
        ? UI_MODE_BOOT_MENU : UI_MODE_SYSTEM_CONTROLS;
    if (sysfail_handoff_blocked(&manager->registry) &&
        reset_type == EfiResetShutdown)
        report_blocked_shutdown(manager, 0);
    else if (manager->timer_event_close_uncertain)
        ui_set_diagnostic(manager, "RESET REQUEST RETURNED; TIMER EVENT OWNERSHIP IS UNCERTAIN",
                          LAUNCH_OPERATION_NONE, manager->timer_event_close_status, 1);
    else if (manager->watchdog_state_uncertain)
        ui_set_diagnostic(manager, "RESET REQUEST RETURNED; UEFI WATCHDOG STATE IS UNCERTAIN",
                          LAUNCH_OPERATION_WATCHDOG, manager->watchdog_state_status, 1);
    else if (manager->event_wait_degraded)
        ui_set_diagnostic(manager, "RESET REQUEST RETURNED; SAFE FAILURE STATE REMAINS",
                          manager->input_service_failure_operation,
                          manager->input_service_failure_status, 1);
    else if (EFI_ERROR(timer_status))
        ui_set_diagnostic(manager, "RESET REQUEST RETURNED; TIMER EVENT CLOSURE IS UNCERTAIN",
                          LAUNCH_OPERATION_NONE, timer_status, 1);
    else
        ui_set_feedback(manager, operation, 1);
    ui_draw(manager);
}

static BOOLEAN handle_degraded_key(BootManager *manager, EFI_EVENT *timer_event,
                                   EFI_INPUT_KEY key) {
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        if (key.UnicodeChar == 's' || key.UnicodeChar == 'S') {
            manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
            manager->system_control_selected = 0;
        }
        return 0;
    }
    if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        if (manager->system_control_selected > 1)
            manager->system_control_selected = 0;
        if (key_is_escape(key)) {
            manager->ui_mode = UI_MODE_BOOT_MENU;
            return 0;
        }
        if (key.ScanCode == EFI_SCAN_UP || key.ScanCode == EFI_SCAN_DOWN) {
            manager->system_control_selected = 1 - manager->system_control_selected;
            return 0;
        }
        if (key.UnicodeChar == '\r' || key.UnicodeChar == '\n')
            manager->ui_mode = manager->system_control_selected == 0
                ? UI_MODE_CONFIRM_RESTART : UI_MODE_CONFIRM_SHUTDOWN;
        return 0;
    }
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART ||
        manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        if (key.UnicodeChar == 'y' || key.UnicodeChar == 'Y') {
            perform_reset(manager, timer_event, 1);
            return 1;
        } else if (key.UnicodeChar == 'n' || key.UnicodeChar == 'N' || key_is_escape(key)) {
            manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
            manager->system_control_selected = 0;
        }
        return 0;
    }
    manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
    manager->system_control_selected = 0;
    return 0;
}

static EFI_STATUS wait_for_hidden_menu_key(BootManager *manager, BOOLEAN *menu_requested,
                                           EFI_STATUS *cleanup_status_out) {
    EFI_EVENT timer_event = 0;
    EFI_EVENT created_event = 0;
    EFI_EVENT events[4];
    UINTN event_index = 0;
    UINTN simple_pointer_index = EVENT_INDEX_NONE;
    UINTN absolute_pointer_index = EVENT_INDEX_NONE;
    EFI_STATUS status, cleanup_status;
    EFI_INPUT_KEY ignored_key = {0};
    if (manager == 0 || menu_requested == 0 || cleanup_status_out == 0 ||
        manager->system_table == 0 || manager->system_table->BootServices == 0 ||
        manager->system_table->ConIn == 0 || manager->system_table->ConIn->WaitForKey == 0)
        return EFI_INVALID_PARAMETER;
    *menu_requested = 0;
    *cleanup_status_out = EFI_SUCCESS;
    status = manager->system_table->BootServices->CreateEvent != 0
        ? manager->system_table->BootServices->CreateEvent(
            EVT_TIMER, TPL_APPLICATION, 0, 0, &created_event)
        : EFI_UNSUPPORTED;
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (created_event == 0) return EFI_DEVICE_ERROR;
    timer_event = created_event;
    status = manager->system_table->BootServices->SetTimer != 0
        ? manager->system_table->BootServices->SetTimer(
            timer_event, TIMER_RELATIVE, TIMER_TICK_100MS)
        : EFI_UNSUPPORTED;
    if (status == EFI_SUCCESS) {
        for (;;) {
            UINTN event_count = 0;
            events[event_count++] = manager->system_table->ConIn->WaitForKey;
            events[event_count++] = timer_event;
            simple_pointer_index = EVENT_INDEX_NONE;
            absolute_pointer_index = EVENT_INDEX_NONE;
            UINTN first_pointer_index = event_count;
            if (manager->simple_pointer_enabled && manager->simple_pointer != 0) {
                simple_pointer_index = append_pointer_event(events, &event_count,
                    first_pointer_index, manager->simple_pointer->WaitForInput);
            }
            if (manager->absolute_pointer_enabled && manager->absolute_pointer != 0) {
                absolute_pointer_index = append_pointer_event(events, &event_count,
                    first_pointer_index, manager->absolute_pointer->WaitForInput);
            }
            event_index = 0;
            status = manager->system_table->BootServices->WaitForEvent != 0
                ? manager->system_table->BootServices->WaitForEvent(
                    event_count, events, &event_index)
                : EFI_UNSUPPORTED;
            status = normalize_event_wait_status(status, event_index, event_count);
            if (status != EFI_SUCCESS || event_index == 1) break;
            if (event_index == 0) {
                *menu_requested = 1;
                /* The opening keystroke reveals the menu; it must not activate an entry. */
                status = manager->system_table->ConIn->ReadKeyStroke(
                    manager->system_table->ConIn, &ignored_key);
                if (status == EFI_NOT_READY) status = EFI_SUCCESS;
                else if (status != EFI_SUCCESS && !EFI_ERROR(status))
                    status = EFI_DEVICE_ERROR;
                break;
            }
            if (event_index == simple_pointer_index ||
                event_index == absolute_pointer_index) {
                EFI_STATUS simple_status = EFI_NOT_FOUND;
                EFI_STATUS absolute_status = EFI_NOT_FOUND;
                if (event_index == simple_pointer_index) {
                    EFI_INPUT_KEY ignored_pointer_key = {0};
                    BOOLEAN ignored_pointer_activation = 0;
                    simple_status = ui_pointer_read(manager, 0,
                        &ignored_pointer_key, &ignored_pointer_activation);
                }
                if (event_index == absolute_pointer_index) {
                    EFI_INPUT_KEY ignored_pointer_key = {0};
                    BOOLEAN ignored_pointer_activation = 0;
                    absolute_status = ui_pointer_read(manager, 1,
                        &ignored_pointer_key, &ignored_pointer_activation);
                }
                if (simple_status == EFI_SUCCESS || absolute_status == EFI_SUCCESS) {
                    status = EFI_SUCCESS;
                } else if ((simple_status == EFI_NOT_READY ||
                            simple_status == EFI_NOT_FOUND) &&
                           (absolute_status == EFI_NOT_READY ||
                            absolute_status == EFI_NOT_FOUND)) {
                    continue;
                } else {
                    status = EFI_ERROR(simple_status) &&
                             simple_status != EFI_NOT_FOUND &&
                             simple_status != EFI_NOT_READY
                        ? simple_status : absolute_status;
                }
                if (simple_status == EFI_SUCCESS || absolute_status == EFI_SUCCESS) {
                    /* Any pointer activity reveals the menu; it never activates an item here. */
                    *menu_requested = 1;
                    status = EFI_SUCCESS;
                    break;
                }
                ui_set_diagnostic(manager,
                    "POINTER INPUT FAILED; AUTOMATIC BOOT CANCELLED; KEYBOARD INPUT REMAINS AVAILABLE",
                    LAUNCH_OPERATION_NONE, status, 1);
                *menu_requested = 1;
                status = EFI_SUCCESS;
                break;
            }
            status = EFI_DEVICE_ERROR;
            break;
        }
    }
    cleanup_status = close_timer_event(manager, &timer_event);
    if (status == EFI_SUCCESS && cleanup_status != EFI_SUCCESS) status = cleanup_status;
    else if (status != EFI_SUCCESS && cleanup_status != EFI_SUCCESS)
        *cleanup_status_out = cleanup_status;
    if (status != EFI_SUCCESS) return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    return EFI_SUCCESS;
}

static void rescan_targets(EFI_HANDLE image_handle, BootManager *manager, EFI_EVENT *timer_event) {
    EFI_STATUS status = manager->countdown_active
        ? cancel_countdown(manager, timer_event)
        : close_timer_event(manager, timer_event);
    if (status != EFI_SUCCESS) {
        ui_set_diagnostic(manager, "TIMER EVENT CLOSURE IS UNCERTAIN; RESCAN STOPPED",
                          LAUNCH_OPERATION_NONE, status, 1);
        ui_draw(manager);
        return;
    }
    refresh_registry(manager, image_handle, 0, 1);
    ui_draw(manager);
}

static void show_enrollment(BootManager *manager, EFI_HANDLE image_handle) {
    EFI_STATUS status;
    if (manager->trust_state_changed) {
        manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
        ui_set_feedback(manager,
            "A TRUST-DATABASE OPERATION ALREADY OCCURRED; NO AUTOMATIC OR REPEATED ENROLLMENT IS ALLOWED",
            1);
        ui_draw(manager);
        return;
    }
    status = secure_boot_enrollment_discover(image_handle, manager->system_table,
                                              &manager->registry,
                                              &manager->enrollment);
    if (EFI_ERROR(status)) {
        manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
        manager->system_control_selected = 3;
        ui_set_feedback(manager, manager->enrollment.status_text, 1);
        ui_draw(manager);
        return;
    }
    if (manager->enrollment.key_set_count != 0)
        (void)secure_boot_enrollment_select_key_set(&manager->enrollment, 0);
    manager->ui_mode = UI_MODE_ENROLLMENT_LIST;
    if (manager->registry.secure_boot_enroll_policy == SECURE_BOOT_ENROLL_POLICY_OFF)
        ui_set_feedback(manager, "ENROLLMENT POLICY IS OFF; SET secure-boot-enroll=manual TO ENABLE OWNER REVIEW", 1);
    else if (manager->registry.secure_boot_enroll_policy != SECURE_BOOT_ENROLL_POLICY_MANUAL)
        ui_set_feedback(manager, "CONFIGURED AUTOMATIC ENROLLMENT MODE IS RECOGNIZED BUT UNSUPPORTED", 1);
    else
        ui_set_feedback(manager, manager->enrollment.status_text,
                        manager->enrollment.key_set_count == 0);
    ui_draw(manager);
}

static void cancel_enrollment(BootManager *manager) {
    EFI_STATUS cleanup_status = secure_boot_enrollment_release(
        manager->system_table, &manager->enrollment, 0);
    manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
    manager->system_control_selected = 3;
    if (EFI_ERROR(cleanup_status))
        ui_set_feedback(manager, "ENROLLMENT CLEANUP FAILED; ALLOCATION OWNERSHIP RETAINED", 1);
    else
        ui_set_feedback(manager, "ENROLLMENT CANCELLED; NO TRUST-DATABASE WRITES WERE ISSUED", 0);
    ui_draw(manager);
}

static void confirm_enrollment(BootManager *manager) {
    EFI_STATUS status;
    status = secure_boot_enrollment_execute(manager->system_table, &manager->enrollment,
        manager->registry.secure_boot_enroll_policy,
        manager->registry.secure_boot_enroll_action,
        sysfail_handoff_blocked(&manager->registry), 1);
    manager->trust_state_changed = manager->enrollment.result.persistent_changes ||
        manager->enrollment.result.resulting_state_uncertain;
    if (manager->trust_state_changed) {
        manager->registry.auto_boot_blocked = 1;
        manager->registry.automatic_boot = 0;
        manager->registry.force_menu = 1;
        manager->registry.menu_disabled = 0;
        manager->countdown_active = 0;
        manager->remaining_ms = 0;
        (void)firmware_read_secure_boot_state(manager->system_table,
                                              &manager->firmware_secure_boot);
    }
    manager->ui_mode = UI_MODE_ENROLLMENT_RESULT;
    if (EFI_ERROR(status)) ui_set_feedback(manager, manager->enrollment.status_text, 1);
    else ui_set_feedback(manager, manager->enrollment.status_text, 0);
    ui_draw(manager);
}

static void handle_key(EFI_HANDLE image_handle, BootManager *manager,
                       EFI_EVENT *timer_event, EFI_INPUT_KEY key) {
    if (manager->ui_output_status != EFI_SUCCESS)
        enter_ui_output_failure_state(manager, timer_event);
    BOOLEAN countdown_was_active = manager->countdown_active;
    if (countdown_was_active) {
        EFI_STATUS timer_status = cancel_countdown(manager, timer_event);
        if (timer_status != EFI_SUCCESS) {
            ui_set_diagnostic(manager, "TIMER EVENT CLOSURE IS UNCERTAIN; INPUT NOT PROCESSED",
                              LAUNCH_OPERATION_NONE, timer_status, 1);
            ui_draw(manager);
            return;
        }
    }
    if (manager->ui_mode == UI_MODE_TARGET_INFORMATION) {
        if (key.UnicodeChar == 'i' || key.UnicodeChar == 'I' || key_is_escape(key)) {
            manager->ui_mode = UI_MODE_BOOT_MENU;
            ui_draw(manager);
        } else if (key.ScanCode == EFI_SCAN_UP &&
                   manager->target_information_page > 0) {
            manager->target_information_page--;
            ui_draw(manager);
        } else if (key.ScanCode == EFI_SCAN_DOWN &&
                   manager->target_information_page + 1 <
                       manager->target_information_page_count) {
            manager->target_information_page++;
            ui_draw(manager);
        } else if (key.UnicodeChar == 'n' || key.UnicodeChar == 'N') {
            manager->target_information_field =
                (UiInformationField)((manager->target_information_field + 1) %
                                     UI_INFORMATION_FIELD_COUNT);
            manager->target_information_page = 0;
            ui_draw(manager);
        } else if (key.UnicodeChar == 'p' || key.UnicodeChar == 'P') {
            manager->target_information_field = manager->target_information_field ==
                    UI_INFORMATION_NAME
                ? (UiInformationField)(UI_INFORMATION_FIELD_COUNT - 1)
                : (UiInformationField)(manager->target_information_field - 1);
            manager->target_information_page = 0;
            ui_draw(manager);
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_BOOT_MENU) {
        if (key_is_escape(key)) {
            if (countdown_was_active) { ui_draw(manager); return; }
            return_to_firmware(manager);
            return;
        }
        if (key.ScanCode == EFI_SCAN_UP || key.ScanCode == EFI_SCAN_DOWN) {
            if (manager->registry.count <= 1 && !countdown_was_active)
                return;
            move_boot_selection(manager, key.ScanCode == EFI_SCAN_DOWN);
            if (countdown_was_active) {
                ui_set_feedback(manager, "AUTO-BOOT CANCELLED", 0);
                manager->countdown_cancelled = 1;
            }
            ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == 'r' || key.UnicodeChar == 'R') {
            rescan_targets(image_handle, manager, timer_event);
            return;
        }
        if (key.UnicodeChar == 'i' || key.UnicodeChar == 'I') {
            manager->ui_mode = UI_MODE_TARGET_INFORMATION;
            manager->target_information_field =
                manager->registry.last_diagnostic[0] != '\0'
                    ? UI_INFORMATION_DISCOVERY : UI_INFORMATION_NAME;
            manager->target_information_page = 0;
            manager->target_information_page_count = 1;
            ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == 's' || key.UnicodeChar == 'S') {
            manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
            manager->system_control_selected = 0;
            if (!countdown_was_active) clear_feedback(manager);
            ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == '\r' || key.UnicodeChar == '\n') {
            clear_feedback(manager);
            launch_selected(image_handle, manager, timer_event, 0);
            return;
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_SYSTEM_CONTROLS) {
        if (key_is_escape(key)) {
            manager->ui_mode = UI_MODE_BOOT_MENU;
            ui_draw(manager);
            return;
        }
        if (key.ScanCode == EFI_SCAN_UP || key.ScanCode == EFI_SCAN_DOWN) {
            move_control_selection(manager, key.ScanCode == EFI_SCAN_DOWN);
            ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == '\r' || key.UnicodeChar == '\n') {
            clear_feedback(manager);
            if (manager->system_control_selected == 0) manager->ui_mode = UI_MODE_CONFIRM_RESTART;
            else if (manager->system_control_selected == 1) manager->ui_mode = UI_MODE_CONFIRM_SHUTDOWN;
            else if (manager->system_control_selected == 2) manager->ui_mode = UI_MODE_BOOT_MENU;
            else { show_enrollment(manager, image_handle); return; }
            ui_draw(manager);
            return;
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_LIST) {
        if (key_is_escape(key) || key.UnicodeChar == 'n' || key.UnicodeChar == 'N') {
            cancel_enrollment(manager);
            return;
        }
        if (key.ScanCode == EFI_SCAN_UP || key.ScanCode == EFI_SCAN_DOWN) {
            if (manager->enrollment.key_set_count != 0) {
                UINTN previous_selection = manager->enrollment.selected_key_set;
                if (key.ScanCode == EFI_SCAN_DOWN)
                    (void)secure_boot_enrollment_select_key_set(
                        &manager->enrollment,
                        (manager->enrollment.selected_key_set + 1) %
                            manager->enrollment.key_set_count);
                else
                    (void)secure_boot_enrollment_select_key_set(
                        &manager->enrollment,
                        (manager->enrollment.selected_key_set +
                         manager->enrollment.key_set_count - 1) %
                            manager->enrollment.key_set_count);
                if (manager->enrollment.selected_key_set != previous_selection)
                    ui_draw(manager);
            }
            return;
        }
        if (key.ScanCode == EFI_SCAN_RIGHT || key.UnicodeChar == ']') {
            if (secure_boot_enrollment_move_name_page(&manager->enrollment, 1))
                ui_draw(manager);
            return;
        }
        if (key.ScanCode == EFI_SCAN_LEFT || key.UnicodeChar == '[') {
            if (secure_boot_enrollment_move_name_page(&manager->enrollment, 0))
                ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == '\r' || key.UnicodeChar == '\n') {
            if (manager->registry.secure_boot_enroll_policy != SECURE_BOOT_ENROLL_POLICY_MANUAL) {
                ui_set_feedback(manager, "ONLY secure-boot-enroll=manual IS IMPLEMENTED; NO INPUT WAS OPENED", 1);
            } else if (manager->enrollment.key_set_count == 0) {
                ui_set_feedback(manager, "NO PREPARED KEY SET IS AVAILABLE; NO TRUST-DATABASE WRITES WERE ISSUED", 1);
            } else {
                EFI_STATUS status = secure_boot_enrollment_prepare(image_handle,
                    manager->system_table, &manager->registry, &manager->enrollment,
                    manager->enrollment.selected_key_set);
                (void)firmware_read_secure_boot_state(manager->system_table,
                                                      &manager->firmware_secure_boot);
                if (!EFI_ERROR(status) && manager->enrollment.eligible)
                    manager->ui_mode = UI_MODE_ENROLLMENT_CONFIRM;
                ui_set_feedback(manager, manager->enrollment.status_text,
                                EFI_ERROR(status));
            }
            ui_draw(manager);
            return;
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_CONFIRM) {
        if (key.ScanCode == EFI_SCAN_RIGHT || key.UnicodeChar == ']') {
            if (secure_boot_enrollment_move_name_page(&manager->enrollment, 1))
                ui_draw(manager);
            return;
        }
        if (key.ScanCode == EFI_SCAN_LEFT || key.UnicodeChar == '[') {
            if (secure_boot_enrollment_move_name_page(&manager->enrollment, 0))
                ui_draw(manager);
            return;
        }
        if (key.UnicodeChar == 'y' || key.UnicodeChar == 'Y') {
            confirm_enrollment(manager);
            return;
        }
        if (key.UnicodeChar == 'n' || key.UnicodeChar == 'N' || key_is_escape(key)) {
            cancel_enrollment(manager);
            return;
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_ENROLLMENT_RESULT) {
        if (key_is_escape(key) || key.UnicodeChar == 'n' || key.UnicodeChar == 'N' ||
            key.UnicodeChar == '\r' || key.UnicodeChar == '\n') {
            EFI_STATUS cleanup_status = secure_boot_enrollment_release(
                manager->system_table, &manager->enrollment, 0);
            manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
            manager->system_control_selected = 3;
            if (EFI_ERROR(cleanup_status))
                ui_set_feedback(manager,
                    "ENROLLMENT CLEANUP FAILED; ALLOCATION OWNERSHIP RETAINED", 1);
            ui_draw(manager);
            return;
        }
        return;
    }
    if (manager->ui_mode == UI_MODE_CONFIRM_RESTART || manager->ui_mode == UI_MODE_CONFIRM_SHUTDOWN) {
        if (key.UnicodeChar == 'y' || key.UnicodeChar == 'Y') {
            perform_reset(manager, timer_event, manager->event_wait_degraded);
            return;
        }
        if (key.UnicodeChar == 'n' || key.UnicodeChar == 'N' || key_is_escape(key)) {
            manager->ui_mode = UI_MODE_SYSTEM_CONTROLS;
            ui_set_feedback(manager, "SYSTEM CONTROL CANCELLED; NO ACTION TAKEN", 0);
            ui_draw(manager);
            return;
        }
    }
}

static EFI_STATUS dispatch_menu_key(EFI_HANDLE image_handle, BootManager *manager,
                                    EFI_EVENT *timer_event, EFI_INPUT_KEY key,
                                    UINT32 *last_text_second,
                                    BOOLEAN *firmware_returned) {
    EFI_STATUS status;
    if (last_text_second != 0) *last_text_second = UINT32_MAX;
    if (firmware_returned != 0) *firmware_returned = 0;
    handle_key(image_handle, manager, timer_event, key);
    if (manager->ui_output_status != EFI_SUCCESS)
        enter_ui_output_failure_state(manager, timer_event);
    if (!manager->firmware_return_requested) return EFI_SUCCESS;
    if (sysfail_handoff_blocked(&manager->registry)) {
        manager->firmware_return_requested = 0;
        report_sysfail_reason_state(manager);
        ui_draw(manager);
        return EFI_SUCCESS;
    }

    status = close_timer_event(manager, timer_event);
    if (EFI_ERROR(status)) {
        manager->firmware_return_requested = 0;
        ui_set_diagnostic(manager,
            "UEFI TIMER EVENT CLOSURE IS UNCERTAIN; REMAINING IN VESPERBOOT",
            LAUNCH_OPERATION_NONE, status, 1);
        ui_draw(manager);
        return EFI_SUCCESS;
    }
    if (!firmware_return_resources_safe(manager)) {
        manager->firmware_return_requested = 0;
        ui_set_feedback(manager,
            "FIRMWARE RETURN BLOCKED: SUBSYSTEM RESOURCE OWNERSHIP IS UNCERTAIN",
            1);
        ui_draw(manager);
        return EFI_SUCCESS;
    }
    status = ui_shutdown(manager);
    if (EFI_ERROR(status)) {
        manager->firmware_return_requested = 0;
        ui_set_diagnostic(manager,
            "GRAPHICS BUFFER OWNERSHIP IS UNCERTAIN; FIRMWARE RETURN IS BLOCKED",
            LAUNCH_OPERATION_NONE, status, 1);
        ui_draw(manager);
        return EFI_SUCCESS;
    }
    status = registry_destroy(manager->system_table, &manager->registry);
    if (EFI_ERROR(status)) {
        manager->firmware_return_requested = 0;
        ui_set_diagnostic(manager,
            "REGISTRY RESOURCE OWNERSHIP IS UNCERTAIN; FIRMWARE RETURN IS BLOCKED",
            LAUNCH_OPERATION_NONE, status, 1);
        ui_draw(manager);
        return EFI_SUCCESS;
    }
    status = manager->system_table->ConOut->ClearScreen != 0
        ? manager->system_table->ConOut->ClearScreen(manager->system_table->ConOut)
        : EFI_UNSUPPORTED;
    if (status != EFI_SUCCESS)
        return EFI_ERROR(status) ? status : EFI_DEVICE_ERROR;
    if (firmware_returned != 0) *firmware_returned = 1;
    return EFI_SUCCESS;
}

EFI_STATUS efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *system_table) {
    BootManager manager = {0};
    EFI_STATUS status;
    EFI_EVENT timer_event = 0;
    EFI_EVENT events[4];
    UINTN event_count;
    UINT32 last_text_second = UINT32_MAX;
    EFI_STATUS boot_count_path_status;
    BOOLEAN timer_only_input_wait = 0;
    UINT8 degraded_read_error_count = 0;
    if (system_table == 0 || system_table->BootServices == 0)
        return EFI_INVALID_PARAMETER;
    manager.system_table = system_table;
    status = efi_disable_watchdog(system_table, 1);
    if (EFI_ERROR(status)) {
        manager.watchdog_state_uncertain = 1;
        manager.watchdog_state_status = status;
    }
    status = launch_watchdog_state();
    if (EFI_ERROR(status)) {
        manager.watchdog_state_uncertain = 1;
        manager.watchdog_state_status = status;
    }
    if (system_table->ConIn == 0 || system_table->ConOut == 0)
        return EFI_INVALID_PARAMETER;
    if (system_table->ConIn->WaitForKey == 0 ||
        system_table->ConIn->ReadKeyStroke == 0 ||
        system_table->BootServices->WaitForEvent == 0)
        return EFI_UNSUPPORTED;
    (void)firmware_read_secure_boot_state(system_table, &manager.firmware_secure_boot);
    refresh_registry(&manager, image_handle, 1, 0);
    if (manager.watchdog_state_uncertain) {
        manager.registry.auto_boot_blocked = 1;
        manager.registry.automatic_boot = 0;
        manager.registry.force_menu = 1;
        manager.registry.menu_disabled = 0;
    }
    boot_count_path_status = boot_assessment_clear(system_table);
    if (EFI_ERROR(boot_count_path_status)) {
        block_automatic_boot(&manager, &timer_event);
        ui_set_diagnostic(&manager, "STALE LOADERBOOTCOUNTPATH COULD NOT BE CLEARED; AUTO-BOOT BLOCKED",
                          LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH, boot_count_path_status, 1);
    }
    if (manager.watchdog_state_uncertain) {
        ui_set_diagnostic(&manager,
            "UEFI WATCHDOG COULD NOT BE DISABLED; TARGET LAUNCH AND FIRMWARE RETURN BLOCKED",
            LAUNCH_OPERATION_WATCHDOG, manager.watchdog_state_status, 1);
        if (EFI_ERROR(boot_count_path_status))
            ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLEAR_BOOT_COUNT_PATH,
                                      boot_count_path_status);
    }
    if (manager.registry.automatic_boot && manager.registry.default_available &&
        !manager.registry.auto_boot_blocked) {
        if (!manager.registry.menu_disabled) {
            BOOLEAN menu_requested = 0;
            EFI_STATUS hidden_menu_cleanup_status = EFI_SUCCESS;
            ui_pointer_initialize(&manager);
            status = wait_for_hidden_menu_key(&manager, &menu_requested,
                                             &hidden_menu_cleanup_status);
            if (EFI_ERROR(status)) {
                manager.registry.automatic_boot = 0;
                manager.registry.force_menu = 1;
                ui_set_diagnostic(&manager, manager.timer_event_close_uncertain
                    ? "HIDDEN MENU TIMER CLOSURE IS UNCERTAIN; AUTO-BOOT DISABLED"
                    : "HIDDEN MENU INPUT WAIT FAILED; AUTO-BOOT DISABLED",
                                  LAUNCH_OPERATION_NONE, status, 1);
                if (hidden_menu_cleanup_status != EFI_SUCCESS)
                    ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_NONE,
                                              hidden_menu_cleanup_status);
            } else if (menu_requested) {
                manager.registry.automatic_boot = 0;
                manager.registry.force_menu = 1;
                if (manager.pointer_failure_status != EFI_SUCCESS)
                    ui_set_diagnostic(&manager,
                        "POINTER INPUT PARTIALLY UNAVAILABLE; KEYBOARD INPUT REMAINS AVAILABLE",
                        LAUNCH_OPERATION_NONE, manager.pointer_failure_status, 1);
                else
                    ui_set_feedback(&manager, "MENU OPENED; SELECT A BOOT TARGET", 0);
            }
        }
        if (manager.registry.automatic_boot)
            launch_selected(image_handle, &manager, &timer_event, 1);
    }
    ui_initialize(&manager);
    ui_pointer_initialize(&manager);
    status = EFI_SUCCESS;
    if (manager.countdown_active) {
        if (manager.timer_event_close_uncertain) {
            status = EFI_ACCESS_DENIED;
        } else if (system_table->BootServices->CreateEvent == 0) {
            status = EFI_UNSUPPORTED;
        } else {
            EFI_EVENT created_event = 0;
            status = system_table->BootServices->CreateEvent(
                EVT_TIMER, TPL_APPLICATION, 0, 0, &created_event);
            if (status == EFI_SUCCESS) {
                if (created_event != 0)
                    timer_event = created_event;
                else
                    status = EFI_DEVICE_ERROR;
            } else if (!EFI_ERROR(status)) {
                status = EFI_DEVICE_ERROR;
            }
        }
    }
    if (manager.countdown_active && (status != EFI_SUCCESS || timer_event == 0)) {
        EFI_STATUS create_status = status == EFI_SUCCESS ? EFI_DEVICE_ERROR :
            (!EFI_ERROR(status) ? EFI_DEVICE_ERROR : status);
        EFI_STATUS close_status = timer_event != 0
            ? close_timer_event(&manager, &timer_event) : EFI_SUCCESS;
        manager.countdown_active = 0;
        manager.remaining_ms = 0;
        ui_set_diagnostic(&manager,
            close_status != EFI_SUCCESS
                ? "UEFI TIMER CREATION FAILED; EVENT CLOSURE IS UNCERTAIN"
                : manager.timer_event_close_uncertain
                    ? "TIMER EVENT OWNERSHIP IS UNCERTAIN; AUTO-BOOT DISABLED"
                    : "UEFI TIMER UNAVAILABLE; AUTO-BOOT DISABLED",
            LAUNCH_OPERATION_NONE, create_status, 1);
        if (close_status != EFI_SUCCESS)
            ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_NONE, close_status);
    } else if (manager.countdown_active) {
        status = system_table->BootServices->SetTimer != 0
            ? system_table->BootServices->SetTimer(
                timer_event, TIMER_PERIODIC, TIMER_TICK_100MS)
            : EFI_UNSUPPORTED;
        if (status != EFI_SUCCESS) {
            if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
            manager.countdown_active = 0;
            manager.remaining_ms = 0;
            EFI_STATUS close_status = close_timer_event(&manager, &timer_event);
            ui_set_diagnostic(&manager,
                close_status != EFI_SUCCESS
                    ? "UEFI TIMER FAILED; TIMER EVENT CLOSURE IS UNCERTAIN"
                    : "UEFI TIMER FAILED; AUTO-BOOT DISABLED",
                LAUNCH_OPERATION_NONE, status, 1);
            if (close_status != EFI_SUCCESS)
                ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_NONE, close_status);
        }
    }
    ui_draw(&manager);
    if (manager.ui_output_status != EFI_SUCCESS)
        enter_ui_output_failure_state(&manager, &timer_event);
    for (;;) {
        UINTN event_index = 0;
        UINTN timer_event_index = EVENT_INDEX_NONE;
        UINTN simple_pointer_event_index = EVENT_INDEX_NONE;
        UINTN absolute_pointer_event_index = EVENT_INDEX_NONE;
        EFI_INPUT_KEY key = {0};
        BOOLEAN dispatch_key_ready = 0;
        BOOLEAN firmware_returned = 0;
        BOOLEAN pointer_wait_recovery_attempted = 0;
        EFI_STATUS pointer_wait_recovery_status = EFI_SUCCESS;
        LaunchOperation pointer_wait_recovery_operation = LAUNCH_OPERATION_NONE;
        if (manager.ui_output_status != EFI_SUCCESS)
            enter_ui_output_failure_state(&manager, &timer_event);
        if (timer_only_input_wait) {
            if (timer_event == 0 || manager.system_table->BootServices->WaitForEvent == 0) {
                ui_set_diagnostic(&manager,
                    "INPUT RECOVERY TIMER UNAVAILABLE; AUTO-BOOT AND TARGET LAUNCH DISABLED",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, EFI_DEVICE_ERROR, 1);
                set_terminal_secondary_status(&manager, LAUNCH_OPERATION_WAIT_FOR_EVENT);
                ui_draw(&manager);
                enter_terminal_failure_state(&manager, &timer_event);
            }
            event_index = 0;
            events[0] = timer_event;
            status = system_table->BootServices->WaitForEvent(1, events, &event_index);
            status = normalize_event_wait_status(status, event_index, 1);
            if (EFI_ERROR(status)) {
                if (manager.input_service_failure_status == EFI_SUCCESS) {
                    manager.input_service_failure_status = status;
                    manager.input_service_failure_operation = LAUNCH_OPERATION_WAIT_FOR_EVENT;
                }
                ui_set_diagnostic(&manager,
                    "INPUT RECOVERY TIMER WAIT FAILED; AUTO-BOOT AND TARGET LAUNCH DISABLED; SYSTEM HALTED",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, status, 1);
                set_terminal_secondary_status(&manager, LAUNCH_OPERATION_WAIT_FOR_EVENT);
                ui_draw(&manager);
                enter_terminal_failure_state(&manager, &timer_event);
            }

            status = system_table->ConIn->ReadKeyStroke(system_table->ConIn, &key);
            if (status == EFI_NOT_READY) continue;
            if (status != EFI_SUCCESS) {
                if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
                degraded_read_error_count++;
                ui_set_diagnostic(&manager,
                    degraded_read_error_count == 1
                        ? "KEYBOARD READ FAILED; ONE TIMER-PACED RETRY REMAINS"
                        : "KEYBOARD READ RECOVERY EXHAUSTED; AUTO-BOOT AND TARGET LAUNCH DISABLED; SYSTEM HALTED",
                    LAUNCH_OPERATION_READ_KEY, status, 1);
                if (manager.input_service_failure_status != EFI_SUCCESS &&
                    (manager.input_service_failure_operation != LAUNCH_OPERATION_READ_KEY ||
                     manager.input_service_failure_status != status))
                    ui_set_diagnostic_secondary(&manager,
                        manager.input_service_failure_operation,
                        manager.input_service_failure_status);
                ui_draw(&manager);
                if (degraded_read_error_count > 1)
                    enter_terminal_failure_state(&manager, &timer_event);
                continue;
            }

            UiMode previous_mode = manager.ui_mode;
            UINTN previous_control = manager.system_control_selected;
            if (!handle_degraded_key(&manager, &timer_event, key) &&
                (manager.ui_mode != previous_mode ||
                 manager.system_control_selected != previous_control)) {
                ui_set_diagnostic(&manager,
                    "INPUT SERVICE FAILURE; TARGET LAUNCH AND FIRMWARE RETURN REMAIN DISABLED",
                    manager.input_service_failure_operation,
                    manager.input_service_failure_status, 1);
                ui_draw(&manager);
            }
            continue;
        }
        event_count = 0;
        events[event_count++] = system_table->ConIn->WaitForKey;
        if (timer_event != 0) {
            timer_event_index = event_count;
            events[event_count++] = timer_event;
        }
        UINTN first_pointer_event_index = event_count;
        if (manager.simple_pointer_enabled && manager.simple_pointer != 0) {
            simple_pointer_event_index = append_pointer_event(events, &event_count,
                first_pointer_event_index, manager.simple_pointer->WaitForInput);
        }
        if (manager.absolute_pointer_enabled && manager.absolute_pointer != 0) {
            absolute_pointer_event_index = append_pointer_event(events, &event_count,
                first_pointer_event_index, manager.absolute_pointer->WaitForInput);
        }
        status = system_table->BootServices->WaitForEvent(event_count, events, &event_index);
        status = normalize_event_wait_status(status, event_index, event_count);
        if (EFI_ERROR(status) &&
            (simple_pointer_event_index != EVENT_INDEX_NONE ||
             absolute_pointer_event_index != EVENT_INDEX_NONE)) {
            EFI_STATUS pointer_wait_status = status;
            EFI_STATUS timer_close_status;
            EFI_STALL stall = system_table->BootServices->Stall;
            pointer_wait_recovery_attempted = 1;
            pointer_wait_recovery_operation = LAUNCH_OPERATION_STALL;
            ui_pointer_disable(&manager, pointer_wait_status);
            timer_close_status = block_automatic_boot(&manager, &timer_event);
            pointer_wait_recovery_status = stall != 0
                ? stall(EVENT_WAIT_RETRY_DELAY_US) : EFI_UNSUPPORTED;
            if (pointer_wait_recovery_status == EFI_SUCCESS) {
                events[0] = system_table->ConIn->WaitForKey;
                event_index = 0;
                pointer_wait_recovery_operation = LAUNCH_OPERATION_WAIT_FOR_EVENT;
                pointer_wait_recovery_status = system_table->BootServices->WaitForEvent(
                    1, events, &event_index);
                pointer_wait_recovery_status = normalize_event_wait_status(
                    pointer_wait_recovery_status, event_index, 1);
            }
            if (pointer_wait_recovery_status == EFI_SUCCESS) {
                ui_set_diagnostic(&manager,
                    "POINTER EVENT WAIT FAILED; POINTER DISABLED; KEYBOARD INPUT REMAINS AVAILABLE",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, pointer_wait_status, 1);
                if (timer_close_status != EFI_SUCCESS)
                    ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                timer_close_status);
                ui_draw(&manager);
                event_index = 0;
                status = EFI_SUCCESS;
                timer_event_index = EVENT_INDEX_NONE;
                simple_pointer_event_index = EVENT_INDEX_NONE;
                absolute_pointer_event_index = EVENT_INDEX_NONE;
                event_count = 1;
            } else {
                status = pointer_wait_status;
            }
        }
        if (EFI_ERROR(status)) {
            EFI_STATUS initial_wait_status = status;
            EFI_STATUS recovery_status = EFI_SUCCESS;
            LaunchOperation recovery_operation = LAUNCH_OPERATION_NONE;
            BOOLEAN had_countdown_event = timer_event != 0;
            BOOLEAN input_wait_recovered = 0;
            if (manager.input_service_failure_status == EFI_SUCCESS) {
                manager.input_service_failure_status = initial_wait_status;
                manager.input_service_failure_operation = LAUNCH_OPERATION_WAIT_FOR_EVENT;
            }
            (void)block_automatic_boot(&manager, &timer_event);

            /* Removing the optional countdown event makes one input-only retry meaningful. */
            if (pointer_wait_recovery_attempted) {
                recovery_operation = pointer_wait_recovery_operation;
                recovery_status = pointer_wait_recovery_status;
                input_wait_recovered = recovery_status == EFI_SUCCESS;
            } else if (had_countdown_event) {
                EFI_STALL stall = system_table->BootServices->Stall;
                recovery_operation = LAUNCH_OPERATION_STALL;
                recovery_status = stall != 0
                    ? stall(EVENT_WAIT_RETRY_DELAY_US) : EFI_UNSUPPORTED;
                if (recovery_status != EFI_SUCCESS && !EFI_ERROR(recovery_status))
                    recovery_status = EFI_DEVICE_ERROR;
                if (recovery_status == EFI_SUCCESS) {
                    events[0] = system_table->ConIn->WaitForKey;
                    event_index = 0;
                    recovery_operation = LAUNCH_OPERATION_WAIT_FOR_EVENT;
                    recovery_status = system_table->BootServices->WaitForEvent(
                        1, events, &event_index);
                    recovery_status = normalize_event_wait_status(
                        recovery_status, event_index, 1);
                    if (recovery_status == EFI_SUCCESS) {
                        input_wait_recovered = 1;
                    }
                }
            }

            manager.event_wait_degraded = 1;
            ui_pointer_disable(&manager, initial_wait_status);
            manager.ui_mode = UI_MODE_SYSTEM_CONTROLS;
            manager.system_control_selected = 0;
            if (input_wait_recovered) {
                ui_set_diagnostic(&manager,
                    "COUNTDOWN EVENT WAIT FAILED; AUTO-BOOT AND TARGET LAUNCH DISABLED; INPUT WAIT RECOVERED",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, initial_wait_status, 1);
                if (manager.timer_event_close_uncertain)
                    ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                manager.timer_event_close_status);
                ui_draw(&manager);
                event_index = 0;
                status = EFI_SUCCESS;
            } else if (manager.timer_event_close_uncertain) {
                ui_set_diagnostic(&manager,
                    "INPUT WAIT RECOVERY FAILED; TIMER OWNERSHIP UNCERTAIN; SYSTEM HALTED",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, initial_wait_status, 1);
                ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                            manager.timer_event_close_status);
                ui_draw(&manager);
                enter_terminal_failure_state(&manager, &timer_event);
            } else {
                EFI_STATUS cleanup_status = EFI_SUCCESS;
                LaunchOperation timer_failure_operation = LAUNCH_OPERATION_CREATE_EVENT;
                EFI_STATUS timer_status = create_degraded_input_timer(
                    &manager, &timer_event, &cleanup_status, &timer_failure_operation);
                if (EFI_ERROR(timer_status)) {
                    ui_set_diagnostic(&manager,
                        "INPUT WAIT RECOVERY FAILED; DELAYED SYSTEM CONTROLS UNAVAILABLE; SYSTEM HALTED",
                        timer_failure_operation, timer_status, 1);
                    if (cleanup_status != EFI_SUCCESS)
                        ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                    cleanup_status);
                    else if (manager.input_service_failure_status != EFI_SUCCESS)
                        ui_set_diagnostic_secondary(&manager,
                            manager.input_service_failure_operation,
                            manager.input_service_failure_status);
                    ui_draw(&manager);
                    enter_terminal_failure_state(&manager, &timer_event);
                }

                timer_only_input_wait = 1;
                ui_set_diagnostic(&manager,
                    "INPUT WAIT FAILED; AUTO-BOOT AND TARGET LAUNCH DISABLED; TIMER-PACED SYSTEM CONTROLS ONLY",
                    LAUNCH_OPERATION_WAIT_FOR_EVENT, initial_wait_status, 1);
                if (EFI_ERROR(recovery_status))
                    ui_set_diagnostic_secondary(&manager, recovery_operation,
                                                recovery_status);
                ui_draw(&manager);
                continue;
            }
        }

        if (event_index == 0) {
            status = system_table->ConIn->ReadKeyStroke(system_table->ConIn, &key);
            if (status == EFI_NOT_READY) continue;
            if (status != EFI_SUCCESS) {
                if (!EFI_ERROR(status)) status = EFI_DEVICE_ERROR;
                EFI_STATUS input_status = status;
                (void)block_automatic_boot(&manager, &timer_event);
                manager.event_wait_degraded = 1;
                if (manager.input_service_failure_status == EFI_SUCCESS) {
                    manager.input_service_failure_status = input_status;
                    manager.input_service_failure_operation = LAUNCH_OPERATION_READ_KEY;
                }
                manager.ui_mode = UI_MODE_SYSTEM_CONTROLS;
                manager.system_control_selected = 0;
                if (manager.timer_event_close_uncertain) {
                    ui_set_diagnostic(&manager,
                        "KEYBOARD READ FAILED; TIMER OWNERSHIP UNCERTAIN; SAFE SYSTEM HALT REQUIRED",
                        LAUNCH_OPERATION_READ_KEY, input_status, 1);
                    ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                manager.timer_event_close_status);
                    ui_draw(&manager);
                    enter_terminal_failure_state(&manager, &timer_event);
                }

                EFI_STATUS cleanup_status = EFI_SUCCESS;
                LaunchOperation timer_failure_operation = LAUNCH_OPERATION_CREATE_EVENT;
                EFI_STATUS timer_status = create_degraded_input_timer(
                    &manager, &timer_event, &cleanup_status, &timer_failure_operation);
                if (EFI_ERROR(timer_status)) {
                    ui_set_diagnostic(&manager,
                        "KEYBOARD READ FAILED; TIMER-PACED RECOVERY UNAVAILABLE; SYSTEM HALTED",
                        timer_failure_operation, timer_status, 1);
                    if (cleanup_status != EFI_SUCCESS)
                        ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                    cleanup_status);
                    else if (manager.input_service_failure_status != EFI_SUCCESS)
                        ui_set_diagnostic_secondary(&manager,
                            manager.input_service_failure_operation,
                            manager.input_service_failure_status);
                    ui_draw(&manager);
                    enter_terminal_failure_state(&manager, &timer_event);
                }

                degraded_read_error_count = 1;
                timer_only_input_wait = 1;
                ui_set_diagnostic(&manager,
                    "KEYBOARD READ FAILED; AUTO-BOOT AND TARGET LAUNCH DISABLED; TIMER-PACED RECOVERY ACTIVE",
                    LAUNCH_OPERATION_READ_KEY, input_status, 1);
                if (manager.input_service_failure_status != EFI_SUCCESS &&
                    (manager.input_service_failure_operation != LAUNCH_OPERATION_READ_KEY ||
                     manager.input_service_failure_status != input_status))
                    ui_set_diagnostic_secondary(&manager,
                        manager.input_service_failure_operation,
                        manager.input_service_failure_status);
                ui_draw(&manager);
                continue;
            }
            if (manager.event_wait_degraded) {
                UiMode previous_mode = manager.ui_mode;
                UINTN previous_control = manager.system_control_selected;
                if (!handle_degraded_key(&manager, &timer_event, key) &&
                    (manager.ui_mode != previous_mode ||
                     manager.system_control_selected != previous_control)) {
                    ui_set_diagnostic(&manager,
                        manager.timer_event_close_uncertain
                            ? "TIMER EVENT OWNERSHIP IS UNCERTAIN; TARGET LAUNCH AND FIRMWARE RETURN BLOCKED"
                            : "INPUT SERVICE FAILURE; TARGET LAUNCH AND FIRMWARE RETURN REMAIN DISABLED",
                        manager.timer_event_close_uncertain
                            ? LAUNCH_OPERATION_CLOSE_EVENT
                            : manager.input_service_failure_operation,
                        manager.timer_event_close_uncertain
                            ? manager.timer_event_close_status
                            : manager.input_service_failure_status, 1);
                    if (manager.timer_event_close_uncertain &&
                        manager.input_service_failure_status != EFI_SUCCESS)
                        ui_set_diagnostic_secondary(&manager, manager.input_service_failure_operation,
                                                  manager.input_service_failure_status);
                    ui_draw(&manager);
                }
                continue;
            }
            dispatch_key_ready = 1;
        } else if (event_index == simple_pointer_event_index ||
                   event_index == absolute_pointer_event_index) {
            BOOLEAN pointer_key_available = 0;
            BOOLEAN pointer_cancelled_countdown = 0;
            EFI_STATUS simple_pointer_status = EFI_NOT_FOUND;
            EFI_STATUS absolute_pointer_status = EFI_NOT_FOUND;
            EFI_INPUT_KEY simple_pointer_key = {0};
            EFI_INPUT_KEY absolute_pointer_key = {0};
            BOOLEAN simple_key_available = 0;
            BOOLEAN absolute_key_available = 0;
            if (event_index == simple_pointer_event_index)
                simple_pointer_status = ui_pointer_read(&manager, 0,
                    &simple_pointer_key, &simple_key_available);
            if (event_index == absolute_pointer_event_index)
                absolute_pointer_status = ui_pointer_read(&manager, 1,
                    &absolute_pointer_key, &absolute_key_available);
            if (simple_pointer_status == EFI_SUCCESS ||
                absolute_pointer_status == EFI_SUCCESS) {
                status = EFI_SUCCESS;
                if (absolute_key_available) {
                    key = absolute_pointer_key;
                    pointer_key_available = 1;
                } else if (simple_key_available) {
                    key = simple_pointer_key;
                    pointer_key_available = 1;
                }
            } else if ((simple_pointer_status == EFI_NOT_READY ||
                        simple_pointer_status == EFI_NOT_FOUND) &&
                       (absolute_pointer_status == EFI_NOT_READY ||
                        absolute_pointer_status == EFI_NOT_FOUND)) {
                continue;
            } else {
                status = EFI_ERROR(simple_pointer_status) &&
                         simple_pointer_status != EFI_NOT_FOUND &&
                         simple_pointer_status != EFI_NOT_READY
                    ? simple_pointer_status : absolute_pointer_status;
            }
            if (EFI_ERROR(status)) {
                EFI_STATUS cancel_status = manager.countdown_active
                    ? cancel_countdown(&manager, &timer_event) : EFI_SUCCESS;
                ui_set_diagnostic(&manager,
                    "POINTER INPUT FAILED; KEYBOARD INPUT REMAINS AVAILABLE",
                    LAUNCH_OPERATION_NONE, status, 1);
                if (EFI_ERROR(cancel_status))
                    ui_set_diagnostic_secondary(&manager, LAUNCH_OPERATION_CLOSE_EVENT,
                                                cancel_status);
                ui_draw(&manager);
                continue;
            }
            if ((simple_pointer_status != EFI_SUCCESS &&
                 simple_pointer_status != EFI_NOT_READY &&
                 simple_pointer_status != EFI_NOT_FOUND) ||
                (absolute_pointer_status != EFI_SUCCESS &&
                 absolute_pointer_status != EFI_NOT_READY &&
                 absolute_pointer_status != EFI_NOT_FOUND))
                ui_draw(&manager);
            if (manager.countdown_active) {
                status = cancel_countdown(&manager, &timer_event);
                if (status != EFI_SUCCESS) {
                    ui_set_diagnostic(&manager,
                        "COUNTDOWN TIMER CLOSURE IS UNCERTAIN; POINTER INPUT NOT PROCESSED",
                        LAUNCH_OPERATION_CLOSE_EVENT, status, 1);
                    ui_draw(&manager);
                    continue;
                }
                pointer_cancelled_countdown = 1;
            }
            if (pointer_key_available) dispatch_key_ready = 1;
            else if (pointer_cancelled_countdown) ui_draw(&manager);
        }
        if (dispatch_key_ready) {
            status = dispatch_menu_key(image_handle, &manager, &timer_event, key,
                                       &last_text_second, &firmware_returned);
            if (EFI_ERROR(status)) return status;
            if (firmware_returned) return EFI_SUCCESS;
        } else if (timer_event_index != EVENT_INDEX_NONE &&
                   event_index == timer_event_index && manager.countdown_active &&
                   manager.registry.auto_boot_blocked) {
            EFI_STATUS close_status = block_automatic_boot(&manager, &timer_event);
            if (close_status == EFI_SUCCESS)
                ui_set_feedback(&manager,
                    "AUTO-BOOT BLOCKED; MANUAL SELECTION REMAINS AVAILABLE", 1);
            ui_draw(&manager);
        } else if (timer_event_index != EVENT_INDEX_NONE &&
                   event_index == timer_event_index && manager.countdown_active) {
            if (manager.remaining_ms > 100) manager.remaining_ms -= 100;
            else manager.remaining_ms = 0;
            if (manager.remaining_ms == 0) {
                launch_selected(image_handle, &manager, &timer_event, 1);
                last_text_second = UINT32_MAX;
            } else if (manager.graphics_active) {
                ui_draw_countdown(&manager);
            } else {
                UINT32 shown_second = (manager.remaining_ms + 999) / 1000;
                if (shown_second != last_text_second) {
                    ui_draw_text(&manager);
                    last_text_second = shown_second;
                }
            }
        }
    }
}
