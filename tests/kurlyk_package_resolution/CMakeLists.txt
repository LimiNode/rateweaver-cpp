cmake_minimum_required(VERSION 3.21)
project(rateweaver_kurlyk_package_policy LANGUAGES NONE)

include(CMakePackageConfigHelpers)
include("${RATEWEAVER_SOURCE_DIR}/cmake/rateweaverKurlykDependency.cmake")

# Keep the fixture independent of any installed packages on the build machine.
set(CMAKE_FIND_ROOT_PATH "${CMAKE_CURRENT_BINARY_DIR}/packages")
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
foreach(package RateWeaverKurlykHttp kurlyk)
    set(${package}_DIR "${CMAKE_FIND_ROOT_PATH}/${package}")
    file(MAKE_DIRECTORY "${${package}_DIR}")
    write_basic_package_version_file("${${package}_DIR}/${package}ConfigVersion.cmake"
        VERSION 1.1.1 COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)
    file(WRITE "${${package}_DIR}/${package}Config.cmake"
        "message(FATAL_ERROR \"The resolver accepted ${package} 1.1.1\")\n")
endforeach()

rateweaver_resolve_kurlyk(FALSE EXISTING)
if(TARGET rateweaver_deps::kurlyk)
    message(FATAL_ERROR "An old package satisfied the optional Kurlyk dependency")
endif()

# A stale HTTP-only package must not mask a compatible full client.
write_basic_package_version_file("${kurlyk_DIR}/kurlykConfigVersion.cmake"
    VERSION 1.2.0 COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)
file(WRITE "${kurlyk_DIR}/kurlykConfig.cmake"
    "add_library(kurlyk::kurlyk INTERFACE IMPORTED)\n")
rateweaver_resolve_kurlyk(TRUE EXISTING)
get_target_property(selected rateweaver_deps::kurlyk INTERFACE_LINK_LIBRARIES)
if(NOT selected STREQUAL "kurlyk::kurlyk")
    message(FATAL_ERROR "The resolver did not select the compatible full client")
endif()
