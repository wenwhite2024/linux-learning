# Week 8 学习报告

## 1. 完成的功能清单

| 阶段 | 目标 | 完成情况 |
|------|------|----------|
| Stage 1 | 基于 epoll 的 TCP 并发服务器 | 完成：支持多客户端接入、边缘触发（ET）、优雅关闭 |
| Stage 2 | 文本协议解析与命令处理 | 完成：`GET_TEMP`、`GET_STATUS`、`DIAG`、`SET_INTERVAL`、`QUIT`、错误处理 |
| Stage 3 | 温度采集后台线程 | 完成：独立线程模拟温度变化，支持动态调整采样间隔 |
| Stage 4 | 诊断模块 | 完成：独立 `diagnostic.c/h`，输出 `DIAG CPU:OK MEM:OK TEMP:OK/OK NET:OK/WARN` |
| Stage 5 | 工程化与测试 | 完成：日志模块、配置文件读取、单元测试、集成测试脚本 |

新增/修改文件概览：

- `src/server.c` / `include/server.h`：epoll 服务器主逻辑
- `src/protocol.c` / `include/protocol.h`：协议解析与命令分发
- `src/temperature.c` / `include/temperature.h`：温度采集线程
- `src/diagnostic.c` / `include/diagnostic.h`：诊断信息生成
- `src/logger.c` / `include/logger.h`：日志模块（控制台 + 文件）
- `src/config.c` / `include/config.h`：配置文件解析
- `src/main.c`：程序入口、信号处理
- `test/test_protocol.c`：协议单元测试
- `test/verify_week8.sh`：一键构建与集成验证脚本
- `config/server.conf`：运行配置

---

## 2. 关键代码设计说明

### 2.1 epoll + LT 模式

服务器使用 `epoll_create1` 创建 epoll 实例，监听套接字和客户端套接字均设置为非阻塞，并以默认的 `EPOLLIN` 水平触发（LT）模式监听可读事件。

```c
struct epoll_event ev = {
    .events = EPOLLIN,
    .data.fd = client_fd,
};
epoll_ctl(epfd, EPOLL_CTL_ADD, client_fd, &ev);
```

在 LT 模式下，只要 fd 仍有未读数据，`epoll_wait` 就会持续返回该 fd 的可读事件，因此事件处理函数中每次只需 `recv` 一次，把已到达的数据追加到缓冲区后解析命令即可，剩余半包留待下次事件触发时继续读取。

每个 fd 对应一个 `client_state_t` 缓冲区，用于解决 TCP 流式传输中的**半包**与**粘包**问题。

### 2.2 协议解析

`parse_command` 从缓冲区中提取以 `\n` 结尾的完整命令，支持 telnet 发送的 `\r\n`，并将命令长度与缓冲区大小比较，防止超长命令导致溢出。

```c
int parse_command(const char *buf, int len, char *cmd, int cmd_size);
```

### 2.3 温度采集线程

温度工作线程与主线程通过 `pthread_mutex_t` 共享 `temp_state_t`，包含当前温度与采样间隔。线程每 `interval_ms` 更新一次温度，并有 5% 概率模拟异常值。

### 2.4 日志模块

`logger.c` 提供线程安全的日志输出，统一格式为：

```
[2026-09-05 21:44:49] [INFO] temperature worker started, interval=1000ms
```

日志同时输出到控制台（stderr）与配置文件中指定的 `log_file`。日志文件路径通过 `config/server.conf` 中的 `log_file` 配置。

---

## 3. 调试过程中的问题与解决

### 3.1 telnet 发送 `\r\n` 导致命令识别失败

**现象**：Windows telnet 客户端发送 `GET_TEMP\r\n`，服务器只去掉 `\n`，命令末尾残留 `\r`，返回 `ERR UNKNOWN_CMD`。

**解决**：在 `parse_command` 中识别到 `\n` 后，再检查命令最后一个字符是否为 `\r`，若是则截断。

```c
if (actual_len > 0 && buf[actual_len - 1] == '\r') {
    actual_len--;
}
```

### 3.2 `epoll_ctl(EPOLL_CTL_DEL)` 在 `close(fd)` 之后调用

**现象**：`strace` 显示 `epoll_ctl(DEL)` 返回 `EBADF`。

**解决**：调整顺序，先 `epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL)`，再 `close(fd)`。

### 3.3 QUIT 后仍对关闭的 fd 调用 `recv`

**现象**：客户端发送 `QUIT` 后，服务器关闭 fd，但外层 `while(1)` 继续 `recv`，产生 `EBADF` 错误日志。

**解决**：增加 `stop_reading` 标志，在 `QUIT` 处理后跳出外层读取循环。

### 3.4 DIAG 输出格式不统一

**现象**：诊断输出格式中途被改为 `DIAG CPU: OK, MEM: OK, ...`，与协议约定和测试用例不匹配。

**解决**：恢复为标准格式 `DIAG CPU:%s MEM:%s TEMP:%s NET:%s\n`。

---

## 4. 自测结果

### 4.1 单元测试

```bash
cmake --build build && ./build/test_protocol
```

结果：

```
[PASS] parse GET_TEMP
[PASS] parse QUIT with \r\n
[PASS] partial packet returns 0
[PASS] sticky packet first cmd
[PASS] sticky packet second cmd
[PASS] over-long command returns error
[PASS] handle GET_TEMP
[PASS] handle QUIT
[PASS] handle GET_STATUS
[PASS] handle UNKNOWN
[PASS] handle SET_INTERVAL
[PASS] handle SET_INTERVAL invalid
[PASS] handle DIAG format
[PASS] handle DIAG NET:WARN

=== Result: 14 passed, 0 failed ===
```

### 4.2 集成测试

```bash
bash test/verify_week8.sh
```

结果：

- 构建成功
- 单元测试通过
- 通过 `nc` 对 `GET_STATUS`、`GET_TEMP`、`DIAG`、`SET_INTERVAL`、未知命令、`QUIT` 完成端到端验证，全部通过

### 4.3 手动验证

```bash
./build/server config/server.conf
```

使用 telnet 连接 `127.0.0.1:8080`，可正常交互：

```
GET_TEMP
TEMP 25.0
DIAG
DIAG CPU:OK MEM:OK TEMP:OK NET:OK
SET_INTERVAL 500
OK INTERVAL 500
QUIT
BYE
```

---

## 5. 后续优化方向

1. **Partial send 处理**：当前 `send` 为一次性写入，若内核发送缓冲区不足可能产生 `EAGAIN`，应实现循环发送或结合 `EPOLLOUT`。
2. **更完善的错误码**：将命令错误细分为 `ERR_INVALID_PARAM`、`ERR_INTERNAL` 等。
3. **日志轮转**：当前日志持续追加，可加入按大小/日期切分机制。
4. **配置热加载**：支持在运行期间通过信号（如 `SIGHUP`）重新读取 `server.conf`。
5. **多客户端压力测试**：使用 `ab` 或自写并发客户端验证 100+ 连接场景下的稳定性。
6. **内存与 fd 泄漏检查**：使用 Valgrind 或 AddressSanitizer 做最终验证。
