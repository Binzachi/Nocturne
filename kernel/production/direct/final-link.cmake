# SPDX-License-Identifier: GPL-2.0-only
# Independent fixed-profile final ELF production. Keep the historical build
# identity differences in the evidence, not in the generated production input.
if(NOT TARGET kernel_independent_modpost OR NOT TARGET kernel_independent_pre_modpost)
    message(FATAL_ERROR "Final link requires the current pre-Modpost graph")
endif()
nocturne_read_direct_template("integration-i09.cmake.in"
    "af6832ef860cbf2d63f4570566d86f5b1db3d908cd47e15ed6b7250db1d0ccd2" final_rules)
set(N_DIRECT_BUILD "${CMAKE_CURRENT_BINARY_DIR}")
set(N_GENERATED_ROOT "${CMAKE_CURRENT_BINARY_DIR}")
set(N_KERNEL_SOURCE "${KERNEL_SOURCE}")
set(N_COMPILER_DIR "${KERNEL_CC_PREFIX}")
set(N_GCC_RUNTIME "${KERNEL_RUNTIME_PREFIX}")
set(N_HOST_BIN "${KERNEL_HOST_PRODUCER_BIN}")
set(N_DIRECT_RECIPE "${CMAKE_CURRENT_BINARY_DIR}/nocturne-final-recipes")
# The original link script uses the host-selected pahole and Bash utilities.
# Preserve its actual fixed-profile BTF/kallsyms operations and explicitly bind
# the required tools. No reference outputs are inputs to this edge.
set(final_link_tools "${KERNEL_PAHOLE}")
foreach(tool IN ITEMS bash ld nm objcopy sed dd stat cmp rm tr uniq)
    list(APPEND final_link_tools "${N_HOST_BIN}/${tool}")
endforeach()
foreach(tool IN LISTS final_link_tools)
    if(NOT IS_ABSOLUTE "${tool}" OR NOT EXISTS "${tool}" OR IS_DIRECTORY "${tool}")
        message(FATAL_ERROR "Missing final-link utility: ${tool}")
    endif()
endforeach()
# Path normalization also applies to the generated kallsyms assembly objects
# and the small BTF carrier object, without removing required DWARF/BTF inputs.
nocturne_read_direct_template("i09-recipes/vmlinux.unstripped.sh.in"
    "182744b833267e18bed66bd82e1b0d1d70493de22432d58bdf20f26e7c4babd6" final_wrapper)
string(REPLACE "-fdebug-prefix-map=@N_DIRECT_BUILD@=@N_GENERATED_ROOT@"
    "-fdebug-prefix-map=@N_KERNEL_SOURCE@=/nocturne/source -fdebug-prefix-map=@N_DIRECT_BUILD@=/nocturne/build"
    final_wrapper "${final_wrapper}")
string(REPLACE "-gz=zstd -fno-lto -c -x c"
    "-gz=zstd -fdebug-prefix-map=@N_KERNEL_SOURCE@=/nocturne/source -fdebug-prefix-map=@N_DIRECT_BUILD@=/nocturne/build -fno-lto -c -x c"
    final_wrapper "${final_wrapper}")
string(REPLACE "pahole -J " "${KERNEL_PAHOLE} -J " final_wrapper "${final_wrapper}")
string(CONFIGURE "${final_wrapper}" final_wrapper @ONLY)
string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" final_wrapper "${final_wrapper}")
if(final_wrapper MATCHES "@N_[A-Z_]+@")
    message(FATAL_ERROR "Unresolved final-link wrapper binding")
endif()
file(REAL_PATH "${N_DIRECT_RECIPE}/i09-recipes" final_recipe_real)
if(NOT final_recipe_real STREQUAL "${N_DIRECT_RECIPE}/i09-recipes" OR
   IS_SYMLINK "${N_DIRECT_RECIPE}/i09-recipes/vmlinux.unstripped.sh" OR
   IS_DIRECTORY "${N_DIRECT_RECIPE}/i09-recipes/vmlinux.unstripped.sh")
    message(FATAL_ERROR "Unexpected final-link wrapper destination")
endif()
file(CONFIGURE OUTPUT "${N_DIRECT_RECIPE}/i09-recipes/vmlinux.unstripped.sh"
    CONTENT "${final_wrapper}" @ONLY)
nocturne_premodpost_wrapper("i09-recipes/vmlinux.sh"
    "9a9e2fad0f27b29fdd37c9c3006fb033afd49d454b570f047af51ebbc283a03b")
nocturne_premodpost_wrapper("i09-recipes/modules.builtin.modinfo.sh"
    "cd6171d781032a212d109da7d42a0d33be38c97479422535addb5ce700056e27")
nocturne_premodpost_wrapper("i09-recipes/modules.builtin.sh"
    "7fad14d8fbe5b30e6f491390c05922dba8944b4fc79d909c3409a845ee80e090")
set(final_link_intermediates
    "${N_DIRECT_BUILD}/.tmp_vmlinux0.syms"
    "${N_DIRECT_BUILD}/.tmp_vmlinux0.kallsyms.S"
    "${N_DIRECT_BUILD}/.tmp_vmlinux0.kallsyms.o"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.BTF_ids"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.btf.o"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.syms"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.kallsyms.S"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.kallsyms.o"
    "${N_DIRECT_BUILD}/.tmp_vmlinux2"
    "${N_DIRECT_BUILD}/.tmp_vmlinux2.syms"
    "${N_DIRECT_BUILD}/.tmp_vmlinux2.kallsyms.S"
    "${N_DIRECT_BUILD}/.tmp_vmlinux2.kallsyms.o"
    "${N_DIRECT_BUILD}/.tmp_vmlinux1.kallsyms.o.sym"
    "${N_DIRECT_BUILD}/.tmp_vmlinux2.kallsyms.o.sym"
    "${N_DIRECT_BUILD}/.tmp_vmlinux.nm-sort"
)
foreach(relative IN ITEMS .vmlinux.export.o vmlinux.unstripped vmlinux modules.builtin.modinfo modules.builtin)
    string(FIND "${final_rules}" "add_custom_command(OUTPUT \"@N_DIRECT_BUILD@/${relative}\"" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing retained final-link rule: ${relative}")
    endif()
    string(SUBSTRING "${final_rules}" ${begin} -1 block)
    string(FIND "${block}" "VERBATIM)" end)
    if(end LESS 0)
        message(FATAL_ERROR "Missing final-link rule terminator: ${relative}")
    endif()
    math(EXPR length "${end}+9")
    string(SUBSTRING "${block}" 0 ${length} block)
    string(REPLACE [=["-fdebug-prefix-map=@N_DIRECT_BUILD@=@N_GENERATED_ROOT@"]=]
        [=[${nocturne_direct_debug_flags}]=] block "${block}")
    if(relative STREQUAL ".vmlinux.export.o")
        string(REPLACE [=[${frozen_inputs}]=]
            [=[${frozen_inputs} nocturne_direct_generated_ready]=] block "${block}")
    elseif(relative STREQUAL "vmlinux.unstripped")
        string(REPLACE [=[
    COMMAND]=] [=[
    BYPRODUCTS ${final_link_intermediates}
    COMMAND]=] block "${block}")
        string(REPLACE [=[${frozen_inputs}]=]
            [=[${frozen_inputs} ${final_link_tools}]=] block "${block}")
    elseif(relative STREQUAL "vmlinux" OR relative STREQUAL "modules.builtin.modinfo")
        string(REPLACE [=[${frozen_inputs}]=]
            [=[${frozen_inputs} "${N_HOST_BIN}/bash" "${N_HOST_BIN}/objcopy"]=] block "${block}")
    elseif(relative STREQUAL "modules.builtin")
        string(REPLACE [=[${frozen_inputs}]=]
            [=[${frozen_inputs} "${N_HOST_BIN}/bash" "${N_HOST_BIN}/tr" "${N_HOST_BIN}/sed" "${N_HOST_BIN}/uniq"]=] block "${block}")
    endif()
    string(CONFIGURE "${block}" bound @ONLY)
    string(REPLACE "${N_COMPILER_DIR}/xgcc" "${KERNEL_CC}" bound "${bound}")
    if(bound MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unresolved final-link rule: ${relative}")
    endif()
    cmake_language(EVAL CODE "${bound}")
endforeach()
add_custom_target(kernel_independent_final_elf DEPENDS
    "${N_DIRECT_BUILD}/vmlinux" "${N_DIRECT_BUILD}/System.map"
    "${N_DIRECT_BUILD}/modules.builtin" "${N_DIRECT_BUILD}/modules.builtin.modinfo")
unset(final_rules)
unset(final_wrapper)
unset(block)
unset(bound)
