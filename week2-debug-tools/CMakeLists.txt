cmake_minimum_required(VERSION 3.10)

project(cy_debug C)

# 锁死 C11，启用 GNU 扩展（POSIX function 都可用）
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)   # Week2 默认 Debug 以配合 gdb
endif()

# 每个 demo 程序都开 -g -O0，方便 gdb/valgrind/ASAN 使用
set(CMAKE_C_FLAGS_DEBUG "-g -O0")

# 通用编译选项
add_compile_options(-Wall -Wextra)

# null_deref: 故意触发空指针
add_executable(null_deref src/null_deref.c)
set_target_properties(null_deref PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# mem_leak: 故意泄漏
add_executable(mem_leak src/mem_leak.c)
set_target_properties(mem_leak PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# oob_write: 故意越界写
add_executable(oob_write src/oob_write.c)
set_target_properties(oob_write PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# syscalls_demo: 完整 syscall 序列
add_executable(syscalls_demo src/syscalls_demo.c)
set_target_properties(syscalls_demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})