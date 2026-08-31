# Week 7 — epoll on Socket (IO 多路复用)

> 分支：`feat/week7-epoll-socket`（从 `feat/week6-socket` 拉新分支）
> 前置：Week 3 (epoll + fork) ✅，Week 6 (socket TCP/UDP) ✅

## 为什么 epoll on Socket 是 Week 6 之后的下一步

Week 6 你写的 `tcp_multi_server` 是**串行**的：accept 一个 client，阻塞在 recv 循环，服务完才能 accept 下一个。这意味着：

- Client A 连着但不发数据 → Server 卡死，Client B/C/D 全在排队
- 10 个 client 同时连 → 只能一个一个服务，延迟线性增长
- 实际生产环境完全不可用

Week 7 的目标是把 Week 6 的阻塞模型升级成 **epoll 事件驱动模型**：

- 单线程同时管理多个连接
- 哪个 fd 有数据就处理哪个，没数据的 fd 不阻塞
- 参考 nginx/redis 的核心架构（epoll + 非阻塞 IO + 事件循环）

这也是 Week 3 学的 epoll 的**实战升级版**：Week 3 监控的是本地文件 fd，Week 7 监控的是**网络 socket fd**。

## 5 天学习计划

### Day 1：阻塞 vs 非阻塞

**核心概念**：
- `O_NONBLOCK` 标志
- `EAGAIN` / `EWOULDBLOCK` 错误码
- 非阻塞 `recv()` 没数据时立即返回 -1，而不是等待

**实践任务**：
1. 写一个 `nonblock_demo.c`：
   - 创建 TCP socket，设置 `O_NONBLOCK`
   - 尝试 `recv()`，观察 `EAGAIN` 行为
   - 用 `fcntl()` 切换阻塞/非阻塞模式
2. 用 `strace -e trace=read,write` 观察非阻塞 IO 的 syscall 序列
3. 写报告 `reports/day1_nonblock.txt`

**验收标准**：
- 能解释为什么非阻塞 `recv()` 没数据时返回 -1 而不是等待
- 能用 `fcntl()` 设置/清除 `O_NONBLOCK`
- 能处理 `EAGAIN` 错误码

---

### Day 2：select / poll（概念理解）

**目标**：知道 select/poll 解决什么问题，以及为什么 epoll 更好。

**核心概念**：
- `select()` 和 `poll()` 的基本用法
- fd_set 和 pollfd 数组
- 超时机制
- 性能瓶颈：O(n) 遍历 fd 集合

**实践任务**：
1. 读 `select()` 和 `poll()` 的 man page，理解参数和返回值
2. 不要求写完整代码，但要能画出 select/poll 的调用流程
3. 对比 select/poll/epoll 的优劣
4. 写报告 `reports/day2_select_poll.txt`

**验收标准**：
- 能说出 select/poll 的核心问题（fd_set 大小限制、O(n) 遍历）
- 能解释为什么 epoll 用红黑树 + 就绪链表解决这些问题

---

### Day 3：epoll 核心 API

**核心概念**：
- `epoll_create()` / `epoll_create1()`
- `epoll_ctl()`：ADD / MOD / DEL
- `epoll_wait()`：等待事件
- interest list（红黑树）vs ready list（就绪链表）
- LT（Level Triggered）vs ET（Edge Triggered）

**实践任务**：
1. 写一个 `epoll_stdin_demo.c`：
   - 用 epoll 监控 stdin，有输入时打印
   - 对比阻塞 read 和 epoll_wait 的区别
2. 理解 LT vs ET 的差异：
   - LT：默认模式，有数据就通知
   - ET：只通知一次，必须循环 read 到 EAGAIN
3. 写报告 `reports/day3_epoll_api.txt`

**验收标准**：
- 能画出 epoll 的 interest list 和 ready list
- 能解释 LT vs ET 的区别
- 能用 `epoll_ctl()` 添加/删除 fd

---

### Day 4：epoll TCP Server（核心实践）

**这是本周最重要的任务**。

**目标**：把 Week 6 的 `tcp_multi_server` 改造成 `epoll_tcp_server`。

**核心改造点**：
1. 用 `epoll_create()` 创建 epoll 实例
2. 用 `epoll_ctl()` 把 listen_fd 加入 interest list
3. 用 `epoll_wait()` 等待事件
4. 如果 listen_fd 可读 → `accept()` 新连接，把 client_fd 加入 epoll
5. 如果 client_fd 可读 → `recv()` + `send()`（echo 逻辑）
6. 如果 client_fd 断开 → `epoll_ctl(DEL)` + `close()`

**实践任务**：
1. 写 `epoll_tcp_server.c`，复用 Week 6 的 `tcp_echo_client.c` 测试
2. 用 `strace -e trace=epoll_*` 观察 epoll syscall 序列
3. 测试多 client 同时连接，验证并发服务能力
4. 写报告 `reports/day4_epoll_server.txt`

**验收标准**：
- 单线程同时服务 3+ 个 client，无明显延迟
- 能处理 client 突然断开（EPOLLHUP / recv 返回 0）
- 能处理 partial recv/send
- strace 能看到完整的 epoll 事件循环

---

### Day 5：故障与边界测试

**目标**：刻意测试各种边界情况，确保 server 健壮。

**测试场景**：
1. **client 突然断开**（Ctrl+C）：server 能否检测到并清理 fd？
2. **多 client 同时发送**：3 个 client 同时发数据，server 能否轮流处理？
3. **partial recv**：client 发 10KB 数据，server 能否正确处理？
4. **partial send**：server 回显 10KB 数据，能否全部发送？
5. **EAGAIN 处理**：非阻塞模式下，recv/send 返回 EAGAIN 时能否正确重试？
6. **EINTR 处理**：server 收到 SIGINT，epoll_wait 返回 -1 时能否继续？
7. **server 关闭**：Ctrl+C 后，所有 fd 是否正确关闭？
8. **fd 泄漏检测**：用 `lsof -p <pid>` 检查 fd 数量

**实践任务**：
1. 写测试脚本 `test/verify_week7.sh`，自动化上述场景
2. 修复发现的所有 bug
3. 写报告 `reports/day5_edge_cases.txt`

**验收标准**：
- 所有边界场景都能正确处理
- 无 fd 泄漏
- server 能稳定运行 10+ 分钟

---

## 目录结构

```
week7-epoll-socket/
├── src/
│   ├── nonblock_demo.c        # Day 1: 非阻塞 IO 演示
│   ├── epoll_stdin_demo.c     # Day 3: epoll 监控 stdin
│   ├── epoll_tcp_server.c     # Day 4: epoll TCP server（核心）
│   └── tcp_echo_client.c      # 复用 Week 6 的 client
├── reports/
│   ├── day1_nonblock.txt
│   ├── day2_select_poll.txt
│   ├── day3_epoll_api.txt
│   ├── day4_epoll_server.txt
│   └── day5_edge_cases.txt
├── test/
│   └── verify_week7.sh        # Day 5: 自动化测试脚本
├── CMakeLists.txt
└── README.md
```

---

## CMakeLists 配置

```cmake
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
```

---

## 与 Week 6 的关系

Week 6 的 `tcp_multi_server` 是**串行阻塞模型**：
```c
while (1) {
    int client_fd = accept(listen_fd, NULL, NULL);  // 阻塞
    while (1) {
        recv(client_fd, buf, ...);  // 阻塞
        send(client_fd, buf, ...);  // 阻塞
    }
    close(client_fd);
}
```

Week 7 的 `epoll_tcp_server` 是**事件驱动模型**：
```c
int epoll_fd = epoll_create1(0);
epoll_ctl(epoll_fd, EPOLL_CTL_ADD, listen_fd, &event);

while (1) {
    int n = epoll_wait(epoll_fd, events, MAX_EVENTS, -1);
    for (int i = 0; i < n; i++) {
        if (events[i].data.fd == listen_fd) {
            int client_fd = accept(listen_fd, NULL, NULL);
            epoll_ctl(epoll_fd, EPOLL_CTL_ADD, client_fd, &event);
        } else {
            recv(events[i].data.fd, buf, ...);
            send(events[i].data.fd, buf, ...);
        }
    }
}
```

**关键区别**：
- Week 6：一个 client 阻塞整个 server
- Week 7：单线程同时管理多个连接，哪个 fd 有数据就处理哪个

---

## 与 Capstone 的对应

| 程序 | Capstone 角色 |
|------|---------------|
| `epoll_tcp_server` (Day 4) | Week 8 综合项目的**接入层**：接收多个车机/诊断工具的 TCP 连接 |
| 非阻塞 IO (Day 1) | Week 8 的**高并发基础**：避免单个慢连接阻塞整个 server |
| epoll 事件循环 (Day 3-4) | Week 8 的**核心架构**：epoll + pthread 混合模型 |

---

## 常见陷阱

### 非阻塞 IO
- **EAGAIN vs EWOULDBLOCK**：Linux 上两者相同，但 POSIX 允许不同，建议都处理
- **fcntl() 返回值**：设置 `O_NONBLOCK` 失败时返回 -1，必须检查
- **非阻塞 accept**：如果没有新连接，`accept()` 返回 -1 `EAGAIN`，不要 perror

### epoll
- **epoll_ctl 的 event 结构体**：必须初始化 `events` 字段（EPOLLIN / EPOLLOUT）
- **ET 模式必须循环 read**：直到返回 `EAGAIN`，否则会丢失数据
- **LT 模式可以只 read 一次**：但建议也循环 read，避免缓冲区满
- **epoll_wait 的 timeout**：-1 表示永久等待，0 表示立即返回，>0 表示毫秒
- **fd 关闭前必须 epoll_ctl(DEL)**：否则 epoll 实例会持有无效 fd

### 边界情况
- **client 突然断开**：`recv()` 返回 0，必须 `epoll_ctl(DEL)` + `close()`
- **EPOLLHUP**：对端关闭连接，和 `recv() == 0` 等价
- **EPOLLERR**：socket 出错，必须清理 fd
- **EINTR**：`epoll_wait()` 被信号打断返回 -1，检查 `errno == EINTR` 后重试

---

## 验收标准

Week 7 整体退出标准（**你能独立做到**才算完成）：
- [ ] 能解释阻塞 vs 非阻塞 IO 的区别
- [ ] 能用 `fcntl()` 设置 `O_NONBLOCK`
- [ ] 能处理 `EAGAIN` / `EWOULDBLOCK`
- [ ] 能画出 epoll 的 interest list 和 ready list
- [ ] 能解释 LT vs ET 的区别
- [ ] 能用 `epoll_create()` / `epoll_ctl()` / `epoll_wait()` 写事件循环
- [ ] 能把 Week 6 的 `tcp_multi_server` 改造成 `epoll_tcp_server`
- [ ] 能处理 client 突然断开、partial I/O、EINTR 等边界情况
- [ ] 能用 `strace -e trace=epoll_*` 观察 epoll syscall 序列
- [ ] 能用 `lsof -p <pid>` 检查 fd 泄漏

---

## 调试命令速查

```bash
# 观察非阻塞 IO 的 syscall
strace -e trace=read,write ./build/nonblock_demo

# 观察 epoll syscall
strace -e trace=epoll_* ./build/epoll_tcp_server

# 检查 server 监听的端口
ss -tlnp | grep 8080

# 检查已建立的连接
ss -tnp | grep 8080

# 检查进程的 fd 数量（检测 fd 泄漏）
lsof -p <pid> | wc -l

# 实时监控 fd 变化
watch -n 1 "lsof -p <pid> | wc -l"
```

---

## 不是目标

- 不实现 UDP 的 epoll（UDP 无连接，epoll 优势不明显）
- 不实现线程池（Week 8 综合项目才需要）
- 不实现 HTTP 协议解析（Week 8 才需要）
- 不深入 epoll 内核实现（除非 debug 必需）
- 不做性能压测（Week 8 综合项目才需要）

---

## 时间节奏

- Day 1-3：概念 + 小 demo，每天 2-3 小时
- Day 4：核心实践，4-5 小时
- Day 5：边界测试，2-3 小时
- 总计约 **15-20 小时**，不机械 = 5 个日历天

**决定进度的不是"今天 Day 几"，是验收是否通过**。真卡住时（如 Day 4 的 epoll 事件循环写不出来），允许在同一天多花时间，**不要为了赶进度跳过**。
