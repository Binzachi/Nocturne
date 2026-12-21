# SPDX-License-Identifier: GPL-2.0-only
# The retained fixed configuration's membership is an explicit production
# input. One CMake build operation materializes its exact ordered records.
# Each module member's source-version record is produced from its own current
# compiler depfile. No historical .cmd or .mod file is a production input.
# This is CMake/Ninja integration; the metadata consumer bridge is C23.
if(DEFINED CMAKE_SCRIPT_MODE_FILE)
    cmake_minimum_required(VERSION 3.29)
    if(NOT DEFINED NOCTURNE_MEMBERSHIP_TEMPLATE OR NOT DEFINED NOCTURNE_MEMBERSHIP_BUILD)
        message(FATAL_ERROR "Missing module membership production binding")
    endif()
    set(membership_template "${NOCTURNE_MEMBERSHIP_TEMPLATE}")
    set(membership_build "${NOCTURNE_MEMBERSHIP_BUILD}")
    set(membership_write TRUE)
else()
    set(membership_template "${CMAKE_CURRENT_LIST_DIR}/templates/module-membership-i09.cmake.in")
    set(membership_build "${CMAKE_CURRENT_BINARY_DIR}")
    set(membership_write FALSE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${membership_template}")
    file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../../configuration/kernel.config" module_version_options
        REGEX "^(CONFIG_MODULE_SRCVERSION_ALL=|# CONFIG_MODVERSIONS is not set$|CONFIG_MODVERSIONS=)")
    if(NOT "CONFIG_MODULE_SRCVERSION_ALL=y" IN_LIST module_version_options OR
       NOT "# CONFIG_MODVERSIONS is not set" IN_LIST module_version_options)
        message(FATAL_ERROR "Source-version record contract requires the established configuration")
    endif()
    set(record_tool "${membership_build}/nocturne-host/module-source-record")
    set(record_source "${CMAKE_CURRENT_LIST_DIR}/module-source-record.c")
    file(MAKE_DIRECTORY "${membership_build}/nocturne-host")
    add_custom_command(OUTPUT "${record_tool}"
        COMMAND "${KERNEL_HOST_CC}" -std=c23 -O2 -Wall -Wextra -Werror -Wconversion -Wshadow -pedantic-errors
            -MD -MF "${record_tool}.d" -MT "${record_tool}" -o "${record_tool}" "${record_source}"
        DEPENDS "${record_source}" "${KERNEL_HOST_CC}"
        DEPFILE "${record_tool}.d"
        WORKING_DIRECTORY "${membership_build}"
        COMMENT "Compile C23 module source-record producer" VERBATIM)
endif()
if(NOT membership_build MATCHES "^/[A-Za-z0-9._+/-]+$" OR
   NOT IS_DIRECTORY "${membership_build}" OR IS_SYMLINK "${membership_build}")
    message(FATAL_ERROR "Invalid module membership build root")
endif()
file(REAL_PATH "${membership_build}" membership_real)
if(NOT membership_build STREQUAL membership_real)
    message(FATAL_ERROR "Noncanonical module membership build root")
endif()
file(SHA256 "${membership_template}" membership_hash)
if(NOT membership_hash STREQUAL "a066447f7c1dd45173254e1e6921f09fee99296428c573871de3f137eb283391")
    message(FATAL_ERROR "Retained module membership changed")
endif()
file(READ "${membership_template}" membership_text)
# This grammar is restricted to the exact SHA-bound file(GENERATE) records.
# Never interpret the captured text as arbitrary CMake commands.
string(REGEX MATCHALL "file\\(GENERATE OUTPUT \"@N_DIRECT_BUILD@/[^\"]+\" CONTENT \\[=\\[[^]]*\\]=\\]\\)" membership_records "${membership_text}")
list(LENGTH membership_records membership_count)
if(NOT membership_count EQUAL 5860)
    message(FATAL_ERROR "Unexpected module membership record count: ${membership_count}")
endif()
set(membership_outputs)
set(record_outputs)
set(module_targets)
set(order_members)
set(normalized_members)
set(alias_count 0)
set(deferred_count 0)
foreach(block IN LISTS membership_records)
    if(NOT block MATCHES "^file\\(GENERATE OUTPUT \"@N_DIRECT_BUILD@/([^\"]+)\" CONTENT \\[=\\[([^]]*)\\]=\\]\\)$")
        message(FATAL_ERROR "Malformed retained membership record")
    endif()
    set(relative "${CMAKE_MATCH_1}")
    set(content "${CMAKE_MATCH_2}")
    if(NOT relative MATCHES "^[A-Za-z0-9._+/-]+$" OR relative MATCHES "(^|/)\\.\\.(/|$)" OR
       IS_ABSOLUTE "${relative}" OR NOT relative MATCHES "(\\.mod$|^modules\\.order$)")
        message(FATAL_ERROR "Invalid module membership output")
    endif()
    set(path "${membership_build}/${relative}")
    list(APPEND membership_outputs "${path}")
    string(REGEX MATCHALL "[^\n]+" members "${content}")
    if(relative STREQUAL "modules.order")
        set(order_members "${members}")
    else()
        string(REGEX REPLACE "\\.mod$" ".o" module_target "${relative}")
        list(APPEND module_targets "${module_target}")
        if(NOT membership_write)
            foreach(member IN LISTS members)
                if(NOT member MATCHES "^[A-Za-z0-9._+/-]+\\.o$" OR IS_ABSOLUTE "${member}")
                    message(FATAL_ERROR "Unexpected module member: ${member}")
                endif()
                cmake_path(NORMAL_PATH member OUTPUT_VARIABLE normal)
                if(normal MATCHES "(^|/)\\.\\.(/|$)")
                    message(FATAL_ERROR "Module member escapes build root: ${member}")
                endif()
                list(APPEND normalized_members "${normal}")
                if(NOT member STREQUAL normal)
                    math(EXPR alias_count "${alias_count}+1")
                endif()
                # The archive/certificate increment adds the final kheaders member
                # only when its real object and depfile producer is enabled.
                if(normal STREQUAL "kernel/kheaders.o" AND NOT KERNEL_ENABLE_ARCHIVE_CERT_INPUTS)
                    math(EXPR deferred_count "${deferred_count}+1")
                    continue()
                endif()
                string(SHA256 member_key "${normal}")
                set("nocturne_module_member_${member_key}" TRUE)
                get_filename_component(object_dir "${normal}" DIRECTORY)
                get_filename_component(object_name "${normal}" NAME)
                set(object "${membership_build}/${normal}")
                set(record "${membership_build}/${object_dir}/.${object_name}.cmd")
                add_custom_command(OUTPUT "${record}"
                    COMMAND "${record_tool}" "${object}.d" "${object}" "${member}"
                        "${KERNEL_SOURCE}" "${membership_build}" "${record}"
                    DEPENDS "${object}" "${object}.d" "${record_tool}" "${membership_template}"
                    WORKING_DIRECTORY "${membership_build}"
                    COMMENT "Source-version metadata ${normal}" VERBATIM)
                list(APPEND record_outputs "${record}")
            endforeach()
        endif()
    endif()
    if(membership_write)
        get_filename_component(parent "${path}" DIRECTORY)
        file(MAKE_DIRECTORY "${parent}")
        file(REAL_PATH "${parent}" parent_real)
        if(NOT parent STREQUAL parent_real OR IS_SYMLINK "${path}" OR IS_DIRECTORY "${path}" OR
           EXISTS "${path}.nocturne-new" OR IS_SYMLINK "${path}.nocturne-new")
            message(FATAL_ERROR "Unexpected membership output boundary: ${path}")
        endif()
        if(EXISTS "${path}")
            file(READ "${path}" current_content)
        else()
            set(current_content "")
        endif()
        if(NOT current_content STREQUAL content)
            file(WRITE "${path}.nocturne-new" "${content}")
            file(RENAME "${path}.nocturne-new" "${path}")
        endif()
    endif()
endforeach()
list(LENGTH module_targets module_count)
list(LENGTH order_members order_count)
list(SORT module_targets)
list(SORT order_members)
if(NOT module_count EQUAL 5859 OR NOT order_count EQUAL 5859 OR NOT module_targets STREQUAL order_members)
    message(FATAL_ERROR "Module order and membership disagree")
endif()
if(NOT membership_write)
    list(LENGTH normalized_members member_count)
    list(REMOVE_DUPLICATES normalized_members)
    list(LENGTH normalized_members unique_members)
    list(LENGTH record_outputs record_count)
    if(KERNEL_ENABLE_ARCHIVE_CERT_INPUTS)
        set(expected_deferred 0)
        set(expected_records 13623)
    else()
        set(expected_deferred 1)
        set(expected_records 13622)
    endif()
    if(NOT member_count EQUAL 13623 OR NOT unique_members EQUAL 13623 OR
       NOT alias_count EQUAL 747 OR NOT deferred_count EQUAL expected_deferred OR NOT record_count EQUAL expected_records)
        message(FATAL_ERROR "Module source metadata inventory differs")
    endif()
    add_custom_command(OUTPUT ${membership_outputs}
        COMMAND "${CMAKE_COMMAND}"
            "-DNOCTURNE_MEMBERSHIP_TEMPLATE=${membership_template}"
            "-DNOCTURNE_MEMBERSHIP_BUILD=${membership_build}"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        DEPENDS "${membership_template}" "${CMAKE_CURRENT_LIST_FILE}"
        WORKING_DIRECTORY "${membership_build}"
        COMMENT "Materialize exact 5859 module memberships and modules.order" VERBATIM)
    add_custom_target(kernel_module_membership DEPENDS ${membership_outputs})
    add_custom_target(kernel_module_source_records DEPENDS ${record_outputs})
    # This target produces source-version records, not Modpost outputs.
    message(STATUS "Module membership: ${module_count}; source-record producers: ${record_count}; deferred: ${deferred_count}")
endif()
