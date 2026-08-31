# Day 4 实战报告：基于 epoll 的高性能 TCP Echo Server

## 一、 核心目标与任务概述
Day 4 的核心任务是完成从传统阻塞网络模型向 I/O 多路复用模型的跨越。通过将 Week 6 编写的传统 TCP 服务器改造为基于 `epoll` 的并发服务器，深入理解事件驱动架构，并掌握处理海量并发连接的核心 API 与底层机制。

**核心改造点：**
1. 使用 `epoll_create1` 创建事件监控中心。
2. 将监听套接字（`listen_fd`）注册到 `epoll` 的兴趣列表（Interest List）中。
3. 通过 `epoll_wait` 构建核心事件循环。
4. 动态管理连接：新连接触发 `accept` 并加入 `epoll`，断开连接触发 `epoll_ctl(DEL)` 与 `close`。
5. 完美处理非阻塞 I/O 下的部分读写（Partial recv/send）与异常断开。

## 二、 核心代码架构与逻辑解析

本次实现的 `epoll_tcp_server.c` 采用了经典的单线程 Reactor 模型，代码结构清晰，分为初始化、事件循环、连接管理、数据处理四个阶段。

### 1. 监听与客户端事件的分发机制
在 `epoll_wait` 返回就绪事件后，通过 `fd == server_fd` 进行业务分发：
*   **`listen_fd` 触发 `EPOLLIN`**：代表 TCP 全连接队列（Accept Queue）中有新连接。此时调用 `accept()` 获取 `client_fd`，并**必须**将其设置为非阻塞（`O_NONBLOCK`），随后以 `EPOLLIN | EPOLLET`（边缘触发模式）加入 `epoll` 监控。
*   **`client_fd` 触发 `EPOLLIN`**：代表客户端发送了业务数据。进入 `while(1)` 循环，持续调用 `recv()` 读取数据，直到返回 `-1` 且 `errno == EAGAIN`，彻底榨干内核接收缓冲区。

### 2. 严密的资源清理与异常处理
在 ET 模式下，网络异常的处理尤为关键：
*   **正常断开**：当 `recv()` 返回 `0` 时，说明对端发送了 FIN 包（四次挥手）。此时需调用 `epoll_ctl(EPOLL_CTL_DEL)` 移除红黑树节点，并 `close(fd)` 释放资源。
*   **异常断开**：当 `recv()` 返回 `-1` 且 `errno != EAGAIN && errno != EINTR` 时（例如客户端被强杀导致 RST），同样需要执行严格的清理逻辑，防止文件描述符泄漏。

## 三、 底层原理深度剖析

### 1. 两种“可读（EPOLLIN）”的本质区别
在 `epoll` 机制中，`EPOLLIN` 是一个抽象的 I/O 就绪事件，但在 TCP 协议栈中，它对应着两种完全不同的内核状态：
*   **`listen_fd` 可读**：本质是**状态变化**。当客户端完成三次握手，内核将连接放入全连接队列，触发 `epoll` 回调。此时并没有业务数据，而是提示应用程序调用 `accept()` 提取连接。
*   **`client_fd` 可读**：本质是**数据到达**。TCP 协议栈将网络报文重组后放入该 Socket 的接收缓冲区，提示应用程序调用 `recv()` 提取数据。

### 2. TCP 全连接队列与 epoll 的联动
`epoll` 监控 `listen_fd`，实际上是在监控**全连接队列（Accept Queue）**。当队列从空变为非空时，`epoll` 被唤醒。如果应用程序处理 `accept()` 的速度过慢，导致队列达到 `listen(backlog)` 的上限，新到达的握手完成连接将被内核直接丢弃（或发送 RST），引发客户端 `Connection reset by peer` 错误。这也是为什么 `listen_fd` 推荐使用 LT（水平触发）模式，以确保高并发下队列能被彻底清空。

## 四、 实战测试与 strace 验证

### 1. 并发服务能力验证
通过开启 3 个以上的终端运行 `tcp_echo_client`，验证了服务器的并发能力。测试结果显示，多个客户端可以同时建立连接并交互数据，互不阻塞。即使某个客户端长时间无输入，其他客户端依然能秒级响应，彻底打破了传统阻塞模型“一客一线程”或“排队处理”的瓶颈。

### 2. strace 系统调用追踪
使用 `strace -e trace=epoll_create1,epoll_ctl,epoll_wait,accept,recv,send ./epoll_tcp_server` 对运行中的服务进行追踪，完美印证了事件驱动的生命周期：
*   **启动期**：仅出现 `epoll_create1` 和一次 `epoll_ctl(ADD, listen_fd)`。
*   **连接期**：客户端连入时，依次出现 `accept` 和 `epoll_ctl(ADD, client_fd)`。
*   **交互期**：数据收发阶段，仅有高频的 `recv` 和 `send`，无多余的 `epoll_wait` 唤醒开销。
*   **断开期**：客户端退出时，精准捕获 `epoll_ctl(DEL, client_fd)` 和 `close`，无资源泄漏。

## 五、 实践心得与避坑指南
1.  **ET 模式的铁律**：在边缘触发模式下，`read/recv` 必须包裹在 `while(1)` 循环中，且必须以 `EAGAIN` 作为 `break` 退出的唯一合法条件。若误用 `continue`，会导致程序陷入死循环疯狂占用 CPU。
2.  **端口复用（SO_REUSEADDR）**：在服务器开发中必须设置此选项，否则在服务端异常退出或重启时，会因大量处于 `TIME_WAIT` 状态的连接导致 `bind: Address already in use` 错误。
3.  **进程挂起与端口占用**：在终端中使用 `Ctrl+Z` 仅会挂起进程（Suspend）而不会释放端口。再次启动服务前，需使用 `fg` 恢复并 `Ctrl+C` 退出，或使用 `kill` 命令彻底终止进程。

