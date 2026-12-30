function(rateweaver_test target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE rateweaver::rateweaver)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES TIMEOUT 30)
endfunction()

# Preserve the selected multi-config build. An unnamed single-config build
# still needs a nonempty --config argument in the independent consumer scripts.
set(rateweaver_test_config "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>")

rateweaver_test(rateweaver_core_tests core_tests.cpp)
rateweaver_test(rateweaver_odr_test "odr_main.cpp;odr_peer.cpp")

add_test(NAME rateweaver_curl_resolution
    COMMAND ${CMAKE_COMMAND} "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBUILD_DIR=${PROJECT_BINARY_DIR}" "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" -P "${CMAKE_CURRENT_SOURCE_DIR}/curl_resolution.cmake")
set_tests_properties(rateweaver_curl_resolution PROPERTIES TIMEOUT 90)

if(RATEWEAVER_ENABLE_KURLYK)
    add_test(NAME rateweaver_kurlyk_package_resolution
        COMMAND "${CMAKE_COMMAND}" -G "${CMAKE_GENERATOR}"
            -S "${CMAKE_CURRENT_SOURCE_DIR}/kurlyk_package_resolution"
            -B "${CMAKE_CURRENT_BINARY_DIR}/kurlyk-package-policy"
            "-DRATEWEAVER_SOURCE_DIR=${PROJECT_SOURCE_DIR}")
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/external/kurlyk/external/asio/include/asio.hpp" OR
       NOT EXISTS "${PROJECT_SOURCE_DIR}/external/kurlyk/external/Simple-WebSocket-Server/client_ws.hpp")
        message(FATAL_ERROR "Full kurlyk consumer tests require: git -C external/kurlyk submodule update --init --depth 1 -- external/asio external/Simple-WebSocket-Server")
    endif()
    if(WIN32)
        # Provision the independent full-client test's OAuth/WebSocket TLS deps
        # during configure, so CTest itself never acquires network dependencies.
        include(FetchContent)
        cmake_policy(PUSH)
        if(POLICY CMP0168)
            cmake_policy(SET CMP0168 NEW)
        endif()
        FetchContent_Declare(rw_ssl
            GIT_REPOSITORY https://github.com/LimiNode/openssl-win64-v3.5.8.git
            GIT_TAG d7528b3ade4da0ab445c8bdb34b65907595d27f5)
        FetchContent_MakeAvailable(rw_ssl)
        cmake_policy(POP)
        set(test_openssl_root "${rw_ssl_SOURCE_DIR}")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(rateweaver_curl_runtime_tests curl_runtime_tests.cpp)
    target_link_libraries(rateweaver_curl_runtime_tests PRIVATE rateweaver::kurlyk)
    set_target_properties(rateweaver_curl_runtime_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    if(MINGW)
        # Isolate curl deployment from the compiler's own runtime DLL search.
        target_link_options(rateweaver_curl_runtime_tests PRIVATE -static)
    endif()
    if(RATEWEAVER_CURL_PROVIDER STREQUAL "PREBUILT")
        target_compile_definitions(rateweaver_curl_runtime_tests PRIVATE RATEWEAVER_TEST_PREBUILT_CURL=1)
    endif()
    add_test(NAME rateweaver_curl_runtime_tests COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/https_server.py" --exe $<TARGET_FILE:rateweaver_curl_runtime_tests>)
    set_tests_properties(rateweaver_curl_runtime_tests PROPERTIES TIMEOUT 40)
    add_executable(rateweaver_native_https_tests native_https_tests.cpp)
    target_link_libraries(rateweaver_native_https_tests PRIVATE rateweaver::kurlyk)
    set_target_properties(rateweaver_native_https_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    if(MINGW)
        target_link_options(rateweaver_native_https_tests PRIVATE -static)
    endif()
    add_test(NAME rateweaver_native_https_tests COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/https_server.py" --native
        --exe $<TARGET_FILE:rateweaver_native_https_tests>)
    set_tests_properties(rateweaver_native_https_tests PROPERTIES TIMEOUT 40)
endif()

add_test(NAME rateweaver_superproject
    COMMAND ${CMAKE_COMMAND}
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCONFIG=${rateweaver_test_config}"
        "-DDEPENDENCY_CONFIG=${PROJECT_BINARY_DIR}/dependency-test-config.cmake"
        "-DHOST_JSON=${RATEWEAVER_BUILD_PROVIDERS}" "-DHOST_ECB=${RATEWEAVER_ENABLE_ECB}"
        "-DHOST_KURLYK=${RATEWEAVER_ENABLE_KURLYK}"
        "-DTEST_OPENSSL_ROOT=${test_openssl_root}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/superproject.cmake")
# These checks install dependencies and compile independent consumers as well.
set_tests_properties(rateweaver_superproject PROPERTIES TIMEOUT 600)

rateweaver_test(rateweaver_provider_tests provider_tests.cpp)
target_compile_definitions(rateweaver_provider_tests PRIVATE
    RATEWEAVER_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
if(RATEWEAVER_BUILD_PROVIDERS)
    target_link_libraries(rateweaver_provider_tests PRIVATE rateweaver::providers)
    target_compile_definitions(rateweaver_provider_tests PRIVATE RATEWEAVER_TEST_JSON=1)
endif()
if(RATEWEAVER_ENABLE_ECB)
    target_link_libraries(rateweaver_provider_tests PRIVATE rateweaver::ecb)
    target_compile_definitions(rateweaver_provider_tests PRIVATE RATEWEAVER_TEST_ECB=1)
endif()

if(RATEWEAVER_ENABLE_KURLYK AND RATEWEAVER_ENABLE_ECB)
    add_executable(rateweaver_ecb_service_tests ecb_service_tests.cpp)
    target_link_libraries(rateweaver_ecb_service_tests PRIVATE rateweaver::service rateweaver::ecb)
    target_compile_definitions(rateweaver_ecb_service_tests PRIVATE KURLYK_AUTO_INIT=0)
    set_target_properties(rateweaver_ecb_service_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_test(NAME rateweaver_ecb_service COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py" --exe $<TARGET_FILE:rateweaver_ecb_service_tests>)
    set_tests_properties(rateweaver_ecb_service PROPERTIES TIMEOUT 100)
endif()

if(RATEWEAVER_ENABLE_KURLYK AND RATEWEAVER_BUILD_PROVIDERS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(rateweaver_service_tests service_tests.cpp)
    target_link_libraries(rateweaver_service_tests PRIVATE rateweaver::service rateweaver::providers)
    set(RATEWEAVER_TEST_PUBLICATIONS 10 CACHE STRING "Sequential updates per service mode (1..2000)")
    if(NOT RATEWEAVER_TEST_PUBLICATIONS MATCHES "^[1-9][0-9]*$" OR RATEWEAVER_TEST_PUBLICATIONS GREATER 2000)
        message(FATAL_ERROR "RATEWEAVER_TEST_PUBLICATIONS must be an integer from 1 to 2000")
    endif()
    target_compile_definitions(rateweaver_service_tests PRIVATE KURLYK_AUTO_INIT=0
        RATEWEAVER_TEST_PUBLICATIONS=${RATEWEAVER_TEST_PUBLICATIONS})
    set_target_properties(rateweaver_service_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    # Each invocation runs two series. Allow 125 ms per update plus the other fixtures.
    math(EXPR service_timeout "90 + 2 * ${RATEWEAVER_TEST_PUBLICATIONS} / 8")
    math(EXPR service_ctest_timeout "${service_timeout} + 10")
    add_test(NAME rateweaver_service_manual COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
        --exe $<TARGET_FILE:rateweaver_service_tests> --timeout ${service_timeout} --manual)
    add_test(NAME rateweaver_service_background COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
        --exe $<TARGET_FILE:rateweaver_service_tests> --timeout ${service_timeout})
    set_tests_properties(rateweaver_service_manual rateweaver_service_background
        PROPERTIES TIMEOUT ${service_ctest_timeout})
    foreach(mode manual background)
        if(TARGET rateweaver_service_${mode})
            add_test(NAME rateweaver_service_${mode}_example COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
                --exe $<TARGET_FILE:rateweaver_service_${mode}> --url-path /cdn --direct --timeout 20)
            set_tests_properties(rateweaver_service_${mode}_example PROPERTIES TIMEOUT 30)
        endif()
    endforeach()
    add_executable(rateweaver_kurlyk_http_tests kurlyk_http_tests.cpp)
    target_link_libraries(rateweaver_kurlyk_http_tests PRIVATE rateweaver::kurlyk rateweaver::providers)
    target_compile_definitions(rateweaver_kurlyk_http_tests PRIVATE KURLYK_AUTO_INIT=0)
    if(RATEWEAVER_ENABLE_ECB)
        target_link_libraries(rateweaver_kurlyk_http_tests PRIVATE rateweaver::ecb)
        target_compile_definitions(rateweaver_kurlyk_http_tests PRIVATE RATEWEAVER_TEST_ECB=1)
    endif()
    set_target_properties(rateweaver_kurlyk_http_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_test(NAME rateweaver_kurlyk_http_tests COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
        --exe $<TARGET_FILE:rateweaver_kurlyk_http_tests> --timeout 90)
    set_tests_properties(rateweaver_kurlyk_http_tests PROPERTIES TIMEOUT 100)
    add_test(NAME rateweaver_native_http_manual COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
        --exe $<TARGET_FILE:rateweaver_kurlyk_http_tests> --timeout 90 --manual)
    set_tests_properties(rateweaver_native_http_manual PROPERTIES TIMEOUT 100)
    if(TARGET rateweaver_provider_refresh)
        add_test(NAME rateweaver_provider_refresh_example COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/http_server.py"
            --exe $<TARGET_FILE:rateweaver_provider_refresh> --url-path /etag --direct --timeout 30)
        set_tests_properties(rateweaver_provider_refresh_example PROPERTIES TIMEOUT 40)
    endif()
endif()

# Each header is the sole include of a C++17 translation unit. Use only its
# owning component so an unrelated optional dependency cannot mask a bad include.
file(GLOB_RECURSE public_headers CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/include/*.hpp")
set(header_components rateweaver providers ecb kurlyk service)
foreach(component IN LISTS header_components)
    set(headers_${component} "")
endforeach()
foreach(header IN LISTS public_headers)
    file(RELATIVE_PATH relative "${PROJECT_SOURCE_DIR}/include" "${header}")
    set(component rateweaver)
    if(relative MATCHES "^rateweaver/providers/(cdn|cbr|json_detail)[.]hpp$" OR
       relative STREQUAL "rateweaver/providers.hpp")
        set(component providers)
    elseif(relative STREQUAL "rateweaver/providers/ecb.hpp")
        set(component ecb)
    elseif(relative STREQUAL "rateweaver/service.hpp")
        set(component service)
    elseif(relative STREQUAL "rateweaver/runtime.hpp" OR relative MATCHES "^rateweaver/runtime/")
        set(component kurlyk)
    endif()
    if(NOT TARGET rateweaver::${component})
        continue()
    endif()
    string(MAKE_C_IDENTIFIER "${relative}" identifier)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/headers/${identifier}.cpp")
    file(CONFIGURE OUTPUT "${source}" CONTENT "#include <${relative}>\n" @ONLY)
    list(APPEND headers_${component} "${source}")
endforeach()

add_custom_target(rateweaver_public_headers ALL)
foreach(component IN LISTS header_components)
    if(headers_${component})
        set(target rateweaver_headers_${component})
        add_library(${target} OBJECT ${headers_${component}})
        target_link_libraries(${target} PRIVATE rateweaver::${component})
        set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
        add_dependencies(rateweaver_public_headers ${target})
    endif()
endforeach()

if(RATEWEAVER_INSTALL AND TARGET rateweaver_kurlyk_http_dependency)
    set(RATEWEAVER_TEST_KURLYK_120_SOURCE_DIR "" CACHE PATH
        "Optional clean Kurlyk 1.2.0 checkout with its Asio and WebSocket gitlinks")
    add_test(NAME rateweaver_installed_clients COMMAND Python3::Interpreter
        "${CMAKE_CURRENT_SOURCE_DIR}/installed_clients.py"
        --build "${PROJECT_BINARY_DIR}" --config "${rateweaver_test_config}"
        --generator "${CMAKE_GENERATOR}" --platform=${CMAKE_GENERATOR_PLATFORM}
        --ssl=${test_openssl_root} --compiler=${CMAKE_CXX_COMPILER}
        --legacy=${RATEWEAVER_TEST_KURLYK_120_SOURCE_DIR}
        "--prefixes=${CMAKE_PREFIX_PATH}")
    set_tests_properties(rateweaver_installed_clients PROPERTIES TIMEOUT 1500)
endif()

if(RATEWEAVER_INSTALL)
    add_test(NAME rateweaver_installed_consumer
        COMMAND ${CMAKE_COMMAND}
            "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
            "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DDEPENDENCY_CONFIG=${PROJECT_BINARY_DIR}/dependency-test-config.cmake"
            "-DCONSUMER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/install_consumer"
            "-DWORK_DIR=${PROJECT_BINARY_DIR}/install-consumer"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DCONFIG=${rateweaver_test_config}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/installed_consumer.cmake")
    set_tests_properties(rateweaver_installed_consumer PROPERTIES TIMEOUT 300)
    if(RATEWEAVER_BUILD_PROVIDERS OR RATEWEAVER_ENABLE_ECB OR RATEWEAVER_ENABLE_KURLYK)
        add_test(NAME rateweaver_installed_components
            COMMAND ${CMAKE_COMMAND}
                "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DDEPENDENCY_CONFIG=${PROJECT_BINARY_DIR}/dependency-test-config.cmake"
                "-DCONSUMER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/install_components"
                "-DWORK_DIR=${PROJECT_BINARY_DIR}/install-components"
                "-DCONSUMER_TYPE=components"
                "-DCONSUME_JSON=${RATEWEAVER_BUILD_PROVIDERS}" "-DCONSUME_ECB=${RATEWEAVER_ENABLE_ECB}"
                "-DCONSUME_KURLYK=${RATEWEAVER_ENABLE_KURLYK}"
                "-DCONSUME_SERVICE=${RATEWEAVER_ENABLE_KURLYK}"
                "-DGENERATOR=${CMAKE_GENERATOR}" "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCONFIG=${rateweaver_test_config}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/installed_consumer.cmake")
        set_tests_properties(rateweaver_installed_components PROPERTIES TIMEOUT 300)
    endif()
endif()

# Persist lists as CMake data so semicolons survive the CTest subprocess boundary.
set(dependency_build_dirs)
get_directory_property(dependency_source_dirs DIRECTORY "${PROJECT_SOURCE_DIR}" SUBDIRECTORIES)
foreach(dependency time-shield-cpp json pugixml curl)
    set(dependency_source "${PROJECT_SOURCE_DIR}/external/${dependency}")
    if(dependency_source IN_LIST dependency_source_dirs)
        get_directory_property(dependency_build DIRECTORY "${dependency_source}" BINARY_DIR)
        list(APPEND dependency_build_dirs "${dependency_build}")
    endif()
endforeach()
file(WRITE "${PROJECT_BINARY_DIR}/dependency-test-config.cmake"
    "set(DEPENDENCY_BUILD_DIRS [==[${dependency_build_dirs}]==])\n"
    "set(DEPENDENCY_PREFIX_PATH [==[${CMAKE_PREFIX_PATH}]==])\n")

if(RATEWEAVER_IS_TOP_LEVEL AND RATEWEAVER_ENABLE_KURLYK)
    foreach(executable rateweaver_kurlyk_http_tests rateweaver_service_tests rateweaver_ecb_service_tests
            rateweaver_curl_runtime_tests rateweaver_native_https_tests)
        if(TARGET ${executable})
            rateweaver_copy_runtime_dlls(${executable})
        endif()
    endforeach()
endif()
