# Week 6 — Socket (网络编程基础)

> 分支：`feat/week6-socket`（Week 6 练习用，从 `feat/week5-pthread` 拉新分支）
> 前置：Week 3 (epoll + fork) ✅，Week 4 (pipe / FIFO / signal / shm) ✅，Week 5 (pthread + 同步) ✅

## 为什么 Socket 是 pthread 之后的下一步

Week 3-5 我们学的都是**单台机器内**的执行流管理：fork（进程）、pthread（线程）、pipe/shm/signal（IPC）。

但 Linux 后台开发的另一个维度是**跨主机 / 跨进程边界的字节流**：

- 车机把温度数据上报到云端（TCP/UDP）
- 诊断工具通过以太网下指令给 ECU（TCP 长连接）
- 同主机内两个 daemon 也经常用 Unix Domain Socket 而不是 TCP（避免走协议栈、性能更好）
- Week 3 写的 epoll_watch 监控的是本地 fd；Week 6/7 把它升级成监控**网络 fd**

Socket 是 Linux 后台开发**和网络打交道的唯一 API**，也是 Week 8 综合项目和未来车载上报/诊断场景的基石。

## 能力里程碑（不按"天"机械切分）   

Week 6 的退出标准是**能力**，不是日历天数。下面 4 个 milestone 是**核心**（必须达到才能进 Week 7），剩下 2 个是**可选**（不阻塞 Week 7/8，看时间和需求回补）。

### 核心 milestone（Week 7 前必须达到）

| # | 程序 | 主题 | 关键 API |
|---|------|------|----------|
| **M1** | `tcp_echo_server` + `tcp_echo_client` | 单 client TCP echo（阻塞），完整走 `socket → bind → listen → accept → connect → send → recv → close` | `socket(AF_INET, SOCK_STREAM, 0)` `bind` `listen` `accept` `connect` `send` `recv` `close` |
| **M2** | `tcp_multi_server` | 多 client 串行 TCP echo：accept loop、partial recv/send、`SO_REUSEADDR`、`shutdown` vs `close` | `accept` loop、`setsockopt(SO_REUSEADDR)`、`shutdown(SHUT_RDWR)` |
| **M3** | `udp_echo` | UDP echo：sendto/recvfrom、无 connect/accept、对比 TCP 的"无连接"语义 | `socket(AF_INET, SOCK_DGRAM, 0)` `sendto` `recvfrom` |
| **M4** | `socket_lib`（模块化重构） | 把 M1-M3 的 server 重构：`accept_loop()` + `conn_handler_t` 函数指针接口，为 Week 7 epoll-on-socket 和 Week 8 综合项目准备 | 重构、函数指针、模块边界 |

### 可选 milestone（不阻塞 Week 7/8）

| # | 程序 | 主题 |
|---|------|------|
| M5 | `uds_echo` | AF_UNIX echo（同主机 daemon 通信，路径长度限制 + 文件权限） |
| M6 | `socket_options_demo` | `SO_REUSEADDR` / `SO_KEEPALIVE` / `SO_RCVTIMEO` 实战 + strace 对比 |

### 时间节奏（参考，非强制）

- 每个 milestone 约 1 个学习单元（3-5 小时投入）
- 总计 M1-M4 约 **4-6 个学习单元**，不机械 = 4-6 个日历天
- **决定进度的不是"今天 Milestone 几"，是验收是否通过**
- 真卡住时（如 M1 的 partial recv 处理不明白），允许在同一个 milestone 多花时间，**不要为了赶进度跳过**
- M5/M6 跳过不会影响 Week 7/8，需要时再回补

### 每个 milestone 跑完做的事

- `strace -e trace=network` 看一次完整 syscall 序列（你的硬性原则：先实测再下结论）
- `reports/m<N>_<topic>.txt` 记录：命令、输出、关键认知、踩坑
- 代码 review：错误处理、fd 泄漏、字节序、partial I/O、shutdown 语义

## 为什么是 TCP → UDP → UDS 这个顺序

| 协议 | 优先级 | 优势 | 局限 |
|------|--------|------|------|
| **TCP (SOCK_STREAM)** | 核心 M1-M2 | 可靠、有序、字节流；HTTP/SSH/数据库连接都基于它 | 要 listen/accept 维护连接状态；握手开销；TIME_WAIT |
| **UDP (SOCK_DGRAM)** | 核心 M3 | 无连接、单次 sendto/recvfrom；低延迟；适合小包上报 | 不可靠（丢、乱序、重复）；要自己加序号/重传；包大小限制 |
| **UDS (AF_UNIX)** | 可选 M5 | 同主机最快（不走协议栈）；文件系统权限天然隔离 | 路径长度限制（~108B）；不能跨主机 |

**先 TCP** 因为它是绝大多数服务端的主路径（accept/连接状态/字节流边界），概念多，先吃透。
**再 UDP** 因为它和 TCP 几乎是另一个范式（无连接、无 accept），对比着学反而清楚。
**UDS 放到可选** 是因为 Week 7/8 不会强依赖它；但 Week 8 综合项目如果做"同主机 daemon 通信"，UDS 是首选，临时回来补 1 个 demo 即可。

## 与之前几周的关系

```
Week 3: epoll + fork          → 多进程 + 文件事件
Week 4: pipe / FIFO / signal  → 同主机进程间通信
Week 5: pthread + 同步        → 同进程多执行流
Week 6: socket (TCP/UDP/UDS)  → 跨主机 + 同主机 socket 通信    ← 现在
Week 7: 非阻塞 + select/poll/epoll on socket → IO 多路复用原理
Week 8: 综合项目               → epoll + pthread + IPC + socket + File I/O 串起来
```

到 Week 8 时，本周写的 echo server 会变成"**接受远程客户端连接的接入层**"，配合 Week 3 的 epoll + Week 5 的 pthread，做成"epoll accept + pthread 处理每个连接"的混合架构（参考 nginx / redis 早期模型）。

## 与 Capstone 的对应

参考 `../capstone-project.md`。

| 程序 | Capstone 角色 |
|------|---------------|
| `tcp_echo_server` (M1) | 车载温度上报服务的**接入层**：接收云端/诊断工具的 TCP 连接 |
| `tcp_multi_server` (M2) | 多客户端并发接入（Week 8 + pthread/epoll 升级） |
| `udp_echo` (M3) | 周期性 UDP 心跳 / 小包上报（车机 → 云端） |
| `socket_lib` (M4) | Week 8 综合项目**直接复用**的接入层模块（accept_loop + conn_handler 接口） |
| `uds_echo` (M5, 可选) | 同主机内主进程 ↔ 诊断 daemon 通信（替代 FIFO，更快、更安全） |

## 边界 / 易踩坑（先把避坑清单写在这里）

### 通用
- **字节序**：port 用 `htons` / `ntohs`，addr 用 `htonl` / `ntohl`。混用 = 永远 bind 失败。IPv4 地址常用 `inet_pton` / `inet_ntop`，**别用**被废弃的 `inet_aton` / `inet_addr`
- **`struct sockaddr_in` 初始化前必须 `memset`**：sin_zero 残留会导致奇怪行为
- **返回值检查**：`socket` / `bind` / `listen` / `accept` / `connect` 都返回 `-1` on error，**不是 0**
- **`close` 失败处理**：被 signal 打断会返回 `-1 EINTR`，重试或忽略要看场景
- **`errno` 用之前要存**：`fprintf(stderr, ...)`, `printf` 之类的都可能改 errno

### TCP 专属
- **listen 的 backlog 是 hint，不是承诺**：内核会调整，最终看 `/proc/sys/net/core/somaxconn`
- **`SO_REUSEADDR` 必须设**（M2 重点）：服务器重启时 TIME_WAIT 会让你 bind 失败 1-2 分钟
- **partial recv**：`recv` 返回 < 你请求的长度是**正常**，不一定是错误。要循环读到 0（EOF）或 -1
- **partial send**：同理，`send` 可能只发一半，大消息必须循环
- **shutdown vs close**：`shutdown(SHUT_WR)` 是 TCP 半关闭（发 FIN 但还能读），常用于 HTTP keep-alive；`close` 把 fd 关掉，引用计数到 0 才真正关连接
- **accept 返回的 fd 必须独立 close**：accept 出来的是新 fd，**不是 listen fd**
- **EINTR 处理**：`accept` / `recv` 阻塞时被信号打断会返回 -1 EINTR；要么重试，要么用 `SA_RESTART`

### UDP 专属
- **UDP 包大小限制**：`SO_SNDBUF` / `SO_RCVBUF` 默认 200K 左右；超了分包或丢
- **UDP "连接"概念**：`connect` UDP socket 后可以用 `send`/`recv`（不带地址），不 connect 只能用 `sendto`/`recvfrom`。**不影响是否真"连接"**——内核不维护状态
- **UDP recvfrom 拿不到客户端 IP/端口就难做回包**：必须每次 `recvfrom` 都拿到 `peer_addr`

### UDS 专属
- **路径长度限制**：`sun_path` 108 字节（含 `\0`），长路径直接 `EINVAL`
- **遗留 socket 文件**：程序退出如果没 `unlink`，下次 bind 失败 `EADDRINUSE`。建议 `bind` 前 `unlink`
- **文件权限**：`bind(unix_path)` 的权限受 umask 影响，daemon 通常 0666 减 umask

### 调试相关（沿用你的硬性反馈原则）
- **`strace -e trace=network`**：只看 socket 相关的 syscall，过滤噪音
- **`ss -tlnp`**：看本地 listening socket + 进程归属
- **`ss -tnp`**：看已建立连接的 TCP socket
- **`netstat -an`**：备用工具，但信息不如 ss 全
- **TIME_WAIT 排查**：`ss -tan state time-wait | grep <port>`

## 验收标准

每个程序至少：
1. `cmake --build build` 编译干净（`-Wall -Wextra` 无 warning）
2. 跑出预期输出（参考各文件头注释的"测试"段）
3. `strace -e trace=network` 验证关键 syscall 序列（**先实测再下结论**）
4. `reports/m<N>_<topic>.txt` 记录：命令、输出、关键认知、踩坑
5. 代码 review 检查：错误处理、fd 泄漏、字节序、partial I/O、shutdown 语义

Week 6 整体退出标准（**你能独立做到**才算完成）：
- [ ] 关掉所有参考，30 分钟内手写一个 TCP echo server（处理 EINTR、partial recv、对端关闭）
- [ ] 能讲清楚 `accept` 出来的 fd 和 `listen` fd 的关系
- [ ] 能讲清楚 TCP 和 UDP 在 `connect`、`sendto`、`recvfrom` 上的语义差异
- [ ] 能用 `SO_REUSEADDR` 解决服务器重启 bind 失败的问题
- [ ] 能用 `strace -e trace=network` 看一个 echo 完整一次往返的 syscall

## 工具配置

### CMakeLists 选项（按 milestone 演进，不一次性写完）

**M1-M3 阶段**：独立 executable，互不依赖
```cmake
cmake_minimum_required(VERSION 3.10)
project(cy_socket C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# M1: TCP 单 client
add_executable(tcp_echo_server src/tcp_echo_server.c)
add_executable(tcp_echo_client src/tcp_echo_client.c)
# M2: TCP 多 client
add_executable(tcp_multi_client src/tcp_multi_client.c)
# M3: UDP
add_executable(udp_echo src/udp_echo.c)

# 全部统一输出到 build/
set_target_properties(${ALL_TARGETS} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
```

**M4 完成重构后**：抽出 `socket_lib`，M1-M3 改为链接库
```cmake
# M4: socket_lib（accept_loop + conn_handler 接口）
add_library(socket_lib STATIC src/socket_lib.c)
target_include_directories(socket_lib PUBLIC include)

# M1-M3 改为链接 socket_lib
add_executable(tcp_echo_server src/tcp_echo_server.c)
target_link_libraries(tcp_echo_server socket_lib)
add_executable(tcp_echo_client src/tcp_echo_client.c)
target_link_libraries(tcp_echo_client socket_lib)
add_executable(tcp_multi_client src/tcp_multi_client.c)
target_link_libraries(tcp_multi_client socket_lib)
add_executable(udp_echo src/udp_echo.c)
target_link_libraries(udp_echo socket_lib)
```

**可选 M5/M6 完成时**：追加 target
```cmake
# M5: UDS
add_executable(uds_echo src/uds_echo.c)
target_link_libraries(uds_echo socket_lib)
# M6: socket options demo
add_executable(socket_options_demo src/socket_options_demo.c)
```

### 推荐用法
```bash
cmake -B build -S .
cmake --build build

# 跑功能（两个终端）
./build/tcp_echo_server 8888        # 终端 A
./build/tcp_echo_client 127.0.0.1 8888  # 终端 B

# strace 验证
strace -e trace=network ./build/tcp_echo_server 8882

# 排查监听/连接
ss -tlnp | grep 8888
ss -tnp | grep 8888
```

### 调试命令速查
```bash
# 看进程在哪些端口 listen
ss -tlnp

# 看已建立的 TCP 连接（含本端/对端地址）
ss -tnp

# 看 TIME_WAIT 数量（服务器重启前排查）
ss -tan state time-wait | wc -l

# 客户端连不上的快速排查
ss -tlnp | grep <port>            # server 真的在 listen 吗？
strace -e trace=connect ./client    # 客户端真的发 connect 了吗？
```

## 与学校课程的协同

大三上「Linux 应用编程」32 课时（socket 是这门课的重点章节之一）要到 9 月初开学后才开课。

暑假自学阶段策略：
- **当前暑假（8 月）**：靠尚硅谷视频课作为知识导入 + AI 查漏补缺（你已经定的输入方式）
- **9 月开学后**：学校讲 socket 时，对照你 `week6-socket/` 里**已经写过的版本**，看学校讲的角度和你自己写的差异，补充你遗漏的细节
- **不要等到开学再学 socket**：开学后那门课进度很紧，等学校讲完再补会拖慢 Week 7/8 的综合项目

目标：Week 6 结束时你的 `week6-socket/` 是**独立于学校课的完整 socket 工程**，开学后可以直接拿这份当复习底稿。

## 不是目标

- 不实现完整 HTTP server / 客户端（HTTP 是 Week 7/8 综合项目范围）
- 不深入 TCP 协议栈源码（除非 debug 必需）
- 不做 raw socket / packet socket（普通应用用不到）
- 不深入 `select` / `poll` / `epoll` on socket（那是 Week 7）
- 不做 TLS / SSL（应用层加密不在路线图）
- 不实现线程池 / 连接池（Capstone 阶段才需要）
