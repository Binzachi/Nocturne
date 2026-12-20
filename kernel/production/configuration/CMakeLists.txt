# Fixed, owner-selected Linux 7.3.9 production configuration.
# This input producer contains no dependency on a historical kernel build.
cmake_minimum_required(VERSION 3.29)
project(NocturneKernelProductionInputs LANGUAGES NONE)
if(NOT CMAKE_GENERATOR STREQUAL "Ninja" OR
   CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_CURRENT_BINARY_DIR)
    message(FATAL_ERROR "Out-of-source Ninja production required")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/configuration.cmake")
