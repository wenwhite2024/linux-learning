# Week 8 最终归档

## 归档信息

- 归档日期：2026-12-02
- 分支：`feat/week8-project`
- 基线提交：`260ac0e`
- 代码状态：包含归档时工作区中的全部项目源码改动
- 归档性质：可编译、可测试的源码快照，不代表已将工作区提交到 Git

本归档只包含项目交付内容，不包含 `.git`、`build/`、`build-asan/`、`build-tsan/`、测试日志、个人学习笔记或临时文件。

## 归档内容

```text
week8-project/
├── CMakeLists.txt
├── README.md
├── config/
├── docs/
├── include/
├── src/
└── test/
```

最终测试结果和复现命令见 `docs/FINAL_TEST_REPORT.md`。

## 系统架构

```mermaid
flowchart TB
    Client[TCP 客户端] -->|非阻塞 socket| Listener[监听 socket]
    Listener --> Epoll[epoll 实例]
    Client --> Epoll

    Epoll --> Server[run_server 事件循环]
    Server --> Accept[accept_pending_clients]
    Accept --> Registry[客户端单链表 active]

    Server --> Read[read_client]
    Read --> Input[每连接输入缓冲 257 B]
    Input --> Extract[protocol_extract_line]
    Extract --> Parse[protocol_parse_line]
    Parse --> Validate[protocol_validate_request]
    Validate --> Execute[command_handler_execute]
    Execute --> Response[protocol_format_response]
    Response --> Output[每连接输出缓冲 1 KiB]
    Output --> Write[write_client / send]
    Write --> Client

    Execute --> Temperature[temperature 模块]
    Temperature --> TempThread[温度采集线程]
    Execute --> Diagnostic[diagnostic 模块]

    Server --> Logger[logger 模块]
    TempThread --> Logger
    Diagnostic --> Logger

    SIGINT[SIGINT handler] --> Server
```

主线程负责 TCP 接入、epoll 事件、客户端状态、超时和资源回收。温度采集线程独立运行，通过 mutex、condition variable 和原子运行标志与主线程同步。协议请求按“分帧 -> 语法解析 -> 参数校验 -> 业务执行 -> 响应编码”流水线处理。

## 关键数据流

```text
TCP bytes
  -> client_state_t.input
  -> protocol_extract_line()
  -> protocol_parse_line()
  -> protocol_validate_request()
  -> command_handler_execute()
  -> protocol_format_response()
  -> client_state_t.output
  -> send()
```

客户端状态由 fd、输入缓冲、输出缓冲、`close_after_flush`、`read_closed` 和超时时间组成。所有活动连接由单链表管理，epoll 通过 `data.ptr` 直接定位连接对象。

## 关键修复记录

| 修复项 | 问题 | 最终处理 |
|---|---|---|
| 服务器入口与清理 | `run_server()` 缺少空参数保护，部分错误路径返回 0，清理逻辑重复 | 增加 `cfg/running` 校验；引入统一 `server_result` 和 `cleanup` 流程；按 fd 获取状态回收资源 |
| epoll 致命错误 | `epoll_wait()` 非 `EINTR` 错误退出后仍返回成功 | 致命错误设置结果为 -1；`EINTR` 重新检查运行标志 |
| accept 资源耗尽 | `EMFILE/ENFILE/ENOMEM` 后监听 fd 持续可读，导致 CPU 忙循环 | 引入 `ACCEPT_RESULT_RETRY`；临时从 epoll 移除监听 fd，100 ms 后重新注册 |
| 客户端半关闭 | `EPOLLRDHUP` 处理不完整，挂断时可能丢弃未读数据或未发响应 | `read_closed` 状态；挂断时排空已到达输入；仅保留 `EPOLLOUT` 发送剩余响应 |
| 温度模块初始化 | 部分 pthread 资源初始化失败后的接口约定不明确 | 每个失败阶段自行回滚；已初始化对象只销毁一次；`run_server()` 不重复清理 |
| TCP 端口校验 | 非法端口可能传入 socket 创建流程 | `create_tcp_server()` 在创建 socket 前检查 1～65535 |
| CRLF 输入边界 | 257 字节最大 CRLF 帧无法完整进入 256 字节暂存缓冲 | 客户端暂存容量改为 `PROTOCOL_LINE_MAX + 1`；255 字节 CRLF 正常解析，256 字节仍报超长 |
| 集成测试稳定性 | 温度线程随机告警时，`STATUS WARN:TEMP_HIGH` 被测试误判为失败 | `GET_STATUS`、粘包和并发测试接受协议允许的 `OK`、`TEMP_HIGH`、`TEMP_LOW` 状态 |

## 资源生命周期

启动顺序：

```text
temperature_init
  -> temperature_start
  -> create_tcp_server
  -> epoll_create1
  -> epoll_ctl ADD listener
```

退出顺序：

```text
accept_paused / event loop 结束
  -> 清理全部客户端
  -> temperature_stop 并 join 温度线程
  -> close listener fd
  -> close epoll fd
  -> main 关闭 logger
```

初始化失败时不会调用尚未完成初始化的清理函数。已成功创建的 fd 只由拥有者关闭一次。

## 运行边界

- 最大客户端状态数：1024。
- 单连接输入暂存容量：257 字节。
- 单连接待发送缓冲上限：1 KiB。
- epoll 最长等待时间：250 ms。
- accept 资源耗尽后的重试间隔：100 ms。
- 诊断模块中的 CPU 和内存指标为模拟值。
