cmake_minimum_required(VERSION 4.5)
project(NocturneInitialUserspace LANGUAGES NONE)
foreach(required IN ITEMS N_CC N_CC_DIR N_RUNTIME_DIR N_COMPILER_INCLUDE N_AS N_LD N_CPIO N_ZSTD N_KERNEL_SOURCE N_KERNEL_BUILD)
    if(NOT DEFINED ${required} OR NOT EXISTS "${${required}}")
        message(FATAL_ERROR "Missing verified build input: ${required}")
    endif()
endforeach()
set(source "${CMAKE_CURRENT_SOURCE_DIR}/source")
set(out "${CMAKE_CURRENT_BINARY_DIR}")
set(language -std=c23 -fasm -fms-extensions -ffreestanding -nostdinc -isystem "${N_COMPILER_INCLUDE}")
set(tool_args "-B${N_CC_DIR}/" "-B${N_RUNTIME_DIR}/")
set(compile_args ${language} -O2 -march=x86-64-v3 -mtune=generic -fPIE
    -fvisibility=hidden -fno-common -fno-builtin -fno-tree-loop-distribute-patterns
    -fstack-protector-strong -mstack-protector-guard=global -fcf-protection=branch
    -fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow
    -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wvla -Wcast-align=strict)
# Export the selected, identity-verified public headers with the retained external
# kernel's own exporter. Neither the export tool nor its headers enter the payload.
set(export_root "${out}/abi-export")
set(export_tool "${out}/scripts/unifdef")
set(export_script "${N_KERNEL_SOURCE}/scripts/headers_install.sh")
set(export_manifest "${CMAKE_CURRENT_SOURCE_DIR}/contract/uapi-inputs.tsv")
add_custom_command(OUTPUT "${export_tool}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${out}/scripts"
    COMMAND "${N_CC}" ${tool_args} -std=c23 -fasm -fms-extensions -D_DEFAULT_SOURCE
        -Wall -Wmissing-prototypes -Wstrict-prototypes -O2 -fomit-frame-pointer
        -MD -MF "${out}/scripts/unifdef.d" -MT "${export_tool}"
        -o "${export_tool}" "${N_KERNEL_SOURCE}/scripts/unifdef.c"
    DEPENDS "${N_KERNEL_SOURCE}/scripts/unifdef.c" "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}" "${N_LD}"
    DEPFILE "${out}/scripts/unifdef.d" VERBATIM COMMENT "Build the retained external ABI header-export tool")
file(STRINGS "${export_manifest}" export_records)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${export_manifest}")
set(exported_headers)
foreach(record IN LISTS export_records)
    string(REPLACE "	" ";" fields "${record}")
    list(LENGTH fields field_count)
    if(NOT field_count EQUAL 4)
        message(FATAL_ERROR "Invalid ABI export record")
    endif()
    list(GET fields 0 origin)
    list(GET fields 1 relative_input)
    list(GET fields 2 relative_output)
    if(origin STREQUAL "source")
        set(input "${N_KERNEL_SOURCE}/${relative_input}")
    elseif(origin STREQUAL "generated")
        set(input "${N_KERNEL_BUILD}/${relative_input}")
    else()
        message(FATAL_ERROR "Invalid ABI export input origin")
    endif()
    set(output "${export_root}/${relative_output}")
    get_filename_component(output_dir "${output}" DIRECTORY)
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${output_dir}"
        COMMAND /usr/bin/sh "${export_script}" "${input}" "${output}"
        WORKING_DIRECTORY "${out}"
        DEPENDS "${input}" "${export_script}" "${export_tool}" "${export_manifest}"
        VERBATIM COMMENT "Export verified public ABI header ${relative_output}")
    list(APPEND exported_headers "${output}")
endforeach()
add_custom_command(OUTPUT "${out}/abi-check.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}" -isystem "${export_root}"
        -Wall -Wextra -Werror -MD -MF "${out}/abi-check.d" -MT "${out}/abi-check.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/abi-check.c" -o "${out}/abi-check.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/abi-check.c" "${source}/abi.h" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/abi-check.d" VERBATIM COMMENT "Verify native executable ABI against the exported kernel headers")
# The font conversion is a native build-time tool. Its library and executable
# never enter the initial filesystem. The original source font is read only.
foreach(required IN ITEMS N_FONT_SOURCE N_FT_INCLUDE N_FT_LIBRARY)
    if(NOT DEFINED ${required} OR NOT EXISTS "${${required}}")
        message(FATAL_ERROR "Missing verified font build input: ${required}")
    endif()
endforeach()
add_custom_command(OUTPUT "${out}/console-font-generator"
    COMMAND "${N_CC}" ${tool_args} -std=c23 -fasm -fms-extensions -O2 -Wall -Wextra -Wpedantic -Werror
        -isystem "${N_FT_INCLUDE}" -MD -MF "${out}/console-font-generator.d" -MT "${out}/console-font-generator"
        -o "${out}/console-font-generator" "${CMAKE_CURRENT_SOURCE_DIR}/tools/console-font-generator.c" "${N_FT_LIBRARY}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/console-font-generator.c" "${N_FT_LIBRARY}" "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/console-font-generator.d" VERBATIM COMMENT "C23 build-time console rasterizer adapter")
add_custom_command(OUTPUT "${out}/console-bitmap.h"
    COMMAND "${out}/console-font-generator" "${N_FONT_SOURCE}" "${out}/console-bitmap.h.tmp"
    COMMAND "${CMAKE_COMMAND}" -E rename "${out}/console-bitmap.h.tmp" "${out}/console-bitmap.h"
    DEPENDS "${out}/console-font-generator" "${N_FONT_SOURCE}"
    VERBATIM COMMENT "Derive approved Nocturne console glyphs")
add_custom_command(OUTPUT "${export_root}/linux/kd.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${export_root}/linux"
    COMMAND /usr/bin/sh "${export_script}" "${N_KERNEL_SOURCE}/include/uapi/linux/kd.h" "${export_root}/linux/kd.h"
    WORKING_DIRECTORY "${out}"
    DEPENDS "${N_KERNEL_SOURCE}/include/uapi/linux/kd.h" "${export_script}" "${export_tool}"
    VERBATIM COMMENT "Export verified public console ABI header")
add_custom_command(OUTPUT "${out}/console-font-abi.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}" -isystem "${export_root}"
        -Wall -Wextra -Werror -MD -MF "${out}/console-font-abi.d" -MT "${out}/console-font-abi.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/console-font-abi.c" -o "${out}/console-font-abi.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/console-font-abi.c" "${source}/console-font.h" "${source}/abi.h"
        "${export_root}/linux/kd.h" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/console-font-abi.d" VERBATIM COMMENT "Verify native console font ABI")
# Verify only the new terminal editing ABI; unrelated executables need not rebuild.
add_custom_command(OUTPUT "${export_root}/asm-generic/termios.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${export_root}/asm-generic"
    COMMAND /usr/bin/sh "${export_script}" "${N_KERNEL_SOURCE}/include/uapi/asm-generic/termios.h" "${export_root}/asm-generic/termios.h"
    WORKING_DIRECTORY "${out}"
    DEPENDS "${N_KERNEL_SOURCE}/include/uapi/asm-generic/termios.h" "${export_script}" "${export_tool}"
    VERBATIM COMMENT "Export verified public terminal dimensions ABI header")
add_custom_command(OUTPUT "${out}/nsh-terminal-abi.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}" -isystem "${export_root}"
        -Wall -Wextra -Werror -MD -MF "${out}/nsh-terminal-abi.d" -MT "${out}/nsh-terminal-abi.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-terminal-abi.c" -o "${out}/nsh-terminal-abi.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-terminal-abi.c" "${source}/nsh-terminal.h" "${source}/abi.h"
        "${export_root}/asm-generic/termios.h" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/nsh-terminal-abi.d" VERBATIM COMMENT "Verify native command editor terminal ABI")
# The viewer pins regular files before reading and checks console readiness only
# while actively reading. These public ABI headers do not enter the runtime.
foreach(header IN ITEMS linux/stat.h asm-generic/poll.h)
    get_filename_component(header_dir "${export_root}/${header}" DIRECTORY)
    add_custom_command(OUTPUT "${export_root}/${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${header_dir}"
        COMMAND /usr/bin/sh "${export_script}" "${N_KERNEL_SOURCE}/include/uapi/${header}" "${export_root}/${header}"
        WORKING_DIRECTORY "${out}"
        DEPENDS "${N_KERNEL_SOURCE}/include/uapi/${header}" "${export_script}" "${export_tool}"
        VERBATIM COMMENT "Export verified viewer ABI header ${header}")
endforeach()
add_custom_command(OUTPUT "${out}/nsh-view-abi.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}" -isystem "${export_root}"
        -Wall -Wextra -Werror -MD -MF "${out}/nsh-view-abi.d" -MT "${out}/nsh-view-abi.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-view-abi.c" -o "${out}/nsh-view-abi.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-view-abi.c" "${source}/nsh-view.h" "${source}/abi.h"
        "${export_root}/linux/stat.h" "${export_root}/asm-generic/poll.h" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/nsh-view-abi.d" VERBATIM COMMENT "Verify native text viewer ABI")
# Native pipeline process-group, pipe and wait contract.
add_custom_command(OUTPUT "${export_root}/linux/wait.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${export_root}/linux"
    COMMAND /usr/bin/sh "${export_script}" "${N_KERNEL_SOURCE}/include/uapi/linux/wait.h" "${export_root}/linux/wait.h"
    WORKING_DIRECTORY "${out}"
    DEPENDS "${N_KERNEL_SOURCE}/include/uapi/linux/wait.h" "${export_script}" "${export_tool}"
    VERBATIM COMMENT "Export verified pipeline wait ABI header")
add_custom_command(OUTPUT "${out}/nsh-pipeline-abi.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}" -isystem "${export_root}"
        -Wall -Wextra -Werror -MD -MF "${out}/nsh-pipeline-abi.d" -MT "${out}/nsh-pipeline-abi.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-pipeline-abi.c" -o "${out}/nsh-pipeline-abi.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/nsh-pipeline-abi.c" "${source}/nsh-pipeline.h" "${source}/abi.h"
        "${export_root}/linux/wait.h" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/nsh-pipeline-abi.d" VERBATIM COMMENT "Verify native pipeline ABI")
foreach(required IN ITEMS N_MODULE_FILE N_RELEASE)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "Missing selected initial module input: ${required}")
    endif()
endforeach()
if(NOT N_RELEASE MATCHES "^[A-Za-z0-9._+-]+$" OR N_RELEASE STREQUAL "." OR N_RELEASE STREQUAL ".." OR NOT IS_ABSOLUTE "${N_MODULE_FILE}" OR NOT EXISTS "${N_MODULE_FILE}" OR IS_DIRECTORY "${N_MODULE_FILE}")
    message(FATAL_ERROR "Invalid selected initial module input")
endif()
set(module_dir "/lib/modules/${N_RELEASE}/kernel/drivers/block")
set(module_uapi "${N_KERNEL_SOURCE}/include/uapi/linux/module.h")
set(module_syscalls "${N_KERNEL_BUILD}/arch/x86/include/generated/uapi/asm/unistd_64.h")
file(GENERATE OUTPUT "${out}/initial-module.h" CONTENT
"#define N_INITIAL_MODULE_PATH \"${module_dir}/loop.ko.zst\"\n#define N_INITIAL_MODULE_NAME \"loop\"\n")
add_custom_command(OUTPUT "${out}/module-abi-check.o"
    COMMAND "${N_CC}" ${tool_args} ${language} -D__EXPORTED_HEADERS__ "-I${source}"
        -iquote "${N_KERNEL_BUILD}/arch/x86/include/generated/uapi/asm" -iquote "${N_KERNEL_SOURCE}/include/uapi/linux"
        -isystem "${export_root}" -Wall -Wextra -Werror
        -MD -MF "${out}/module-abi-check.d" -MT "${out}/module-abi-check.o"
        -c "${CMAKE_CURRENT_SOURCE_DIR}/contract/module-abi-check.c" -o "${out}/module-abi-check.o"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/contract/module-abi-check.c" "${source}/module-abi.h" "${source}/abi.h"
        "${module_uapi}" "${module_syscalls}" ${exported_headers} "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}"
    DEPFILE "${out}/module-abi-check.d" VERBATIM COMMENT "Verify compressed module-load ABI")
foreach(unit IN ITEMS runtime init nsh version cat)
    set(unit_args)
    set(unit_deps)
    if(unit STREQUAL "init")
        set(unit_args "-I${out}")
        set(unit_deps "${out}/console-bitmap.h" "${out}/console-font-abi.o" "${source}/console-font.h"
            "${source}/module-abi.h" "${out}/initial-module.h" "${out}/module-abi-check.o")
    elseif(unit STREQUAL "nsh")
        set(unit_deps "${out}/nsh-terminal-abi.o" "${source}/nsh-terminal.h" "${out}/nsh-view-abi.o" "${source}/nsh-view.h" "${out}/nsh-pipeline-abi.o" "${source}/nsh-pipeline.h")
    endif()
    add_custom_command(OUTPUT "${out}/${unit}.o"
        COMMAND "${N_CC}" ${tool_args} ${compile_args} ${unit_args} -MD -MF "${out}/${unit}.d" -MT "${out}/${unit}.o"
            -c "${source}/${unit}.c" -o "${out}/${unit}.o"
        DEPENDS "${source}/${unit}.c" "${source}/abi.h" "${source}/runtime.h" "${out}/abi-check.o" "${N_CC}" "${N_CC_DIR}/cc1" "${N_AS}" ${unit_deps}
        DEPFILE "${out}/${unit}.d" VERBATIM COMMENT "C23 ${unit}")
endforeach()
foreach(program IN ITEMS init nsh version cat)
    add_custom_command(OUTPUT "${out}/${program}"
        COMMAND "${N_LD}" -m elf_x86_64 -pie --no-dynamic-linker --no-undefined --gc-sections
            -z noexecstack -z separate-code -z relro -z now -z text --build-id=none -e _start
            -o "${out}/${program}" "${out}/runtime.o" "${out}/${program}.o"
        DEPENDS "${out}/runtime.o" "${out}/${program}.o" "${N_LD}"
        VERBATIM COMMENT "Link freestanding ${program}")
endforeach()
file(GENERATE OUTPUT "${out}/initramfs.list" CONTENT
"dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0555 0 0
dir /sys 0555 0 0
dir /bin 0755 0 0
file /init ${out}/init 0700 0 0
file /bin/nsh ${out}/nsh 0755 0 0
file /bin/version ${out}/version 0755 0 0
file /bin/cat ${out}/cat 0755 0 0
dir /lib 0755 0 0
dir /lib/modules 0755 0 0
dir /lib/modules/${N_RELEASE} 0500 0 0
dir /lib/modules/${N_RELEASE}/kernel 0500 0 0
dir /lib/modules/${N_RELEASE}/kernel/drivers 0500 0 0
dir ${module_dir} 0500 0 0
file ${module_dir}/loop.ko.zst ${N_MODULE_FILE} 0400 0 0
")
add_custom_command(OUTPUT "${out}/initramfs.cpio.zst"
    COMMAND /usr/bin/bash -e -o pipefail -c
        [=[ "$1" -t 0 "$2" | "$3" -q -T1 -19 -c > "$4.tmp"; mv -T -- "$4.tmp" "$4" ]=]
        nocturne-initramfs "${N_CPIO}" "${out}/initramfs.list" "${N_ZSTD}" "${out}/initramfs.cpio.zst"
    DEPENDS "${out}/init" "${out}/nsh" "${out}/version" "${out}/cat" "${out}/initramfs.list" "${N_CPIO}" "${N_ZSTD}" "${N_MODULE_FILE}"
    VERBATIM COMMENT "Package original userspace as a root-owned newc initial filesystem")
add_custom_target(initial_userspace ALL DEPENDS "${out}/initramfs.cpio.zst")
