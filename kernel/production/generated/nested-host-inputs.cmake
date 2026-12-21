# Independent hosted Objtool and resolve_btfids production.
# Reuse the identity-bound corrected I11 recipe. Only input/output bindings
# change; the existing hosted C23 compilation/link contexts remain intact.
function(nocturne_nested_host_production)
    foreach(binding IN ITEMS KERNEL_HOST_INCLUDE KERNEL_HOST_LIBELF
                             KERNEL_HOST_LIBXXHASH KERNEL_HOST_LIBOPCODES KERNEL_HOST_LIBZ)
        if(NOT DEFINED ${binding} OR NOT IS_ABSOLUTE "${${binding}}" OR
           NOT EXISTS "${${binding}}" OR NOT "${${binding}}" MATCHES "^/[A-Za-z0-9._+/-]+$")
            message(FATAL_ERROR "Missing explicit nested hosted input: ${binding}")
        endif()
    endforeach()
    if(NOT IS_DIRECTORY "${KERNEL_HOST_INCLUDE}")
        message(FATAL_ERROR "Expected declared host header directory")
    endif()
    foreach(library IN ITEMS KERNEL_HOST_LIBELF KERNEL_HOST_LIBXXHASH KERNEL_HOST_LIBOPCODES KERNEL_HOST_LIBZ)
        if(IS_DIRECTORY "${${library}}")
            message(FATAL_ERROR "Expected declared host library file: ${library}")
        endif()
    endforeach()
    # The five installed libbpf public headers are unchanged shipped sources.
    # Both the installed-header edges and their consuming C23 edges are in
    # the same Ninja graph. No prior libbpf installation is consumed.
    set(bpf_headers btf.h libbpf.h libbpf_common.h libbpf_legacy.h libbpf_version.h)
    set(bpf_include "${CMAKE_CURRENT_BINARY_DIR}/tools/bpf/resolve_btfids/libbpf/include/bpf")
    file(MAKE_DIRECTORY "${bpf_include}")
    foreach(header IN LISTS bpf_headers)
        set(input "${KERNEL_SOURCE}/tools/lib/bpf/${header}")
        set(output "${bpf_include}/${header}")
        add_custom_command(OUTPUT "${output}"
            COMMAND "${CMAKE_COMMAND}" -E copy "${input}" "${output}"
            DEPENDS "${input}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            COMMENT "INSTALL libbpf source header ${header}" VERBATIM)
    endforeach()
    # Do not maintain a second copy of 76 retained compilation/link rules.
    # Materialize their exact, reviewed location substitutions in private
    # build metadata. All source and tool inputs remain explicit bindings.
    set(template "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../direct/templates/nested-hosts-i11.cmake.in")
    file(SHA256 "${template}" digest)
    if(NOT digest STREQUAL "2e6c4e5b4e97f508b4d5616c554a6f7e8eaa22acf4a5134f181aa49bc34886a4")
        message(FATAL_ERROR "Corrected I11 hosted rule identity changed")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${template}")
    file(READ "${template}" rules)
    string(REPLACE [=[${CMAKE_CURRENT_SOURCE_DIR}/host-source-c23]=] [=[${KERNEL_HOST_OVERLAY}]=] rules "${rules}")
    string(REPLACE [=[${CMAKE_CURRENT_BINARY_DIR}/host-tools-i11]=] [=[${CMAKE_CURRENT_BINARY_DIR}]=] rules "${rules}")
    string(REPLACE [=[${KERNEL_GENERATED_ROOT}]=] [=[${CMAKE_CURRENT_BINARY_DIR}]=] rules "${rules}")
    set(N_HOST_INCLUDE "${KERNEL_HOST_INCLUDE}")
    set(N_HOST_BIN "${KERNEL_HOST_PRODUCER_BIN}")
    set(N_GCC_RUNTIME "${KERNEL_RUNTIME_PREFIX}")
    set(KERNEL_FRONTEND "${KERNEL_CC_PREFIX}/cc1")
    set(KERNEL_ASSEMBLER "${KERNEL_CC_PREFIX}/as")
    set(KERNEL_SYSTEM_AS "${KERNEL_HOST_PRODUCER_BIN}/as")
    string(CONFIGURE "${rules}" rules @ONLY)
    if(rules MATCHES "@N_[A-Z_]+@" OR rules MATCHES "host-source-c23|host-tools-i11|KERNEL_GENERATED_ROOT")
        message(FATAL_ERROR "Incomplete nested hosted rule binding")
    endif()
    set(materialized "${CMAKE_CURRENT_BINARY_DIR}/nocturne-nested-host-rules.cmake")
    file(CONFIGURE OUTPUT "${materialized}" CONTENT "${rules}" @ONLY NEWLINE_STYLE UNIX)
    include("${materialized}")
    # Preserve the established linker argument order. Also give Ninja explicit
    # dependencies on the declared libraries selected by the native driver.
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tools/objtool/objtool"
        APPEND DEPENDS "${KERNEL_HOST_LIBELF}" "${KERNEL_HOST_LIBXXHASH}" "${KERNEL_HOST_LIBOPCODES}")
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tools/bpf/resolve_btfids/resolve_btfids"
        APPEND DEPENDS "${KERNEL_HOST_LIBELF}" "${KERNEL_HOST_LIBZ}")
    set(outputs)
    foreach(header IN LISTS bpf_headers)
        list(APPEND outputs "${bpf_include}/${header}")
    endforeach()
    add_custom_target(kernel_nested_host_inputs DEPENDS ${outputs})
    add_dependencies(kernel_nested_host_inputs kernel_i11_nested_hosts)
endfunction()
nocturne_nested_host_production()
