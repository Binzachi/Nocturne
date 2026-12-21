# SPDX-License-Identifier: GPL-2.0-only
# Independent fixed-profile boot-image construction. All kernel inputs are
# outputs of the current graph, not artifacts from the historical build.
if(NOT TARGET kernel_independent_final_elf)
    message(FATAL_ERROR "Boot image requires the current final ELF graph")
endif()
nocturne_read_direct_template("integration-i09.cmake.in"
    "af6832ef860cbf2d63f4570566d86f5b1db3d908cd47e15ed6b7250db1d0ccd2" boot_rules)
set(N_DIRECT_BUILD "${CMAKE_CURRENT_BINARY_DIR}")
set(N_GENERATED_ROOT "${CMAKE_CURRENT_BINARY_DIR}")
set(N_KERNEL_SOURCE "${KERNEL_SOURCE}")
set(N_COMPILER_DIR "${KERNEL_CC_PREFIX}")
set(N_GCC_RUNTIME "${KERNEL_RUNTIME_PREFIX}")
set(N_HOST_BIN "${KERNEL_HOST_PRODUCER_BIN}")
set(N_DIRECT_RECIPE "${CMAKE_CURRENT_BINARY_DIR}/nocturne-final-recipes")
foreach(tool IN ITEMS bash ld nm sed objcopy dd cat stat zstd mktemp mv rm)
    if(NOT IS_ABSOLUTE "${N_HOST_BIN}/${tool}" OR
       NOT EXISTS "${N_HOST_BIN}/${tool}" OR IS_DIRECTORY "${N_HOST_BIN}/${tool}")
        message(FATAL_ERROR "Missing boot-production utility: ${tool}")
    endif()
endforeach()
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/voffset.h.sh"
    "6b805b94a223e5d8512deb9565e0e21fb14a91e390f5f17fd02a8883508e4cd1")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/compressed/vmlinux.bin.sh"
    "7d5f0a5c33b290df00cd83c52eebd18bd057cda3c7bcc38de1f392b996de923a")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/compressed/vmlinux.relocs.sh"
    "22cc8ee610a4cfc638c85383e581f44aecfec87ce654cf2c5be7c92c4a2a4976")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/compressed/piggy.S.sh"
    "cc7136dfbf96b55f0fb49559a8f95dd320a964f96df9262a9f73c22389bbfc0d")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/compressed/vmlinux.sh"
    "90bf10c2d4a19583976e51e9b612a502b996483a23d3fd4add6d23c7ab867f17")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/zoffset.h.sh"
    "e221e61e67e3abd666bdce3673f638e1f5ce0f27036d72a9846a0ea82f762adf")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/setup.elf.sh"
    "a84ca1f21a2c83eb97c7c2a1a742a0b16b482f158f4061e0b932933a7ea1c83b")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/setup.bin.sh"
    "10629dc5721af9916748d715c866d1cb441cd1e359aa17a6fb947d282e83a97b")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/vmlinux.bin.sh"
    "da76c0b17057623f030a7fb2b9e3da1c7ee0ba41eeadae4dc2bba9b051df1bdd")
nocturne_premodpost_wrapper("i09-recipes/arch/x86/boot/bzImage.sh"
    "acec8e44571277840b744d0caaa9185e281bb59786c909b40dcf3c6c49b8d304")
# The retained recipe is verified even though its historical fixed trailer
# is intentionally replaced with the same Linux size-append contract.
nocturne_read_direct_template("i09-recipes/arch/x86/boot/compressed/vmlinux.bin.zst.sh.in"
    "b2ec759cefebe7987a39b38285cd5fb1265935548410e111772774266f574f08" historical_compression)
set(boot_compression [==[
#!@N_HOST_BIN@/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
bin=arch/x86/boot/compressed/vmlinux.bin
relocs=arch/x86/boot/compressed/vmlinux.relocs
out=arch/x86/boot/compressed/vmlinux.bin.zst
for input in "$bin" "$relocs"; do
    [[ -f "$input" && ! -L "$input" ]] || { printf 'Invalid compression input: %s\n' "$input" >&2; exit 1; }
done
bin_size=$("@N_HOST_BIN@/stat" -c %s -- "$bin")
relocs_size=$("@N_HOST_BIN@/stat" -c %s -- "$relocs")
[[ $bin_size =~ ^[0-9]{1,10}$ && $relocs_size =~ ^[0-9]{1,10}$ ]] || exit 1
size=$((10#$bin_size + 10#$relocs_size))
# The x86 compressed-image trailer is an unsigned 32-bit little-endian length.
(( size > 0 && size <= 4294967295 )) || { printf 'Invalid uncompressed boot-payload size\n' >&2; exit 1; }
printf -v trailer '\\0%03o\\0%03o\\0%03o\\0%03o' "$((size & 255))" "$(((size >> 8) & 255))" "$(((size >> 16) & 255))" "$(((size >> 24) & 255))"
tmp=$("@N_HOST_BIN@/mktemp" -- "${out}.XXXXXXXX")
trap '"@N_HOST_BIN@/rm" -f -- "$tmp"' EXIT
{ "@N_HOST_BIN@/cat" -- "$bin" "$relocs" | "@N_HOST_BIN@/zstd" -22 --ultra; printf '%b' "$trailer"; } > "$tmp"
"@N_HOST_BIN@/mv" -T -- "$tmp" "$out"
trap - EXIT
]==])
string(CONFIGURE "${boot_compression}" boot_compression @ONLY)
set(boot_wrapper "${N_DIRECT_RECIPE}/i09-recipes/arch/x86/boot/compressed/vmlinux.bin.zst.sh")
get_filename_component(boot_parent "${boot_wrapper}" DIRECTORY)
file(MAKE_DIRECTORY "${boot_parent}")
file(REAL_PATH "${boot_parent}" boot_parent_real)
if(NOT boot_parent STREQUAL boot_parent_real OR IS_SYMLINK "${boot_wrapper}" OR IS_DIRECTORY "${boot_wrapper}")
    message(FATAL_ERROR "Unexpected boot compression wrapper destination")
endif()
file(CONFIGURE OUTPUT "${boot_wrapper}" CONTENT "${boot_compression}" @ONLY)
set(nocturne_boot_outputs
    "arch/x86/boot/compressed/acpi.o"
    "arch/x86/boot/compressed/cmdline.o"
    "arch/x86/boot/compressed/cpuflags.o"
    "arch/x86/boot/compressed/early_serial_console.o"
    "arch/x86/boot/compressed/efi.o"
    "arch/x86/boot/compressed/error.o"
    "arch/x86/boot/compressed/ident_map_64.o"
    "arch/x86/boot/compressed/idt_64.o"
    "arch/x86/boot/compressed/kaslr.o"
    "arch/x86/boot/compressed/mem.o"
    "arch/x86/boot/compressed/misc.o"
    "arch/x86/boot/compressed/pgtable_64.o"
    "arch/x86/boot/compressed/sev-handle-vc.o"
    "arch/x86/boot/compressed/sev.o"
    "arch/x86/boot/compressed/string.o"
    "arch/x86/boot/compressed/tdx-shared.o"
    "arch/x86/boot/compressed/tdx.o"
    "arch/x86/boot/header.o"
    "arch/x86/boot/compressed/head_64.o"
    "arch/x86/boot/compressed/idt_handlers_64.o"
    "arch/x86/boot/compressed/kernel_info.o"
    "arch/x86/boot/compressed/mem_encrypt.o"
    "arch/x86/boot/compressed/piggy.o"
    "arch/x86/boot/compressed/tdcall.o"
    "arch/x86/boot/compressed/vmlinux.lds"
    "arch/x86/boot/voffset.h"
    "arch/x86/boot/compressed/vmlinux.bin"
    "arch/x86/boot/compressed/vmlinux.relocs"
    "arch/x86/boot/compressed/vmlinux.bin.zst"
    "arch/x86/boot/compressed/piggy.S"
    "arch/x86/boot/compressed/vmlinux"
    "arch/x86/boot/zoffset.h"
    "arch/x86/boot/setup.elf"
    "arch/x86/boot/setup.bin"
    "arch/x86/boot/vmlinux.bin"
    "arch/x86/boot/bzImage"
)
foreach(relative IN LISTS nocturne_boot_outputs)
    string(FIND "${boot_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/${relative}\"" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing retained boot rule: ${relative}")
    endif()
    string(SUBSTRING "${boot_rules}" ${begin} -1 block)
    string(FIND "${block}" "VERBATIM)" end)
    if(end LESS 0)
        message(FATAL_ERROR "Missing boot rule terminator: ${relative}")
    endif()
    math(EXPR length "${end}+9")
    string(SUBSTRING "${block}" 0 ${length} block)
    string(REPLACE [=["-fdebug-prefix-map=@N_DIRECT_BUILD@=@N_GENERATED_ROOT@"]=]
        [=[${nocturne_direct_debug_flags}]=] block "${block}")
    set(boot_extra_dependencies)
    if(relative MATCHES "\\.(o|lds)$")
        list(APPEND boot_extra_dependencies nocturne_direct_generated_ready)
    else()
        list(APPEND boot_extra_dependencies "${N_HOST_BIN}/bash")
        if(relative MATCHES "/(voffset|zoffset)\\.h$")
            list(APPEND boot_extra_dependencies "${N_HOST_BIN}/nm" "${N_HOST_BIN}/sed")
        elseif(relative STREQUAL "arch/x86/boot/compressed/vmlinux.bin.zst")
            foreach(tool IN ITEMS stat cat zstd mktemp mv rm)
                list(APPEND boot_extra_dependencies "${N_HOST_BIN}/${tool}")
            endforeach()
        elseif(relative MATCHES "(/setup\\.elf|/compressed/vmlinux)$")
            list(APPEND boot_extra_dependencies "${N_HOST_BIN}/ld")
        elseif(relative MATCHES "\\.bin$")
            list(APPEND boot_extra_dependencies "${N_HOST_BIN}/objcopy")
        elseif(relative STREQUAL "arch/x86/boot/bzImage")
            list(APPEND boot_extra_dependencies "${N_HOST_BIN}/dd" "${N_HOST_BIN}/cat")
        endif()
    endif()
    string(REPLACE [=[${frozen_inputs}]=]
        [=[${frozen_inputs} ${boot_extra_dependencies}]=] block "${block}")
    string(CONFIGURE "${block}" bound @ONLY)
    string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
    if(bound MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unresolved boot rule: ${relative}")
    endif()
    cmake_language(EVAL CODE "${bound}")
endforeach()
add_custom_target(kernel_independent_boot_image DEPENDS
    "${N_DIRECT_BUILD}/arch/x86/boot/bzImage")
unset(boot_rules)
unset(historical_compression)
unset(boot_compression)
unset(block)
unset(bound)
