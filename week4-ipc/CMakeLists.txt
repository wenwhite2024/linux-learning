cmake_minimum_required(VERSION 3.10)

project(cy_ipc C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# Day 1: pipe (anonymous)
add_executable(pipe_demo src/pipe_demo.c)
set_target_properties(pipe_demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Day 2: FIFO (named pipe)
add_executable(fifo_chat src/fifo_chat.c)
set_target_properties(fifo_chat PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Day 3: signal
add_executable(signal_demo src/signal_demo.c)
set_target_properties(signal_demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# Day 4: mmap + POSIX sem (sem_* 在 -lrt)
add_executable(mmap_share src/mmap_share.c)
target_link_libraries(mmap_share rt)
set_target_properties(mmap_share PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})