# M1+M2：TCP Echo (tcp_echo_server + tcp_echo_client + tcp_multi_server)

## 目录

1. [Socket 基础概念](#1-socket-基础概念)
2. [Socket API 详解](#2-socket-api-详解)
3. [Server 端完整逻辑剖析](#3-server-端完整逻辑剖析)
4. [Client 端完整逻辑剖析](#4-client-端完整逻辑剖析)
5. [Partial I/O（部分发送）处理](#5-partial-io部分发送处理)
6. [strace 网络调试](#6-strace-网络调试)
7. [CMakeLists 构建配置](#7-cmakelists-构建配置)
8. [单线程阻塞模型的缺陷](#8-单线程阻塞模型的缺陷)
9. [命令行参数支持](#9-命令行参数支持)
10. [常见陷阱与最佳实践](#10-常见陷阱与最佳实践)
11. [M2：多 Client 串行 TCP Echo](#11-m2多-client-串行-tcp-echo)

---

## 1. Socket 基础概念

Socket（套接字）是操作系统提供的网络通信抽象接口。可以把 Socket 想象成一台"总机"：

- `socket()` → 申请一台总机（拿到文件描述符 fd）
- `bind()` → 给总机插上电话线（绑定 IP 和端口）
- `listen()` → 总机开始响铃，等待来电
- `accept()` → 接起电话，分配一个"分机"专门和对方通话
- `send()`/`recv()` → 通过分机打电话/听对方说话
- `close()` → 挂断电话

### TCP 三次握手

```
Client 发 SYN  →  Server 回 SYN+ACK  →  Client 回 ACK
握手完成后，连接建立，双方可以开始收发数据。
```

### TCP 四次挥手

```
主动关闭方发 FIN  →  被动方回 ACK  →  被动方发 FIN  →  主动方回 ACK
```

### 网络字节序 vs 主机字节序

- **网络字节序**：大端模式（Big-endian），所有联网设备统一使用
- **主机字节序**：x86 是小端模式（Little-endian），ARM 可大可小
- 端口号必须用网络字节序传输，所以需要用 `htons()`/`ntohs()` 转换

---

## 2. Socket API 详解

### 2.1 socket()

```c
int socket(int domain, int type, int protocol);
```

**参数说明**：
- `domain`：地址族
  - `AF_INET` → IPv4
  - `AF_INET6` → IPv6
  - `AF_UNIX` → 本地域套接字（Unix Domain Socket）
- `type`：传输类型
  - `SOCK_STREAM` → TCP（面向连接、可靠字节流）
  - `SOCK_DGRAM` → UDP（无连接、数据报）
- `protocol`：通常传 0，表示自动选择默认协议

**返回值**：
- 成功：返回文件描述符（fd），从 0 开始的整数
- 失败：返回 -1，设置 errno

**示例**：
```c
int server_fd = socket(AF_INET, SOCK_STREAM, 0);
```

### 2.2 bind()

```c
int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
```

**参数说明**：
- `sockfd`：socket() 返回的文件描述符
- `addr`：指向 sockaddr 结构体的指针，包含 IP 和端口信息
- `addrlen`：addr 结构体的大小，用 `sizeof(addr)` 传入

**sockaddr_in 结构体（IPv4）**：
```c
struct sockaddr_in {
    sa_family_t    sin_family;  // 地址族，设为 AF_INET
    in_port_t      sin_port;    // 端口号（网络字节序）
    struct in_addr sin_addr;    // IP 地址（网络字节序）
};
```

**返回值**：
- 成功：返回 0
- 失败：返回 -1

**示例**：
```c
struct sockaddr_in addr;
memset(&addr, 0, sizeof(addr));
addr.sin_family = AF_INET;
addr.sin_port = htons(8080);
inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
bind(server_fd, (struct sockaddr *)&addr, sizeof(addr));
```

### 2.3 listen()

```c
int listen(int sockfd, int backlog);
```

**参数说明**：
- `sockfd`：socket() 返回的文件描述符
- `backlog`：全连接队列的最大长度（即最多允许多少个未 accept 的连接排队）

**返回值**：
- 成功：返回 0
- 失败：返回 -1

**说明**：
`listen()` 将 socket 从"主动连接"状态转为"被动监听"状态。只有调用了 `listen()` 之后，`accept()` 才能工作。`backlog` 参数控制内核的全连接队列长度。

### 2.4 accept()

```c
int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
```

**参数说明**：
- `sockfd`：监听套接字的文件描述符（总机）
- `addr`：（输出参数）用来保存客户端的地址信息（IP + 端口）
  - 传 `NULL` 表示不关心客户端是谁，只需要拿到通信用的 fd
- `addrlen`：（输入/输出参数）addr 结构体的长度
  - 传 `NULL` 配合参数 2 使用

**返回值**：
- 成功：返回一个新的文件描述符（分机），专门用于和该客户端通信
- 失败：返回 -1

**说明**：
- `accept()` 是阻塞调用。如果全连接队列为空，线程会睡眠，直到有客户端连接。
- `accept()` 返回的 fd 和监听 fd 是两个独立的 fd，各有自己的收发缓冲区。
- 每次 `accept()` 成功，内核都会分配一个全新的 fd。

**示例**：
```c
struct sockaddr_in client_addr;
socklen_t client_len = sizeof(client_addr);
int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_len);

// 如果不关心客户端地址：
int client_fd = accept(server_fd, NULL, NULL);
```

### 2.5 connect()

```c
int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
```

**参数说明**：
- `sockfd`：socket() 返回的文件描述符
- `addr`：指向服务端地址信息的指针（包含服务端的 IP 和端口）
- `addrlen`：addr 结构体的大小

**返回值**：
- 成功：返回 0
- 失败：返回 -1

**说明**：
- `connect()` 是阻塞调用，内核自动发起 TCP 三次握手。
- 只有当三次握手成功完成后，`connect()` 才会返回。
- 必须强转为 `(struct sockaddr *)`，否则编译器会报警告。

**示例**：
```c
struct sockaddr_in addr;
if (connect(client_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    perror("connect");
    exit(EXIT_FAILURE);
}
```

### 2.6 send()

```c
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
```

**参数说明**：
- `sockfd`：通信用的文件描述符
- `buf`：指向要发送数据的缓冲区
- `len`：要发送的字节数
- `flags`：通常为 0

**返回值**：
- 成功：返回实际发送的字节数（<= len）
- 失败：返回 -1，设置 errno

**重要说明（Partial I/O）**：
`send()` 返回的字节数可能小于请求发送的字节数！因为 TCP 是字节流，`send()` 只是把数据拷贝到内核的发送缓冲区。如果缓冲区满了，内核可能只接收一部分。

**严谨写法（循环确保全部发送）**：
```c
size_t total_sent = 0;
size_t to_send = strlen(buf);
while (total_sent < to_send) {
    ssize_t sent = send(sockfd, buf + total_sent, to_send - total_sent, 0);
    if (sent < 0) {
        if (errno == EINTR) continue;  // 被信号打断，重试
        perror("send");
        goto cleanup;
    }
    total_sent += sent;
}
```

其中 `buf + total_sent` 是指针算术：每次成功发送后，指针向后移动已发送的字节数，确保下一次从剩余数据的起始位置开始发送，避免重复发送。

### 2.7 recv()

```c
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
```

**参数说明**：
- `sockfd`：通信用的文件描述符
- `buf`：接收缓冲区的地址
- `len`：缓冲区最大长度
- `flags`：通常为 0

**返回值**：
- `> 0`：成功接收的字节数
- `== 0`：对端优雅关闭（收到 FIN 包），连接已断开
- `== -1`：出错，检查 errno
  - `EINTR`：被信号中断，可以重试
  - `EAGAIN`/`EWOULDBLOCK`：非阻塞模式下无数据可读

**说明**：
- `recv()` 是阻塞调用（默认情况下），会一直等到有数据到达。
- 收到数据后，需要手动在 `buf[n]` 处添加 `'\0'` 才能作为 C 字符串使用。
- 接收长度应传 `sizeof(buf) - 1`，留一个字节给 `'\0'`。

### 2.8 setsockopt()

```c
int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen);
```

**参数说明**：
- `sockfd`：要设置属性的 socket 文件描述符
- `level`：选项所在的协议层
  - `SOL_SOCKET` → 套接字层（通用选项）
  - `IPPROTO_TCP` → TCP 层（TCP 专属选项）
- `optname`：具体的选项名称
  - `SO_REUSEADDR` → 允许端口复用
  - `SO_RCVTIMEO` → 设置接收超时
  - `SO_SNDTIMEO` → 设置发送超时
  - `SO_LINGER` → 设置优雅关闭行为
- `optval`：指向选项值的指针（`void *` 万能指针）
  - 存放你要设置的值，如 `int opt = 1;` 则传 `&opt`
- `optlen`：optval 指向的内存长度（字节数）
  - 如 `sizeof(opt)`，内核据此精确读取指定长度的数据

**返回值**：
- 成功：返回 0
- 失败：返回 -1

**示例（开启端口复用）**：
```c
int opt = 1;
setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

// strace 输出解读：setsockopt(3, SOL_SOCKET, SO_REUSEADDR, [1], 4) = 0
// [1] 表示指针指向的内存中存放着数值 1
// 4 表示该数据的长度为 4 字节（int 类型）
```

**常见选项**：
1. `SO_REUSEADDR`（int）：允许绑定处于 TIME_WAIT 状态的端口
2. `SO_RCVTIMEO`（struct timeval）：设置 recv 超时
   ```c
   struct timeval tv;
   tv.tv_sec = 5; tv.tv_usec = 0;
   setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
   ```
3. `SO_LINGER`（struct linger）：设置 close() 时的行为
   ```c
   struct linger ling;
   ling.l_onoff = 1;
   ling.l_linger = 5;
   setsockopt(fd, SOL_SOCKET, SO_LINGER, &ling, sizeof(ling));
   ```

### 2.9 inet_pton()

```c
int inet_pton(int af, const char *src, void *dst);
```

全称：inet presentation to numeric

**参数说明**：
- `af`：地址族，`AF_INET`（IPv4）或 `AF_INET6`（IPv6）
- `src`：点分十进制 IP 字符串，如 `"192.168.1.1"`
- `dst`：输出参数，指向 `struct in_addr` 的指针，接收二进制网络地址

**返回值**：
- `1`：成功转换
- `0`：src 格式不正确
- `-1`：出错，设置 errno

**说明**：
- 把人类可读的 IP 字符串翻译成内核需要的二进制网络地址（已转为网络字节序）。
- 是 `inet_addr()` 的更安全替代品。

**示例**：
```c
struct sockaddr_in addr;
addr.sin_family = AF_INET;
addr.sin_port = htons(8080);
if (inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) <= 0) {
    perror("inet_pton");
    exit(EXIT_FAILURE);
}
```

### 2.10 htons()

```c
uint16_t htons(uint16_t hostshort);
```

全称：Host TO Network Short（主机字节序转网络字节序，处理 16 位短整型）

**参数说明**：
- `hostshort`：主机字节序的 16 位整数（通常是端口号）

**返回值**：
- 网络字节序的 16 位整数

**说明**：
- 端口号在网络上必须以网络字节序（大端）传输，所以需要用 `htons()` 转换。
- 同理，接收到的网络字节序端口号需要用 `ntohs()` 转回主机字节序。
- 类似函数还有 `htonl()`/`ntohl()`，用于 32 位整数（如 IP 地址）。

**示例**：
```c
addr.sin_port = htons(8080);  // 端口号必须转网络字节序
```

### 2.11 close()

```c
int close(int fd);
```

**参数说明**：
- `fd`：要关闭的文件描述符

**返回值**：
- 成功：返回 0
- 失败：返回 -1

**说明**：
- `close()` 会触发 TCP 四次挥手（如果连接已建立）。
- 只关闭指定的 fd，不影响其他 fd。
- 服务器端：关闭 client_fd 只断开该客户端连接，不影响 server_fd 的监听。
- 进程退出时，内核会自动关闭所有打开的 fd，但显式 `close()` 是好习惯。

---

## 3. Server 端完整逻辑剖析

Server 的核心逻辑是"无限循环 + 嵌套循环"，对应 TCP 服务端的完整生命周期。

### 阶段一：准备阶段（总机的建立）

```c
1. socket()     → 内核创建 socket 结构，分配 fd
2. setsockopt() → 开启 SO_REUSEADDR，允许端口复用
3. bind()       → 绑定 IP 和端口
4. listen()     → 标记为被动监听，初始化全连接队列（backlog=10）
```

### 阶段二：外层循环（等待新客户端）

```c
while(1) {
    int client_fd = accept(server_fd, NULL, NULL);
    // accept 是阻塞调用，队列为空时线程睡眠
    // 有客户端完成三次握手后，accept 返回新的 fd
}
```

### 阶段三：内层循环（Echo 业务处理）

```c
while((n = recv(client_fd, buf, sizeof(buf), 0)) > 0) {
    // recv 从内核接收缓冲区拷贝数据到用户态 buf
    // 回显：原封不动发回去
    send(client_fd, buf, n, 0);
}
```

**断开判定**：
- `n == 0`：客户端优雅关闭（收到 FIN），内层循环退出
- `n < 0`：真实错误，检查 errno（EINTR 可重试）

### 阶段四：善后（挂断分机）

```c
close(client_fd);  // 只关闭分机，触发四次挥手
// server_fd（总机）不受影响，继续 accept 下一个客户端
```

---

## 4. Client 端完整逻辑剖析

Client 的逻辑是一条直线，没有嵌套循环（不需要"接客"）。

### 阶段一：主动连接

```c
1. socket()      → 创建 socket
2. inet_pton()   → 将服务端 IP 字符串转为二进制
3. connect()     → 阻塞等待三次握手完成
```

### 阶段二：交互循环

```c
while(fgets(buf, sizeof(buf), stdin) != NULL) {
    // 1. 发送用户输入（带 Partial Send 处理）
    size_t total_sent = 0;
    size_t len = strlen(buf);
    while (total_sent < len) {
        ssize_t sent = send(client_fd, buf + total_sent, len - total_sent, 0);
        if (sent < 0) {
            if (errno == EINTR) continue;
            perror("send");
            goto cleanup;
        }
        total_sent += sent;
    }

    // 2. 等待回显
    ssize_t n = recv(client_fd, buf, sizeof(buf) - 1, 0);
    if (n == 0) {
        printf("Server disconnected\n");
        break;
    }
    if (n < 0) {
        if (errno == EINTR) continue;
        perror("recv");
        break;
    }
    buf[n] = '\0';
    printf("Server: %s", buf);
}
```

### 阶段三：优雅退出

```c
cleanup:
  close(client_fd);
  return 0;
```

---

## 5. Partial I/O（部分发送）处理

### 问题背景

TCP 是字节流协议。`send()` 只是把数据从用户态拷贝到内核的发送缓冲区。如果内核缓冲区满了，`send()` 可能只拷贝了一部分数据就返回了。

例如：要发送 10 个字节 `"0123456789"`
- 第一次 `send()` 只成功发了 4 个字节 `"0123"`，返回 `sent=4`
- 剩下的 `"456789"` 还在用户态 buf 中，需要继续发

### buf + total_sent 的作用

- `buf` 是数组名，本质是指向首地址的指针
- `buf + total_sent` 是指针算术，让指针向后移动 `total_sent` 个位置
- 第一次循环：`total_sent=0`，`buf+0` 指向 `'0'`，从开头发
- 第二次循环：`total_sent=4`，`buf+4` 指向 `'4'`，从剩余数据开始发

如果不加 `total_sent`，第二次 `send(buf, ...)` 会从头开始发，导致数据重复！

### 形象比喻

`buf` 是一列火车，`send()` 是卸货。第一次卸了前 4 节车厢，第二次必须把火车往前开，让第 5 节车厢对准卸货口，才能卸完剩下的货。

---

## 6. strace 网络调试

`strace` 是 Linux 下追踪系统调用的利器，可以查看程序在内核中的所有动作。

**常用命令**：
```bash
strace -e trace=network ./tcp_echo_server
# 只追踪网络相关的系统调用
```

**strace 输出解读示例**：
```
socket(AF_INET, SOCK_STREAM, IPPROTO_IP) = 3
# 创建 socket，内核分配 fd=3

setsockopt(3, SOL_SOCKET, SO_REUSEADDR, [1], 4) = 0
# 给 fd=3 开启 SO_REUSEADDR，[1] 表示值为 1，4 表示 4 字节

bind(3, {sa_family=AF_INET, sin_port=htons(8080), sin_addr=inet_addr("127.0.0.1")}, 16) = 0
# 绑定 127.0.0.1:8080

listen(3, 10) = 0
# 开始监听，队列长度 10

accept(3, NULL, NULL) = 4
# 客户端连接，内核分配新 fd=4

recvfrom(4, "123\n", 1024, 0, NULL, NULL) = 4
# 从 fd=4 收到 4 个字节 "123\n"

sendto(4, "123\n", 4, 0, NULL, 0) = 4
# 向 fd=4 发送 4 个字节 "123\n"
```

**strace 中 `[值], 长度` 的格式**：
- `[1]` 表示指针指向的内存中存放着数值 1
- `4` 表示该数据的长度为 4 字节
- 例如：`setsockopt(3, SOL_SOCKET, SO_REUSEADDR, [1], 4) = 0`

---

## 7. CMakeLists 构建配置

### M1-M3 阶段（独立可执行文件，互不依赖）

```cmake
cmake_minimum_required(VERSION 3.10)
project(cy_socket C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

set(M1_M3_TARGETS
    tcp_echo_server
    tcp_echo_client
    tcp_multi_client
    udp_echo
)

foreach(target ${M1_M3_TARGETS})
    add_executable(${target} src/${target}.c)
endforeach()

set_target_properties(${M1_M3_TARGETS} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)
```

### M4 完成后（模块化重构，抽出 socket_lib）

```cmake
# 添加静态库
add_library(socket_lib STATIC src/socket_lib.c)
target_include_directories(socket_lib PUBLIC ${CMAKE_SOURCE_DIR}/include)

# 可执行文件链接库
foreach(target ${APP_TARGETS})
    add_executable(${target} src/${target}.c)
    target_link_libraries(${target} PRIVATE socket_lib)
endforeach()
```

**构建命令**：
```bash
cmake -B build && cmake --build build
```

---

## 8. 单线程阻塞模型的缺陷

### 问题描述

Server 是单线程阻塞的。当 Client A 连上后，Server 进入内层 `recv()` 循环，死死盯住 Client A 的 fd。此时 Client B 发起 connect：

1. 内核其实已经完成了三次握手，把 Client B 的连接放进了全连接队列
2. 但 Server 的主线程正卡在 Client A 的 `recv()` 上
3. 它根本没有机会回到外层循环去执行 `accept()`
4. Client B 永远拿不到属于它的"分机 fd"

**结果**：Client B 必须等 Client A 断开后，才能被 Server 接待。

### 解决方案（按学习路线）

- **M2**：使用 pthread 多线程，每个客户端分配一个线程处理
- **M3**：使用 select/poll/epoll IO 多路复用，单线程管理多个连接
- **生产级服务器（Nginx/Redis）**：epoll + 非阻塞 IO + 事件驱动

---

## 9. 命令行参数支持

让程序支持命令行参数，避免端口写死在代码里：

```c
int main(int argc, char *argv[]) {
    int port = SERVER_PORT;  // 默认使用宏定义的 8080

    // 如果运行时传了参数，就用传入的端口覆盖默认值
    if (argc > 1) {
        port = atoi(argv[1]);
    }

    // 后续代码中，所有用到端口的地方替换为变量 port
    // addr.sin_port = htons(port);
    // ...
}
```

**使用方式**：
```bash
./tcp_echo_server 9000    # 监听 9000 端口
./tcp_echo_server         # 使用默认端口 8080
```

---

## 10. 常见陷阱与最佳实践

### 陷阱

1. **connect() 缺少强转**
   - 错误：`connect(client_fd, &addr, sizeof(addr))`
   - 正确：`connect(client_fd, (struct sockaddr *)&addr, sizeof(addr))`

2. **send() 未检查返回值**
   - `send()` 可能只发送了部分数据，必须用循环确保全部发送

3. **recv() 返回 0 未处理**
   - `n==0` 表示对端优雅关闭，必须退出循环并关闭连接

4. **recv() 未手动添加 '\0'**
   - `recv()` 不是字符串操作，不会自动添加结束符，必须 `buf[n] = '\0'`

5. **listen() 返回值判断不严谨**
   - 应写 `if(listen(...) < 0)` 而不是 `if(listen(...))`

6. **端口写死在代码里**
   - 应通过命令行参数或配置文件传入，提高开发灵活性

### 最佳实践

1. 所有系统调用都必须检查返回值
2. 处理 EINTR（信号中断）：如果 `errno == EINTR`，`continue` 重试
3. 使用 `goto cleanup` 统一资源释放出口，避免 fd 泄漏
4. 使用 `setsockopt` + `SO_REUSEADDR` 避免重启时报 "Address already in use"
5. 使用 `strace` 调试网络问题，直观查看内核中的系统调用
6. 使用 CMake 管理多文件项目，支持模块化构建
7. 使用命令行参数配置端口，避免修改代码后重新编译

---

## 11. M2：多 Client 串行 TCP Echo

M2 在 M1 的基础上，把 server 从"只服务一个 client"升级为"依次服务多个 client"。client 端直接复用 M1 的 `tcp_echo_client`，不需要新写。

### 11.1 accept loop（多 client 串行服务）

M1 的 server 只 accept 一次，服务完一个 client 就退出了。M2 的 server 在外层 `while(1)` 里循环 accept，服务完一个 client 后回到循环顶部，继续 accept 下一个。

```c
while(1) {
    int client_fd = accept(server_fd, NULL, NULL);
    // ... 内层 recv/send 循环处理 echo ...
    // client 断开后，回到循环顶部，accept 下一个 client
}
```

**关键认知**：
- `server_fd`（总机）在整个 server 生命周期内只创建一次
- 每次 `accept()` 都会从全连接队列取出一个已完成的连接，分配新的 client_fd
- `client_fd` 是"分机"，每个 client 有独立的 fd，互不干扰
- 内层循环结束后（client 断开），必须 `close(client_fd)`，否则 fd 泄漏

### 11.2 SO_REUSEADDR（端口复用）

**问题背景**：
TCP 四次挥手后，主动关闭方会进入 TIME_WAIT 状态，持续约 60 秒（内核参数 `/proc/sys/net/tcp_fin_timeout` 可调）。TIME_WAIT 期间，该端口不能被重新 bind。

这意味着：如果 server 重启（或 Ctrl+C 后重新启动），`bind()` 会失败，报 "Address already in use"。

**解决方案**：
在 `bind()` 之前调用 `setsockopt()` 开启 `SO_REUSEADDR`：

```c
int opt = 1;
setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
```

这样即使端口处于 TIME_WAIT 状态，`bind()` 也能成功。

**strace 验证**：
```
setsockopt(3, SOL_SOCKET, SO_REUSEADDR, [1], 4) = 0
bind(3, {sa_family=AF_INET, sin_port=htons(8080), ...}, 16) = 0
```

可以看到 `setsockopt` 在 `bind` 之前调用，`[1]` 表示开启。

**注意**：
- `SO_REUSEADDR` 必须在 `bind()` 之前设置，bind 之后再设就晚了
- 它只解决 TIME_WAIT 问题，不能复用 LISTEN 状态的端口（另一个 server 还在跑）

### 11.3 Partial recv 处理

M1 的 recv 循环是 `while((n = recv(...)) > 0)`，没有区分 partial recv。M2 明确要求处理 partial recv：`recv()` 返回的字节数可能小于请求的长度。

例如：请求 `recv(buf, 1023, 0)`，可能只返回 3 个字节 `"hi\n"`

这不算错误，是正常行为。TCP 是字节流，`recv()` 只是从内核缓冲区拷贝数据，缓冲区里有多少就拷贝多少。

**处理方式**：
- `recv()` 返回 `> 0`：正常，处理收到的 n 个字节
- `recv()` 返回 `== 0`：对端关闭（收到 FIN），退出内层循环
- `recv()` 返回 `< 0`：检查 errno
  - `EINTR`：被信号打断，`continue` 重试
  - 其他错误：`break` 退出

**注意**：recv 不需要像 send 那样循环"确保收全"，因为 TCP 是字节流，没有"消息边界"的概念。应用层需要自己处理粘包/拆包（M2 暂不涉及）。

### 11.4 Partial send 处理

M1 的 client 端已经实现了 partial send 循环。M2 的 server 端同样需要：

```c
ssize_t total_sent = 0;
while (total_sent < n) {
    ssize_t sent = send(client_fd, buf + total_sent, n - total_sent, 0);
    if (sent < 0) {
        if (errno == EINTR) continue;
        perror("send");
        goto cleanup;
    }
    total_sent += sent;
}
```

原理和 M1 一样：`send()` 可能只发送了部分数据，必须循环确保全部发送。`buf + total_sent` 是指针算术，每次从剩余数据的起始位置开始发。

### 11.5 shutdown vs close

这是 M2 的重点概念。两者都能"关闭"连接，但语义不同。

**close(fd)**：
- 减少 fd 的引用计数
- 引用计数到 0 时，触发 TCP 四次挥手（发 FIN）
- 释放 fd，之后不能再使用
- 如果有多个进程共享同一个 fd（fork 后），只有最后一个 close 才真正关闭连接

**shutdown(fd, SHUT_RDWR)**：
- 立即关闭连接的读写方向
- `SHUT_RD`：关闭读方向（不再接收数据）
- `SHUT_WR`：关闭写方向（发 FIN，但还能读）—— TCP 半关闭
- `SHUT_RDWR`：同时关闭读写
- 不释放 fd，之后还能调用 `close()`
- 不受引用计数影响，立即生效

**典型用法**：
1. 先 `shutdown(fd, SHUT_WR)` 通知对端"我发完了"，然后继续读对端的剩余数据（HTTP keep-alive 场景）
2. 最后 `close(fd)` 释放 fd

**M2 的 server 端**：
```c
cleanup:
    shutdown(client_fd, SHUT_RDWR);  // 可选：通知对端连接已关闭
    close(client_fd);                 // 必须：释放 fd，避免泄漏
```

只 shutdown 不 close 会导致 fd 泄漏！每服务一个 client 就泄漏一个 fd。

### 11.6 strace 验证 M2

```bash
strace -e trace=network ./build/tcp_multi_server
```

**输出（服务两个 client 的完整序列）**：
```
socket(AF_INET, SOCK_STREAM, IPPROTO_IP) = 3
setsockopt(3, SOL_SOCKET, SO_REUSEADDR, [1], 4) = 0
bind(3, {sa_family=AF_INET, sin_port=htons(8080), sin_addr=inet_addr("127.0.0.1")}, 16) = 0
listen(3, 10) = 0

// 第一个 client
accept(3, NULL, NULL) = 4
recvfrom(4, "hi\n", 1023, 0, NULL, NULL) = 3
sendto(4, "hi\n", 3, 0, NULL, 0) = 3
recvfrom(4, "nice to meet you\n", 1023, 0, NULL, NULL) = 17
sendto(4, "nice to meet you\n", 17, 0, NULL, 0) = 17
recvfrom(4, "", 1023, 0, NULL, NULL) = 0          // client 关闭，收到 FIN
shutdown(4, SHUT_RDWR) = 0
// close(4) 不会出现在 strace -e trace=network 中（不是 network syscall）

// 第二个 client（同一个端口，复用 fd=4）
accept(3, NULL, NULL) = 4
recvfrom(4, "hello\n", 1023, 0, NULL, NULL) = 6
sendto(4, "hello\n", 6, 0, NULL, 0) = 6
recvfrom(4, "I`m alice\n", 1023, 0, NULL, NULL) = 10
sendto(4, "I`m alice\n", 10, 0, NULL, 0) = 10
recvfrom(4, "", 1023, 0, NULL, NULL) = 0
shutdown(4, SHUT_RDWR) = 0
```

**关键观察**：
1. accept 返回的 fd 可以复用（第一个 client 关闭后，第二个 client 拿到相同的 fd=4）
   这是因为 fd 编号是内核按最小可用编号分配的，不是固定的
2. `recvfrom` 返回 0 表示对端关闭（收到 FIN）
3. `shutdown` 在 `close` 之前调用，确保对端收到关闭通知
4. 整个过程中 server 没有退出，一直在 accept 循环里

### 11.7 M2 踩坑记录

**坑 1：只 shutdown 不 close，导致 fd 泄漏**
- 现象：服务几个 client 后，accept 开始报错 "Too many open files"
- 原因：shutdown 不释放 fd，每个 client 占用一个 fd，最终耗尽
- 解决：shutdown 后必须 close

**坑 2：accept 被信号打断**
- 现象：server 运行中收到 SIGINT（Ctrl+C），accept 返回 -1，errno=EINTR
- 解决：`if (errno == EINTR) continue;` 重试

**坑 3：strace 看不到 close**
- 现象：`strace -e trace=network` 只追踪网络 syscall，close 不是网络 syscall
- 解释：close 是通用文件操作，不在 network 类别里。要看 close 需要用 `strace -e trace=close` 或 `strace -e trace=all`

### 11.8 M2 验收清单

- [x] accept loop：server 能依次服务多个 client
- [x] SO_REUSEADDR：server 重启不会报 "Address already in use"
- [x] partial recv：正确处理 recv 返回 < 请求长度的情况
- [x] partial send：循环确保全部发送
- [x] shutdown vs close：理解两者区别，避免 fd 泄漏
- [x] strace 验证：能看到完整的多 client 服务序列
- [x] 代码 review：错误处理、fd 泄漏、字节序、EINTR 处理

---

**M1+M2 完成时间**：2026-08-24
