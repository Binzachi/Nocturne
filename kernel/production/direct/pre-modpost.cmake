# SPDX-License-Identifier: GPL-2.0-only
# Fixed-profile pre-Modpost production. Reuse the exact retained production
# definitions; do not consume an earlier build or its command records.
if(NOT KERNEL_ENABLE_ARCHIVE_CERT_INPUTS OR NOT KERNEL_ENABLE_MODULE_METADATA)
    message(FATAL_ERROR "Pre-Modpost production requires the independent prerequisite graph")
endif()
nocturne_read_direct_template("integration-i09.cmake.in"
    "af6832ef860cbf2d63f4570566d86f5b1db3d908cd47e15ed6b7250db1d0ccd2" premodpost_rules)
# Restrict the working text to the exact pre-Modpost boundary. No final-link,
# image-construction or final module compilation is selected in this increment.
string(FIND "${premodpost_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/vmlinux.unstripped\"" premodpost_end)
if(premodpost_end LESS 0)
    message(FATAL_ERROR "Missing pre-Modpost recipe boundary")
endif()
string(SUBSTRING "${premodpost_rules}" 0 ${premodpost_end} premodpost_rules)
set(N_DIRECT_BUILD "${CMAKE_CURRENT_BINARY_DIR}")
set(N_GENERATED_ROOT "${CMAKE_CURRENT_BINARY_DIR}")
set(N_KERNEL_SOURCE "${KERNEL_SOURCE}")
set(N_COMPILER_DIR "${KERNEL_CC_PREFIX}")
set(N_GCC_RUNTIME "${KERNEL_RUNTIME_PREFIX}")
set(N_HOST_BIN "${KERNEL_HOST_PRODUCER_BIN}")
set(N_DIRECT_RECIPE "${CMAKE_CURRENT_BINARY_DIR}/nocturne-final-recipes")
function(nocturne_premodpost_wrapper name expected)
    nocturne_read_direct_template("${name}.in" "${expected}" wrapper)
    string(CONFIGURE "${wrapper}" bound @ONLY)
    string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
    if(bound MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unresolved script binding: ${name}")
    endif()
    set(output "${N_DIRECT_RECIPE}/${name}")
    get_filename_component(parent "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent}")
    file(REAL_PATH "${parent}" parent_real)
    if(NOT parent STREQUAL parent_real OR IS_SYMLINK "${output}" OR IS_DIRECTORY "${output}")
        message(FATAL_ERROR "Unexpected recipe output boundary: ${name}")
    endif()
    file(CONFIGURE OUTPUT "${output}" CONTENT "${bound}" @ONLY)
endfunction()
nocturne_premodpost_wrapper("i09-recipes/arch/x86/entry/vdso/vdso64/vdso64-image.c.sh"
    "0fd1bfc0e08b8212cd985b97aca42fdc385d8e039f99773058ac65e7b7d12437")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/entry/vdso/vdso64/vdso64.so.dbg.sh"
    "a1ecdaf58efa8b521c2b06af5aa686c926effb709d3f5d7cbb5da73471b673f6")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/entry/vdso/vdso64/vdso64.so.sh"
    "296a15def196aaa5cf45e92e4cf384cce8786565516e453f4e89fc966cb61dc1")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/purgatory/purgatory.chk.sh"
    "cc78c4ab4ab6e2ef3b60d052fae805536a4fc5efa4ed1acee722b0d5e878222f")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/purgatory/purgatory.ro.sh"
    "ab3b33eca71f5fec3b15db2b9d4bf00e7b3cbe340323528eee13c94f06d1467f")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/realmode/rm/pasyms.h.sh"
    "31d8509b80743763aaf025e8dfcb6f2aa1ef364d1aec0c4d896ae2192af85947")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/realmode/rm/realmode.bin.sh"
    "4e2e7edb8009f5f06d2cf58f6cda2e5090b1d70a78720593358d79122c281a00")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/realmode/rm/realmode.elf.sh"
    "700577b1827d4f6dbb1dea22b76c4877f2103898cf84814217fca3a36fafd2af")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/realmode/rm/realmode.relocs.sh"
    "1043246287d2874361f57da3502bc2b74debfff8242f43ecc1ab25cd4da82b4e")
nocturne_premodpost_wrapper("i09-recipes/built-in-fixup.a.sh"
    "c14b9f858d22848d5bd6b9d1daa5185eb2dc59ea9da5f51a34c42f31c8dca938")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/alignedmem.stub.o.sh"
    "886cdc49d19da20d3e4787720f23e2830149fbe91931cd5d022f1dabc6e3d875")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/bitmap.stub.o.sh"
    "52bb918fbe69b7226ef36ec6497c11f4ebc4674fc5c7d46de03ff8fc5cdcdc24")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/efi-stub-helper.stub.o.sh"
    "4543ae8ac8805b33208d72bf7416ef9097c6673a1ad4fd0655787b925aac5153")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/file.stub.o.sh"
    "b891e607780f25c48aeba73afc3dde00d276f1f0fd54ca40cc240e50f307ba59")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/find.stub.o.sh"
    "b469ed819457a23f2e8d7c9363c25559e56123916b0486b25a9d4f4fc8701fc1")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/gop.stub.o.sh"
    "6ccf9469a7d2426d65a0ac418a1534bfd2c0881ab2a039502b46935f9f867b05")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/lib-cmdline.stub.o.sh"
    "1191f32eeaeb5f4bd8134fd52abc702405e39d619d572064c285d339dbd6d4f1")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/lib-ctype.stub.o.sh"
    "6079b7f846edd4fb525441357563e32f996ceba187645eeca046adfc0aa9c29d")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/mem.stub.o.sh"
    "4f839436f459d8c110160f0a2ba836c90780f443ac7ddb7b8d7f49f8b018622c")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/pci.stub.o.sh"
    "2c6992fc2c52653523ac575f459a0db350af11ffc06946d5495cd1661193bf91")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/printk.stub.o.sh"
    "e8070356a5b75ab70472e060d5ba2c366e5cd62221c0a400400fde9c9dfdc8d9")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/random.stub.o.sh"
    "a9aa74d5d2e651d4e32855c02b4954a9e15947c289d8d1e224ee5b5f2527abd4")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/randomalloc.stub.o.sh"
    "8941974ecec9187e2ca1c5619f6eea31a39620272c5e27e28f29a559b4fb68bb")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/secureboot.stub.o.sh"
    "aa372de83ae28cee0a9a51941de880fbcbe93cfd57b62d682eba94d28ad516ea")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/skip_spaces.stub.o.sh"
    "07097b7e583216f970609106e373b4a718a10dc6f09d77551ae43cd5eb4e2c1e")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/smbios.stub.o.sh"
    "373dfbb9b9dce9e3fa40fa520a09a5049be94b3ab4283f7d3573a5f5d7e789c2")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/tpm.stub.o.sh"
    "8c08f35a097c6d6fa268d2eccb8d1bbf1b0b99a34c60c6bb71f5c057845a262e")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/unaccepted_memory.stub.o.sh"
    "2749e64bfd501f3d4608113ff1335c260d545efb5be56bac664dd8e394a108eb")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/vsprintf.stub.o.sh"
    "d53ae75c0260a07cad61d148ec17f4672377322c3097a8262dc956aad1deb068")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/x86-5lvl.stub.o.sh"
    "ee447084716650be6c97e4bf73be981f1d892ff8b7dedcae423aad348f070fed")
nocturne_premodpost_wrapper("i09-recipes/drivers/firmware/efi/libstub/x86-stub.stub.o.sh"
    "857432026e8fcc1497a9c3f49ab1e49629e3b5eb6248d1457f9d64aa60126718")
nocturne_premodpost_wrapper("i09-recipes/lib/crypto/x86/poly1305-x86_64-cryptogams.S.sh"
    "f7bbfa3d93ab9f973cb4a1f1259a0de7e559b7a38557c905cacc92b0315f91fb")
nocturne_premodpost_wrapper("i09-recipes/usr/initramfs_data.cpio.sh"
    "ad5b6326e19bf7d13e8adc2b5d5a0ef0ce35d18958232ed594ea311f85012436")
nocturne_premodpost_wrapper("i09-recipes/usr/initramfs_inc_data.sh"
    "324fe3eca6636513f02bfa22932a73b70d3a1b914755dd0e810ce41c4e4d4fdb")
nocturne_premodpost_wrapper("i09-recipes/vmlinux.a.sh"
    "7e23099d0d2ebc74393f1f8bd3ae601b6f622324b0ea7be208386fe9215cd6a5")
set(nocturne_premodpost_new_outputs
    "arch/x86/boot/a20.o"
    "arch/x86/boot/cmdline.o"
    "arch/x86/boot/cpu.o"
    "arch/x86/boot/cpucheck.o"
    "arch/x86/boot/cpuflags.o"
    "arch/x86/boot/early_serial_console.o"
    "arch/x86/boot/edd.o"
    "arch/x86/boot/main.o"
    "arch/x86/boot/memory.o"
    "arch/x86/boot/pm.o"
    "arch/x86/boot/printf.o"
    "arch/x86/boot/regs.o"
    "arch/x86/boot/startup/gdt_idt.o"
    "arch/x86/boot/startup/map_kernel.o"
    "arch/x86/boot/startup/sev-startup.o"
    "arch/x86/boot/startup/sme.o"
    "arch/x86/boot/string.o"
    "arch/x86/boot/tty.o"
    "arch/x86/boot/version.o"
    "arch/x86/boot/video-bios.o"
    "arch/x86/boot/video-mode.o"
    "arch/x86/boot/video-vesa.o"
    "arch/x86/boot/video-vga.o"
    "arch/x86/boot/video.o"
    "arch/x86/entry/vdso/vdso64/vclock_gettime.o"
    "arch/x86/entry/vdso/vdso64/vdso64-image.o"
    "arch/x86/entry/vdso/vdso64/vfutex.o"
    "arch/x86/entry/vdso/vdso64/vgetcpu.o"
    "arch/x86/entry/vdso/vdso64/vgetrandom.o"
    "arch/x86/boot/bioscall.o"
    "arch/x86/boot/copy.o"
    "arch/x86/boot/pmjump.o"
    "arch/x86/boot/startup/la57toggle.o"
    "arch/x86/entry/vdso/vdso64/note.o"
    "arch/x86/entry/vdso/vdso64/vgetrandom-chacha.o"
    "arch/x86/entry/vdso/vdso64/vsgx.o"
    "arch/x86/purgatory/entry64.o"
    "arch/x86/purgatory/kexec-purgatory.o"
    "arch/x86/purgatory/setup-x86_64.o"
    "arch/x86/purgatory/stack.o"
    "arch/x86/realmode/rmpiggy.o"
    "arch/x86/realmode/rm/bioscall.o"
    "arch/x86/realmode/rm/copy.o"
    "arch/x86/realmode/rm/header.o"
    "arch/x86/realmode/rm/reboot.o"
    "arch/x86/realmode/rm/stack.o"
    "arch/x86/realmode/rm/trampoline_64.o"
    "arch/x86/realmode/rm/wakeup_asm.o"
    "lib/crypto/x86/poly1305-x86_64-cryptogams.o"
    "usr/initramfs_data.o"
    "arch/x86/entry/vdso/vdso64/vdso64.lds"
    "arch/x86/realmode/rm/realmode.lds"
    "arch/x86/kernel/vmlinux.lds"
    "scripts/module.lds"
    "lib/crypto/x86/poly1305-x86_64-cryptogams.S"
    "usr/initramfs_data.cpio"
    "usr/initramfs_inc_data"
    "arch/x86/purgatory/purgatory.ro"
    "arch/x86/purgatory/purgatory.chk"
    "arch/x86/realmode/rm/pasyms.h"
    "arch/x86/realmode/rm/realmode.elf"
    "arch/x86/realmode/rm/realmode.bin"
    "arch/x86/realmode/rm/realmode.relocs"
    "arch/x86/entry/vdso/vdso64/vdso64.so.dbg"
    "arch/x86/entry/vdso/vdso64/vdso64.so"
    "arch/x86/entry/vdso/vdso64/vdso64-image.c"
    "arch/x86/boot/startup/gdt_idt.pi.o"
    "arch/x86/boot/startup/map_kernel.pi.o"
    "arch/x86/boot/startup/sme.pi.o"
    "arch/x86/boot/startup/sev-startup.pi.o"
    "drivers/firmware/efi/libstub/alignedmem.stub.o"
    "drivers/firmware/efi/libstub/bitmap.stub.o"
    "drivers/firmware/efi/libstub/efi-stub-helper.stub.o"
    "drivers/firmware/efi/libstub/file.stub.o"
    "drivers/firmware/efi/libstub/find.stub.o"
    "drivers/firmware/efi/libstub/gop.stub.o"
    "drivers/firmware/efi/libstub/lib-cmdline.stub.o"
    "drivers/firmware/efi/libstub/lib-ctype.stub.o"
    "drivers/firmware/efi/libstub/mem.stub.o"
    "drivers/firmware/efi/libstub/pci.stub.o"
    "drivers/firmware/efi/libstub/printk.stub.o"
    "drivers/firmware/efi/libstub/random.stub.o"
    "drivers/firmware/efi/libstub/randomalloc.stub.o"
    "drivers/firmware/efi/libstub/secureboot.stub.o"
    "drivers/firmware/efi/libstub/skip_spaces.stub.o"
    "drivers/firmware/efi/libstub/smbios.stub.o"
    "drivers/firmware/efi/libstub/tpm.stub.o"
    "drivers/firmware/efi/libstub/unaccepted_memory.stub.o"
    "drivers/firmware/efi/libstub/vsprintf.stub.o"
    "drivers/firmware/efi/libstub/x86-5lvl.stub.o"
    "drivers/firmware/efi/libstub/x86-stub.stub.o"
    "built-in-fixup.a"
    "arch/x86/boot/startup/built-in.a"
    "arch/x86/boot/startup/lib.a"
    "arch/x86/built-in.a"
    "arch/x86/entry/built-in.a"
    "arch/x86/entry/vdso/built-in.a"
    "arch/x86/entry/vdso/vdso64/built-in.a"
    "arch/x86/purgatory/built-in.a"
    "arch/x86/realmode/built-in.a"
    "built-in.a"
    "certs/built-in.a"
    "drivers/firmware/efi/libstub/lib.a"
    "lib/built-in.a"
    "lib/crypto/built-in.a"
    "usr/built-in.a"
    "vmlinux.a"
    "vmlinux.o"
)
# Reuse nine already-owned outputs; avoid duplicate production declarations.
set(nocturne_premodpost_reused_outputs
    "arch/x86/boot/cpustr.h"
    "certs/blacklist_hash_list"
    "certs/blacklist_hashes.o"
    "certs/revocation_certificates.o"
    "certs/system_certificates.o"
    "certs/x509_certificate_list"
    "certs/x509_revocation_list"
    "kernel/kheaders.o"
    "scripts/mod/empty.o"
)
# Include the previously reconciled 66 relative generated inputs. They now
# have actual producers, not historical source-record bindings.
nocturne_read_direct_template("modpost-inputs-i09.cmake.in"
    "71494fb9b140ae24ffd44f1d31da518ac52b2d95faeefbf4c003fe25da882c07" relative_inputs)
# Retain the list, not the historical APPEND operation and subsequent unset.
string(FIND "${relative_inputs}" "add_custom_command(" relative_end)
if(relative_end LESS 0)
    message(FATAL_ERROR "Missing Modpost relative-input rule boundary")
endif()
string(SUBSTRING "${relative_inputs}" 0 ${relative_end} relative_inputs)
cmake_language(EVAL CODE "${relative_inputs}")
list(LENGTH nocturne_modpost_relative_inputs relative_count)
if(NOT relative_count EQUAL 66)
    message(FATAL_ERROR "Modpost generated-input inventory differs")
endif()
# Exact retained command boundaries and inputs are bound to the current tree.
# Existing debug normalization is preserved. The complete current producer
# target supplies cold-build ordering; depfiles track subsequent changes.
foreach(relative IN LISTS nocturne_premodpost_new_outputs)
    string(FIND "${premodpost_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/${relative}\"" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing retained pre-Modpost rule: ${relative}")
    endif()
    string(SUBSTRING "${premodpost_rules}" ${begin} -1 block)
    string(FIND "${block}" "VERBATIM)" end)
    if(end LESS 0)
        message(FATAL_ERROR "Missing rule terminator: ${relative}")
    endif()
    math(EXPR length "${end}+9")
    string(SUBSTRING "${block}" 0 ${length} block)
    get_filename_component(parent "${N_DIRECT_BUILD}/${relative}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent}")
    string(REPLACE [=["-fdebug-prefix-map=@N_DIRECT_BUILD@=@N_GENERATED_ROOT@"]=]
        [=[${nocturne_direct_debug_flags}]=] block "${block}")
    string(REPLACE [=[${frozen_inputs}]=]
        [=[${frozen_inputs} nocturne_direct_generated_ready]=] block "${block}")
    string(CONFIGURE "${block}" bound @ONLY)
    string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
    if(bound MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unresolved pre-Modpost rule binding: ${relative}")
    endif()
    cmake_language(EVAL CODE "${bound}")
endforeach()
# The retained vDSO link wrapper includes vfutex.o, but its original DEPENDS
# list omitted this object. The current C23 producer already exists. Add the
# necessary file-level edge without changing the original link command.
add_custom_command(OUTPUT "${N_DIRECT_BUILD}/arch/x86/entry/vdso/vdso64/vdso64.so.dbg" APPEND
    DEPENDS "${N_DIRECT_BUILD}/arch/x86/entry/vdso/vdso64/vfutex.o")
# Reuse the original single Modpost invocation and its exact output list.
# The 13,623 source-record paths now refer to current compiler-derived records.
string(FIND "${premodpost_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/Module.symvers\"" begin)
if(begin LESS 0)
    message(FATAL_ERROR "Missing retained Modpost command")
endif()
string(SUBSTRING "${premodpost_rules}" ${begin} -1 block)
string(FIND "${block}" "VERBATIM)" end)
if(end LESS 0)
    message(FATAL_ERROR "Missing Modpost rule terminator")
endif()
math(EXPR length "${end}+9")
string(SUBSTRING "${block}" 0 ${length} block)
string(REPLACE [=[${frozen_inputs}]=] [=[${frozen_inputs} ${nocturne_modpost_relative_inputs}]=] block "${block}")
set(nocturne_stable_input_script "${CMAKE_CURRENT_LIST_DIR}/stable-input.cmake")
set(modpost_command [=[COMMAND "@N_GENERATED_ROOT@/scripts/mod/modpost" "-M" "-a" "-N" "-o" "Module.symvers" "-n" "-T" "modules.order" "vmlinux.o"]=])
string(FIND "${block}" "${modpost_command}" modpost_command_position)
if(modpost_command_position LESS 0)
    message(FATAL_ERROR "Retained Modpost producer command differs")
endif()
string(REPLACE "${modpost_command}"
    [=[COMMAND "${CMAKE_COMMAND}" -DN_OPERATION=modpost "-DN_BUILD=@N_DIRECT_BUILD@" "-DN_TOOL=@N_GENERATED_ROOT@/scripts/mod/modpost" "-DN_OUTPUT=@N_DIRECT_BUILD@/Module.symvers" -P "${nocturne_stable_input_script}"]=]
    block "${block}")
string(CONFIGURE "${block}" bound @ONLY)
string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
if(bound MATCHES "@N_[A-Z_]+@")
    message(FATAL_ERROR "Unresolved Modpost rule binding")
endif()
cmake_language(EVAL CODE "${bound}")
add_custom_command(OUTPUT "${N_DIRECT_BUILD}/Module.symvers" APPEND
    DEPENDS "${nocturne_stable_input_script}")
# Select the genuine complete pre-Modpost boundary, including the module
# aggregates and every current source-record producer. No final .ko build.
set(premodpost_inputs "${N_DIRECT_BUILD}/scripts/mod/modpost")
foreach(relative IN LISTS nocturne_premodpost_new_outputs nocturne_premodpost_reused_outputs module_targets)
    list(APPEND premodpost_inputs "${N_DIRECT_BUILD}/${relative}")
endforeach()
add_custom_target(kernel_independent_pre_modpost DEPENDS ${premodpost_inputs}
    ${nocturne_modpost_relative_inputs})
add_dependencies(kernel_independent_pre_modpost kernel_module_membership kernel_module_source_records)
add_custom_target(kernel_independent_modpost DEPENDS "${N_DIRECT_BUILD}/Module.symvers")
unset(premodpost_rules)
unset(block)
unset(bound)

# CONFIG_IKCONFIG: the assembler reads this binary through .incbin, which
# is not a reliable compiler-header depfile input. Reproduce the maintained
# Linux 7.3.9 kernel/Makefile and scripts/Makefile.lib producer contract.
# The resolved .config is the current graph's output, never a historical file.
set(nocturne_config_data "${N_DIRECT_BUILD}/kernel/config_data")
set(nocturne_config_gzip "${N_DIRECT_BUILD}/kernel/config_data.gz")
set(nocturne_gzip "${KERNEL_HOST_PRODUCER_BIN}/gzip")
if(NOT IS_ABSOLUTE "${nocturne_gzip}" OR NOT EXISTS "${nocturne_gzip}" OR
   IS_DIRECTORY "${nocturne_gzip}")
    message(FATAL_ERROR "Missing explicitly bound gzip production utility")
endif()
add_custom_command(OUTPUT "${nocturne_config_data}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${N_DIRECT_BUILD}/.config" "${nocturne_config_data}"
    DEPENDS "${N_DIRECT_BUILD}/.config"
    WORKING_DIRECTORY "${N_DIRECT_BUILD}"
    COMMENT "Materialize current resolved kernel configuration" VERBATIM)
add_custom_command(OUTPUT "${nocturne_config_gzip}"
    COMMAND "${nocturne_gzip}" -n -f -9 < "${nocturne_config_data}" > "${nocturne_config_gzip}"
    DEPENDS "${nocturne_config_data}" "${nocturne_gzip}"
    WORKING_DIRECTORY "${N_DIRECT_BUILD}"
    COMMENT "Compress embedded kernel configuration" VERBATIM)
add_custom_command(OUTPUT "${N_DIRECT_BUILD}/kernel/configs.o" APPEND
    DEPENDS "${nocturne_config_gzip}")
