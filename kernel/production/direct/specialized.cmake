# Independent specialized and prelink consumers (fixed maintained 7.3.9 profile).
# Retain the established compile/link definitions; reuse the existing producers.
# No target introduced here is automatically selected by a default build.
nocturne_read_direct_template("link-archive-i06.cmake.in"
    "5a6a4c1879d0e1404902f0d3ca5b122b04dfcc199951e493134742edde7d6ca0" specialized_rules)
string(REPLACE "@N_HOST_BIN@" [=[${KERNEL_HOST_PRODUCER_BIN}]=] specialized_rules "${specialized_rules}")
string(REPLACE " ALL DEPENDS" " DEPENDS" specialized_rules "${specialized_rules}")
cmake_language(EVAL CODE "${specialized_rules}")
unset(specialized_rules)

nocturne_read_direct_template("assembly-link-i07.cmake.in"
    "9a78364334702223fc7af4d2fa2733809575684d2b6d12351cfc1b5dd59c9c03" specialized_rules)
# Remove the obsolete second depfile-rebasing pass. Compilation and depfiles
# now share the current build root, as in the ordinary consumer rules.
set(old_asm_rebase [=[        COMMAND "${CMAKE_COMMAND}" -E cmake_transform_depfile Ninja gccdepfile
            "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}" "${KERNEL_GENERATED_ROOT}" "${raw}" "${depfile}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${raw}"
]=])
string(REPLACE "${old_asm_rebase}" "" specialized_rules "${specialized_rules}")
nocturne_bind_direct_rules("${specialized_rules}" specialized_rules)
if(specialized_rules MATCHES "cmake_transform_depfile")
    message(FATAL_ERROR "Historical assembly depfile rebase retained")
endif()
cmake_language(EVAL CODE "${specialized_rules}")
unset(specialized_rules)

nocturne_read_direct_template("generated-link-i08.cmake.in"
    "873b511770aca2034b0be73defc89d72628924fd0b8adc824415ecc64c5f30ff" specialized_rules)
nocturne_read_direct_template("shipped-certs-i08.cmake.in"
    "bfb6d1c5658690218dde760ff567bfaa05cad0bc95bee0e70001aff0e2804431" shipped_rule)
unset(shipped_rule)
# Nineteen generator commands are already owned by the earlier producer graph.
# Select exactly the seven still-needed source producers from the retained recipe.
set(specialized_sources
    "drivers/tty/vt/defkeymap.c"
    "fs/unicode/utf8data.c"
    "lib/raid/raid6/int1.c"
    "lib/raid/raid6/int2.c"
    "lib/raid/raid6/int4.c"
    "lib/raid/raid6/int8.c"
    "net/wireless/shipped-certs.c"
)
set(new_generator_rules "")
foreach(relative IN LISTS specialized_sources)
    set(marker "add_custom_command(OUTPUT \"\${CMAKE_CURRENT_BINARY_DIR}/${relative}\"")
    string(FIND "${specialized_rules}" "${marker}" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing specialized source producer: ${relative}")
    endif()
    string(SUBSTRING "${specialized_rules}" ${begin} -1 block)
    string(FIND "${block}" "VERBATIM)" end)
    if(end LESS 0)
        message(FATAL_ERROR "Invalid specialized source producer: ${relative}")
    endif()
    math(EXPR length "${end}+9")
    string(SUBSTRING "${block}" 0 ${length} block)
    get_filename_component(parent "${CMAKE_CURRENT_BINARY_DIR}/${relative}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent}")
    string(APPEND new_generator_rules "${block}\n")
endforeach()
string(FIND "${specialized_rules}" "add_custom_target(kernel_i08_generated_inputs DEPENDS" begin)
if(begin LESS 0)
    message(FATAL_ERROR "Missing specialized consumer boundary")
endif()
string(SUBSTRING "${specialized_rules}" ${begin} -1 specialized_rules)
set(specialized_rules "${new_generator_rules}${specialized_rules}")
string(REPLACE "@N_HOST_BIN@" [=[${KERNEL_HOST_PRODUCER_BIN}]=] specialized_rules "${specialized_rules}")
string(REPLACE [=[${CMAKE_CURRENT_SOURCE_DIR}/shipped-certs-i08.cmake]=]
    [=[${nocturne_direct_template_dir}/shipped-certs-i08.cmake.in]=] specialized_rules "${specialized_rules}")
string(REPLACE [=[            "-fdebug-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=${KERNEL_GENERATED_ROOT}"
]=] "" specialized_rules "${specialized_rules}")
string(REPLACE [=[DEPENDS ${inputs} ${frozen_inputs}]=]
    [=[DEPENDS ${inputs} ${frozen_inputs} nocturne_direct_generated_ready]=] specialized_rules "${specialized_rules}")
nocturne_bind_direct_rules("${specialized_rules}" specialized_rules)
cmake_language(EVAL CODE "${specialized_rules}")
unset(specialized_rules)
# New source generators have no target-object prerequisites. Share the cold
# build ordering with the ordinary graph; actual depfiles track file changes.
add_dependencies(nocturne_direct_generated_ready kernel_i08_generated_inputs)
add_custom_target(kernel_prelink_consumers)
add_dependencies(kernel_prelink_consumers kernel_ordinary_c23_consumers kernel_i06 kernel_i07 kernel_i08)
# Bounded real production scope: every specialized leaf, a small relocatable
# link and a thin archive (and the three ordinary prerequisites of those two).
add_custom_target(kernel_specialized_consumers DEPENDS
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/coco/tdx/tdcall.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aegis128-aesni-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aes-ctr-avx-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aes-gcm-aesni-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aes-gcm-vaes-avx2.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aes-gcm-vaes-avx512.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aes-xts-avx-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aesni-intel_asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aria-aesni-avx-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aria-aesni-avx2-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/aria-gfni-avx512-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/blowfish-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/camellia-aesni-avx-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/camellia-aesni-avx2-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/camellia-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/cast5-avx-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/cast6-avx-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/serpent-avx-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/serpent-avx2-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/serpent-sse2-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/sm4-aesni-avx-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/sm4-aesni-avx2-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/twofish-avx-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/twofish-x86_64-asm_64-3way.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/crypto/twofish-x86_64-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/entry.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/entry_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/entry_64_fred.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/thunk.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/acpi/madt_playdead.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/acpi/wakeup_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/cpu/capflags.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/ftrace_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/head_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/ibt_selftest.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/irqflags.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/relocate_kernel_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kvm/svm/vmenter.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kvm/vmx/vmenter.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/bhi.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/clear_page_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/cmpxchg16b_emu.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/copy_mc_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/copy_page_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/copy_user_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/copy_user_uncached_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/csum-copy_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/getuser.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/hweight.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/memcpy_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/memmove_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/memset_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/msr-reg.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/putuser.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/retpoline.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/mm/mem_encrypt_boot.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/net/bpf_timed_may_goto.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/platform/efi/efi_stub_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/platform/pvh/head.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/power/hibernate_asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/virt/vmx/tdx/seamcall.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/xen/xen-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/mscode.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/pkcs7.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/pkcs8.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/pkcs8_key_parser.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/x509.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/asymmetric_keys/x509_akid.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/ecdsasignature.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/ecrdsa_params.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/ecrdsa_pub_key.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/rsaprivkey.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/crypto/rsapubkey.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/consolemap_deftbl.o"
    "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/defkeymap.o"
    "${CMAKE_CURRENT_BINARY_DIR}/fs/smb/client/cifs_spnego_negtokeninit.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/fs/smb/server/ksmbd_spnego_negtokeninit.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/fs/smb/server/ksmbd_spnego_negtokentarg.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/fs/unicode/built-in.a"
    "${CMAKE_CURRENT_BINARY_DIR}/fs/unicode/utf8data.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/x86/crc16-msb-pclmul.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/x86/crc32-pclmul.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/x86/crc32c-3way.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/x86/crc64-pclmul.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/aes-aesni.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/blake2s-core.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/chacha-avx2-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/chacha-avx512vl-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/chacha-ssse3-x86_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/ghash-pclmul.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/nh-avx2.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/nh-sse2.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/polyval-pclmul-avx.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha1-avx2-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha1-ni-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha1-ssse3-and-avx.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha256-avx-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha256-avx2-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha256-ni-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha256-ssse3-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha512-avx-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha512-avx2-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sha512-ssse3-asm.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crypto/x86/sm3-avx-asm_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/raid/raid6/int1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/raid/raid6/int2.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/raid/raid6/int4.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/raid/raid6/int8.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/raid/raid6/tables.o"
    "${CMAKE_CURRENT_BINARY_DIR}/net/ipv4/netfilter/nf_nat_snmp_basic.asn1.o"
    "${CMAKE_CURRENT_BINARY_DIR}/net/wireless/shipped-certs.o"
    "${CMAKE_CURRENT_BINARY_DIR}/security/ipe/boot_policy.o"
    "${CMAKE_CURRENT_BINARY_DIR}/security/keys/trusted-keys/tpm2key.asn1.o"
)
