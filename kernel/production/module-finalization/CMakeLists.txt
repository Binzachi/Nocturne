cmake_minimum_required(VERSION 3.31)
project(NocturneCanonicalModuleFinalization LANGUAGES NONE)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/modules.txt" modules)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/zstd-arguments.txt" zstd_arguments)
set(outputs)
foreach(member IN LISTS modules)
    set(input "${DIRECT_BUILD}/${member}")
    set(output "${MODULE_ROOT}/kernel/${member}.zst")
    add_custom_command(OUTPUT "${output}"
        COMMAND /usr/bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/stage-module.sh" "${input}" "${output}" "${SIGNER}" "${SIGNING_KEY}" "${SIGNING_CERT}" "${PUBLIC_CERT}" "${KERNEL_RELEASE}" "${SCRATCH}" "${MODINFO}" ${zstd_arguments}
        DEPENDS "${input}" "${SIGNER}" "${SIGNING_KEY}" "${SIGNING_CERT}" "${PUBLIC_CERT}" "${MODINFO}" "${CMAKE_CURRENT_SOURCE_DIR}/stage-module.sh" "${CMAKE_CURRENT_SOURCE_DIR}/zstd-arguments.txt"
        COMMENT "SIGN VERIFY ZSTD ${member}"
        VERBATIM)
    list(APPEND outputs "${output}")
endforeach()
add_custom_target(canonical_modules DEPENDS ${outputs})
