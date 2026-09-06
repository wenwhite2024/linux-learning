cmake_minimum_required(VERSION 3.10)
project(week8_project C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# POSIX 扩展（sigaction 等）
add_definitions(-D_POSIX_C_SOURCE=200809L)

# 添加 include 目录
include_directories(${CMAKE_SOURCE_DIR}/include)

# 编译选项
add_compile_options(-Wall -Wextra -g)

# 可执行文件
add_executable(server
    src/main.c
    src/server.c
    src/protocol.c
    src/temperature.c
    src/config.c
    src/diagnostic.c
    src/logger.c
)

# 链接 pthread
target_link_libraries(server pthread)

# 协议单元测试
add_executable(test_protocol
    test/test_protocol.c
    src/protocol.c
    src/temperature.c
    src/diagnostic.c
    src/logger.c
)
target_link_libraries(test_protocol pthread)
