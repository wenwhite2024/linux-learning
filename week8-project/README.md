# Week 8：车载温度上报与诊断服务

这是一个基于 Linux `epoll` 的多客户端 TCP 服务，包含温度采集线程、诊断模块、应用层文本协议、配置与日志模块。

本阶段的工程重点是：把协议处理从服务器事件循环和业务代码中拆出来，让每条请求都经过一条明确、可测试的流水线。

## 目录结构

```text
week8-project/
├── CMakeLists.txt
├── README.md
├── config/
│   └── server.conf
├── docs/
│   ├── FINAL_ARCHIVE.md
│   ├── FINAL_TEST_REPORT.md
│   ├── LEARNING_PLAN.md
│   └── REPORT.md
├── include/
│   ├── command_handler.h
│   ├── config.h
│   ├── diagnostic.h
│   ├── logger.h
│   ├── request_pipeline.h
│   ├── server.h
│   ├── temperature.h
│   └── protocol/
│       ├── protocol.h
│       ├── response.h
│       └── validator.h
├── src/
│   ├── main.c
│   ├── server.c
│   ├── request_pipeline.c
│   ├── command_handler.c
│   ├── temperature.c
│   ├── diagnostic.c
│   ├── config.c
│   ├── logger.c
│   └── protocol/
│       ├── protocol.c
│       ├── response.c
│       └── validator.c
└── test/
    ├── test_protocol.c
    └── verify_week8.sh
```

## 请求处理流程

```text
TCP Client
    │  GET_TEMP\n
    ▼
server.c                 收字节、维护每连接缓冲区、处理半包/粘包
    │  完整文本行
    ▼
protocol_extract_line()  切出一帧
    │
    ▼
protocol_parse_line()    文本 -> protocol_request_t
    │
    ▼
protocol_validate_request()
    │  参数范围与命令合法性
    ▼
command_handler_execute()
    │  调用温度/诊断模块，返回 command_result_t
    ▼
protocol_format_response()
    │  "OK TEMP 37.2\n"
    ▼
server.c                 send()
```

各层职责如下：

| 层 | 文件 | 职责 |
|---|---|---|
| 网络接入 | `src/server.c` | `epoll`、收发字节、连接缓冲、半包/粘包 |
| 解析 | `src/protocol/protocol.c` | 文本分帧、命令识别、参数字面量解析 |
| 校验 | `src/protocol/validator.c` | 检查数值范围等业务约束 |
| 业务 | `src/command_handler.c` | 调用温度与诊断模块，产生结构化结果 |
| 响应 | `src/protocol/response.c` | 将结构化结果统一编码为协议文本 |
| 编排 | `src/request_pipeline.c` | 串联“解析 -> 校验 -> 业务 -> 响应” |

解析层不包含 `temperature.h` 或 `diagnostic.h`，业务层也不拼接协议字符串。这样协议格式和业务逻辑可以分别测试、分别修改。

## 协议

请求使用 `\n` 作为消息边界，同时兼容 telnet 的 `\r\n`。

| 请求 | 参数 | 成功响应 |
|---|---|---|
| `GET_TEMP` | 无 | `TEMP 25.6\n` |
| `GET_STATUS` | 无 | `STATUS OK\n` |
| `DIAG` | 无 | `DIAG CPU:OK MEM:OK TEMP:OK NET:OK\n` |
| `SET_TEMP 37.2` | 摄氏温度，范围 `-40.0` 到 `125.0` | `OK TEMP 37.2\n` |
| `SET_INTERVAL 500` | 毫秒，范围 `10` 到 `60000` | `OK INTERVAL 500\n` |
| `QUIT` | 无 | `BYE\n`，随后关闭连接 |

状态与诊断响应可能包含：

```text
STATUS WARN:TEMP_HIGH
STATUS WARN:TEMP_LOW
DIAG CPU:OK MEM:OK TEMP:WARN NET:WARN
```

错误响应：

```text
ERR UNKNOWN_CMD
ERR INVALID_SYNTAX
ERR INVALID_PARAM
ERR LINE_TOO_LONG
ERR INTERNAL
```

`SET_TEMP` 修改当前模拟温度；后台采集线程仍会按采样间隔继续产生新温度，因此该命令主要用于运行中注入测试状态。

## 构建

```bash
cmake -S . -B build
cmake --build build --parallel
```

CMake 使用一个 `week8_core` 静态库承载业务与协议代码，`server` 和测试程序都链接该目标，避免维护重复的源文件列表。

连接与日志保护参数可以在 `config/server.conf` 中配置：

```text
client_idle_timeout_ms=30000
client_partial_timeout_ms=5000
log_rate_limit_per_second=100
```

- `client_idle_timeout_ms`：完全空闲连接的超时时间。
- `client_partial_timeout_ms`：半包从首次出现开始允许持续的最长时间。
- `log_rate_limit_per_second`：每种日志级别每秒最多输出的条数，`0` 表示不限流。

## 运行

```bash
./build/server config/server.conf
```

默认监听 `8080` 端口。可用 `nc` 验证：

```bash
printf 'SET_TEMP 37.2\nGET_TEMP\nGET_STATUS\nDIAG\nQUIT\n' | nc 127.0.0.1 8080
```

典型响应：

```text
OK TEMP 37.2
TEMP 37.2
STATUS WARN:TEMP_HIGH
DIAG CPU:OK MEM:OK TEMP:WARN NET:OK
BYE
```

## 测试

协议与流水线单元测试：

```bash
ctest --test-dir build --output-on-failure
```

完整构建、单元测试和 TCP 集成测试：

```bash
bash test/verify_week8.sh
```

42 项单元检查和 TCP 集成测试覆盖分帧、半包、粘包、LF/CRLF 长度边界、完整命令后的缓冲区尾部、嵌入 NUL、数值溢出、超长命令恢复、线程启停与 join、错误日志限流、空闲/半包超时、20 个并发客户端和 `QUIT` 关闭语义。

最终归档说明和架构图见 `docs/FINAL_ARCHIVE.md`，详细测试证据见
`docs/FINAL_TEST_REPORT.md`。

## 当前边界

- 每个连接最多缓存 1 KiB 待发送数据；超过上限时服务器会关闭该连接，避免慢客户端无限占用内存。
- 单进程最多保存 1024 个客户端连接状态，达到上限后新连接会被立即关闭。
- 温度采集间隔的最小值和最大值在协议校验层定义，不来自配置文件。
- 诊断中的 CPU、MEM 检查目前是固定模拟值；TEMP 和 NET 使用真实运行状态。
