cmake_minimum_required(VERSION 3.10)

project(cy_pthread C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# pthread 阶段所有 target 都加 -pthread（编译+链接）
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# tsan 选项：默认 OFF，cmake -B build -DENABLE_TSAN=ON 开启
# Day 2 起每个程序都用 tsan 编译两遍：一遍正常跑功能，一遍 tsan 查竞态
option(ENABLE_TSAN "Build with ThreadSanitizer (Day 2+ recommended)" OFF)
if(ENABLE_TSAN)
    message(STATUS "ThreadSanitizer ENABLED (-fsanitize=thread -g)")
    add_compile_options(-fsanitize=thread -g)
    add_link_options(-fsanitize=thread)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# 公共函数：加一个 C 可执行 + pthread + 输出到 build/
function(add_pthread_exe name)
    add_executable(${name} src/${name}.c)
    target_link_libraries(${name} Threads::Threads)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endfunction()

# Day 1: 线程生命周期
add_pthread_exe(pthread_hello)

# Day 2: 共享变量竞态 + mutex
add_pthread_exe(race_fix)

# Day 3: rwlock + spinlock + atomic
add_pthread_exe(rwlock_atomic)

# Day 4: condvar + 环形缓冲
add_pthread_exe(condvar_pipeline)

# Day 5: 综合 - pthread + IPC 桥接
add_pthread_exe(pthread_ipc_bridge)