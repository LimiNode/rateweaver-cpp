cmake_minimum_required(VERSION 3.21)
project(rateweaver VERSION 0.2.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# An embedded build must not acquire tests, examples or provider dependencies.
set(RATEWEAVER_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(RATEWEAVER_IS_TOP_LEVEL ON)
endif()
option(RATEWEAVER_BUILD_TESTS "Build deterministic offline tests" ${RATEWEAVER_IS_TOP_LEVEL})
option(RATEWEAVER_BUILD_EXAMPLES "Build examples for enabled components" OFF)
option(RATEWEAVER_BUILD_PROVIDERS "Enable JSON rate providers" OFF)
option(RATEWEAVER_ENABLE_ECB "Enable the optional ECB XML provider" OFF)
option(RATEWEAVER_ENABLE_KURLYK "Enable native asynchronous kurlyk refresh" OFF)
option(RATEWEAVER_BUILD_LIVE_SMOKE "Build and register opt-in live HTTPS provider smoke" OFF)
set(RATEWEAVER_LIVE_CA_FILE "" CACHE FILEPATH "Optional CA bundle for the opt-in HTTPS smoke")
option(RATEWEAVER_INSTALL "Generate install rules and CMake package" ON)
if(RATEWEAVER_IS_TOP_LEVEL)
    set(dependency_mode_default BUNDLED)
else()
    set(dependency_mode_default EXISTING)
endif()
set(RATEWEAVER_DEPENDENCY_MODE "${dependency_mode_default}" CACHE STRING "BUNDLED or EXISTING dependency resolution")
set_property(CACHE RATEWEAVER_DEPENDENCY_MODE PROPERTY STRINGS BUNDLED EXISTING)
set(RATEWEAVER_CURL_MODE AUTO CACHE STRING "AUTO, SYSTEM, PREBUILT or SOURCE libcurl resolution")
set_property(CACHE RATEWEAVER_CURL_MODE PROPERTY STRINGS AUTO SYSTEM PREBUILT SOURCE)
if(RATEWEAVER_CURL_MODE STREQUAL "BUNDLED")
    message(DEPRECATION "RATEWEAVER_CURL_MODE=BUNDLED is deprecated; use SOURCE")
    set(RATEWEAVER_CURL_MODE SOURCE CACHE STRING "AUTO, SYSTEM, PREBUILT or SOURCE libcurl resolution" FORCE)
    # CMP0126 preserves a caller's normal variable when the cache is updated.
    set(RATEWEAVER_CURL_MODE SOURCE)
endif()
if(NOT RATEWEAVER_DEPENDENCY_MODE MATCHES "^(BUNDLED|EXISTING)$" OR
   NOT RATEWEAVER_CURL_MODE MATCHES "^(AUTO|SYSTEM|PREBUILT|SOURCE)$")
    message(FATAL_ERROR "Invalid RateWeaver dependency mode")
endif()
include(cmake/rateweaverDependencies.cmake)
include(cmake/rateweaverRuntime.cmake)

find_package(Threads REQUIRED)
rateweaver_resolve_time_shield()
add_library(rateweaver INTERFACE)
add_library(rateweaver::rateweaver ALIAS rateweaver)
target_compile_features(rateweaver INTERFACE cxx_std_17)
target_include_directories(rateweaver INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(rateweaver INTERFACE Threads::Threads time_shield::time_shield)

if(RATEWEAVER_BUILD_PROVIDERS)
    rateweaver_resolve_json()
    add_library(rateweaver_providers INTERFACE)
    add_library(rateweaver::providers ALIAS rateweaver_providers)
    set_target_properties(rateweaver_providers PROPERTIES EXPORT_NAME providers)
    target_link_libraries(rateweaver_providers INTERFACE
        rateweaver::rateweaver nlohmann_json::nlohmann_json)
endif()

if(RATEWEAVER_ENABLE_ECB)
    rateweaver_resolve_pugixml()
    add_library(rateweaver_ecb INTERFACE)
    add_library(rateweaver::ecb ALIAS rateweaver_ecb)
    set_target_properties(rateweaver_ecb PROPERTIES EXPORT_NAME ecb)
    target_link_libraries(rateweaver_ecb INTERFACE rateweaver::rateweaver pugixml::pugixml)
endif()

if(RATEWEAVER_ENABLE_KURLYK)
    include(cmake/rateweaverKurlykDependency.cmake)
    rateweaver_resolve_kurlyk(TRUE "${RATEWEAVER_DEPENDENCY_MODE}")
    add_library(rateweaver_kurlyk INTERFACE)
    add_library(rateweaver::kurlyk ALIAS rateweaver_kurlyk)
    set_target_properties(rateweaver_kurlyk PROPERTIES EXPORT_NAME kurlyk)
    # In a shared prefix the selected client must precede the common include root.
    target_link_libraries(rateweaver_kurlyk INTERFACE
        rateweaver_deps::kurlyk rateweaver::rateweaver)

    add_library(rateweaver_service INTERFACE)
    add_library(rateweaver::service ALIAS rateweaver_service)
    set_target_properties(rateweaver_service PROPERTIES EXPORT_NAME service)
    target_link_libraries(rateweaver_service INTERFACE rateweaver::kurlyk)
endif()

if(RATEWEAVER_INSTALL)
    set(RATEWEAVER_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/rateweaver")
    install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" COMPONENT RateWeaver)
    install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/rateweaver" COMPONENT RateWeaver)
    install(TARGETS rateweaver EXPORT rateweaverTargets COMPONENT RateWeaver)
    install(EXPORT rateweaverTargets NAMESPACE rateweaver::
        DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
    if(RATEWEAVER_BUILD_PROVIDERS)
        install(TARGETS rateweaver_providers EXPORT rateweaverProviderTargets COMPONENT RateWeaver)
        install(EXPORT rateweaverProviderTargets NAMESPACE rateweaver::
            DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
    endif()
    if(RATEWEAVER_ENABLE_ECB)
        install(TARGETS rateweaver_ecb EXPORT rateweaverEcbTargets COMPONENT RateWeaver)
        install(EXPORT rateweaverEcbTargets NAMESPACE rateweaver::
            DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
    endif()
    if(RATEWEAVER_ENABLE_KURLYK)
        install(TARGETS rateweaver_kurlyk EXPORT rateweaverKurlykTargets COMPONENT RateWeaver)
        install(EXPORT rateweaverKurlykTargets NAMESPACE rateweaver::
            DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
        install(FILES cmake/rateweaverKurlykDependency.cmake
            DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
        install(TARGETS rateweaver_service EXPORT rateweaverServiceTargets COMPONENT RateWeaver)
        install(EXPORT rateweaverServiceTargets NAMESPACE rateweaver::
            DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
    endif()
    configure_package_config_file(cmake/rateweaverConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/rateweaverConfig.cmake"
        INSTALL_DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}")
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/rateweaverConfigVersion.cmake"
        VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion ARCH_INDEPENDENT)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/rateweaverConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/rateweaverConfigVersion.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/rateweaverRuntime.cmake"
        DESTINATION "${RATEWEAVER_CMAKE_INSTALL_DIR}" COMPONENT RateWeaver)
endif()
if(RATEWEAVER_BUILD_LIVE_SMOKE)
    if(NOT RATEWEAVER_ENABLE_KURLYK OR NOT RATEWEAVER_BUILD_PROVIDERS OR NOT RATEWEAVER_ENABLE_ECB)
        message(FATAL_ERROR "Live smoke requires RATEWEAVER_ENABLE_KURLYK, RATEWEAVER_BUILD_PROVIDERS and RATEWEAVER_ENABLE_ECB")
    endif()
    add_executable(rateweaver_live_providers examples/live_providers.cpp)
    target_link_libraries(rateweaver_live_providers PRIVATE
        rateweaver::kurlyk rateweaver::providers rateweaver::ecb)
    target_compile_definitions(rateweaver_live_providers PRIVATE KURLYK_AUTO_INIT=0)
    enable_testing()
    add_test(NAME rateweaver_live_providers COMMAND rateweaver_live_providers "${RATEWEAVER_LIVE_CA_FILE}")
    set_tests_properties(rateweaver_live_providers PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 LABELS live)
endif()

if(RATEWEAVER_BUILD_EXAMPLES)
    add_executable(rateweaver_convert examples/convert.cpp)
    target_link_libraries(rateweaver_convert PRIVATE rateweaver::rateweaver)
    if(RATEWEAVER_ENABLE_KURLYK AND RATEWEAVER_BUILD_PROVIDERS)
        add_executable(rateweaver_provider_refresh examples/provider_refresh.cpp)
        target_link_libraries(rateweaver_provider_refresh PRIVATE rateweaver::kurlyk rateweaver::providers)
        foreach(mode manual background)
            add_executable(rateweaver_service_${mode} examples/rate_service_${mode}.cpp)
            target_link_libraries(rateweaver_service_${mode} PRIVATE rateweaver::service rateweaver::providers)
            target_compile_definitions(rateweaver_service_${mode} PRIVATE KURLYK_AUTO_INIT=0)
        endforeach()
    endif()
endif()
if(RATEWEAVER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(RATEWEAVER_IS_TOP_LEVEL AND RATEWEAVER_ENABLE_KURLYK)
    foreach(executable rateweaver_live_providers rateweaver_provider_refresh
            rateweaver_service_manual rateweaver_service_background)
        if(TARGET ${executable})
            rateweaver_copy_runtime_dlls(${executable})
        endif()
    endforeach()
endif()
