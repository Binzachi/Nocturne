# SPDX-License-Identifier: GPL-2.0-only
# Reuse the actual maintained Linux header-archive and certificate producers.
# The fixed source/header inventory is independent of earlier compiled trees.
# CMake integration provides a bounded output transaction and explicit inputs.
function(nocturne_archive_inventory manifest source source_output generated_output)
    file(SHA256 "${manifest}" manifest_hash)
    if(NOT manifest_hash STREQUAL "50d7af24072305082d2070eed694de7b43efe7df83b73ffcc600aad598fc8e5d")
        message(FATAL_ERROR "Maintained archive source manifest differs")
    endif()
    set(archive_generated_headers
        "arch/x86/include/generated/asm/cpufeaturemasks.h"
        "arch/x86/include/generated/asm/device.h"
        "arch/x86/include/generated/asm/early_ioremap.h"
        "arch/x86/include/generated/asm/fprobe.h"
        "arch/x86/include/generated/asm/irq_regs.h"
        "arch/x86/include/generated/asm/kexec_handover.h"
        "arch/x86/include/generated/asm/kmap_size.h"
        "arch/x86/include/generated/asm/local64.h"
        "arch/x86/include/generated/asm/mcs_spinlock.h"
        "arch/x86/include/generated/asm/mmiowb.h"
        "arch/x86/include/generated/asm/mmzone.h"
        "arch/x86/include/generated/asm/module.lds.h"
        "arch/x86/include/generated/asm/orc_hash.h"
        "arch/x86/include/generated/asm/ring_buffer.h"
        "arch/x86/include/generated/asm/rwonce.h"
        "arch/x86/include/generated/asm/syscalls_32.h"
        "arch/x86/include/generated/asm/syscalls_64.h"
        "arch/x86/include/generated/asm/unistd_32_ia32.h"
        "arch/x86/include/generated/asm/unistd_64_x32.h"
        "arch/x86/include/generated/asm/xen-hypercalls.h"
        "arch/x86/include/generated/uapi/asm/bpf_perf_event.h"
        "arch/x86/include/generated/uapi/asm/errno.h"
        "arch/x86/include/generated/uapi/asm/fcntl.h"
        "arch/x86/include/generated/uapi/asm/ioctl.h"
        "arch/x86/include/generated/uapi/asm/ioctls.h"
        "arch/x86/include/generated/uapi/asm/ipcbuf.h"
        "arch/x86/include/generated/uapi/asm/param.h"
        "arch/x86/include/generated/uapi/asm/poll.h"
        "arch/x86/include/generated/uapi/asm/resource.h"
        "arch/x86/include/generated/uapi/asm/socket.h"
        "arch/x86/include/generated/uapi/asm/sockios.h"
        "arch/x86/include/generated/uapi/asm/termbits.h"
        "arch/x86/include/generated/uapi/asm/termios.h"
        "arch/x86/include/generated/uapi/asm/types.h"
        "arch/x86/include/generated/uapi/asm/unistd_32.h"
        "arch/x86/include/generated/uapi/asm/unistd_64.h"
        "arch/x86/include/generated/uapi/asm/unistd_x32.h"
        "include/generated/asm-offsets.h"
        "include/generated/autoconf.h"
        "include/generated/bounds.h"
        "include/generated/compile.h"
        "include/generated/rq-offsets.h"
        "include/generated/timeconst.h"
        "include/generated/uapi/linux/version.h"
        "include/generated/utsrelease.h"
    )
    list(LENGTH archive_generated_headers generated_count)
    if(NOT generated_count EQUAL 45)
        message(FATAL_ERROR "Archive generated-header inventory differs")
    endif()
    # Every regular source header is selected directly from the canonical source
    # manifest. Four source symlinks are included because upstream find includes
    # their names; source preparation has already verified the exact tree layout.
    file(STRINGS "${manifest}" archive_manifest_rows REGEX "  \\./(include/|arch/x86/include/).*\\.h$")
    set(archive_source_headers)
    foreach(row IN LISTS archive_manifest_rows)
        string(SUBSTRING "${row}" 68 -1 rel)
        if(rel MATCHES "^(include|arch/x86/include)/generated/" OR NOT rel MATCHES "^[A-Za-z0-9._+,/-]+$")
            message(FATAL_ERROR "Unexpected source-header manifest member: ${rel}")
        endif()
        list(APPEND archive_source_headers "${source}/${rel}")
    endforeach()
    list(LENGTH archive_source_headers regular_count)
    if(NOT regular_count EQUAL 7154)
        message(FATAL_ERROR "Archive regular source-header inventory differs: ${regular_count}")
    endif()
    if(NOT IS_SYMLINK "${source}/include/dt-bindings/clock/qcom,dispcc-sm8150.h")
        message(FATAL_ERROR "Missing source header symlink: include/dt-bindings/clock/qcom,dispcc-sm8150.h")
    endif()
    file(READ_SYMLINK "${source}/include/dt-bindings/clock/qcom,dispcc-sm8150.h" link_target)
    if(NOT link_target STREQUAL "qcom,dispcc-sm8250.h")
        message(FATAL_ERROR "Source header symlink target differs: include/dt-bindings/clock/qcom,dispcc-sm8150.h")
    endif()
    list(APPEND archive_source_headers "${source}/include/dt-bindings/clock/qcom,dispcc-sm8150.h")
    if(NOT IS_SYMLINK "${source}/include/dt-bindings/clock/qcom,dispcc-sm8350.h")
        message(FATAL_ERROR "Missing source header symlink: include/dt-bindings/clock/qcom,dispcc-sm8350.h")
    endif()
    file(READ_SYMLINK "${source}/include/dt-bindings/clock/qcom,dispcc-sm8350.h" link_target)
    if(NOT link_target STREQUAL "qcom,dispcc-sm8250.h")
        message(FATAL_ERROR "Source header symlink target differs: include/dt-bindings/clock/qcom,dispcc-sm8350.h")
    endif()
    list(APPEND archive_source_headers "${source}/include/dt-bindings/clock/qcom,dispcc-sm8350.h")
    if(NOT IS_SYMLINK "${source}/include/dt-bindings/clock/qcom,sm8650-dispcc.h")
        message(FATAL_ERROR "Missing source header symlink: include/dt-bindings/clock/qcom,sm8650-dispcc.h")
    endif()
    file(READ_SYMLINK "${source}/include/dt-bindings/clock/qcom,sm8650-dispcc.h" link_target)
    if(NOT link_target STREQUAL "qcom,sm8550-dispcc.h")
        message(FATAL_ERROR "Source header symlink target differs: include/dt-bindings/clock/qcom,sm8650-dispcc.h")
    endif()
    list(APPEND archive_source_headers "${source}/include/dt-bindings/clock/qcom,sm8650-dispcc.h")
    if(NOT IS_SYMLINK "${source}/include/dt-bindings/input/linux-event-codes.h")
        message(FATAL_ERROR "Missing source header symlink: include/dt-bindings/input/linux-event-codes.h")
    endif()
    file(READ_SYMLINK "${source}/include/dt-bindings/input/linux-event-codes.h" link_target)
    if(NOT link_target STREQUAL "../../uapi/linux/input-event-codes.h")
        message(FATAL_ERROR "Source header symlink target differs: include/dt-bindings/input/linux-event-codes.h")
    endif()
    list(APPEND archive_source_headers "${source}/include/dt-bindings/input/linux-event-codes.h")
    list(SORT archive_source_headers)
    set("${source_output}" "${archive_source_headers}" PARENT_SCOPE)
    set("${generated_output}" "${archive_generated_headers}" PARENT_SCOPE)
endfunction()

if(DEFINED CMAKE_SCRIPT_MODE_FILE)
    cmake_minimum_required(VERSION 3.29)
    foreach(required IN ITEMS N_BUILD N_SOURCE N_BIN N_TOOL_PATH N_OPERATION)
        if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
            message(FATAL_ERROR "Missing archive/certificate production binding: ${required}")
        endif()
    endforeach()
    foreach(root IN ITEMS N_BUILD N_SOURCE N_BIN)
        if(NOT "${${root}}" MATCHES "^/[A-Za-z0-9._+/-]+$" OR NOT IS_DIRECTORY "${${root}}")
            message(FATAL_ERROR "Invalid producer root: ${root}")
        endif()
        file(REAL_PATH "${${root}}" actual_root)
        if(NOT actual_root STREQUAL "${${root}}")
            message(FATAL_ERROR "Noncanonical producer root: ${root}")
        endif()
    endforeach()
    function(nocturne_publish_output trial output)
        if(IS_SYMLINK "${output}" OR IS_DIRECTORY "${output}" OR IS_SYMLINK "${trial}" OR NOT EXISTS "${trial}")
            message(FATAL_ERROR "Unexpected producer output boundary: ${output}")
        endif()
        if(EXISTS "${output}")
            file(SHA256 "${trial}" new_hash)
            file(SHA256 "${output}" old_hash)
            if(new_hash STREQUAL old_hash)
                file(REMOVE "${trial}")
                return()
            endif()
        endif()
        file(RENAME "${trial}" "${output}")
    endfunction()
    if(N_OPERATION STREQUAL "archive")
        if(NOT DEFINED N_TIMESTAMP OR N_TIMESTAMP STREQUAL "" OR NOT DEFINED N_MANIFEST OR NOT EXISTS "${N_MANIFEST}")
            message(FATAL_ERROR "Missing deterministic archive timestamp")
        endif()
        set(parent "${N_BUILD}/kernel")
        file(REAL_PATH "${parent}" actual_parent)
        if(NOT actual_parent STREQUAL parent OR NOT IS_DIRECTORY "${parent}")
            message(FATAL_ERROR "Unexpected archive output parent")
        endif()
        set(work "${parent}/nocturne-kheaders-tmp")
        set(output "${parent}/kheaders_data.tar.xz")
        if(EXISTS "${work}" OR IS_SYMLINK "${work}" OR IS_SYMLINK "${output}" OR IS_DIRECTORY "${output}")
            message(FATAL_ERROR "Unexpected archive output or retained temporary state; reconcile it before retrying")
        endif()
        nocturne_archive_inventory("${N_MANIFEST}" "${N_SOURCE}" source_headers generated_headers)
        foreach(relative IN LISTS generated_headers)
            if(NOT EXISTS "${N_BUILD}/${relative}" OR IS_SYMLINK "${N_BUILD}/${relative}" OR IS_DIRECTORY "${N_BUILD}/${relative}")
                message(FATAL_ERROR "Missing current generated archive header: ${relative}")
            endif()
        endforeach()
        file(MAKE_DIRECTORY "${work}")
        string(REPLACE ";" "\n" source_list "${source_headers}")
        string(REPLACE ";" "\n" generated_list "${generated_headers}")
        file(WRITE "${work}/srclist" "${source_list}\n")
        file(WRITE "${work}/objlist" "${generated_list}\n")
        # The upstream generator performs the source/objtree header merge,
        # SPDX-preserving comment removal and normalized tar/xz production.
        # Its internal temporary tree is confined to this new private folder.
        execute_process(COMMAND "${N_BIN}/env" -i "PATH=${N_TOOL_PATH}" LC_ALL=C
            "HOME=${N_BUILD}" "TMPDIR=${work}" "TAR=${N_BIN}/tar" "XZ=${N_BIN}/xz"
            "srctree=${N_SOURCE}" "${N_BIN}/bash" -e -o pipefail
            "${N_SOURCE}/kernel/gen_kheaders.sh" "${work}/kheaders_data.tar.xz"
            "${work}/srclist" "${work}/objlist" "${N_TIMESTAMP}"
            WORKING_DIRECTORY "${N_BUILD}" RESULT_VARIABLE result)
        if(NOT result STREQUAL "0")
            message(FATAL_ERROR "Kernel-header archive production failed; private operation retained: ${work}")
        endif()
        # The upstream Make-format dependency list is not used by Ninja. Its
        # exact path and scope are known; declared source and generated header
        # dependencies are already present on the custom command.
        if(NOT EXISTS "${work}/.kheaders_data.tar.xz.d" OR IS_SYMLINK "${work}/.kheaders_data.tar.xz.d" OR
           EXISTS "${work}/.tmp_dir" OR IS_SYMLINK "${work}/.tmp_dir" OR
           EXISTS "${work}/.tmp_dir.contents.txt" OR IS_SYMLINK "${work}/.tmp_dir.contents.txt")
            message(FATAL_ERROR "Unexpected upstream archive resource state")
        endif()
        file(GLOB remaining LIST_DIRECTORIES TRUE "${work}/*" "${work}/.*")
        list(SORT remaining)
        set(expected "${work}/.kheaders_data.tar.xz.d;${work}/kheaders_data.tar.xz;${work}/objlist;${work}/srclist")
        if(NOT remaining STREQUAL expected)
            message(FATAL_ERROR "Unexpected archive temporary membership")
        endif()
        nocturne_publish_output("${work}/kheaders_data.tar.xz" "${output}")
        file(REMOVE "${work}/.kheaders_data.tar.xz.d" "${work}/srclist" "${work}/objlist")
        execute_process(COMMAND "${N_BIN}/rmdir" -- "${work}" COMMAND_ERROR_IS_FATAL ANY)
        return()
    elseif(N_OPERATION STREQUAL "certificate")
        if(NOT DEFINED N_CERT OR NOT IS_ABSOLUTE "${N_CERT}" OR IS_SYMLINK "${N_CERT}" OR IS_DIRECTORY "${N_CERT}" OR NOT EXISTS "${N_CERT}" OR
           NOT DEFINED N_CERT_SHA256 OR NOT DEFINED N_DER_SHA256)
            message(FATAL_ERROR "Explicit public PEM certificate and identity required")
        endif()
        file(REAL_PATH "${N_CERT}" actual_cert)
        if(NOT actual_cert STREQUAL N_CERT)
            message(FATAL_ERROR "Noncanonical certificate input")
        endif()
        file(SHA256 "${N_CERT}" actual_hash)
        if(NOT actual_hash STREQUAL N_CERT_SHA256)
            message(FATAL_ERROR "Selected public certificate input identity differs")
        endif()
        file(READ "${N_CERT}" pem)
        # Exactly one public certificate, not a key bundle or multiple PEM blocks.
        if(NOT pem MATCHES "^-----BEGIN CERTIFICATE-----\n[A-Za-z0-9+/=\n]+-----END CERTIFICATE-----\n?$")
            message(FATAL_ERROR "Selected certificate input is not a single public PEM certificate")
        endif()
        set(parent "${N_BUILD}/certs")
        file(REAL_PATH "${parent}" actual_parent)
        if(NOT actual_parent STREQUAL parent OR NOT IS_DIRECTORY "${parent}")
            message(FATAL_ERROR "Unexpected certificate output parent")
        endif()
        set(output "${parent}/signing_key.x509")
        set(trial "${output}.nocturne-new")
        if(EXISTS "${trial}" OR IS_SYMLINK "${trial}" OR IS_SYMLINK "${output}" OR IS_DIRECTORY "${output}")
            message(FATAL_ERROR "Unexpected certificate output boundary")
        endif()
        execute_process(COMMAND "${N_BIN}/env" -i "PATH=${N_TOOL_PATH}" LC_ALL=C "HOME=${N_BUILD}"
            "${parent}/extract-cert" "${N_CERT}" "${trial}"
            WORKING_DIRECTORY "${N_BUILD}" COMMAND_ERROR_IS_FATAL ANY)
        file(SHA256 "${trial}" actual_der)
        if(NOT actual_der STREQUAL N_DER_SHA256)
            message(FATAL_ERROR "Selected public DER identity differs; output retained")
        endif()
        nocturne_publish_output("${trial}" "${output}")
        return()
    else()
        message(FATAL_ERROR "Unknown archive/certificate production operation")
    endif()
endif()

if(NOT KERNEL_ENABLE_MODULE_METADATA OR NOT KERNEL_ENABLE_ARCHIVE_CERT_INPUTS)
    message(FATAL_ERROR "The current module metadata graph is required")
endif()
set(archive_rules "${CMAKE_CURRENT_LIST_FILE}")
set(archive_root "${CMAKE_CURRENT_BINARY_DIR}")
file(MAKE_DIRECTORY "${archive_root}/kernel" "${archive_root}/certs")
foreach(tool IN ITEMS env bash sh tar xz perl find xargs sed rm mkdir rmdir dirname basename)
    if(NOT EXISTS "${KERNEL_HOST_PRODUCER_BIN}/${tool}" OR IS_DIRECTORY "${KERNEL_HOST_PRODUCER_BIN}/${tool}")
        message(FATAL_ERROR "Missing archive/certificate utility: ${tool}")
    endif()
endforeach()
foreach(value IN ITEMS KERNEL_PUBLIC_CERTIFICATE KERNEL_PUBLIC_CERTIFICATE_SHA256 KERNEL_PUBLIC_CERTIFICATE_DER_SHA256)
    if(NOT DEFINED ${value} OR "${${value}}" STREQUAL "")
        message(FATAL_ERROR "Missing explicit public certificate binding: ${value}")
    endif()
endforeach()
foreach(value IN ITEMS KERNEL_PUBLIC_CERTIFICATE_SHA256 KERNEL_PUBLIC_CERTIFICATE_DER_SHA256)
    string(LENGTH "${${value}}" digest_length)
    if(NOT digest_length EQUAL 64 OR NOT "${${value}}" MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "Invalid public certificate identity: ${value}")
    endif()
endforeach()
if(NOT IS_ABSOLUTE "${KERNEL_PUBLIC_CERTIFICATE}" OR IS_SYMLINK "${KERNEL_PUBLIC_CERTIFICATE}" OR NOT EXISTS "${KERNEL_PUBLIC_CERTIFICATE}" OR IS_DIRECTORY "${KERNEL_PUBLIC_CERTIFICATE}")
    message(FATAL_ERROR "Missing selected public certificate")
endif()
file(SHA256 "${KERNEL_PUBLIC_CERTIFICATE}" actual_public_cert_hash)
if(NOT actual_public_cert_hash STREQUAL KERNEL_PUBLIC_CERTIFICATE_SHA256)
    message(FATAL_ERROR "Selected public certificate hash differs")
endif()
foreach(option IN ITEMS "CONFIG_IKHEADERS=m" "CONFIG_SYSTEM_TRUSTED_KEYS=\"\"" "CONFIG_SYSTEM_REVOCATION_KEYS=\"\"" "CONFIG_SYSTEM_BLACKLIST_HASH_LIST=\"\"" "CONFIG_MODULE_SIG=y")
    file(STRINGS "${config_input}" config_lines REGEX "^${option}$")
    if(NOT config_lines STREQUAL option)
        message(FATAL_ERROR "Archive/certificate fixed profile differs: ${option}")
    endif()
endforeach()
# Complete the archive-only header membership from the actual x86 mandatory,
# generic and syscall rules; existing twenty-five wrappers remain untouched.
nocturne_forward_header(arch/x86/include/generated/asm/kexec_handover.h include/asm-generic/kexec_handover.h kexec_handover)
nocturne_forward_header(arch/x86/include/generated/asm/module.lds.h include/asm-generic/module.lds.h module.lds)
function(nocturne_archive_syscall output generator table)
    add_custom_command(OUTPUT "${archive_root}/${output}"
        COMMAND "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/${generator}" ${ARGN}
            "${KERNEL_SOURCE}/arch/x86/entry/syscalls/${table}" "${output}"
        DEPENDS "${KERNEL_SOURCE}/scripts/${generator}" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/${table}"
            "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile" "${archive_rules}"
            "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/sed"
            "${KERNEL_HOST_PRODUCER_BIN}/grep" "${KERNEL_HOST_PRODUCER_BIN}/tr"
        WORKING_DIRECTORY "${archive_root}" COMMENT "Generate archive-only ${output}" VERBATIM)
endfunction()
nocturne_archive_syscall(arch/x86/include/generated/asm/syscalls_32.h syscalltbl.sh syscall_32.tbl --abis i386)
nocturne_archive_syscall(arch/x86/include/generated/uapi/asm/unistd_32.h syscallhdr.sh syscall_32.tbl --abis i386 --emit-nr)
nocturne_archive_syscall(arch/x86/include/generated/uapi/asm/unistd_x32.h syscallhdr.sh syscall_64.tbl --abis common,x32 --emit-nr --offset __X32_SYSCALL_BIT)
nocturne_archive_inventory("${KERNEL_SOURCE_MANIFEST}" "${KERNEL_SOURCE}" archive_source_headers archive_generated_headers)
set(archive_generated_paths)
foreach(relative IN LISTS archive_generated_headers)
    list(APPEND archive_generated_paths "${archive_root}/${relative}")
endforeach()
set(archive_common
    "-DN_BUILD=${archive_root}" "-DN_SOURCE=${KERNEL_SOURCE}" "-DN_BIN=${KERNEL_HOST_PRODUCER_BIN}"
    "-DN_TOOL_PATH=${KERNEL_TOOL_PATH}")
set(archive_tool_paths)
foreach(tool IN ITEMS env bash tar xz perl find xargs sed rm mkdir rmdir dirname basename)
    list(APPEND archive_tool_paths "${KERNEL_HOST_PRODUCER_BIN}/${tool}")
endforeach()
add_custom_command(OUTPUT "${archive_root}/kernel/kheaders_data.tar.xz"
    COMMAND "${CMAKE_COMMAND}" ${archive_common} -DN_OPERATION=archive "-DN_MANIFEST=${KERNEL_SOURCE_MANIFEST}" "-DN_TIMESTAMP=${nocturne_build_timestamp}" -P "${archive_rules}"
    DEPENDS ${archive_source_headers} ${archive_generated_paths} "${KERNEL_SOURCE_MANIFEST}"
        "${KERNEL_SOURCE}/kernel/gen_kheaders.sh" "${KERNEL_SOURCE}/kernel/Makefile" "${archive_rules}"
        "${config_input}" "${CMAKE_CURRENT_LIST_DIR}/target-preparation.cmake" ${archive_tool_paths}
    WORKING_DIRECTORY "${archive_root}" COMMENT "Produce deterministic kernel header archive" VERBATIM)
add_custom_command(OUTPUT "${archive_root}/certs/signing_key.x509"
    COMMAND "${CMAKE_COMMAND}" ${archive_common} -DN_OPERATION=certificate
        "-DN_CERT=${KERNEL_PUBLIC_CERTIFICATE}" "-DN_CERT_SHA256=${KERNEL_PUBLIC_CERTIFICATE_SHA256}"
        "-DN_DER_SHA256=${KERNEL_PUBLIC_CERTIFICATE_DER_SHA256}" -P "${archive_rules}"
    DEPENDS "${KERNEL_PUBLIC_CERTIFICATE}" "${archive_root}/certs/extract-cert" "${archive_rules}"
        "${config_input}" "${KERNEL_SOURCE}/certs/Makefile"
    WORKING_DIRECTORY "${archive_root}" COMMENT "Produce selected public module certificate DER" VERBATIM)
# The fixed profile explicitly selects empty additional trust and revocation
# lists. The existing upstream extract-cert producer creates those empty lists.
foreach(name IN ITEMS x509_certificate_list x509_revocation_list)
    add_custom_command(OUTPUT "${archive_root}/certs/${name}"
        COMMAND "${archive_root}/certs/extract-cert" "" "certs/${name}"
        DEPENDS "${archive_root}/certs/extract-cert" "${KERNEL_SOURCE}/certs/Makefile" "${config_input}"
        WORKING_DIRECTORY "${archive_root}" COMMENT "Produce configured empty ${name}" VERBATIM)
endforeach()
add_custom_command(OUTPUT "${archive_root}/certs/blacklist_hash_list"
    COMMAND "${CMAKE_COMMAND}" -E echo NULL > certs/blacklist_hash_list
    DEPENDS "${config_input}" "${KERNEL_SOURCE}/certs/Makefile"
    WORKING_DIRECTORY "${archive_root}" COMMENT "Produce configured empty blacklist hash list" VERBATIM)
# Select the four exact target compile contexts from the SHA-bound retained
# recipe. Replace only location bindings and the previously normalized debug
# prefixes. Every generated binary input now has a producer above.
nocturne_read_direct_template("integration-i09.cmake.in"
    "af6832ef860cbf2d63f4570566d86f5b1db3d908cd47e15ed6b7250db1d0ccd2" archive_original_rules)
set(N_DIRECT_BUILD "${archive_root}")
set(N_GENERATED_ROOT "${archive_root}")
set(N_KERNEL_SOURCE "${KERNEL_SOURCE}")
set(N_COMPILER_DIR "${KERNEL_CC_PREFIX}")
set(N_GCC_RUNTIME "${KERNEL_RUNTIME_PREFIX}")
set(N_HOST_BIN "${KERNEL_HOST_PRODUCER_BIN}")
foreach(relative IN ITEMS kernel/kheaders.o certs/system_certificates.o certs/revocation_certificates.o certs/blacklist_hashes.o)
    string(FIND "${archive_original_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/${relative}\"" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing retained archive/certificate context: ${relative}")
    endif()
    string(SUBSTRING "${archive_original_rules}" ${begin} -1 block)
    string(FIND "${block}" "VERBATIM)" end)
    if(end LESS 0)
        message(FATAL_ERROR "Invalid archive/certificate context: ${relative}")
    endif()
    math(EXPR length "${end}+9")
    string(SUBSTRING "${block}" 0 ${length} block)
    string(REPLACE [=["-fdebug-prefix-map=@N_DIRECT_BUILD@=@N_GENERATED_ROOT@"]=] [=[${nocturne_direct_debug_flags}]=] block "${block}")
    string(REPLACE [=[${frozen_inputs}]=] [=[${frozen_inputs} nocturne_direct_generated_ready]=] block "${block}")
    if(relative STREQUAL "kernel/kheaders.o")
        string(REPLACE [=[DEPFILE "@N_DIRECT_BUILD@/kernel/kheaders.o.d"]=]
            [=[BYPRODUCTS "@N_DIRECT_BUILD@/kernel/kheaders.o.d"
    DEPFILE "@N_DIRECT_BUILD@/kernel/kheaders.o.d"]=] block "${block}")
    endif()
    string(CONFIGURE "${block}" bound @ONLY)
    string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
    if(bound MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unresolved archive/certificate template binding")
    endif()
    cmake_language(EVAL CODE "${bound}")
endforeach()
unset(archive_original_rules)
unset(block)
unset(bound)
add_custom_target(kernel_archive_certificate_inputs DEPENDS
    "${archive_root}/kernel/kheaders_data.tar.xz" "${archive_root}/kernel/kheaders.o"
    "${archive_root}/kernel/.kheaders.o.cmd" "${archive_root}/certs/system_certificates.o"
    "${archive_root}/certs/revocation_certificates.o" "${archive_root}/certs/blacklist_hashes.o")
