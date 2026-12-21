# Generate the exact already-selected configuration's build inputs. This is not
# a new configuration selection. The earlier independently examined Kconfig C23
# source and CMake producer include the established explicit-C23/path correction.
foreach(required IN ITEMS KERNEL_SOURCE KCONFIG_SOURCE KERNEL_CC KERNEL_CC_PREFIX
                         KERNEL_RUNTIME_PREFIX KERNEL_HOST_CC KERNEL_PAHOLE)
    if(NOT DEFINED ${required} OR NOT IS_ABSOLUTE "${${required}}" OR
       NOT EXISTS "${${required}}")
        message(FATAL_ERROR "Missing production input: ${required}")
    endif()
endforeach()
set(config_input "${CMAKE_CURRENT_LIST_DIR}/../../configuration/kernel.config")
set(config_identity "${CMAKE_CURRENT_LIST_DIR}/expected-generated.sha256")
set(config_dependencies_file "${CMAKE_CURRENT_LIST_DIR}/kconfig-dependency-sources.txt")
file(SHA256 "${config_input}" config_hash)
if(NOT config_hash STREQUAL "dea0d12fb1cf7314257f80e213a43b96bef8a5682f6bf61c5e8897611334a0c9")
    message(FATAL_ERROR "The approved effective R28 configuration changed")
endif()
file(STRINGS "${config_dependencies_file}" config_source_paths)
set(config_source_dependencies)
foreach(path IN LISTS config_source_paths)
    if(IS_ABSOLUTE "${path}" OR path MATCHES "(^|/)\\.\\.(/|$)" OR
       NOT EXISTS "${KERNEL_SOURCE}/${path}")
        message(FATAL_ERROR "Unresolved Kconfig source: ${path}")
    endif()
    list(APPEND config_source_dependencies "${KERNEL_SOURCE}/${path}")
endforeach()
# Include the existing direct configuration compiler, not the inherited
# Makefile-based configuration producer. C23 is enforced by its source and target.
add_subdirectory("${KCONFIG_SOURCE}/scripts/kconfig" "${CMAKE_CURRENT_BINARY_DIR}/kconfig")
get_property(selected_compiler CACHE CMAKE_C_COMPILER PROPERTY VALUE)
if(NOT "${selected_compiler}" STREQUAL "${KERNEL_HOST_CC}")
    message(FATAL_ERROR "Kconfig host compiler identity changed")
endif()
foreach(tool IN ITEMS env sha256sum rmdir as ld ar nm objcopy)
    find_program(config_tool_${tool} NAMES "${tool}" REQUIRED)
endforeach()
if(NOT DEFINED KERNEL_TOOL_PATH OR KERNEL_TOOL_PATH STREQUAL "")
    message(FATAL_ERROR "Missing controlled tool-search path")
endif()
set(config_output "${CMAKE_CURRENT_BINARY_DIR}/.config")
set(config_auto "${CMAKE_CURRENT_BINARY_DIR}/include/config/auto.conf")
set(config_command "${config_auto}.cmd")
set(config_header "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h")
set(config_rust "${CMAKE_CURRENT_BINARY_DIR}/include/generated/rustc_cfg")
set(config_tmp "${CMAKE_CURRENT_BINARY_DIR}/configuration-tmp")
# Bind metadata to the actual installed-layout compiler invoked via its xgcc alias.
execute_process(COMMAND "${KERNEL_CC}" --version
    OUTPUT_VARIABLE selected_driver_version COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCH "^[^\r\n]+" selected_driver_version "${selected_driver_version}")
if(NOT selected_driver_version STREQUAL "xgcc (GCC) 16.2.1 20261212")
    message(FATAL_ERROR "Actual compiler version differs from the approved configuration: ${selected_driver_version}")
endif()
set(config_environment
    "PATH=${KERNEL_TOOL_PATH}" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "LC_ALL=C"
    "TMPDIR=${config_tmp}" "CONFIG_SHELL=sh" "BASH=bash"
    "HOSTCC=${KERNEL_HOST_CC}" "HOSTCXX=g++" "CROSS_COMPILE="
    "AR=ar" "ARCH=x86_64" "SRCARCH=x86" "BINDGEN=bindgen"
    "CC=${KERNEL_CC} -B${KERNEL_RUNTIME_PREFIX}/ -B${KERNEL_CC_PREFIX}/"
    "CC_VERSION_TEXT=${selected_driver_version}" "KERNELVERSION=7.3.9"
    "LD=ld" "NM=nm" "OBJCOPY=objcopy" "OBJDUMP=objdump"
    "READELF=readelf" "STRIP=strip" "PAHOLE=${KERNEL_PAHOLE}"
    "PAHOLE_VERSION=132" "PYTHON3=python3" "RUSTC=rustc"
    "RUSTC_VERSION_TEXT=" "RUSTC_BOOTSTRAP=1" "CLIPPY_CONF_DIR=${KERNEL_SOURCE}"
    "srctree=${KERNEL_SOURCE}" "KCONFIG_CONFIG=${config_output}"
    "KCONFIG_AUTOCONFIG=include/config/auto.conf"
    "KCONFIG_AUTOHEADER=include/generated/autoconf.h"
    "KCONFIG_RUSTCCFG=include/generated/rustc_cfg"
    "KCONFIG_NOSILENTUPDATE=1" "KCONFIG_WARN_UNKNOWN_SYMBOLS=1"
    "KCONFIG_WARN_CHANGED_INPUT=1" "KCONFIG_WERROR=1")
add_custom_command(
    OUTPUT "${config_output}" "${config_auto}" "${config_command}"
           "${config_header}" "${config_rust}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${config_tmp}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${config_input}" "${config_output}"
    COMMAND "${config_tool_env}" -i ${config_environment} "$<TARGET_FILE:conf>" --syncconfig Kconfig
    COMMAND "${config_tool_sha256sum}" --check --strict "${config_identity}"
    COMMAND "${config_tool_rmdir}" -- "${config_tmp}"
    DEPENDS conf "${config_input}" "${config_identity}" "${config_dependencies_file}"
            ${config_source_dependencies}
            "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1"
            "${KERNEL_RUNTIME_PREFIX}/libgcc.a"
            "${KERNEL_HOST_CC}" "${KERNEL_PAHOLE}"
            "${config_tool_as}" "${config_tool_ld}" "${config_tool_ar}"
            "${config_tool_nm}" "${config_tool_objcopy}"
            "${KERNEL_SOURCE}/scripts/cc-can-link.sh"
            "${KERNEL_SOURCE}/scripts/cc-version.sh"
            "${KERNEL_SOURCE}/scripts/as-version.sh"
            "${KERNEL_SOURCE}/scripts/ld-version.sh"
            "${KERNEL_SOURCE}/scripts/pahole-version.sh"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Generate and verify exact R28 C23 configuration inputs"
    VERBATIM)
add_custom_target(kernel_configuration ALL DEPENDS
    "${config_output}" "${config_auto}" "${config_command}"
    "${config_header}" "${config_rust}")
