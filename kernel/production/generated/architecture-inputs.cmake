# Architecture metadata and Speakup producer integration.
# Existing upstream source generators are invoked directly, not through Make.
# Hosted C23 compile/link contracts retain the established I10 arguments.
# No historical generated file or command record is a production input.
foreach(tool IN ITEMS sh awk sed tr grep wc basename sha1sum cut rm)
    if(NOT EXISTS "${KERNEL_HOST_PRODUCER_BIN}/${tool}" OR
       IS_DIRECTORY "${KERNEL_HOST_PRODUCER_BIN}/${tool}")
        message(FATAL_ERROR "Missing declared architecture producer tool: ${tool}")
    endif()
endforeach()

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/unistd_32_ia32.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "--abis" "i386" "--emit-nr" "--prefix" "ia32_" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_32.tbl" "arch/x86/include/generated/asm/unistd_32_ia32.h"
    DEPENDS "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_32.tbl" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/tr" "${KERNEL_HOST_PRODUCER_BIN}/grep" "${KERNEL_HOST_PRODUCER_BIN}/basename" "${KERNEL_HOST_PRODUCER_BIN}/sed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/asm/unistd_32_ia32.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/unistd_64_x32.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "--abis" "x32" "--emit-nr" "--prefix" "x32_" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "arch/x86/include/generated/asm/unistd_64_x32.h"
    DEPENDS "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/tr" "${KERNEL_HOST_PRODUCER_BIN}/grep" "${KERNEL_HOST_PRODUCER_BIN}/basename" "${KERNEL_HOST_PRODUCER_BIN}/sed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/asm/unistd_64_x32.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/uapi/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/uapi/asm/unistd_64.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "--abis" "common,64" "--emit-nr" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "arch/x86/include/generated/uapi/asm/unistd_64.h"
    DEPENDS "${KERNEL_SOURCE}/scripts/syscallhdr.sh" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/tr" "${KERNEL_HOST_PRODUCER_BIN}/grep" "${KERNEL_HOST_PRODUCER_BIN}/basename" "${KERNEL_HOST_PRODUCER_BIN}/sed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/uapi/asm/unistd_64.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/syscalls_64.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/syscalltbl.sh" "--abis" "common,64" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "arch/x86/include/generated/asm/syscalls_64.h"
    DEPENDS "${KERNEL_SOURCE}/scripts/syscalltbl.sh" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/syscall_64.tbl" "${KERNEL_SOURCE}/arch/x86/entry/syscalls/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/tr" "${KERNEL_HOST_PRODUCER_BIN}/grep"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/asm/syscalls_64.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/cpufeaturemasks.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/awk" "-f" "${KERNEL_SOURCE}/arch/x86/tools/cpufeaturemasks.awk" "${KERNEL_SOURCE}/arch/x86/include/asm/cpufeatures.h" ".config" > "arch/x86/include/generated/asm/cpufeaturemasks.h"
    DEPENDS "${KERNEL_SOURCE}/arch/x86/tools/cpufeaturemasks.awk" "${KERNEL_SOURCE}/arch/x86/include/asm/cpufeatures.h" "${CMAKE_CURRENT_BINARY_DIR}/.config" "${KERNEL_SOURCE}/arch/x86/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/awk"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/asm/cpufeaturemasks.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/include/generated/asm/orc_hash.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/scripts/orc_hash.sh" < "${KERNEL_SOURCE}/arch/x86/include/asm/orc_types.h" > "arch/x86/include/generated/asm/orc_hash.h"
    DEPENDS "${KERNEL_SOURCE}/scripts/orc_hash.sh" "${KERNEL_SOURCE}/arch/x86/include/asm/orc_types.h" "${KERNEL_SOURCE}/arch/x86/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/awk" "${KERNEL_HOST_PRODUCER_BIN}/sha1sum" "${KERNEL_HOST_PRODUCER_BIN}/cut" "${KERNEL_HOST_PRODUCER_BIN}/sed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/include/generated/asm/orc_hash.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/cpu")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/cpu/capflags.c"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_SOURCE}/arch/x86/kernel/cpu/mkcapflags.sh" "arch/x86/kernel/cpu/capflags.c" "${KERNEL_SOURCE}/arch/x86/include/asm/cpufeatures.h" "${KERNEL_SOURCE}/arch/x86/include/asm/vmxfeatures.h"
    DEPENDS "${KERNEL_SOURCE}/arch/x86/kernel/cpu/mkcapflags.sh" "${KERNEL_SOURCE}/arch/x86/include/asm/cpufeatures.h" "${KERNEL_SOURCE}/arch/x86/include/asm/vmxfeatures.h" "${KERNEL_SOURCE}/arch/x86/kernel/cpu/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/sh" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr" "${KERNEL_HOST_PRODUCER_BIN}/wc" "${KERNEL_HOST_PRODUCER_BIN}/rm"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/kernel/cpu/capflags.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/lib/inat-tables.c"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/awk" "-f" "${KERNEL_SOURCE}/arch/x86/tools/gen-insn-attr-x86.awk" "${KERNEL_SOURCE}/arch/x86/lib/x86-opcode-map.txt" > "arch/x86/lib/inat-tables.c"
    DEPENDS "${KERNEL_SOURCE}/arch/x86/tools/gen-insn-attr-x86.awk" "${KERNEL_SOURCE}/arch/x86/lib/x86-opcode-map.txt" "${KERNEL_SOURCE}/arch/x86/lib/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/awk"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE arch/x86/lib/inat-tables.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/arch/x86/lib")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/arch/x86/lib/inat-tables.c"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/awk" "-f" "${KERNEL_SOURCE}/tools/arch/x86/tools/gen-insn-attr-x86.awk" "${KERNEL_SOURCE}/tools/arch/x86/lib/x86-opcode-map.txt" > "tools/objtool/arch/x86/lib/inat-tables.c"
    DEPENDS "${KERNEL_SOURCE}/tools/arch/x86/tools/gen-insn-attr-x86.awk" "${KERNEL_SOURCE}/tools/arch/x86/lib/x86-opcode-map.txt" "${KERNEL_SOURCE}/tools/objtool/arch/x86/Build" "${KERNEL_HOST_PRODUCER_BIN}/awk"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE tools/objtool/arch/x86/lib/inat-tables.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/arch/x86/lib")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/arch/x86/lib/cpu-feature-names.c"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${KERNEL_HOST_PRODUCER_BIN}/awk" "-f" "${KERNEL_SOURCE}/tools/arch/x86/tools/gen-cpu-feature-names-x86.awk" "${KERNEL_SOURCE}/tools/arch/x86/include/asm/cpufeatures.h" > "tools/objtool/arch/x86/lib/cpu-feature-names.c"
    DEPENDS "${KERNEL_SOURCE}/tools/arch/x86/tools/gen-cpu-feature-names-x86.awk" "${KERNEL_SOURCE}/tools/arch/x86/include/asm/cpufeatures.h" "${KERNEL_SOURCE}/tools/objtool/arch/x86/Build" "${KERNEL_HOST_PRODUCER_BIN}/awk"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE tools/objtool/arch/x86/lib/cpu-feature-names.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot")

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup")

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-include" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h" "-D__EXPORTED_HEADERS__" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr" "${KERNEL_SOURCE}/arch/x86/boot/mkcpustr.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/boot/mkcpustr.c" "${KERNEL_SOURCE}/arch/x86/include/asm/cpufeatures.h" "${KERNEL_SOURCE}/arch/x86/include/asm/vmxfeatures.h" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/kernel/cpu/capflags.c" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/boot/mkcpustr"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-o" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-LINK drivers/accessibility/speakup/genmap"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-o" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-LINK drivers/accessibility/speakup/makemapdata"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o" "${KERNEL_SOURCE}/drivers/accessibility/speakup/genmap.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/drivers/accessibility/speakup/genmap.c" "${KERNEL_SOURCE}/drivers/accessibility/speakup/utils.h" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/mapdata.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 drivers/accessibility/speakup/genmap.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o" "${KERNEL_SOURCE}/drivers/accessibility/speakup/makemapdata.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/drivers/accessibility/speakup/makemapdata.c" "${KERNEL_SOURCE}/drivers/accessibility/speakup/utils.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 drivers/accessibility/speakup/makemapdata.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/cpustr.h"
    COMMAND "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr" > "arch/x86/boot/cpustr.h"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/mkcpustr"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 PRODUCE arch/x86/boot/cpustr.h"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/speakupmap.h"
    COMMAND "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap" "${KERNEL_SOURCE}/drivers/accessibility/speakup/speakupmap.map" > "drivers/accessibility/speakup/speakupmap.h"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/genmap" "${KERNEL_SOURCE}/drivers/accessibility/speakup/speakupmap.map"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 PRODUCE drivers/accessibility/speakup/speakupmap.h"
    VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/mapdata.h"
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "${CMAKE_COMMAND}" "-E" "env" "TOPDIR=${KERNEL_SOURCE}" "SPKDIR=${KERNEL_SOURCE}/drivers/accessibility/speakup" "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata" > "drivers/accessibility/speakup/mapdata.h"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/drivers/accessibility/speakup/makemapdata" "${KERNEL_SOURCE}/include/linux/input.h" "${KERNEL_SOURCE}/include/uapi/linux/input-event-codes.h" "${KERNEL_SOURCE}/drivers/accessibility/speakup/spk_priv_keyinfo.h" "${KERNEL_SOURCE}/drivers/accessibility/speakup/Makefile"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE drivers/accessibility/speakup/mapdata.h" VERBATIM)

set(nocturne_architecture_generated
    arch/x86/boot/cpustr.h
    arch/x86/include/generated/asm/cpufeaturemasks.h
    arch/x86/include/generated/asm/orc_hash.h
    arch/x86/include/generated/asm/syscalls_64.h
    arch/x86/include/generated/asm/unistd_32_ia32.h
    arch/x86/include/generated/asm/unistd_64_x32.h
    arch/x86/include/generated/uapi/asm/unistd_64.h
    arch/x86/kernel/cpu/capflags.c
    arch/x86/lib/inat-tables.c
    drivers/accessibility/speakup/mapdata.h
    drivers/accessibility/speakup/speakupmap.h
    tools/objtool/arch/x86/lib/cpu-feature-names.c
    tools/objtool/arch/x86/lib/inat-tables.c
)

set(nocturne_architecture_executables
    arch/x86/boot/mkcpustr
    drivers/accessibility/speakup/genmap
    drivers/accessibility/speakup/makemapdata
)

set(nocturne_architecture_objects
    drivers/accessibility/speakup/genmap.o
    drivers/accessibility/speakup/makemapdata.o
)
set(nocturne_architecture_outputs ${nocturne_architecture_generated} ${nocturne_architecture_executables} ${nocturne_architecture_objects})
list(TRANSFORM nocturne_architecture_outputs PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
add_custom_target(kernel_architecture_inputs DEPENDS ${nocturne_architecture_outputs})
foreach(kind IN ITEMS generated executables objects)
    string(REPLACE ";" "\n" contents "${nocturne_architecture_${kind}}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nocturne-architecture-${kind}.txt" CONTENT "${contents}\n")
endforeach()
