# Direct ordinary C23 consumer integration. GPL-2.0-only (project licensing policy).
# Use the existing retained fixed-profile CMake rules, not historical build outputs.
# No full-kernel target is introduced by this file. All consumer targets are opt-in.
foreach(required IN ITEMS KERNEL_SOURCE KERNEL_CC KERNEL_CC_PREFIX KERNEL_RUNTIME_PREFIX
                         KERNEL_HOST_PRODUCER_BIN CMAKE_CURRENT_BINARY_DIR)
    if(NOT DEFINED ${required} OR NOT IS_ABSOLUTE "${${required}}" OR
       NOT EXISTS "${${required}}")
        message(FATAL_ERROR "Missing direct-consumer binding: ${required}")
    endif()
endforeach()
set(KERNEL_GENERATED_ROOT "${CMAKE_CURRENT_BINARY_DIR}")
set(KERNEL_OBJTOOL "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/objtool")
set(KERNEL_AR "${KERNEL_HOST_PRODUCER_BIN}/ar")
set(KERNEL_FRONTEND "${KERNEL_CC_PREFIX}/cc1")
set(KERNEL_ASSEMBLER "${KERNEL_CC_PREFIX}/as")
set(KERNEL_SYSTEM_AS "${KERNEL_HOST_PRODUCER_BIN}/as")
set(KERNEL_SOURCE_MANIFEST "${CMAKE_CURRENT_LIST_DIR}/../../patches/target/final-source.sha256")
file(SHA256 "${KERNEL_SOURCE_MANIFEST}" source_identity)
if(NOT source_identity STREQUAL "50d7af24072305082d2070eed694de7b43efe7df83b73ffcc600aad598fc8e5d")
    message(FATAL_ERROR "Maintained source identity contract changed")
endif()
# Generated inputs have their own verified production edges. Do not require their
# prior existence during CMake configuration; do not copy a frozen reference tree.
set(frozen_inputs
    "${CMAKE_CURRENT_BINARY_DIR}/.config"
    "${CMAKE_CURRENT_BINARY_DIR}/include/config/auto.conf"
    "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    "${CMAKE_CURRENT_BINARY_DIR}/include/generated/rustc_cfg"
    "${KERNEL_SOURCE_MANIFEST}")
# Cold-build ordering uses a shared target-level prerequisite. The compiler's
# actual depfile supplies file-level incremental dependencies after compilation.
add_custom_target(nocturne_direct_generated_ready)
foreach(producer IN ITEMS kernel_configuration kernel_generated_inputs
          kernel_bootstrap_inputs kernel_architecture_inputs kernel_data_inputs
          kernel_nested_host_inputs kernel_target_preparation)
    if(NOT TARGET "${producer}")
        message(FATAL_ERROR "Missing current input producer: ${producer}")
    endif()
    add_dependencies(nocturne_direct_generated_ready "${producer}")
endforeach()
# Use separate deterministic virtual debug roots, not the owner machine's paths.
# Preserve the original macro prefix and compressed DWARF options in the templates.
set(nocturne_direct_debug_flags
    "-fdebug-prefix-map=${KERNEL_SOURCE}=/nocturne/source"
    "-fdebug-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=/nocturne/build")
set(nocturne_direct_template_dir "${CMAKE_CURRENT_LIST_DIR}/templates")
function(nocturne_read_direct_template name expected output)
    set(input "${nocturne_direct_template_dir}/${name}")
    file(SHA256 "${input}" observed)
    if(NOT observed STREQUAL expected)
        message(FATAL_ERROR "Unexpected retained direct recipe: ${name}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
    file(READ "${input}" data)
    set("${output}" "${data}" PARENT_SCOPE)
endfunction()
# The templates are identity-bound, so the following narrow, fixed textual
# adaptations cannot silently apply to a different compile rule contract.
function(nocturne_bind_direct_rules input output)
    set(data "${input}")
    string(REPLACE [=[DEPENDS "${input}" ${frozen_inputs}]=]
        [=[DEPENDS "${input}" ${frozen_inputs} nocturne_direct_generated_ready]=] data "${data}")
    string(REPLACE [=[-MMD -MF]=] [=[${nocturne_direct_debug_flags} -MMD -MF]=] data "${data}")
    # The old rebasing pass was necessary only when compiling in a different
    # reference root. Now all compilation and depfile paths share this build root.
    string(REPLACE [=[    set(raw "${output}.raw.d")
]=] "" data "${data}")
    string(REPLACE [=[-MF "${raw}"]=] [=[-MF "${depfile}"]=] data "${data}")
    set(old_rebase [=[        # The compiler runs in the frozen reference root. Rebase relative
        # dependencies before CMake's own Ninja depfile transformation.
        COMMAND "${CMAKE_COMMAND}" -E cmake_transform_depfile Ninja gccdepfile
            "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_BINARY_DIR}" "${KERNEL_GENERATED_ROOT}" "${raw}" "${depfile}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${raw}"
]=])
    string(REPLACE "${old_rebase}" "" data "${data}")
    string(FIND "${data}" [=[${raw}]=] raw_remaining)
    if(NOT raw_remaining EQUAL -1 OR data MATCHES "@N_[A-Z_]+@")
        message(FATAL_ERROR "Unreconciled direct rule binding")
    endif()
    # Declare raw compiler depfiles only where a module's source-version
    # producer consumes them. Other compilers retain ordinary Ninja DEPFILE
    # accounting. Ninja will naturally rebuild existing affected leaves once.
    string(REPLACE [=[set(depfile "${output}.d")]=] [=[set(depfile "${output}.d")
    set(nocturne_depfile_outputs)
    if(KERNEL_ENABLE_MODULE_METADATA)
        file(RELATIVE_PATH nocturne_member_path "${CMAKE_CURRENT_BINARY_DIR}" "${output}")
        string(SHA256 nocturne_member_key "${nocturne_member_path}")
        if(DEFINED "nocturne_module_member_${nocturne_member_key}")
            set(nocturne_depfile_outputs BYPRODUCTS "${depfile}")
        endif()
    endif()]=] data "${data}")
    string(REPLACE [=[DEPFILE "${depfile}"]=]
        [=[${nocturne_depfile_outputs}
        DEPFILE "${depfile}"]=] data "${data}")
    # No automatic full compile merely because the graph was configured.
    string(REPLACE " ALL DEPENDS" " DEPENDS" data "${data}")
    set("${output}" "${data}" PARENT_SCOPE)
endfunction()

nocturne_read_direct_template("CMakeLists.txt.in"
    "82ecda2e053c4feed4735aad4719e86b0881bfc331f835094b18e71bc288eeee" rules)
# The original entry point defines its own project and historical configure-time
# frozen-file checks. Keep only its actual initialization compile/archive rules.
string(FIND "${rules}" "set(kernel_c_flags" start)
string(FIND "${rules}" [=[include("${CMAKE_CURRENT_SOURCE_DIR}/expansion-i03.cmake")]=] end)
if(start LESS 0 OR end LESS_EQUAL start)
    message(FATAL_ERROR "Initialization recipe boundary changed")
endif()
math(EXPR length "${end}-${start}")
string(SUBSTRING "${rules}" ${start} ${length} rules)
nocturne_bind_direct_rules("${rules}" bound_rules)
cmake_language(EVAL CODE "${bound_rules}")
unset(rules)
unset(bound_rules)

nocturne_read_direct_template("expansion-i03.cmake.in"
    "6571631bf6382caa75636b0e911d2624e0c5d09a64215bb92eb94eb68f6d0fdc" rules)
nocturne_bind_direct_rules("${rules}" bound_rules)
cmake_language(EVAL CODE "${bound_rules}")
unset(rules)
unset(bound_rules)

nocturne_read_direct_template("foundation-i02.cmake.in"
    "f99cb012e915249bb46837bae67e3a63a2e6813a886b748f716a96d80ca68431" rules)
# The Objtool producer belongs to the same graph; its executable need not
# already exist at configure time. Keep its explicit file dependency.
string(REPLACE [=[if(NOT IS_ABSOLUTE "${KERNEL_OBJTOOL}" OR NOT EXISTS "${KERNEL_OBJTOOL}")
    message(FATAL_ERROR "The frozen Objtool executable is required")
endif()
]=] "" rules "${rules}")
nocturne_bind_direct_rules("${rules}" bound_rules)
cmake_language(EVAL CODE "${bound_rules}")
unset(rules)
unset(bound_rules)

nocturne_read_direct_template("expansion-i04.cmake.in"
    "90945a3a9b0432c2f13795b5daedbce71e8980d289b319b19ebf350ee835e452" rules)
nocturne_bind_direct_rules("${rules}" bound_rules)
cmake_language(EVAL CODE "${bound_rules}")
unset(rules)
unset(bound_rules)

nocturne_read_direct_template("expansion-i05.cmake.in"
    "e10ccb6f4056fb319dcacae770f13973dadc8776a523cf5b392c3001a656f60b" rules)
nocturne_bind_direct_rules("${rules}" bound_rules)
cmake_language(EVAL CODE "${bound_rules}")
unset(rules)
unset(bound_rules)

# Ordinary C objects only. The remaining assembly/special-source, module metadata,
# certificate/archive and final linking operations are not included yet.
add_dependencies(kernel_direct kernel_i03 kernel_i04 kernel_i05)
add_custom_target(kernel_ordinary_c23_consumers)
add_dependencies(kernel_ordinary_c23_consumers kernel_direct)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/syscall_64.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/syscalls_64.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/inat.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/inat-tables.c")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc32-main.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc32table.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc64-main.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc64table.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lib/oid_registry.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/lib/oid_registry_data.c")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/capability.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/capability_names.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/main.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/speakupmap.h")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs.o" APPEND
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_fallback_table.h" "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_recompose_table.h" "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_width_table.h")
add_custom_target(kernel_initial_consumers DEPENDS
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/entry/syscall_64.o"
    "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/inat.o"
    "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/main.o"
    "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/842/842_compress.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc32-main.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/crc/crc64-main.o"
    "${CMAKE_CURRENT_BINARY_DIR}/lib/oid_registry.o"
    "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/capability.o"
)
add_dependencies(kernel_initial_consumers kernel_init)
