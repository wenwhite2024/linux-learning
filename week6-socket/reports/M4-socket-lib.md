# M4：socket_lib 模块化重构

M4 把 M1-M3 里重复的 server 初始化代码抽成公共库 socket_lib，用函数指针接口实现"框架固定、业务可插拔"，为 Week 7 epoll-on-socket 和 Week 8 综合项目准备。

## 目录

1. [为什么要重构](#1-为什么要重构)
2. [socket_lib 的设计](#2-socket_lib-的设计)
3. [函数指针接口 conn_handler_t](#3-函数指针接口-conn_handler_t)
4. [重构 M1/M2 的 server](#4-重构-m1m2-的-server)
5. [CMakeLists 配置](#5-cmakelists-配置)
6. [重构的踩坑记录](#6-重构的踩坑记录)
7. [模块边界](#7-模块边界)
8. [为 Week 7/8 做准备](#8-为-week-78-做准备)
9. [M4 验收清单](#9-m4-验收清单)

---

## 1. 为什么要重构

M1-M3 的 server 代码有大量重复：
- `socket()` + `setsockopt(SO_REUSEADDR)` + `bind()` + `listen()`
- accept loop + EINTR 处理
- 错误处理 + fd 泄漏防护

每个 server 都写一遍，维护成本高。重构后：
- 公共逻辑抽到 socket_lib
- 每个 server 只写自己的 handler（业务逻辑）
- 新增 server 时只需要写 handler，不需要重复初始化代码

---

## 2. socket_lib 的设计

### 2.1 接口定义（include/socket_lib.h）

```c
#ifndef SOCKET_LIB_H
#define SOCKET_LIB_H

#include <sys/socket.h>

// 业务处理函数的类型定义（函数指针）
typedef void (*conn_handler_t)(int client_fd);

// 创建 TCP 服务端并绑定端口，返回 listen_fd
int create_tcp_server(int port);

// 进入无限 accept 循环，每连上一个客户端，就调用 handler 处理
void accept_loop(int listen_fd, conn_handler_t conn_handler);

// 默认 echo handler（可复用）
void echo_handler(int client_fd);

#endif
```

**关键设计**：
1. `conn_handler_t` 是函数指针类型，接收 client_fd，返回 void
2. `create_tcp_server()` 封装 socket/bind/listen，返回 listen_fd
3. `accept_loop()` 封装 accept 循环，调用传入的 handler
4. `echo_handler()` 是默认实现，可以直接用或参考

### 2.2 实现（src/socket_lib.c）

```c
int create_tcp_server(int port) {
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd == -1) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int opt = 1;  // 必须初始化！
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(sockfd);
        exit(EXIT_FAILURE);
    }
    if (listen(sockfd, 10) < 0) {
        perror("listen");
        close(sockfd);
        exit(EXIT_FAILURE);
    }
    return sockfd;
}

void accept_loop(int listen_fd, conn_handler_t handler) {
    while (1) {
        int client_fd = accept(listen_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            continue;
        }
        handler(client_fd);  // 调用业务处理函数
        close(client_fd);     // handler 返回后关闭 fd，避免泄漏
    }
}

void echo_handler(int client_fd) {
    char buf[1024];
    ssize_t n;
    while ((n = recv(client_fd, buf, sizeof(buf), 0)) > 0) {
        ssize_t total_sent = 0;
        while (total_sent < n) {
            ssize_t sent = send(client_fd, buf + total_sent, n - total_sent, 0);
            if (sent < 0) {
                if (errno == EINTR) continue;
                perror("send");
                return;
            }
            total_sent += sent;
        }
    }
    if (n == 0) printf("Client disconnected\n");
    else if (n < 0 && errno != EINTR) perror("recv");
}
```

---

## 3. 函数指针接口 conn_handler_t

函数指针是 C 语言实现"回调"的方式。`conn_handler_t` 定义：

```c
typedef void (*conn_handler_t)(int client_fd);
```

**含义**：
- `conn_handler_t` 是一个函数指针类型
- 指向的函数接收 `int client_fd`，返回 void
- 可以指向任何符合这个签名的函数

**使用方式**：
```c
void my_handler(int client_fd) {
    // 业务逻辑
}

accept_loop(listen_fd, my_handler);  // 传入函数指针
```

**优势**：
- `accept_loop` 不需要知道 handler 具体做什么
- handler 不需要知道 accept 循环怎么实现
- 框架和业务解耦，各自独立演进

**Week 7 的扩展**：
- `accept_loop` 内部从阻塞 accept 改成 epoll_wait
- handler 接口不变，现有 server 代码不需要改

---

## 4. 重构 M1/M2 的 server

### 4.1 tcp_echo_server.c（M1，单 client）

```c
#include "socket_lib.h"

int main() {
    int port = 8080;
    int listen_fd = create_tcp_server(port);
    printf("TCP Echo Server listening on port %d...\n", port);

    // M1 只服务一个 client，手动 accept
    int client_fd = accept(listen_fd, NULL, NULL);
    if (client_fd < 0) {
        perror("accept");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    echo_handler(client_fd);  // 复用 socket_lib 的默认 handler
    close(client_fd);

    printf("M1 Server: Task completed, shutting down...\n");
    close(listen_fd);
    return 0;
}
```

**说明**：
- M1 保持"只服务一个 client"的语义，手动 accept 是合理的
- `echo_handler` 从 socket_lib 复用，不需要重复写

### 4.2 tcp_multi_server.c（M2，多 client）

```c
#include "socket_lib.h"

int main() {
    int port = 8080;
    int server_fd = create_tcp_server(port);
    printf("TCP Echo Server listening on port %d...\n", port);
    accept_loop(server_fd, echo_handler);  // 使用 accept_loop + 默认 handler
    close(server_fd);
    return 0;
}
```

**说明**：
- M2 用 `accept_loop` 循环服务多个 client
- `echo_handler` 从 socket_lib 复用
- 代码从 97 行缩减到 12 行

---

## 5. CMakeLists 配置

```cmake
cmake_minimum_required(VERSION 3.10)
project(cy_socket C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# 1. 定义 M1-M3 的可执行文件
set(APP_TARGETS
    tcp_echo_server
    tcp_echo_client
    tcp_multi_server
    udp_echo_server
    udp_echo_client
)

# 2. 批量创建可执行文件
foreach(target ${APP_TARGETS})
    add_executable(${target} src/${target}.c)
endforeach()

# 3. 单独构建 socket_lib 为静态库
add_library(socket_lib STATIC src/socket_lib.c)
target_include_directories(socket_lib PUBLIC ${CMAKE_SOURCE_DIR}/include)

# 4. 让所有可执行文件都链接 socket_lib
foreach(target ${APP_TARGETS})
    target_link_libraries(${target} PRIVATE socket_lib)
endforeach()

# 5. 统一输出目录
set_target_properties(${APP_TARGETS} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)
```

**关键点**：
- `add_library(socket_lib STATIC ...)` 创建静态库
- `target_include_directories(... PUBLIC ...)` 让链接者自动找到头文件
- `target_link_libraries(... PRIVATE ...)` 链接静态库

---

## 6. 重构的踩坑记录

**坑 1：setsockopt 的 opt 未初始化**
- 现象：SO_REUSEADDR 没生效，server 重启后 bind 失败
- 原因：`int opt;` 没赋值，传给 setsockopt 的是栈上的垃圾值
- 解决：`int opt = 1;` 必须显式初始化

**坑 2：include guard 缺失**
- 现象：编译报错 "redefinition of 'conn_handler_t'"
- 原因：socket_lib.h 被多个 .c 文件包含，类型定义重复
- 解决：加 `#ifndef SOCKET_LIB_H` / `#define SOCKET_LIB_H` / `#endif`

**坑 3：accept_loop 里没 close(client_fd)**
- 现象：服务几个 client 后 fd 耗尽
- 原因：handler 返回后没关闭 client_fd
- 解决：`accept_loop` 里 `handler(client_fd)` 后必须 `close(client_fd)`

**坑 4：M1 的 echo_handler 和 M2 的重复**
- 现象：两个文件各写了一份一模一样的 echo_handler
- 解决：抽到 socket_lib 里作为默认 handler，两个 server 都复用

---

## 7. 模块边界

重构后的模块边界：

```
socket_lib（框架层）
  - create_tcp_server()：初始化 server
  - accept_loop()：accept 循环
  - echo_handler()：默认业务逻辑

tcp_echo_server / tcp_multi_server（应用层）
  - main()：调用 socket_lib 的接口
  - 可以自定义 handler（如 http_handler、diag_handler）
```

**边界清晰**：
- socket_lib 不关心业务逻辑，只负责连接管理
- 应用层不关心 socket 初始化，只写 handler
- Week 7 改 accept_loop 内部实现（epoll），应用层代码不需要改

---

## 8. 为 Week 7/8 做准备

**Week 7：epoll-on-socket**
- `accept_loop` 内部从阻塞 accept 改成 epoll_wait
- handler 接口不变，现有 server 代码不需要改
- 新增非阻塞 I/O 处理

**Week 8：综合项目**
- 直接复用 socket_lib
- 新增 handler：温度上报、诊断服务、HTTP 解析等
- 结合 Week 5 的 pthread，每个连接分配一个线程处理

---

## 9. M4 验收清单

- [x] socket_lib.h：定义 `conn_handler_t` 函数指针类型
- [x] socket_lib.c：实现 `create_tcp_server()` + `accept_loop()`
- [x] echo_handler 抽到 socket_lib，M1/M2 复用
- [x] tcp_echo_server.c：用 `create_tcp_server()` + 手动 accept
- [x] tcp_multi_server.c：用 `create_tcp_server()` + `accept_loop()`
- [x] CMakeLists.txt：socket_lib 静态库 + 链接配置
- [x] include guard：防止重复定义
- [x] 编译测试：所有 server 功能正常

---

**M4 完成时间**：2026-08-24
