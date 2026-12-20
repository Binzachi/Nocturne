cmake_minimum_required(VERSION 4.5)
project(VesperBoot LANGUAGES NONE)

# The product is freestanding x64 EFI. The hosted structural checker is a
# native production tool, not part of the EFI executable or a VM fixture.
if(NOT CMAKE_GENERATOR STREQUAL "Ninja")
    message(FATAL_ERROR "VesperBoot requires the established Ninja generator")
endif()
if(NOT DEFINED N_WORKSPACE_ROOT OR NOT IS_DIRECTORY "${N_WORKSPACE_ROOT}")
    message(FATAL_ERROR "Supply the verified native workspace root")
endif()
file(REAL_PATH "${N_WORKSPACE_ROOT}" workspace)
file(REAL_PATH "${CMAKE_BINARY_DIR}" build)
if(NOT workspace STREQUAL N_WORKSPACE_ROOT OR NOT build STREQUAL CMAKE_BINARY_DIR OR
   NOT build STREQUAL "${workspace}/.scratch/vesperboot/production/build" OR
   NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL "${workspace}/vesperboot")
    message(FATAL_ERROR "Use canonical source and the private persistent VesperBoot production build directory")
endif()
# Owner-run preflight must establish ownership, private permissions, disk-backed
# scratch, exact approved toolchain closure and absence of concurrent changes.
foreach(tool IN ITEMS N_EFI_CC N_EFI_LINKER N_HOST_CC)
    if(NOT DEFINED ${tool} OR NOT IS_ABSOLUTE "${${tool}}" OR
       NOT EXISTS "${${tool}}" OR IS_DIRECTORY "${${tool}}" OR
       NOT DEFINED ${tool}_SHA256)
        message(FATAL_ERROR "Missing approved tool and SHA-256: ${tool}")
    endif()
    file(REAL_PATH "${${tool}}" tool_path)
    if(NOT tool_path STREQUAL "${${tool}}")
        message(FATAL_ERROR "Supply the canonical approved executable path: ${tool}")
    endif()
    file(SHA256 "${tool_path}" observed)
    if(NOT observed STREQUAL "${${tool}_SHA256}")
        message(FATAL_ERROR "Approved tool identity differs: ${tool}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tool_path}")
endforeach()

set(efi_flags --target=x86_64-pc-windows-msvc -std=c23 -O2 -Wall -Wextra -Werror
    -ffreestanding -fshort-wchar -fno-stack-protector -fno-builtin
    -mno-red-zone -mno-stack-arg-probe -Iinclude)
# Inspect the actual selected compiler and target mode, not its version label.
execute_process(COMMAND "${N_EFI_CC}" ${efi_flags} -dM -E -x c /dev/null
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    RESULT_VARIABLE probe_status OUTPUT_VARIABLE macros ERROR_VARIABLE diagnostics)
if(NOT probe_status STREQUAL "0" OR NOT diagnostics STREQUAL "")
    message(FATAL_ERROR "EFI compiler contract probe failed: ${diagnostics}")
endif()
foreach(required IN ITEMS "__STDC_VERSION__ 202311L" "__STDC_HOSTED__ 0"
    "__x86_64__ 1" "__SIZEOF_POINTER__ 8" "__SIZEOF_WCHAR_T__ 2" "_WIN64 1")
    string(FIND "\n${macros}" "\n#define ${required}\n" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "EFI compiler contract not satisfied: ${required}")
    endif()
endforeach()

# Retain the exact order, membership and semantic options of the unpublished
# production script. Only dependency recording and destination paths differ.
set(sources main config registry loader initrd uri ui runtime target_order bli
    boot_assessment firmware_state secure_boot_state secure_boot_enrollment
    crypto_sha256 random_seed utf)
set(objects)
foreach(name IN LISTS sources)
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/src/${name}.c")
    set(object "${build}/${name}.obj")
    add_custom_command(OUTPUT "${object}"
        COMMAND "${N_EFI_CC}" ${efi_flags} -MD -MF "${object}.d" -MT "${object}"
            -c "${input}" -o "${object}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        DEPENDS "${input}" "${N_EFI_CC}"
        DEPFILE "${object}.d" VERBATIM COMMENT "Compile VesperBoot ${name}")
    list(APPEND objects "${object}")
endforeach()
set(image "${build}/VesperBoot.efi")
add_custom_command(OUTPUT "${image}"
    COMMAND "${N_EFI_LINKER}" -flavor link /machine:x64 /subsystem:efi_application
        /entry:efi_main /nodefaultlib /incremental:no /Brepro "/out:${image}" ${objects}
    DEPENDS ${objects} "${N_EFI_LINKER}" VERBATIM COMMENT "Link VesperBoot EFI application")

set(checker "${build}/verify-efi-pe")
set(check_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/verify-efi-pe.c")
add_custom_command(OUTPUT "${checker}"
    COMMAND "${N_HOST_CC}" -std=c23 -O2 -Wall -Wextra -Wpedantic -Werror
        -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes
        -MD -MF "${checker}.d" -MT "${checker}" "${check_source}" -o "${checker}"
    DEPENDS "${check_source}" "${N_HOST_CC}"
    DEPFILE "${checker}.d" VERBATIM COMMENT "Compile the native C23 structural verifier")
# Keep structural verification independent of linking so changing the checker
# does not needlessly relink unchanged EFI objects. A successful link alone is
# not a verified candidate. Run the named target, not a selected output file.
set(receipt "${build}/VesperBoot.efi.sha256")
add_custom_command(OUTPUT "${receipt}"
    COMMAND "${CMAKE_COMMAND}" "-DN_IMAGE=${image}" "-DN_CHECKER=${checker}" "-DN_RECEIPT=${receipt}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/record-image.cmake"
    DEPENDS "${image}" "${checker}" "${CMAKE_CURRENT_SOURCE_DIR}/record-image.cmake"
    VERBATIM COMMENT "Verify the unsigned EFI image and record its identity")
add_custom_target(vesperboot ALL DEPENDS "${receipt}")
