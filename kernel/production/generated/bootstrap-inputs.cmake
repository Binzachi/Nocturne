# Fixed-configuration bootstrap inputs: x86 generic forwarding headers and
# the established I10 hosted compilation/link edges required by later consumers.
# These are production edges; no retained reference file is an input.
set(nocturne_bootstrap_headers)
function(nocturne_forward_header relative generic name)
    if(NOT EXISTS "${KERNEL_SOURCE}/${generic}")
        message(FATAL_ERROR "Missing generic header: ${generic}")
    endif()
    set(output "${CMAKE_CURRENT_BINARY_DIR}/${relative}")
    cmake_path(GET output PARENT_PATH parent)
    file(MAKE_DIRECTORY "${parent}")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E echo "#include <asm-generic/${name}.h>" > "${output}"
        DEPENDS "${KERNEL_SOURCE}/${generic}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        COMMENT "GENERATE ${relative}" VERBATIM)
    set(nocturne_bootstrap_headers ${nocturne_bootstrap_headers} "${relative}" PARENT_SCOPE)
endfunction()
nocturne_forward_header(arch/x86/include/generated/asm/device.h include/asm-generic/device.h device)
nocturne_forward_header(arch/x86/include/generated/asm/early_ioremap.h include/asm-generic/early_ioremap.h early_ioremap)
nocturne_forward_header(arch/x86/include/generated/asm/fprobe.h include/asm-generic/fprobe.h fprobe)
nocturne_forward_header(arch/x86/include/generated/asm/irq_regs.h include/asm-generic/irq_regs.h irq_regs)
nocturne_forward_header(arch/x86/include/generated/asm/kmap_size.h include/asm-generic/kmap_size.h kmap_size)
nocturne_forward_header(arch/x86/include/generated/asm/local64.h include/asm-generic/local64.h local64)
nocturne_forward_header(arch/x86/include/generated/asm/mcs_spinlock.h include/asm-generic/mcs_spinlock.h mcs_spinlock)
nocturne_forward_header(arch/x86/include/generated/asm/mmiowb.h include/asm-generic/mmiowb.h mmiowb)
nocturne_forward_header(arch/x86/include/generated/asm/mmzone.h include/asm-generic/mmzone.h mmzone)
nocturne_forward_header(arch/x86/include/generated/asm/ring_buffer.h include/asm-generic/ring_buffer.h ring_buffer)
nocturne_forward_header(arch/x86/include/generated/asm/rwonce.h include/asm-generic/rwonce.h rwonce)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/bpf_perf_event.h include/uapi/asm-generic/bpf_perf_event.h bpf_perf_event)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/errno.h include/uapi/asm-generic/errno.h errno)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/fcntl.h include/uapi/asm-generic/fcntl.h fcntl)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/ioctl.h include/uapi/asm-generic/ioctl.h ioctl)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/ioctls.h include/uapi/asm-generic/ioctls.h ioctls)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/ipcbuf.h include/uapi/asm-generic/ipcbuf.h ipcbuf)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/param.h include/uapi/asm-generic/param.h param)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/poll.h include/uapi/asm-generic/poll.h poll)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/resource.h include/uapi/asm-generic/resource.h resource)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/socket.h include/uapi/asm-generic/socket.h socket)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/sockios.h include/uapi/asm-generic/sockios.h sockios)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/termbits.h include/uapi/asm-generic/termbits.h termbits)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/termios.h include/uapi/asm-generic/termios.h termios)
nocturne_forward_header(arch/x86/include/generated/uapi/asm/types.h include/uapi/asm-generic/types.h types)

# The exact I10 compile and link arguments are retained, with only location
# bindings relocated to the current independent build.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/certs")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scripts")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/usr")

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed/mkpiggy"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed/mkpiggy.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed/mkpiggy" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed/mkpiggy" "${KERNEL_SOURCE}/arch/x86/boot/compressed/mkpiggy.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/boot/compressed/mkpiggy.c" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/boot/compressed/mkpiggy"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/boot/compressed/mkpiggy.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-LINK arch/x86/tools/relocs"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I${KERNEL_SOURCE}/include/uapi" "-I${KERNEL_SOURCE}/arch//include/uapi" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o" "${KERNEL_SOURCE}/arch/x86/tools/relocs_32.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/tools/relocs_32.c" "${KERNEL_SOURCE}/arch/x86/tools/relocs.h" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${KERNEL_SOURCE}/arch/x86/tools/relocs.c" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/tools/relocs_32.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_32.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I${KERNEL_SOURCE}/include/uapi" "-I${KERNEL_SOURCE}/arch//include/uapi" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o" "${KERNEL_SOURCE}/arch/x86/tools/relocs_64.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/tools/relocs_64.c" "${KERNEL_SOURCE}/arch/x86/tools/relocs.h" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${KERNEL_SOURCE}/arch/x86/tools/relocs.c" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/tools/relocs_64.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_64.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I${KERNEL_SOURCE}/include/uapi" "-I${KERNEL_SOURCE}/arch//include/uapi" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o" "${KERNEL_SOURCE}/arch/x86/tools/relocs_common.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/tools/relocs_common.c" "${KERNEL_SOURCE}/arch/x86/tools/relocs.h" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/tools/relocs_common.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/relocs_common.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/vdso2c"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/vdso2c.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/vdso2c" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I${KERNEL_SOURCE}/include/uapi" "-I${KERNEL_SOURCE}/arch//include/uapi" "-I" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools" "-o" "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/vdso2c" "${KERNEL_SOURCE}/arch/x86/tools/vdso2c.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/arch/x86/tools/vdso2c.c" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${KERNEL_SOURCE}/include/uapi/linux/elf.h" "${KERNEL_SOURCE}/tools/include/linux/types.h" "${KERNEL_SOURCE}/include/uapi/linux/elf-em.h" "${KERNEL_SOURCE}/tools/include/linux/kernel.h" "${KERNEL_SOURCE}/tools/include/linux/build_bug.h" "${KERNEL_SOURCE}/tools/include/linux/compiler.h" "${KERNEL_SOURCE}/tools/include/linux/compiler_types.h" "${KERNEL_SOURCE}/tools/include/linux/compiler-context-analysis.h" "${KERNEL_SOURCE}/tools/include/linux/compiler-gcc.h" "${KERNEL_SOURCE}/tools/include/linux/math.h" "${KERNEL_SOURCE}/tools/include/linux/panic.h" "${KERNEL_SOURCE}/tools/include/linux/container_of.h" "${KERNEL_SOURCE}/arch/x86/tools/vdso2c.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 arch/x86/tools/vdso2c"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/arch/x86/tools/vdso2c.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/certs/extract-cert"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/certs/extract-cert.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/certs/extract-cert" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/scripts" "-I" "${CMAKE_CURRENT_BINARY_DIR}/certs" "-o" "${CMAKE_CURRENT_BINARY_DIR}/certs/extract-cert" "${KERNEL_SOURCE}/certs/extract-cert.c" "-lcrypto"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/certs/extract-cert.c" "${KERNEL_SOURCE}/scripts/ssl-common.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 certs/extract-cert"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/certs/extract-cert.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o" "${KERNEL_SOURCE}/scripts/elf-parse.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/elf-parse.c" "${KERNEL_SOURCE}/scripts/elf-parse.h" "${KERNEL_SOURCE}/tools/include/tools/be_byteshift.h" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 scripts/elf-parse.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/kallsyms"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/scripts/kallsyms.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/scripts/kallsyms" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/kallsyms" "${KERNEL_SOURCE}/scripts/kallsyms.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/kallsyms.c" "${KERNEL_SOURCE}/scripts/include/xalloc.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 scripts/kallsyms"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/scripts/kallsyms.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/mk_elfconfig"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/mk_elfconfig.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/mk_elfconfig" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/mk_elfconfig" "${KERNEL_SOURCE}/scripts/mod/mk_elfconfig.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/mod/mk_elfconfig.c" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 scripts/mod/mk_elfconfig"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/scripts/mod/mk_elfconfig.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/sign-file"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sign-file.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sign-file" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include/uapi/" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sign-file" "${KERNEL_SOURCE}/scripts/sign-file.c" "-lcrypto"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/sign-file.c" "${KERNEL_SOURCE}/scripts/ssl-common.h" "${KERNEL_SOURCE}/tools/include/uapi/linux/module_signature.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 scripts/sign-file"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/scripts/sign-file.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o" "-lpthread"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/elf-parse.o"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-LINK scripts/sorttable"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I${KERNEL_SOURCE}/tools/include" "-I${KERNEL_SOURCE}/tools/arch/x86/include" "-DUNWINDER_ORC_ENABLED" "-DMCOUNT_SORT_ENABLED" "-I" "${CMAKE_CURRENT_BINARY_DIR}/scripts" "-c" "-o" "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o" "${KERNEL_SOURCE}/scripts/sorttable.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/scripts/sorttable.c" "${KERNEL_SOURCE}/scripts/elf-parse.h" "${KERNEL_SOURCE}/tools/include/tools/be_byteshift.h" "${KERNEL_SOURCE}/tools/include/tools/le_byteshift.h" "${KERNEL_SOURCE}/tools/arch/x86/include/asm/orc_types.h" "${KERNEL_SOURCE}/tools/include/linux/types.h" "${KERNEL_SOURCE}/tools/include/linux/compiler.h" "${KERNEL_SOURCE}/tools/include/linux/compiler_types.h" "${KERNEL_SOURCE}/tools/include/linux/compiler-context-analysis.h" "${KERNEL_SOURCE}/tools/include/linux/compiler-gcc.h" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 scripts/sorttable.o"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/scripts/sorttable.o.d"
    VERBATIM)

add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/usr/gen_init_cpio"
    COMMAND "${KERNEL_CC}" "-B${KERNEL_CC_PREFIX}/" "-B${KERNEL_RUNTIME_PREFIX}/" "-MD" "-MF" "${CMAKE_CURRENT_BINARY_DIR}/usr/gen_init_cpio.d" "-MT" "${CMAKE_CURRENT_BINARY_DIR}/usr/gen_init_cpio" "-Wall" "-Wmissing-prototypes" "-Wstrict-prototypes" "-O2" "-fomit-frame-pointer" "-std=c23" "-D_DEFAULT_SOURCE" "-I" "${KERNEL_SOURCE}/scripts/include" "-I" "${CMAKE_CURRENT_BINARY_DIR}/usr" "-o" "${CMAKE_CURRENT_BINARY_DIR}/usr/gen_init_cpio" "${KERNEL_SOURCE}/usr/gen_init_cpio.c"
    DEPENDS "${KERNEL_CC}" "${KERNEL_CC_PREFIX}/cc1" "${KERNEL_CC_PREFIX}/as" "${KERNEL_HOST_PRODUCER_BIN}/as" "${KERNEL_HOST_PRODUCER_BIN}/ld" "${KERNEL_SOURCE}/usr/gen_init_cpio.c" "${CMAKE_CURRENT_BINARY_DIR}/include/generated/autoconf.h"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "I10 HOST-C23 usr/gen_init_cpio"
    DEPFILE "${CMAKE_CURRENT_BINARY_DIR}/usr/gen_init_cpio.d"
    VERBATIM)

set(nocturne_bootstrap_executables
    arch/x86/boot/compressed/mkpiggy
    arch/x86/tools/relocs
    arch/x86/tools/vdso2c
    certs/extract-cert
    scripts/kallsyms
    scripts/mod/mk_elfconfig
    scripts/sign-file
    scripts/sorttable
    usr/gen_init_cpio
)
set(nocturne_bootstrap_objects
    arch/x86/tools/relocs_32.o
    arch/x86/tools/relocs_64.o
    arch/x86/tools/relocs_common.o
    scripts/elf-parse.o
    scripts/sorttable.o
)
set(nocturne_bootstrap_outputs ${nocturne_bootstrap_headers} ${nocturne_bootstrap_executables} ${nocturne_bootstrap_objects})
list(TRANSFORM nocturne_bootstrap_outputs PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
add_custom_target(kernel_bootstrap_inputs DEPENDS ${nocturne_bootstrap_outputs})
foreach(kind IN ITEMS headers executables objects)
    list(SORT nocturne_bootstrap_${kind})
    string(REPLACE ";" "\n" contents "${nocturne_bootstrap_${kind}}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nocturne-bootstrap-${kind}.txt" CONTENT "${contents}\n")
endforeach()
