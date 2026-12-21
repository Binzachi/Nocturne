# Generated kernel inputs, using the established corrected Increment 10
# hosted C23 compilation and generation contracts. Production inputs are the
# maintained source, separate hosted overlay, new configuration and tools.
# The old reference tree and its artifacts are not production inputs.
foreach(binding IN ITEMS KERNEL_HOST_PRODUCER_BIN KERNEL_HOST_OVERLAY)
    if(NOT DEFINED ${binding} OR NOT IS_DIRECTORY "${${binding}}")
        message(FATAL_ERROR "Missing explicit hosted-producer binding: ${binding}")
    endif()
endforeach()
foreach(binding IN ITEMS KERNEL_SOURCE KERNEL_HOST_OVERLAY KERNEL_CC
                         KERNEL_CC_PREFIX KERNEL_RUNTIME_PREFIX
                         KERNEL_HOST_PRODUCER_BIN CMAKE_CURRENT_BINARY_DIR)
    if(NOT "${${binding}}" MATCHES "^/[A-Za-z0-9._+/-]+$" OR
       "${${binding}}" MATCHES "//|(^|/)\\.\\.?(/|$)")
        message(FATAL_ERROR "Invalid hosted-production binding: ${binding}")
    endif()
    file(REAL_PATH "${${binding}}" resolved)
    if(NOT resolved STREQUAL "${${binding}}")
        message(FATAL_ERROR "Aliased hosted-production binding: ${binding}")
    endif()
endforeach()
foreach(tool IN ITEMS "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as"
                      "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld")
    if(NOT EXISTS "${tool}" OR IS_DIRECTORY "${tool}")
        message(FATAL_ERROR "Missing declared hosted tool: ${tool}")
    endif()
endforeach()
set_property(GLOBAL PROPERTY nocturne_host_generator_paths "")
set_property(GLOBAL PROPERTY nocturne_host_generated_paths "")

# Preserve the established I10 compiler flags and explicit prerequisites;
# compiler depfiles also account for transitively consumed headers.
function(nocturne_host_generator relative input)
    cmake_parse_arguments(PARSE_ARGV 2 p "" "" "INCLUDES;DEPS")
    if(p_UNPARSED_ARGUMENTS OR p_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid hosted generator declaration: ${relative}")
    endif()
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${relative}")
    cmake_path(GET out PARENT_PATH parent)
    file(MAKE_DIRECTORY "${parent}")
    add_custom_command(OUTPUT "${out}"
        COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/"
            "-MD" "-MF" "${out}.d" "-MT" "${out}"
            "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2"
            "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE"
            "-I" "${KERNEL_SOURCE}/scripts/include" ${p_INCLUDES}
            "-I" "${parent}" "-o" "${out}" "${input}"
        DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as"
            "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld"
            "${input}" ${p_DEPS} "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        COMMENT "HOST-C23 ${relative}" DEPFILE "${out}.d" VERBATIM)
    set_property(GLOBAL APPEND PROPERTY nocturne_host_generator_paths "${relative}")
endfunction()

# Produce a declared file from a hosted generator's standard output. The
# original relative output spellings are preserved; the root is this build.
function(nocturne_generate_stdout relative generator)
    cmake_parse_arguments(PARSE_ARGV 2 p "" "" "ARGS;DEPS")
    if(p_UNPARSED_ARGUMENTS OR p_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid generated output declaration: ${relative}")
    endif()
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${relative}")
    cmake_path(GET out PARENT_PATH parent)
    file(MAKE_DIRECTORY "${parent}")
    add_custom_command(OUTPUT "${out}"
        COMMAND "${CMAKE_CURRENT_BINARY_DIR}/${generator}" ${p_ARGS} > "${relative}"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${generator}" ${p_DEPS}
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        COMMENT "GENERATE ${relative}" VERBATIM)
    set_property(GLOBAL APPEND PROPERTY nocturne_host_generated_paths "${relative}")
endfunction()

# ASN.1 and Xe generators receive their output file names as arguments, not
# through shell redirection. Both output files share one producer edge.
function(nocturne_generate_pair stem generator input)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${stem}")
    cmake_path(GET out PARENT_PATH parent)
    file(MAKE_DIRECTORY "${parent}")
    add_custom_command(OUTPUT "${out}.c" "${out}.h"
        COMMAND "${CMAKE_CURRENT_BINARY_DIR}/${generator}" "${input}" "${stem}.c" "${stem}.h"
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${generator}" "${input}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        COMMENT "GENERATE ${stem}.c and .h" VERBATIM)
    set_property(GLOBAL APPEND PROPERTY nocturne_host_generated_paths "${stem}.c" "${stem}.h")
endfunction()

nocturne_host_generator(scripts/asn1_compiler "${KERNEL_HOST_OVERLAY}/scripts/asn1_compiler.c"
    INCLUDES "-I${KERNEL_SOURCE}/include"
    DEPS "${KERNEL_SOURCE}/include/linux/asn1_ber_bytecode.h" "${KERNEL_SOURCE}/include/linux/asn1.h")
foreach(stem IN ITEMS crypto/asymmetric_keys/mscode crypto/asymmetric_keys/pkcs7
                      crypto/asymmetric_keys/pkcs8 crypto/asymmetric_keys/x509
                      crypto/asymmetric_keys/x509_akid crypto/ecdsasignature
                      crypto/ecrdsa_params crypto/ecrdsa_pub_key crypto/rsaprivkey
                      crypto/rsapubkey fs/smb/client/cifs_spnego_negtokeninit
                      fs/smb/server/ksmbd_spnego_negtokeninit fs/smb/server/ksmbd_spnego_negtokentarg
                      net/ipv4/netfilter/nf_nat_snmp_basic security/keys/trusted-keys/tpm2key)
    nocturne_generate_pair("${stem}.asn1" scripts/asn1_compiler "${KERNEL_SOURCE}/${stem}.asn1")
endforeach()

nocturne_host_generator(drivers/tty/vt/conmakehash "${KERNEL_SOURCE}/drivers/tty/vt/conmakehash.c")
nocturne_generate_stdout(drivers/tty/vt/consolemap_deftbl.c drivers/tty/vt/conmakehash
    ARGS "${KERNEL_SOURCE}/drivers/tty/vt/cp437.uni" DEPS "${KERNEL_SOURCE}/drivers/tty/vt/cp437.uni")

nocturne_host_generator(lib/raid/raid6/mktables "${KERNEL_SOURCE}/lib/raid/raid6/mktables.c")
nocturne_generate_stdout(lib/raid/raid6/tables.c lib/raid/raid6/mktables)

nocturne_host_generator(lib/crc/gen_crc32table "${KERNEL_SOURCE}/lib/crc/gen_crc32table.c"
    DEPS "${KERNEL_SOURCE}/include/linux/crc32poly.h")
nocturne_host_generator(lib/crc/gen_crc64table "${KERNEL_SOURCE}/lib/crc/gen_crc64table.c")
foreach(width IN ITEMS 32 64)
    nocturne_generate_stdout("lib/crc/crc${width}table.h" "lib/crc/gen_crc${width}table")
endforeach()

nocturne_host_generator(drivers/gpu/drm/radeon/mkregtable "${KERNEL_SOURCE}/drivers/gpu/drm/radeon/mkregtable.c")
foreach(chip IN ITEMS cayman evergreen r100 r200 r300 r420 r600 rn50 rs600 rv515)
    set(registry "${KERNEL_SOURCE}/drivers/gpu/drm/radeon/reg_srcs/${chip}")
    nocturne_generate_stdout("drivers/gpu/drm/radeon/${chip}_reg_safe.h" drivers/gpu/drm/radeon/mkregtable
        ARGS "${registry}" DEPS "${registry}")
endforeach()

nocturne_host_generator(drivers/gpu/drm/xe/xe_gen_wa_oob "${KERNEL_SOURCE}/drivers/gpu/drm/xe/xe_gen_wa_oob.c")
foreach(stem IN ITEMS xe_wa_oob xe_device_wa_oob)
    nocturne_generate_pair("drivers/gpu/drm/xe/generated/${stem}" drivers/gpu/drm/xe/xe_gen_wa_oob
        "${KERNEL_SOURCE}/drivers/gpu/drm/xe/${stem}.rules")
endforeach()

nocturne_host_generator(scripts/ipe/polgen/polgen "${KERNEL_SOURCE}/scripts/ipe/polgen/polgen.c"
    INCLUDES "-I${KERNEL_SOURCE}/include" "-I${KERNEL_SOURCE}/include/uapi")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/security/ipe")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/ipe/boot_policy.c"
    COMMAND "${CMAKE_CURRENT_BINARY_DIR}/scripts/ipe/polgen/polgen" "security/ipe/boot_policy.c"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/scripts/ipe/polgen/polgen"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE security/ipe/boot_policy.c" VERBATIM)
set_property(GLOBAL APPEND PROPERTY nocturne_host_generated_paths security/ipe/boot_policy.c)

nocturne_host_generator(security/selinux/genheaders "${KERNEL_SOURCE}/security/selinux/genheaders.c"
    INCLUDES "-I${KERNEL_SOURCE}/security/selinux/include"
    DEPS "${KERNEL_SOURCE}/security/selinux/include/classmap.h"
         "${KERNEL_SOURCE}/security/selinux/include/initial_sid_to_string.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/selinux/flask.h"
                          "${CMAKE_CURRENT_BINARY_DIR}/security/selinux/av_permissions.h"
    COMMAND "${CMAKE_CURRENT_BINARY_DIR}/security/selinux/genheaders" "security/selinux/flask.h" "security/selinux/av_permissions.h"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/security/selinux/genheaders"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE SELinux headers" VERBATIM)
set_property(GLOBAL APPEND PROPERTY nocturne_host_generated_paths security/selinux/flask.h security/selinux/av_permissions.h)

get_property(generators GLOBAL PROPERTY nocturne_host_generator_paths)
get_property(generated GLOBAL PROPERTY nocturne_host_generated_paths)
list(SORT generators)
list(SORT generated)
list(LENGTH generators generator_count)
list(LENGTH generated output_count)
if(NOT generator_count EQUAL 9 OR NOT output_count EQUAL 51)
    message(FATAL_ERROR "Unexpected hosted production scope")
endif()
set(outputs "${generated}")
list(TRANSFORM outputs PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
add_custom_target(kernel_generated_inputs DEPENDS ${outputs})
string(REPLACE ";" "\n" generator_list "${generators}")
string(REPLACE ";" "\n" output_list "${generated}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nocturne-host-generators.txt" CONTENT "${generator_list}\n")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nocturne-generated-inputs.txt" CONTENT "${output_list}\n")
