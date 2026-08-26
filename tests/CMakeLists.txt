cmake_minimum_required(VERSION 3.16)
project(apexpulse_bridge_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(Threads REQUIRED)
enable_testing()

set(CORE_DIR "${CMAKE_CURRENT_LIST_DIR}/../components/modbus_proxy_core")
set(IDENTITY_DIR "${CMAKE_CURRENT_LIST_DIR}/../components/bridge_identity")

add_library(bridge_identity STATIC "${IDENTITY_DIR}/bridge_identity.c")
target_include_directories(bridge_identity PUBLIC "${IDENTITY_DIR}/include")
target_compile_options(bridge_identity PRIVATE -Wall -Wextra -Werror -Wpedantic)

add_executable(test_bridge_identity test_bridge_identity.c)
target_link_libraries(test_bridge_identity PRIVATE bridge_identity)
target_compile_options(test_bridge_identity PRIVATE -Wall -Wextra -Werror
                                                        -Wpedantic)
add_test(NAME bridge_identity COMMAND test_bridge_identity)

add_library(modbus_proxy_core STATIC
    "${CORE_DIR}/modbus_tcp.c"
    "${CORE_DIR}/proxy_upstream.c"
    "${CORE_DIR}/proxy_session.c"
    "${CORE_DIR}/proxy_client_admission.c"
)
target_include_directories(modbus_proxy_core PUBLIC "${CORE_DIR}/include")
target_compile_definitions(modbus_proxy_core PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(modbus_proxy_core PRIVATE -Wall -Wextra -Werror -Wpedantic)

add_executable(test_modbus_tcp test_modbus_tcp.c)
target_link_libraries(test_modbus_tcp PRIVATE modbus_proxy_core)
target_compile_options(test_modbus_tcp PRIVATE -Wall -Wextra -Werror -Wpedantic)
add_test(NAME modbus_tcp_framing COMMAND test_modbus_tcp)

add_executable(test_client_admission test_client_admission.c)
target_link_libraries(test_client_admission PRIVATE modbus_proxy_core
                                                      Threads::Threads)
target_compile_definitions(test_client_admission PRIVATE
                           _POSIX_C_SOURCE=200809L)
target_compile_options(test_client_admission PRIVATE -Wall -Wextra -Werror
                                                     -Wpedantic)
add_test(NAME client_admission COMMAND test_client_admission)

add_executable(test_proxy_integration test_proxy_integration.c)
target_link_libraries(test_proxy_integration PRIVATE modbus_proxy_core Threads::Threads)
target_compile_definitions(test_proxy_integration PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(test_proxy_integration PRIVATE -Wall -Wextra -Werror -Wpedantic)
add_test(NAME proxy_integration COMMAND test_proxy_integration)
