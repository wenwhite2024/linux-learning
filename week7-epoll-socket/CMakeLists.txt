cmake_minimum_required(VERSION 3.10)
project(week7_epoll_socket C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra)

# Day 1: 非阻塞 IO 演示
add_executable(nonblock_demo src/nonblock_demo.c)

# Day 3: epoll 监控 stdin
add_executable(epoll_stdin_demo src/epoll_stdin_demo.c)

# Day 4: epoll TCP server
add_executable(epoll_tcp_server src/epoll_tcp_server.c)

# 复用 Week 6 的 client
add_executable(tcp_echo_client src/tcp_echo_client.c)

# 统一输出到 build/
set_target_properties(
    nonblock_demo
    epoll_stdin_demo
    epoll_tcp_server
    tcp_echo_client
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)
