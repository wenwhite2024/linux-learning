# Week 8 学习报告

## 1. 完成的功能清单

| 阶段 | 目标 | 完成情况 |
|------|------|----------|
| Stage 1 | 基于 epoll 的 TCP 并发服务器 | 完成：支持多客户端接入、水平触发（LT）、优雅关闭 |
| Stage 2 | 文本协议解析与命令处理 | 完成：`GET_TEMP`、`GET_STATUS`、`DIAG`、`SET_TEMP`、`SET_INTERVAL`、`QUIT`、错误处理 |
| Stage 3 | 温度采集后台线程 | 完成：独立线程模拟温度变化，支持动态调整采样间隔 |
| Stage 4 | 诊断模块 | 完成：独立 `diagnostic.c/h`，输出 `DIAG CPU:OK MEM:OK TEMP:OK/OK NET:OK/WARN` |
| Stage 5 | 工程化与测试 | 完成：日志模块、配置文件读取、单元测试、集成测试脚本 |

新增/修改文件概览：

- `src/server.c` / `include/server.h`：epoll 服务器主逻辑
- `src/protocol/` / `include/protocol/`：分帧、语法解析、参数校验、响应编码
- `src/request_pipeline.c` / `include/request_pipeline.h`：请求流水线编排
- `src/command_handler.c` / `include/command_handler.h`：业务处理与结构化结果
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

服务器使用 `epoll_create1` 创建 epoll 实例，监听套接字和客户端套接字均设置为非阻塞，并以水平触发（LT）模式监听读事件。监听 fd 使用 `accept` 循环持续接纳连接直到返回 `EAGAIN`。

```c
struct epoll_event ev = {
    .events = EPOLLIN,
    .data.ptr = client,
};
epoll_ctl(epfd, EPOLL_CTL_ADD, client_fd, &ev);
```

在 LT 模式下，只要 fd 仍有未读数据，`epoll_wait` 就会持续返回该 fd 的可读事件，因此事件处理函数中每次只需 `recv` 一次，把已到达的数据追加到缓冲区后解析命令即可，剩余半包留待下次事件触发时继续读取。

动态分配的 `client_state_t` 同时保存连接 fd、输入缓冲区、待发送缓冲区和连接链表指针。epoll 通过 `data.ptr` 直接定位连接对象，不再要求 fd 数值小于状态数组长度。输入缓冲区用于解决 TCP 流式传输中的**半包**与**粘包**问题；输出缓冲区与 `EPOLLOUT` 配合处理 partial send，并通过 `MSG_NOSIGNAL` 避免向已关闭连接发送数据时触发进程级 `SIGPIPE`。

服务器默认每 250 ms 检查一次连接时限。完全空闲连接和长期半包连接使用独立的超时时间，半包时限从首次出现未完成输入开始计算，慢速逐字节发送不会持续刷新该时限。

### 2.2 协议分层

协议处理已经拆成四个阶段：

```text
protocol_extract_line()
        ↓
protocol_parse_line()
        ↓
protocol_validate_request()
        ↓
command_handler_execute()
        ↓
protocol_format_response()
```

`protocol_extract_line` 负责从 TCP 字节流中提取以 `\n` 结尾的完整文本帧，兼容 `\r\n`，并报告半包或超长帧。`protocol_parse_line` 只把文本转换成 `protocol_request_t`，不依赖温度和诊断模块。合法性检查独立放在 validator 中，业务层返回结构化 `command_result_t`，最终由 response 层统一生成协议文本。

`request_pipeline_process_line` 串联上述阶段，服务器事件循环不再直接比较命令字符串。

### 2.3 温度采集线程

温度工作线程与主线程通过 `pthread_mutex_t` 共享 `temp_state_t`，包含当前温度与采样间隔。停止标志使用 `atomic_bool`，避免未同步地读写 `volatile int`。线程通过条件变量等待采样周期，停止或修改采样间隔时会立即唤醒；关闭流程使用 `pthread_join` 确认线程退出后才销毁 mutex 和条件变量。

### 2.4 日志模块

`logger.c` 提供线程安全的日志输出，统一格式为：

```
[2026-09-05 21:44:49] [INFO] temperature worker started, interval=1000ms
```

日志同时输出到控制台（stderr）与配置文件中指定的 `log_file`。日志文件路径通过 `config/server.conf` 中的 `log_file` 配置。

日志按级别使用 1 秒固定窗口限流。每个窗口内超过配置上限的消息会被抑制，并在下一个窗口输出一条 suppressed 汇总，避免错误请求刷满磁盘。解析失败日志只记录行长度，不再回显原始输入，以避免控制字符进入终端和日志文件。

---

## 3. 调试过程中的问题与解决

### 3.1 telnet 发送 `\r\n` 导致命令识别失败

**现象**：Windows telnet 客户端发送 `GET_TEMP\r\n`，服务器只去掉 `\n`，命令末尾残留 `\r`，返回 `ERR UNKNOWN_CMD`。

**解决**：在 `protocol_extract_line` 中识别到 `\n` 后，再检查帧最后一个字符是否为 `\r`，若是则截断。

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

**解决**：增加 `close_after_flush` 状态，在 `QUIT` 响应完整发送后关闭连接，并停止继续解析该连接后续字节。

### 3.4 DIAG 输出格式不统一

**现象**：诊断输出格式中途被改为 `DIAG CPU: OK, MEM: OK, ...`，与协议约定和测试用例不匹配。

**解决**：恢复为标准格式 `DIAG CPU:%s MEM:%s TEMP:%s NET:%s\n`。

### 3.5 分帧偏移导致 size_t 下溢

**现象**：同一缓冲区先解析一条完整命令，再遇到填满输入缓冲区的尾部半包时，`input_length` 被清零但 `offset` 仍大于 0，计算 `input_length - offset` 发生无符号下溢，随后 `memmove` 使用超大长度并破坏内存。

**解决**：超长判断改用当前未解析尾部长度；进入超长丢弃状态时同步重置 `offset`，压缩缓冲区前保证 `offset <= input_length`。新增“完整命令 + 247 字节尾部半包”回归用例。

---

## 4. 自测结果

### 4.1 单元测试

```bash
cmake --build build && ./build/test_protocol
```

结果：42 项检查全部通过，覆盖分帧、半包、粘包、LF/CRLF 长度边界、嵌入 NUL、数值溢出、参数边界、`SET_TEMP`、诊断告警、线程启停与 join 和 `QUIT` 关闭语义。

### 4.2 集成测试

```bash
bash test/verify_week8.sh
```

结果：

- 构建成功
- 单元测试通过
- 通过 `nc` 和 Python Socket 对 `GET_STATUS`、`GET_TEMP`、`DIAG`、`SET_INTERVAL`、`SET_TEMP`、参数错误、未知命令、`QUIT`、TCP 半包/粘包、分帧偏移回归、2000 字节超长行恢复、日志限流、空闲/半包超时和 20 个并发客户端完成端到端验证，全部通过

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
SET_TEMP 37.2
OK TEMP 37.2
QUIT
BYE
```

---

## 5. 后续优化方向

1. **更完善的错误码**：将命令错误细分为 `ERR_INVALID_PARAM`、`ERR_INTERNAL` 等。
2. **日志轮转**：当前日志持续追加，可加入按大小/日期切分机制。
3. **配置热加载**：支持在运行期间通过信号（如 `SIGHUP`）重新读取 `server.conf`。
4. **更大规模压力测试**：使用 `ab` 或自写并发客户端验证 100+ 连接和慢客户端场景下的稳定性。
5. **内存与 fd 泄漏检查**：使用 Valgrind 或 AddressSanitizer 做最终验证。
