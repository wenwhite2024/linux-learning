cmake_minimum_required(VERSION 3.10)

#项目元数据
project(cy_sys C)

#锁死C标准为C11（嵌入式主流）
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

#默认Release,可通过-DCMAKE_BUILD_TYPE=Debug来覆盖
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

#设置输出目录
add_executable(cp_sys src/syscall_copy.c)
set_target_properties(cp_sys PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(cp_sys PRIVATE -Wall -Wextra -O2)

add_executable(dup2_redirect src/dup2_redirect.c)
set_target_properties(dup2_redirect PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(dup2_redirect PRIVATE -Wall -Wextra -O2)

add_executable(inotify_minimal src/inotify_minimal.c)
set_target_properties(inotify_minimal PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(inotify_minimal PRIVATE -Wall -Wextra -O2)

add_executable(config_parser src/config_parser.c)
set_target_properties(config_parser PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_compile_options(config_parser PRIVATE -Wall -Wextra -O2)