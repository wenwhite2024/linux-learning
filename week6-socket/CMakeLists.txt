cmake_minimum_required(VERSION 3.10)
project(cy_socket C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# 0. 查找线程库
find_package(Threads REQUIRED)

# 1. 定义 M1-M3 的可执行文件（注意：这里不要包含 socket_lib）
set(APP_TARGETS
    tcp_echo_server
    tcp_echo_client
    tcp_multi_server
    udp_echo_server
    udp_echo_client
    tcp_chat_server
    tcp_chat_client
)

# 2. 批量创建可执行文件
foreach(target ${APP_TARGETS})
    add_executable(${target} src/${target}.c)
endforeach()

# 3. 【核心修改】单独构建 socket_lib 为静态库
add_library(socket_lib STATIC src/socket_lib.c)
# 让所有链接了这个库的程序，都能自动找到 include/ 目录下的头文件
target_include_directories(socket_lib PUBLIC ${CMAKE_SOURCE_DIR}/include)

# 4. 让所有的可执行文件都链接 socket_lib 和 pthread
foreach(target ${APP_TARGETS})
    target_link_libraries(${target} PRIVATE socket_lib Threads::Threads)
endforeach()

# 5. 统一输出目录
set_target_properties(${APP_TARGETS} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)