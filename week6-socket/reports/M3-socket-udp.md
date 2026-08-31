# M3：UDP Echo (udp_echo_server + udp_echo_client)

M3 从 TCP 切换到 UDP，学习"无连接"的通信范式。UDP 没有 listen/accept/connect，直接用 sendto/recvfrom 收发数据报，每个数据报都是独立的。

## 目录

1. [UDP 基础概念](#1-udp-基础概念)
2. [UDP Socket API](#2-udp-socket-api)
3. [UDP Server 逻辑](#3-udp-server-逻辑)
4. [UDP Client 逻辑](#4-udp-client-逻辑)
5. [UDP vs TCP 对比（代码层面）](#5-udp-vs-tcp-对比代码层面)
6. [strace 验证](#6-strace-验证)
7. [UDP 的"连接"概念（可选 connect）](#7-udp-的连接概念可选-connect)
8. [UDP 数据报边界](#8-udp-数据报边界)
9. [UDP 的不可靠性](#9-udp-的不可靠性)
10. [M3 踩坑记录](#10-m3-踩坑记录)
11. [M3 验收清单](#11-m3-验收清单)
12. [UDP 在车载场景的应用](#12-udp-在车载场景的应用)
13. [下一步：M4 模块化重构](#13-下一步m4-模块化重构)

---

## 1. UDP 基础概念

UDP（User Datagram Protocol）是传输层协议，和 TCP 并列，但特性完全不同：

| 特性 | TCP | UDP |
|------|-----|-----|
| 连接 | 面向连接（三次握手） | 无连接（直接发数据报） |
| 可靠性 | 可靠传输（确认、重传、排序） | 不可靠（可能丢包、乱序、重复） |
| 数据边界 | 字节流（无边界） | 数据报（有边界，一次 send 对应一次 recv） |
| 双工 | 全双工 | 全双工 |
| 头部开销 | 20 字节 | 8 字节 |
| 适用场景 | HTTP、SSH、数据库 | DNS、视频流、游戏、小包上报 |

**UDP 的"无连接"语义**：
- 不需要建立连接，每次 sendto 都要指定目标地址
- 每个数据报独立路由，可能走不同路径
- 内核不维护连接状态，没有"半开连接"的概念
- 适合"一问一答"或"周期性上报"场景

---

## 2. UDP Socket API

### 2.1 socket()

```c
int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
```

**关键区别**：`type` 参数是 `SOCK_DGRAM`（数据报），不是 `SOCK_STREAM`（字节流）。内核据此创建 UDP socket，而不是 TCP socket。

### 2.2 bind()（仅 server 需要）

```c
struct sockaddr_in addr;
memset(&addr, 0, sizeof(addr));
addr.sin_family = AF_INET;
addr.sin_port = htons(PORT);
addr.sin_addr.s_addr = INADDR_ANY;  // 监听所有网卡
bind(sockfd, (struct sockaddr *)&addr, sizeof(addr));
```

和 TCP 一样，server 需要 bind 到固定端口。client 不需要 bind，内核会自动分配临时端口。

**INADDR_ANY 的作用**：
- 监听所有网卡（0.0.0.0），包括 127.0.0.1、192.168.x.x 等
- 如果只监听 127.0.0.1，外部机器连不上
- 车载场景：车机可能有多个网卡（以太网、WiFi），用 INADDR_ANY 最灵活

### 2.3 sendto()

```c
ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen);
```

**参数说明**：
- `sockfd`：UDP socket 的文件描述符
- `buf`：要发送的数据
- `len`：数据长度（字节）
- `flags`：通常为 0
- `dest_addr`：目标地址（IP + 端口）
- `addrlen`：地址结构体大小

**返回值**：
- 成功：返回实际发送的字节数（UDP 是数据报，通常等于 len）
- 失败：返回 -1，设置 errno

**和 TCP 的 send() 区别**：
- `send()` 不需要目标地址（连接已建立）
- `sendto()` 每次都要指定目标地址（无连接）
- `send()` 可能 partial send，`sendto()` 通常不会（UDP 数据报要么全发要么失败）

### 2.4 recvfrom()

```c
ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen);
```

**参数说明**：
- `sockfd`：UDP socket 的文件描述符
- `buf`：接收缓冲区
- `len`：缓冲区大小
- `flags`：通常为 0
- `src_addr`：（输出参数）发送方地址
- `addrlen`：（输入/输出参数）地址结构体大小

**返回值**：
- 成功：返回实际接收的字节数
- 失败：返回 -1，设置 errno

**和 TCP 的 recv() 区别**：
- `recv()` 不需要源地址（连接已建立）
- `recvfrom()` 可以拿到发送方地址（用于回包）
- `recv()` 是字节流，可能 partial recv；`recvfrom()` 是数据报，一次 recv 对应一次 send

---

## 3. UDP Server 逻辑

UDP server 没有 listen/accept，直接循环 recvfrom + sendto：

```c
while(1) {
    socklen_t client_addr_len = sizeof(client_addr);
    ssize_t n = recvfrom(sockfd, buf, sizeof(buf), 0,
                         (struct sockaddr *)&client_addr, &client_addr_len);
    if (n < 0) {
        if (errno == EINTR) continue;
        perror("recvfrom");
        break;
    }
    sendto(sockfd, buf, n, 0, (struct sockaddr *)&client_addr, client_addr_len);
}
```

**关键点**：
1. 没有 `listen()`：UDP 无连接，不需要全连接队列
2. 没有 `accept()`：每次 recvfrom 自动拿到发送方地址
3. `client_addr_len` 必须在循环内重置：recvfrom 会修改它
4. sendto 用 recvfrom 拿到的 client_addr 回包：实现"谁发来的就回给谁"

---

## 4. UDP Client 逻辑

UDP client 没有 connect，直接 sendto + recvfrom：

```c
while (fgets(buf, BUF_SIZE, stdin) != NULL) {
    sendto(sockfd, buf, strlen(buf), 0,
           (struct sockaddr *)&server_addr, sizeof(server_addr));
    ssize_t n = recvfrom(sockfd, buf, BUF_SIZE - 1, 0, NULL, NULL);
    if (n < 0) {
        if (errno == EINTR) continue;
        perror("recvfrom");
        break;
    }
    buf[n] = '\0';
    printf("Server: %s", buf);
}
```

**关键点**：
1. 没有 `connect()`：直接 sendto 指定 server 地址
2. 交叉循环：发一条、收一条（和 TCP client 类似）
3. recvfrom 的 src_addr 传 NULL：client 不关心 server 是谁（已知）
4. buf 大小用 `BUF_SIZE - 1`：留一个字节给 `'\0'`

---

## 5. UDP vs TCP 对比（代码层面）

| 特性 | TCP | UDP |
|------|-----|-----|
| socket type | `SOCK_STREAM` | `SOCK_DGRAM` |
| server 流程 | socket→bind→listen→accept | socket→bind→recvfrom |
| client 流程 | socket→connect→send/recv | socket→sendto/recvfrom |
| 收发 API | send/recv | sendto/recvfrom |
| 连接管理 | 有（三次握手、四次挥手） | 无 |
| 数据边界 | 无（字节流） | 有（数据报） |
| partial I/O | 需要循环处理 | 通常不需要 |
| 可靠性 | 内核保证 | 应用层自己处理（或接受丢失） |

---

## 6. strace 验证

### UDP Server

```bash
strace -e trace=network ./build/udp_echo_server
```

**输出**：
```
socket(AF_INET, SOCK_DGRAM, IPPROTO_IP) = 3
bind(3, {sa_family=AF_INET, sin_port=htons(8080), sin_addr=inet_addr("0.0.0.0")}, 16) = 0
recvfrom(3, "hello\n", 1024, 0, {sa_family=AF_INET, sin_port=htons(12345),
          sin_addr=inet_addr("127.0.0.1")}, [16]) = 6
sendto(3, "hello\n", 6, 0, {sa_family=AF_INET, sin_port=htons(12345),
        sin_addr=inet_addr("127.0.0.1")}, 16) = 6
```

**关键观察**：
1. 没有 listen/accept：UDP 直接 bind 后就能 recvfrom
2. recvfrom 拿到 client 地址：`sin_port=htons(12345)`（内核分配的临时端口）
3. sendto 用同样的地址回包：实现 echo
4. 没有三次握手：第一个 recvfrom 就是数据

### UDP Client

```bash
strace -e trace=network ./build/udp_echo_client
```

**输出**：
```
socket(AF_INET, SOCK_DGRAM, IPPROTO_IP) = 3
sendto(3, "hello\n", 6, 0, {sa_family=AF_INET, sin_port=htons(8080),
        sin_addr=inet_addr("127.0.0.1")}, 16) = 6
recvfrom(3, "hello\n", 1023, 0, NULL, NULL) = 6
```

**关键观察**：
1. 没有 connect：直接 sendto
2. sendto 指定 server 地址：127.0.0.1:8080
3. recvfrom 的 src_addr 传 NULL：client 不关心 server 是谁

---

## 7. UDP 的"连接"概念（可选 connect）

UDP 虽然是无连接的，但可以调用 connect()：

```c
connect(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr));
```

**调用 connect 后的变化**：
- 可以用 send/recv 代替 sendto/recvfrom（不需要每次指定地址）
- 内核会过滤：只接收来自 connect 目标的数据报
- 但内核不维护连接状态：没有三次握手，没有确认

**典型用法**：
- 周期性上报：先 connect，然后循环 send/recv（代码更简洁）
- 多 server 切换：disconnect 后 connect 新的 server

**注意**：
- connect UDP socket 后，仍然可以用 sendto 发往其他地址（覆盖 connect 的目标）
- UDP connect 不会阻塞（没有握手）

---

## 8. UDP 数据报边界

**TCP 是字节流，没有消息边界**：
- 发送方 `send("hello")` + `send("world")`
- 接收方可能 `recv("helloworld")` 或 `recv("hel")` + `recv("loworld")`

**UDP 是数据报，有消息边界**：
- 发送方 `sendto("hello")` + `sendto("world")`
- 接收方一定 `recvfrom("hello")` + `recvfrom("world")`（如果不丢包）

**应用层影响**：
- TCP 需要自己处理粘包/拆包（加长度前缀或分隔符）
- UDP 不需要，一次 sendto 对应一次 recvfrom
- 但 UDP 有包大小限制（通常 65535 字节，实际受 MTU 限制）

---

## 9. UDP 的不可靠性

UDP 可能丢包、乱序、重复，应用层需要自己处理：

**丢包**：
- 网络拥塞、路由错误、缓冲区满
- 应用层对策：超时重传、序号确认

**乱序**：
- 不同数据报走不同路径，到达顺序不同
- 应用层对策：序号排序

**重复**：
- 重传导致重复
- 应用层对策：去重（序号 + 缓存）

**典型场景**：
- DNS：单次查询，丢了就重试（简单）
- 视频流：丢了就丢，不重传（实时性优先）
- 车载上报：加序号 + ACK，保证可靠性（类似 TCP）

---

## 10. M3 踩坑记录

**坑 1：变量名混淆（socket vs sockfd）**
- 现象：编译报错 "expected expression before 'struct'"
- 原因：把变量 sockfd 误写成函数名 socket
- 解决：仔细检查变量名，socket 是函数，sockfd 是变量

**坑 2：struct sockaddr 拼写错误**
- 现象：编译报错 "unknown type name 'socketaddr'"
- 原因：写成 `struct socketaddr`，正确是 `struct sockaddr`
- 解决：记住是 sock + addr，不是 socket + addr

**坑 3：client_addr_len 没在循环内重置**
- 现象：第二个 client 的地址信息错误（端口号不对）
- 原因：recvfrom 会修改 client_addr_len，下次循环时值不对
- 解决：每次循环开始都重置 `client_addr_len = sizeof(client_addr)`

**坑 4：recvfrom 返回 -1 没检查**
- 现象：sendto 发送了巨量数据（len 变成无符号大数）
- 原因：recvfrom 返回 -1（被信号打断），直接传给 sendto 的 len 参数
- 解决：检查 `n < 0`，处理 EINTR 或其他错误

**坑 5：recvfrom 的 len 参数用 BUF_SIZE 而不是 BUF_SIZE - 1**
- 现象：`buf[n] = '\0'` 越界访问
- 原因：如果 server 回了 1024 字节，`buf[1024]` 越界
- 解决：recvfrom 的 len 用 `BUF_SIZE - 1`，留一个字节给 `'\0'`

---

## 11. M3 验收清单

- [x] UDP socket 创建：`socket(AF_INET, SOCK_DGRAM, 0)`
- [x] server bind：监听所有网卡（INADDR_ANY）
- [x] sendto/recvfrom：无 connect/accept，直接收发
- [x] client_addr_len 循环内重置
- [x] recvfrom 返回值检查（n < 0 处理）
- [x] 数据报边界：一次 sendto 对应一次 recvfrom
- [x] strace 验证：能看到完整的一问一答序列
- [x] 对比 TCP：理解"无连接"语义

---

## 12. UDP 在车载场景的应用

根据 capstone-project.md，UDP 适合以下车载场景：

1. **周期性心跳上报**
   - 车机每 5 秒发一次状态包（温度、GPS、电量）
   - 丢了就丢了，下一个包会覆盖
   - 用 UDP 而不是 TCP：减少连接管理开销

2. **诊断工具广播**
   - 诊断工具发送广播包，所有 ECU 都能收到
   - UDP 支持广播（broadcast），TCP 不支持

3. **实时视频流**
   - 车载摄像头视频上传
   - 丢了就丢，不重传（实时性优先）
   - 应用层加 FEC（前向纠错）或丢帧处理

4. **同主机 daemon 通信（备选 UDS）**
   - 如果同主机，UDS（Unix Domain Socket）更快
   - 但 UDP 也能用，跨平台性更好

---

## 13. 下一步：M4 模块化重构

M1-M3 完成了 TCP/UDP 的 echo server/client，代码有很多重复：
- socket/bind/listen/accept 的初始化逻辑
- 错误处理（EINTR、partial I/O）
- 命令行参数解析

M4 要把这些公共逻辑抽成 socket_lib：
- `accept_loop()`：封装 server 的 accept 循环
- `conn_handler_t`：函数指针接口，处理每个连接
- 复用 M1-M3 的代码，为 Week 7 epoll-on-socket 和 Week 8 综合项目准备

---

**M3 完成时间**：2026-08-24
