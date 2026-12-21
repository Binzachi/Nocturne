# Complete the known source/target preparation inputs for the fixed 7.3.9 profile.
# The build labels, timestamp, release and build number are deterministic inputs
# from the established C23 profile, not values obtained from the executing host.
# The target assembly contexts retain the established kernel C23 flags, with
# DEBUG_CFLAGS removed as prescribed by upstream scripts/Makefile.build.
# Upstream shell/sed generators are used only for their existing integration.
foreach(binding IN ITEMS KERNEL_SOURCE KERNEL_CC KERNEL_CC_PREFIX KERNEL_RUNTIME_PREFIX
                         KERNEL_HOST_PRODUCER_BIN CMAKE_CURRENT_BINARY_DIR)
    if(NOT IS_ABSOLUTE "${${binding}}" OR NOT "${${binding}}" MATCHES "^/[A-Za-z0-9._+/-]+$")
        message(FATAL_ERROR "Unusable fixed-profile producer binding: ${binding}")
    endif()
endforeach()
foreach(tool IN ITEMS env bash sh sed ld awk sort head cut cat)
    if(NOT EXISTS "${KERNEL_HOST_PRODUCER_BIN}/${tool}" OR IS_DIRECTORY "${KERNEL_HOST_PRODUCER_BIN}/${tool}")
        message(FATAL_ERROR "Missing target preparation tool: ${tool}")
    endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${config_input}")
file(STRINGS "${config_input}" nocturne_cc_line REGEX "^CONFIG_CC_VERSION_TEXT=\"[^\"]+\"$")
list(LENGTH nocturne_cc_line nocturne_cc_count)
if(NOT nocturne_cc_count EQUAL 1)
    message(FATAL_ERROR "Missing or ambiguous configured compiler identity")
endif()
string(REGEX REPLACE "^CONFIG_CC_VERSION_TEXT=\"(.*)\"$" "\\1" nocturne_cc_version "${nocturne_cc_line}")
if(NOT nocturne_cc_version STREQUAL "xgcc (GCC) 16.2.1 20261212")
    message(FATAL_ERROR "Unexpected configured compiler identity")
endif()
foreach(symbol IN ITEMS X86_64 SMP PREEMPT_DYNAMIC XEN)
    file(STRINGS "${config_input}" selected REGEX "^CONFIG_${symbol}=y$")
    if(NOT selected STREQUAL "CONFIG_${symbol}=y")
        message(FATAL_ERROR "Unexpected fixed-profile configuration: ${symbol}")
    endif()
endforeach()
# Reproduction profile, not an official release or a machine identity.
set(nocturne_build_user nocturne)
set(nocturne_build_host reference)
set(nocturne_build_number 1)
set(nocturne_build_timestamp "Fri Dec 18 10:03:01 UTC 2026")
set(nocturne_release "${nocturne_data_VERSION}.${nocturne_data_PATCHLEVEL}.${nocturne_data_SUBLEVEL}-nocturne-r28-c23-i01")
if(NOT nocturne_release STREQUAL "7.3.9-nocturne-r28-c23-i01")
    message(FATAL_ERROR "Unexpected fixed-profile release")
endif()
set(nocturne_uts_version "#${nocturne_build_number} SMP PREEMPT_DYNAMIC ${nocturne_build_timestamp}")
string(LENGTH "${nocturne_uts_version}" nocturne_uts_length)
if(nocturne_uts_length GREATER 64)
    string(SUBSTRING "${nocturne_uts_version}" 0 64 nocturne_uts_version)
endif()
set(nocturne_target_root "${CMAKE_CURRENT_BINARY_DIR}")
file(MAKE_DIRECTORY "${nocturne_target_root}/include/generated" "${nocturne_target_root}/init"
    "${nocturne_target_root}/arch/x86/include/generated/asm" "${nocturne_target_root}/kernel/sched"
    "${nocturne_target_root}/arch/x86/kernel" "${nocturne_target_root}/arch/x86/kvm"
    "${nocturne_target_root}/scripts/mod")
add_custom_command(OUTPUT "${nocturne_target_root}/include/generated/utsrelease.h"
    COMMAND "${CMAKE_COMMAND}" -E echo "#define UTS_RELEASE \"${nocturne_release}\"" > include/generated/utsrelease.h
    DEPENDS "${KERNEL_SOURCE}/Makefile" "${config_input}"
    WORKING_DIRECTORY "${nocturne_target_root}" VERBATIM)
foreach(header IN ITEMS include/generated/utsversion.h init/utsversion-tmp.h)
    add_custom_command(OUTPUT "${nocturne_target_root}/${header}"
        COMMAND "${CMAKE_COMMAND}" -E echo "#define UTS_VERSION \"${nocturne_uts_version}\"" > "${header}"
        DEPENDS "${KERNEL_SOURCE}/init/Makefile" "${config_input}"
        WORKING_DIRECTORY "${nocturne_target_root}" VERBATIM)
endforeach()
add_custom_command(OUTPUT "${nocturne_target_root}/include/generated/compile.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" -i "PATH=${KERNEL_TOOL_PATH}" LC_ALL=C
        "HOME=${nocturne_target_root}" "TMPDIR=${nocturne_target_root}"
        "KBUILD_BUILD_USER=${nocturne_build_user}" "KBUILD_BUILD_HOST=${nocturne_build_host}"
        "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/mkcompile_h" x86_64
        "${nocturne_cc_version}" "${KERNEL_HOST_PRODUCER_BIN}/ld" > include/generated/compile.h
    DEPENDS "${KERNEL_SOURCE}/Makefile" "${KERNEL_SOURCE}/scripts/mkcompile_h" "${config_input}"
        "${KERNEL_CC}" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_HOST_PRODUCER_BIN}/env"
        "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/head"
        "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/cat"
    WORKING_DIRECTORY "${nocturne_target_root}" VERBATIM)
# Upstream LINUXINCLUDE/CPP contract for Xen hypercall generation. Restrict
# paths above because the maintained upstream generator interprets CPP and
# LINUXINCLUDE as shell words. The fixed manifest supplies the source identity.
set(nocturne_xen_headers
    "${KERNEL_SOURCE}/include/xen/interface/xen-mca.h"
    "${KERNEL_SOURCE}/include/xen/interface/xen.h"
    "${KERNEL_SOURCE}/include/xen/interface/xenpmu.h")
file(GLOB nocturne_xen_actual LIST_DIRECTORIES false "${KERNEL_SOURCE}/include/xen/interface/xen*.h")
list(SORT nocturne_xen_actual)
if(NOT nocturne_xen_actual STREQUAL nocturne_xen_headers)
    message(FATAL_ERROR "Unexpected Xen generator source membership")
endif()
set(nocturne_linux_include
    "-I${KERNEL_SOURCE}/arch/x86/include" "-I${nocturne_target_root}/arch/x86/include/generated"
    "-I${KERNEL_SOURCE}/include" "-I${nocturne_target_root}/include"
    "-I${KERNEL_SOURCE}/arch/x86/include/uapi" "-I${nocturne_target_root}/arch/x86/include/generated/uapi"
    "-I${KERNEL_SOURCE}/include/uapi" "-I${nocturne_target_root}/include/generated/uapi"
    -include "${KERNEL_SOURCE}/include/linux/compiler-version.h" -include "${KERNEL_SOURCE}/include/linux/kconfig.h")
string(JOIN " " nocturne_xen_include ${nocturne_linux_include})
set(nocturne_xen_cpp "${KERNEL_CC} -B${KERNEL_CC_PREFIX}/ -B${KERNEL_RUNTIME_PREFIX}/ -E")
# Initial archprepare inputs already have explicit producers in this graph.
set(nocturne_arch_prepare_paths
    include/generated/autoconf.h include/generated/uapi/linux/version.h
    include/generated/utsrelease.h include/generated/compile.h
    arch/x86/include/generated/asm/cpufeaturemasks.h arch/x86/include/generated/asm/orc_hash.h
    arch/x86/include/generated/asm/syscalls_64.h arch/x86/include/generated/asm/unistd_32_ia32.h
    arch/x86/include/generated/asm/unistd_64_x32.h arch/x86/include/generated/uapi/asm/unistd_64.h
    arch/x86/include/generated/asm/device.h
    arch/x86/include/generated/asm/early_ioremap.h
    arch/x86/include/generated/asm/fprobe.h
    arch/x86/include/generated/asm/irq_regs.h
    arch/x86/include/generated/asm/kmap_size.h
    arch/x86/include/generated/asm/local64.h
    arch/x86/include/generated/asm/mcs_spinlock.h
    arch/x86/include/generated/asm/mmiowb.h
    arch/x86/include/generated/asm/mmzone.h
    arch/x86/include/generated/asm/ring_buffer.h
    arch/x86/include/generated/asm/rwonce.h
    arch/x86/include/generated/uapi/asm/bpf_perf_event.h
    arch/x86/include/generated/uapi/asm/errno.h
    arch/x86/include/generated/uapi/asm/fcntl.h
    arch/x86/include/generated/uapi/asm/ioctl.h
    arch/x86/include/generated/uapi/asm/ioctls.h
    arch/x86/include/generated/uapi/asm/ipcbuf.h
    arch/x86/include/generated/uapi/asm/param.h
    arch/x86/include/generated/uapi/asm/poll.h
    arch/x86/include/generated/uapi/asm/resource.h
    arch/x86/include/generated/uapi/asm/socket.h
    arch/x86/include/generated/uapi/asm/sockios.h
    arch/x86/include/generated/uapi/asm/termbits.h
    arch/x86/include/generated/uapi/asm/termios.h
    arch/x86/include/generated/uapi/asm/types.h
)
set(nocturne_arch_prepare_dependencies)
foreach(path IN LISTS nocturne_arch_prepare_paths)
    list(APPEND nocturne_arch_prepare_dependencies "${nocturne_target_root}/${path}")
endforeach()
add_custom_command(OUTPUT "${nocturne_target_root}/arch/x86/include/generated/asm/xen-hypercalls.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" -i "PATH=${KERNEL_TOOL_PATH}" LC_ALL=C
        "HOME=${nocturne_target_root}" "TMPDIR=${nocturne_target_root}"
        "CPP=${nocturne_xen_cpp}" "LINUXINCLUDE=${nocturne_xen_include}"
        "${KERNEL_HOST_PRODUCER_BIN}/bash" -e -o pipefail
        "${KERNEL_SOURCE}/scripts/xen-hypercalls.sh" arch/x86/include/generated/asm/xen-hypercalls.h
        ${nocturne_xen_headers}
    DEPENDS ${nocturne_xen_headers} ${nocturne_arch_prepare_dependencies}
        "${KERNEL_SOURCE}/scripts/xen-hypercalls.sh" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile"
        "${KERNEL_SOURCE}/include/linux/compiler-version.h" "${KERNEL_SOURCE}/include/linux/kconfig.h"
        "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_HOST_PRODUCER_BIN}/env"
        "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/awk" "${KERNEL_HOST_PRODUCER_BIN}/sort"
    WORKING_DIRECTORY "${nocturne_target_root}" VERBATIM)
list(APPEND nocturne_arch_prepare_dependencies "${nocturne_target_root}/arch/x86/include/generated/asm/xen-hypercalls.h")
# Preserve the authorized common target compiler options from the retained
# direct-production recipe; omit the two init-directory-only flags. This
# transitional fixed-profile list must be reconciled with the shared consumer
# flag contract at consumer integration. No historical command file is read.
set(nocturne_target_flags
    "-B${KERNEL_CC_PREFIX}/"
    "-B${KERNEL_RUNTIME_PREFIX}/"
    "-nostdinc"
    "-I${KERNEL_SOURCE}/arch/x86/include"
    "-I${nocturne_target_root}/arch/x86/include/generated"
    "-I${KERNEL_SOURCE}/include"
    "-I${nocturne_target_root}/include"
    "-I${KERNEL_SOURCE}/arch/x86/include/uapi"
    "-I${nocturne_target_root}/arch/x86/include/generated/uapi"
    "-I${KERNEL_SOURCE}/include/uapi"
    "-I${nocturne_target_root}/include/generated/uapi"
    "-include"
    "${KERNEL_SOURCE}/include/linux/compiler-version.h"
    "-include"
    "${KERNEL_SOURCE}/include/linux/kconfig.h"
    "-include"
    "${KERNEL_SOURCE}/include/linux/compiler_types.h"
    "-D__KERNEL__"
    "-fmacro-prefix-map=${KERNEL_SOURCE}/="
    "-fshort-wchar"
    "-funsigned-char"
    "-fno-common"
    "-fno-PIE"
    "-fno-strict-aliasing"
    "-std=c23"
    "-fasm"
    "-fms-extensions"
    "-mno-sse"
    "-mno-mmx"
    "-mno-sse2"
    "-mno-3dnow"
    "-mno-avx"
    "-mno-sse4a"
    "-fcf-protection=branch"
    "-fno-jump-tables"
    "-m64"
    "-falign-jumps=1"
    "-falign-loops=1"
    "-mno-80387"
    "-mno-fp-ret-in-387"
    "-mpreferred-stack-boundary=3"
    "-mskip-rax-setup"
    "-march=x86-64"
    "-mtune=generic"
    "-mno-red-zone"
    "-mcmodel=kernel"
    "-mstack-protector-guard-reg=gs"
    "-mstack-protector-guard-symbol=__ref_stack_chk_guard"
    "-Wno-sign-compare"
    "-fno-asynchronous-unwind-tables"
    "-mindirect-branch=thunk-extern"
    "-mindirect-branch-register"
    "-mindirect-branch-cs-prefix"
    "-mfunction-return=thunk-extern"
    "-fno-jump-tables"
    "-mharden-sls=all"
    "-fpatchable-function-entry=16,16"
    "-fno-delete-null-pointer-checks"
    "-O2"
    "-fno-allow-store-data-races"
    "-fstack-protector-strong"
    "-ftrivial-auto-var-init=zero"
    "-fzero-init-padding-bits=all"
    "-fno-stack-clash-protection"
    "-fdiagnostics-show-context=2"
    "-pg"
    "-mrecord-mcount"
    "-mfentry"
    "-DCC_USING_FENTRY"
    "-fmin-function-alignment=16"
    "-fstrict-flex-arrays=3"
    "-fno-strict-overflow"
    "-fno-stack-check"
    "-fconserve-stack"
    "-fno-builtin-wcslen"
    "-Wall"
    "-Wextra"
    "-Wundef"
    "-Werror=implicit-function-declaration"
    "-Werror=implicit-int"
    "-Werror=return-type"
    "-Werror=strict-prototypes"
    "-Wno-format-security"
    "-Wno-trigraphs"
    "-Wno-frame-address"
    "-Wno-address-of-packed-member"
    "-Wmissing-declarations"
    "-Wmissing-prototypes"
    "-Wframe-larger-than=2048"
    "-Wno-main"
    "-Wno-type-limits"
    "-Wno-dangling-pointer"
    "-Wvla-larger-than=1"
    "-Wno-pointer-sign"
    "-Wcast-function-type"
    "-Wno-unterminated-string-initialization"
    "-Wno-array-bounds"
    "-Wno-stringop-overflow"
    "-Wno-alloc-size-larger-than"
    "-Wimplicit-fallthrough=5"
    "-Werror=date-time"
    "-Werror=incompatible-pointer-types"
    "-Werror=designated-init"
    "-Wenum-conversion"
    "-Wunused"
    "-Wno-unused-but-set-variable"
    "-Wno-unused-const-variable"
    "-Wno-packed-not-aligned"
    "-Wno-format-overflow"
    "-Wno-format-truncation"
    "-Wno-stringop-truncation"
    "-Wno-override-init"
    "-Wno-missing-field-initializers"
    "-Wno-shift-negative-value"
    "-Wno-maybe-uninitialized"
    "-Wno-sign-compare"
    "-Wno-unused-parameter"
    "-g"
    "-gdwarf-5"
    "-gz=zstd"
)
set(nocturne_offset_flags ${nocturne_target_flags})
list(REMOVE_ITEM nocturne_offset_flags -g -gdwarf-5 -gz=zstd)
# The exact maintained scripts/Makefile.lib sed-offsets and filechk_offsets
# transformations are bound below. Fail closed if sed or output fails.
set(nocturne_offset_filter [=[set -euo pipefail; { printf '%s\n' "#ifndef $3" "#define $3" '/*' ' * DO NOT MODIFY.' ' *' ' * This file was generated by Kbuild' ' */' ''; "$4" -ne 's:^[[:space:]]*\.ascii[[:space:]]*"\(.*\)".*:\1:; /^->/{s:->#\(.*\):/* \1 */:; s:^->\([^ ]*\) [\$#]*\([^ ]*\) \(.*\):#define \1 \2 /* \3 */:; s:->::; p;}' < "$1"; printf '\n#endif\n'; } > "$2"]=])
function(nocturne_target_offset relative header guard module modfile directory)
    set(asm "${nocturne_target_root}/${relative}.s")
    set(src "${KERNEL_SOURCE}/${relative}.c")
    set(out "${nocturne_target_root}/${header}")
    set(extra_flags)
    if(directory STREQUAL "arch/x86/kvm")
        list(APPEND extra_flags -I "${KERNEL_SOURCE}/arch/x86/kvm")
    endif()
    add_custom_command(OUTPUT "${asm}"
        COMMAND "${KERNEL_CC}" ${nocturne_offset_flags} ${extra_flags}
            "-I${KERNEL_SOURCE}/${directory}" "-I${directory}"
            "-DKBUILD_MODFILE=\"${modfile}\"" "-DKBUILD_BASENAME=\"${module}\""
            "-DKBUILD_MODNAME=\"${module}\"" "-D__KBUILD_MODNAME=${module}"
            -MMD -MF "${asm}.d" -MT "${asm}" -fverbose-asm -S -o "${asm}" "${src}"
        DEPENDS "${src}" ${nocturne_arch_prepare_dependencies} ${ARGN}
            "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as"
            "${KERNEL_SOURCE}/scripts/Makefile.build" "${KERNEL_SOURCE}/include/linux/kbuild.h"
        DEPFILE "${asm}.d" WORKING_DIRECTORY "${nocturne_target_root}"
        COMMENT "C23 TARGET OFFSETS ${relative}.s" VERBATIM)
    add_custom_command(OUTPUT "${out}"
        COMMAND "${KERNEL_HOST_PRODUCER_BIN}/bash" -c "${nocturne_offset_filter}"
            nocturne-offsets "${asm}" "${out}" "${guard}" "${KERNEL_HOST_PRODUCER_BIN}/sed"
        DEPENDS "${asm}" "${KERNEL_SOURCE}/scripts/Makefile.lib"
            "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/sed"
        WORKING_DIRECTORY "${nocturne_target_root}" COMMENT "EXTRACT OFFSETS ${header}" VERBATIM)
endfunction()
nocturne_target_offset(kernel/bounds include/generated/bounds.h __LINUX_BOUNDS_H__ bounds ./bounds .
    "${KERNEL_SOURCE}/Kbuild")
nocturne_target_offset(arch/x86/kernel/asm-offsets include/generated/asm-offsets.h __ASM_OFFSETS_H__ asm_offsets ./asm-offsets .
    "${KERNEL_SOURCE}/Kbuild" "${KERNEL_SOURCE}/arch/x86/kernel/asm-offsets_64.c"
    "${nocturne_target_root}/include/generated/bounds.h" "${nocturne_target_root}/include/generated/timeconst.h")
nocturne_target_offset(kernel/sched/rq-offsets include/generated/rq-offsets.h __RQ_OFFSETS_H__ rq_offsets ./rq-offsets .
    "${KERNEL_SOURCE}/Kbuild" "${nocturne_target_root}/include/generated/asm-offsets.h"
    "${nocturne_target_root}/include/generated/bounds.h" "${nocturne_target_root}/include/generated/timeconst.h")
nocturne_target_offset(arch/x86/kvm/kvm-asm-offsets arch/x86/kvm/kvm-asm-offsets.h __KVM_ASM_OFFSETS_H__ kvm_asm_offsets arch/x86/kvm/kvm-asm-offsets arch/x86/kvm
    "${KERNEL_SOURCE}/arch/x86/kvm/Makefile" "${KERNEL_SOURCE}/virt/kvm/Makefile.kvm"
    "${nocturne_target_root}/include/generated/asm-offsets.h" "${nocturne_target_root}/include/generated/bounds.h"
    "${nocturne_target_root}/include/generated/rq-offsets.h" "${nocturne_target_root}/include/generated/timeconst.h")
nocturne_target_offset(scripts/mod/devicetable-offsets scripts/mod/devicetable-offsets.h __DEVICETABLE_OFFSETS_H__ devicetable_offsets scripts/mod/devicetable-offsets scripts/mod
    "${KERNEL_SOURCE}/scripts/mod/Makefile")
# The existing target empty.o rule is needed only for ELF class/endianness
# extraction by the already produced mk_elfconfig hosted executable.
add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/empty.o"
    COMMAND "${KERNEL_CC}" ${nocturne_target_flags}
        "-I${KERNEL_SOURCE}/scripts/mod" "-Iscripts/mod"
        "-DKBUILD_MODFILE=\"scripts/mod/empty\"" "-DKBUILD_BASENAME=\"empty\""
        "-DKBUILD_MODNAME=\"empty\"" "-D__KBUILD_MODNAME=empty"
        -MMD -MF "${nocturne_target_root}/scripts/mod/empty.o.d" -MT "${nocturne_target_root}/scripts/mod/empty.o"
        -c -o scripts/mod/empty.o "${KERNEL_SOURCE}/scripts/mod/empty.c"
    DEPENDS "${KERNEL_SOURCE}/scripts/mod/empty.c" "${KERNEL_SOURCE}/scripts/mod/Makefile"
        ${nocturne_arch_prepare_dependencies} "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as"
    DEPFILE "${nocturne_target_root}/scripts/mod/empty.o.d" WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "C23 target scripts/mod/empty.o" VERBATIM)
# Exact retained I10 hosted ELF metadata and Modpost compile/link rules, with
# only the input/output/tool bindings changed to this production graph.
add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/elfconfig.h"
    COMMAND "${nocturne_target_root}/scripts/mod/mk_elfconfig" < "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/empty.o" > "scripts/mod/elfconfig.h"
    DEPENDS "${nocturne_target_root}/scripts/mod/mk_elfconfig" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/empty.o"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 PRODUCE scripts/mod/elfconfig.h"
    VERBATIM)

add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/file2alias.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${nocturne_target_root}/scripts/mod/file2alias.o.d" "-MT" "${nocturne_target_root}/scripts/mod/file2alias.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${nocturne_target_root}/scripts/mod" "-I" "${nocturne_target_root}/scripts/mod" "-c" "-o" "${nocturne_target_root}/scripts/mod/file2alias.o" "${KERNEL_SOURCE}/scripts/mod/file2alias.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/mod/file2alias.c" "${KERNEL_SOURCE}/scripts/include/list.h" "${KERNEL_SOURCE}/scripts/include/list_types.h" "${KERNEL_SOURCE}/scripts/include/xalloc.h" "${KERNEL_SOURCE}/scripts/mod/modpost.h" "${KERNEL_SOURCE}/include/linux/module_symbol.h" "${nocturne_target_root}/scripts/mod/elfconfig.h" "${nocturne_target_root}/scripts/mod/devicetable-offsets.h" "${KERNEL_SOURCE}/include/linux/mod_devicetable.h" "${KERNEL_SOURCE}/include/linux/device-id/acpi.h" "${KERNEL_SOURCE}/include/linux/device-id/amba.h" "${KERNEL_SOURCE}/include/linux/device-id/ap.h" "${KERNEL_SOURCE}/include/linux/device-id/apr.h" "${KERNEL_SOURCE}/include/linux/device-id/auxiliary.h" "${KERNEL_SOURCE}/include/linux/device-id/bcma.h" "${KERNEL_SOURCE}/include/linux/device-id/ccw.h" "${KERNEL_SOURCE}/include/linux/device-id/cdx.h" "${KERNEL_SOURCE}/include/linux/device-id/coreboot.h" "${KERNEL_SOURCE}/include/linux/device-id/css.h" "${KERNEL_SOURCE}/include/linux/device-id/dfl.h" "${KERNEL_SOURCE}/include/linux/device-id/dmi.h" "${KERNEL_SOURCE}/include/linux/device-id/eisa.h" "${KERNEL_SOURCE}/include/linux/device-id/fsl_mc.h" "${KERNEL_SOURCE}/include/linux/device-id/hda.h" "${KERNEL_SOURCE}/include/linux/device-id/hid.h" "${KERNEL_SOURCE}/include/linux/device-id/hv_vmbus.h" "${KERNEL_SOURCE}/include/linux/device-id/i2c.h" "${KERNEL_SOURCE}/include/linux/device-id/i3c.h" "${KERNEL_SOURCE}/include/linux/device-id/ieee1394.h" "${KERNEL_SOURCE}/include/linux/device-id/input.h" "${KERNEL_SOURCE}/include/linux/device-id/ipack.h" "${KERNEL_SOURCE}/include/linux/device-id/isapnp.h" "${KERNEL_SOURCE}/include/linux/device-id/ishtp.h" "${KERNEL_SOURCE}/include/linux/device-id/mcb.h" "${KERNEL_SOURCE}/include/linux/device-id/mdio.h" "${KERNEL_SOURCE}/include/linux/device-id/mei_cl.h" "${KERNEL_SOURCE}/include/linux/device-id/mhi.h" "${KERNEL_SOURCE}/include/linux/device-id/mips_cdmm.h" "${KERNEL_SOURCE}/include/linux/device-id/of.h" "${KERNEL_SOURCE}/include/linux/device-id/parisc.h" "${KERNEL_SOURCE}/include/linux/device-id/pci.h" "${KERNEL_SOURCE}/include/linux/device-id/pcmcia.h" "${KERNEL_SOURCE}/include/linux/device-id/platform.h" "${KERNEL_SOURCE}/include/linux/device-id/pnp.h" "${KERNEL_SOURCE}/include/linux/device-id/rio.h" "${KERNEL_SOURCE}/include/linux/device-id/rpmsg.h" "${KERNEL_SOURCE}/include/linux/device-id/sdio.h" "${KERNEL_SOURCE}/include/linux/device-id/sdw.h" "${KERNEL_SOURCE}/include/linux/device-id/serio.h" "${KERNEL_SOURCE}/include/linux/device-id/slim.h" "${KERNEL_SOURCE}/include/linux/device-id/spi.h" "${KERNEL_SOURCE}/include/linux/device-id/spmi.h" "${KERNEL_SOURCE}/include/linux/device-id/ssam.h" "${KERNEL_SOURCE}/include/linux/device-id/ssb.h" "${KERNEL_SOURCE}/include/linux/device-id/tb.h" "${KERNEL_SOURCE}/include/linux/device-id/tee_client.h" "${KERNEL_SOURCE}/include/linux/device-id/typec.h" "${KERNEL_SOURCE}/include/linux/device-id/ulpi.h" "${KERNEL_SOURCE}/include/linux/device-id/usb.h" "${KERNEL_SOURCE}/include/linux/device-id/vchiq.h" "${KERNEL_SOURCE}/include/linux/device-id/vio.h" "${KERNEL_SOURCE}/include/linux/device-id/virtio.h" "${KERNEL_SOURCE}/include/linux/device-id/wmi.h" "${KERNEL_SOURCE}/include/linux/device-id/x86_cpu.h" "${KERNEL_SOURCE}/include/linux/device-id/zorro.h" "${nocturne_target_root}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 HOST-C23 scripts/mod/file2alias.o"
    DEPFILE "${nocturne_target_root}/scripts/mod/file2alias.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/modpost.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${nocturne_target_root}/scripts/mod/modpost.o.d" "-MT" "${nocturne_target_root}/scripts/mod/modpost.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${nocturne_target_root}/scripts/mod" "-I" "${nocturne_target_root}/scripts/mod" "-c" "-o" "${nocturne_target_root}/scripts/mod/modpost.o" "${KERNEL_SOURCE}/scripts/mod/modpost.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/mod/modpost.c" "${KERNEL_SOURCE}/scripts/include/hash.h" "${KERNEL_SOURCE}/scripts/include/hashtable.h" "${KERNEL_SOURCE}/scripts/include/array_size.h" "${KERNEL_SOURCE}/scripts/include/list.h" "${KERNEL_SOURCE}/scripts/include/list_types.h" "${KERNEL_SOURCE}/scripts/include/xalloc.h" "${KERNEL_SOURCE}/scripts/mod/modpost.h" "${KERNEL_SOURCE}/include/linux/module_symbol.h" "${nocturne_target_root}/scripts/mod/elfconfig.h" "${KERNEL_SOURCE}/include/linux/license.h" "${nocturne_target_root}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 HOST-C23 scripts/mod/modpost.o"
    DEPFILE "${nocturne_target_root}/scripts/mod/modpost.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/sumversion.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${nocturne_target_root}/scripts/mod/sumversion.o.d" "-MT" "${nocturne_target_root}/scripts/mod/sumversion.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${nocturne_target_root}/scripts/mod" "-I" "${nocturne_target_root}/scripts/mod" "-c" "-o" "${nocturne_target_root}/scripts/mod/sumversion.o" "${KERNEL_SOURCE}/scripts/mod/sumversion.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/mod/sumversion.c" "${KERNEL_SOURCE}/scripts/include/xalloc.h" "${KERNEL_SOURCE}/scripts/mod/modpost.h" "${KERNEL_SOURCE}/include/linux/module_symbol.h" "${KERNEL_SOURCE}/scripts/include/list_types.h" "${nocturne_target_root}/scripts/mod/elfconfig.h" "${nocturne_target_root}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 HOST-C23 scripts/mod/sumversion.o"
    DEPFILE "${nocturne_target_root}/scripts/mod/sumversion.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/symsearch.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${nocturne_target_root}/scripts/mod/symsearch.o.d" "-MT" "${nocturne_target_root}/scripts/mod/symsearch.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${nocturne_target_root}/scripts/mod" "-I" "${nocturne_target_root}/scripts/mod" "-c" "-o" "${nocturne_target_root}/scripts/mod/symsearch.o" "${KERNEL_SOURCE}/scripts/mod/symsearch.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/mod/symsearch.c" "${KERNEL_SOURCE}/scripts/include/xalloc.h" "${KERNEL_SOURCE}/scripts/mod/modpost.h" "${KERNEL_SOURCE}/include/linux/module_symbol.h" "${KERNEL_SOURCE}/scripts/include/list_types.h" "${nocturne_target_root}/scripts/mod/elfconfig.h" "${nocturne_target_root}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 HOST-C23 scripts/mod/symsearch.o"
    DEPFILE "${nocturne_target_root}/scripts/mod/symsearch.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${nocturne_target_root}/scripts/mod/modpost"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-o" "${nocturne_target_root}/scripts/mod/modpost" "${nocturne_target_root}/scripts/mod/modpost.o" "${nocturne_target_root}/scripts/mod/file2alias.o" "${nocturne_target_root}/scripts/mod/sumversion.o" "${nocturne_target_root}/scripts/mod/symsearch.o"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${nocturne_target_root}/scripts/mod/modpost.o" "${nocturne_target_root}/scripts/mod/file2alias.o" "${nocturne_target_root}/scripts/mod/sumversion.o" "${nocturne_target_root}/scripts/mod/symsearch.o"
    WORKING_DIRECTORY "${nocturne_target_root}"
    COMMENT "I10 HOST-LINK scripts/mod/modpost"
    VERBATIM)

add_custom_target(kernel_target_preparation DEPENDS
    "${nocturne_target_root}/arch/x86/include/generated/asm/xen-hypercalls.h"
    "${nocturne_target_root}/arch/x86/kernel/asm-offsets.s"
    "${nocturne_target_root}/arch/x86/kvm/kvm-asm-offsets.h"
    "${nocturne_target_root}/arch/x86/kvm/kvm-asm-offsets.s"
    "${nocturne_target_root}/include/generated/asm-offsets.h"
    "${nocturne_target_root}/include/generated/bounds.h"
    "${nocturne_target_root}/include/generated/compile.h"
    "${nocturne_target_root}/include/generated/rq-offsets.h"
    "${nocturne_target_root}/include/generated/utsrelease.h"
    "${nocturne_target_root}/include/generated/utsversion.h"
    "${nocturne_target_root}/init/utsversion-tmp.h"
    "${nocturne_target_root}/kernel/bounds.s"
    "${nocturne_target_root}/kernel/sched/rq-offsets.s"
    "${nocturne_target_root}/scripts/mod/devicetable-offsets.h"
    "${nocturne_target_root}/scripts/mod/devicetable-offsets.s"
    "${nocturne_target_root}/scripts/mod/elfconfig.h"
    "${nocturne_target_root}/scripts/mod/empty.o"
    "${nocturne_target_root}/scripts/mod/file2alias.o"
    "${nocturne_target_root}/scripts/mod/modpost"
    "${nocturne_target_root}/scripts/mod/modpost.o"
    "${nocturne_target_root}/scripts/mod/sumversion.o"
    "${nocturne_target_root}/scripts/mod/symsearch.o"
)
