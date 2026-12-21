# Integrate the maintained Linux 7.3.9 source-data producers directly in Ninja.
# The shipped Unicode data is part of the verified upstream source release.
# Existing upstream Perl, bc and shell transformations retain their semantics;
# CMake only binds their inputs, tools, output locations and dependency edges.
# No reference output or historical command record is a production input.
foreach(tool IN ITEMS env bash sed tr perl bc)
    if(NOT IS_ABSOLUTE "${KERNEL_HOST_PRODUCER_BIN}" OR
       NOT EXISTS "${KERNEL_HOST_PRODUCER_BIN}/${tool}" OR
       IS_DIRECTORY "${KERNEL_HOST_PRODUCER_BIN}/${tool}")
        message(FATAL_ERROR "Missing declared data producer utility: ${tool}")
    endif()
endforeach()
# Derive the version header from the verified maintained Makefile, never the
# executing host. Derive HZ from the exact tracked configuration input.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${KERNEL_SOURCE}/Makefile" "${config_input}")
foreach(field IN ITEMS VERSION PATCHLEVEL SUBLEVEL)
    file(STRINGS "${KERNEL_SOURCE}/Makefile" value REGEX "^${field} = [0-9]+$")
    list(LENGTH value count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Ambiguous upstream version field: ${field}")
    endif()
    string(REGEX REPLACE "^${field} = " "" "nocturne_data_${field}" "${value}")
endforeach()
if(NOT "${nocturne_data_VERSION}.${nocturne_data_PATCHLEVEL}.${nocturne_data_SUBLEVEL}" STREQUAL "7.3.9")
    message(FATAL_ERROR "Unsupported maintained-source identity")
endif()
math(EXPR nocturne_data_version_code "${nocturne_data_VERSION} * 65536 + ${nocturne_data_PATCHLEVEL} * 256 + ${nocturne_data_SUBLEVEL}")
file(STRINGS "${config_input}" hz_line REGEX "^CONFIG_HZ=[0-9]+$")
list(LENGTH hz_line hz_count)
if(NOT hz_count EQUAL 1 OR NOT hz_line STREQUAL "CONFIG_HZ=1000")
    message(FATAL_ERROR "Unexpected selected CONFIG_HZ")
endif()
string(REGEX REPLACE "^CONFIG_HZ=" "" nocturne_data_hz "${hz_line}")

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/scsi")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/scsi/scsi_devinfo_tbl.c"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "${KERNEL_HOST_PRODUCER_BIN}/sed" "-n" "s/.*define *BLIST_\\([A-Z0-9_]*\\) *.*/BLIST_FLAG_NAME(\\1),/p" "${KERNEL_SOURCE}/include/scsi/scsi_devinfo.h" > "drivers/scsi/scsi_devinfo_tbl.c"
    DEPENDS "${KERNEL_SOURCE}/include/scsi/scsi_devinfo.h" "${KERNEL_SOURCE}/drivers/scsi/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/sed"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE drivers/scsi/scsi_devinfo_tbl.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_fallback_table.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "copy" "${KERNEL_SOURCE}/drivers/tty/vt/ucs_fallback_table.h_shipped" "drivers/tty/vt/ucs_fallback_table.h"
    DEPENDS "${KERNEL_SOURCE}/drivers/tty/vt/ucs_fallback_table.h_shipped" "${KERNEL_SOURCE}/drivers/tty/vt/Makefile" "${KERNEL_SOURCE}/scripts/Makefile.lib"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE drivers/tty/vt/ucs_fallback_table.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_recompose_table.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "copy" "${KERNEL_SOURCE}/drivers/tty/vt/ucs_recompose_table.h_shipped" "drivers/tty/vt/ucs_recompose_table.h"
    DEPENDS "${KERNEL_SOURCE}/drivers/tty/vt/ucs_recompose_table.h_shipped" "${KERNEL_SOURCE}/drivers/tty/vt/Makefile" "${KERNEL_SOURCE}/scripts/Makefile.lib"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE drivers/tty/vt/ucs_recompose_table.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/drivers/tty/vt/ucs_width_table.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "copy" "${KERNEL_SOURCE}/drivers/tty/vt/ucs_width_table.h_shipped" "drivers/tty/vt/ucs_width_table.h"
    DEPENDS "${KERNEL_SOURCE}/drivers/tty/vt/ucs_width_table.h_shipped" "${KERNEL_SOURCE}/drivers/tty/vt/Makefile" "${KERNEL_SOURCE}/scripts/Makefile.lib"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE drivers/tty/vt/ucs_width_table.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fs/smb/client")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fs/smb/client/smb2_mapping_table.c"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "srctree=${KERNEL_SOURCE}" "${KERNEL_HOST_PRODUCER_BIN}/perl" "${KERNEL_SOURCE}/fs/smb/client/gen_smb2_mapping" "${KERNEL_SOURCE}/fs/smb/common/smb2status.h" "fs/smb/client/smb2_mapping_table.c"
    DEPENDS "${KERNEL_SOURCE}/fs/smb/client/gen_smb2_mapping" "${KERNEL_SOURCE}/fs/smb/common/smb2status.h" "${KERNEL_SOURCE}/fs/smb/client/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/perl"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE fs/smb/client/smb2_mapping_table.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lib")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lib/oid_registry_data.c"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "srctree=${KERNEL_SOURCE}" "${KERNEL_HOST_PRODUCER_BIN}/perl" "${KERNEL_SOURCE}/lib/build_OID_registry" "${KERNEL_SOURCE}/include/linux/oid_registry.h" "lib/oid_registry_data.c"
    DEPENDS "${KERNEL_SOURCE}/lib/build_OID_registry" "${KERNEL_SOURCE}/include/linux/oid_registry.h" "${KERNEL_SOURCE}/lib/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/perl"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE lib/oid_registry_data.c" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/capability_names.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "${KERNEL_HOST_PRODUCER_BIN}/bash" "-e" "-o" "pipefail" "-c" [=[printf '%s\n' 'static const char *const capability_names[] = {' > "$2"; "$3" -r -n -e '/CAP_FS_MASK/d' -e 's/^#define[ \t]+CAP_([A-Z0-9_]+)[ \t]+([0-9]+)/[\2] = "\L\1",/p' "$1" >> "$2"; printf '%s\n' '};' >> "$2"; printf '%s' '#define AA_SFS_CAPS_MASK "' >> "$2"; "$3" -r -n -e '/CAP_FS_MASK/d' -e 's/^#define[ \t]+CAP_([A-Z0-9_]+)[ \t]+([0-9]+)/\L\1/p' "$1" | "$4" '\n' ' ' | "$3" -e 's/ $/"\n/' >> "$2"]=] "nocturne-source-data" "${KERNEL_SOURCE}/include/uapi/linux/capability.h" "security/apparmor/capability_names.h" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    DEPENDS "${KERNEL_SOURCE}/include/uapi/linux/capability.h" "${KERNEL_SOURCE}/security/apparmor/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE security/apparmor/capability_names.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/rlim_names.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "${KERNEL_HOST_PRODUCER_BIN}/bash" "-e" "-o" "pipefail" "-c" [=[printf '%s\n' 'static const char *const rlim_names[RLIM_NLIMITS] = {' > "$2"; "$3" -r -n -e 's/^# ?define[ \t]+(RLIMIT_([A-Z0-9_]+)).*/[\1] = "\L\2",/p' "$1" >> "$2"; printf '%s\n' '};' 'static const int rlim_map[RLIM_NLIMITS] = {' >> "$2"; "$3" -r -n 's/^# ?define[ \t]+(RLIMIT_[A-Z0-9_]+).*/\1,/p' "$1" >> "$2"; printf '%s\n' '};' >> "$2"; printf '%s' '#define AA_SFS_RLIMIT_MASK "' >> "$2"; "$3" -r -n 's/^# ?define[ \t]+RLIMIT_([A-Z0-9_]+).*/\L\1/p' "$1" | "$4" '\n' ' ' | "$3" -e 's/ $/"\n/' >> "$2"]=] "nocturne-source-data" "${KERNEL_SOURCE}/include/uapi/asm-generic/resource.h" "security/apparmor/rlim_names.h" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    DEPENDS "${KERNEL_SOURCE}/include/uapi/asm-generic/resource.h" "${KERNEL_SOURCE}/security/apparmor/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE security/apparmor/rlim_names.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/security/apparmor/net_names.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "${KERNEL_HOST_PRODUCER_BIN}/bash" "-e" "-o" "pipefail" "-c" [=[printf '%s\n' 'static const char *const address_family_names[] = {' > "$3"; "$4" -r -n -e '/AF_MAX/d' -e '/AF_LOCAL/d' -e '/AF_ROUTE/d' -e 's/^#define[ \t]+AF_([A-Z0-9_]+)[ \t]+([0-9]+)(.*)/[\2] = "\L\1",/p' "$1" >> "$3"; printf '%s\n' '};' >> "$3"; printf '%s' '#define AA_SFS_AF_MASK "' >> "$3"; "$4" -r -n -e '/AF_MAX/d' -e '/AF_LOCAL/d' -e '/AF_ROUTE/d' -e 's/^#define[ \t]+AF_([A-Z0-9_]+)[ \t]+([0-9]+)(.*)/\L\1/p' "$1" | "$5" '\n' ' ' | "$4" -e 's/ $/"\n/' >> "$3"; printf '%s\n' 'static const char *const sock_type_names[] = {' >> "$3"; "$4" -r -n -e 's/^\tSOCK_([A-Z0-9_]+)[\t]+=[ \t]+([0-9]+)(.*)/[\2] = "\L\1",/p' "$1" "$2" >> "$3"; printf '%s\n' '};' >> "$3"]=] "nocturne-source-data" "${KERNEL_SOURCE}/include/linux/socket.h" "${KERNEL_SOURCE}/include/linux/net.h" "security/apparmor/net_names.h" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    DEPENDS "${KERNEL_SOURCE}/include/linux/socket.h" "${KERNEL_SOURCE}/include/linux/net.h" "${KERNEL_SOURCE}/security/apparmor/Makefile" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/sed" "${KERNEL_HOST_PRODUCER_BIN}/tr"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE security/apparmor/net_names.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/generated")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/include/generated/timeconst.h"
    COMMAND "${KERNEL_HOST_PRODUCER_BIN}/env" "-i" "PATH=${KERNEL_TOOL_PATH}" "LC_ALL=C" "HOME=${CMAKE_CURRENT_BINARY_DIR}" "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}" "${KERNEL_HOST_PRODUCER_BIN}/bash" "-e" "-o" "pipefail" "-c" [=[printf '%s\n' "$1" | "$2" -q "$3" > "$4"]=] "nocturne-source-data" "${nocturne_data_hz}" "${KERNEL_HOST_PRODUCER_BIN}/bc" "${KERNEL_SOURCE}/kernel/time/timeconst.bc" "include/generated/timeconst.h"
    DEPENDS "${KERNEL_SOURCE}/kernel/time/timeconst.bc" "${KERNEL_SOURCE}/Kbuild" "${CMAKE_CURRENT_BINARY_DIR}/.config" "${config_input}" "${KERNEL_HOST_PRODUCER_BIN}/env" "${KERNEL_HOST_PRODUCER_BIN}/bash" "${KERNEL_HOST_PRODUCER_BIN}/bc"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE include/generated/timeconst.h" VERBATIM)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/generated/uapi/linux")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/include/generated/uapi/linux/version.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "echo" "#define LINUX_VERSION_CODE ${nocturne_data_version_code}" > "include/generated/uapi/linux/version.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "echo" "#define KERNEL_VERSION(a,b,c) (((a) << 16) + ((b) << 8) + ((c) > 255 ? 255 : (c)))" >> "include/generated/uapi/linux/version.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "echo" "#define LINUX_VERSION_MAJOR ${nocturne_data_VERSION}" >> "include/generated/uapi/linux/version.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "echo" "#define LINUX_VERSION_PATCHLEVEL ${nocturne_data_PATCHLEVEL}" >> "include/generated/uapi/linux/version.h"
    COMMAND "${CMAKE_COMMAND}" "-E" "echo" "#define LINUX_VERSION_SUBLEVEL ${nocturne_data_SUBLEVEL}" >> "include/generated/uapi/linux/version.h"
    DEPENDS "${KERNEL_SOURCE}/Makefile"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "GENERATE include/generated/uapi/linux/version.h" VERBATIM)

set(nocturne_data_paths
    drivers/scsi/scsi_devinfo_tbl.c
    drivers/tty/vt/ucs_fallback_table.h
    drivers/tty/vt/ucs_recompose_table.h
    drivers/tty/vt/ucs_width_table.h
    fs/smb/client/smb2_mapping_table.c
    include/generated/timeconst.h
    include/generated/uapi/linux/version.h
    lib/oid_registry_data.c
    security/apparmor/capability_names.h
    security/apparmor/net_names.h
    security/apparmor/rlim_names.h
)
set(nocturne_data_outputs ${nocturne_data_paths})
list(TRANSFORM nocturne_data_outputs PREPEND "${CMAKE_CURRENT_BINARY_DIR}/")
add_custom_target(kernel_data_inputs DEPENDS ${nocturne_data_outputs})
string(REPLACE ";" "\n" nocturne_data_inventory "${nocturne_data_paths}")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nocturne-data-generated.txt" CONTENT "${nocturne_data_inventory}\n")
