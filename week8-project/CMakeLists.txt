cmake_minimum_required(VERSION 3.16)

project(week8_project LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(week8_core STATIC
    src/command_handler.c
    src/config.c
    src/diagnostic.c
    src/logger.c
    src/protocol/protocol.c
    src/protocol/response.c
    src/protocol/validator.c
    src/request_pipeline.c
    src/server.c
    src/temperature.c
)

target_include_directories(week8_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_definitions(week8_core PUBLIC
    _POSIX_C_SOURCE=200809L
)

target_compile_options(week8_core PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -g
)

target_link_libraries(week8_core PUBLIC pthread)

add_executable(server src/main.c)
target_link_libraries(server PRIVATE week8_core)

enable_testing()

add_executable(test_protocol test/test_protocol.c)
target_link_libraries(test_protocol PRIVATE week8_core)

add_test(NAME protocol_pipeline COMMAND test_protocol)
