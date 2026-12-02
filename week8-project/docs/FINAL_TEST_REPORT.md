# Week 8 最终测试报告

## 测试对象

- 分支：`feat/week8-project`
- 基线提交：`260ac0e`
- 测试日期：2026-12-02
- 编译器：GCC 13.3.0
- CMake：3.28.3
- 构建目录：`build-asan` 与 `build`

## 自动测试

### ASan/UBSan 构建

```bash
cmake --build build-asan -j2
```

结果：成功，无新增编译告警。

### 单元测试

```bash
ctest --test-dir build-asan --output-on-failure
```

结果：

```text
100% tests passed, 0 tests failed out of 1
=== Result: 42 passed, 0 failed ===
```

覆盖内容包括：

- LF/CRLF 分帧和长度边界
- TCP 半包与粘包
- 嵌入 NUL 和超长帧恢复
- 命令语法与参数范围
- 温度状态、诊断响应和 `QUIT` 语义
- 温度线程启动、停止和 join

### 完整集成测试

```bash
bash test/verify_week8.sh
```

结果：

```text
=== Result: 42 passed, 0 failed ===
integration_passes=58
[verify] all tests passed
```

其中单元检查 42 项，集成检查 16 项。集成检查覆盖：

- `GET_STATUS`、`GET_TEMP`、`DIAG`
- `SET_INTERVAL`、`SET_TEMP` 和非法参数
- 未知命令与 `QUIT`
- TCP 分片和粘包
- 2000 字节超长命令恢复
- 完整命令后的缓冲尾部半包
- 日志限流
- 20 个并发客户端
- 空闲连接与半行输入超时

## 定向回归测试

### accept 资源耗尽

测试条件：

- 服务端 `RLIMIT_NOFILE=24`
- 30 个客户端连接持续占用 fd
- 触发 `accept()` 返回 `EMFILE`

结果：

```text
accept_emfile_cpu_percent=0.0
accept_retry_logs=7
recovery=1
server_rc=0
```

资源释放后服务端恢复接受连接并正常响应 `GET_STATUS`，SIGINT 退出返回 0。

### TCP 半关闭

客户端一次发送 100 条 `GET_STATUS`，随后执行 `shutdown(SHUT_WR)`。

结果：

```text
half_close_100_requests=PASS
```

服务端完整返回 1000 字节，即 100 条 `STATUS OK\n`，随后正常关闭连接。

### CRLF 边界

| 输入 | 结果 |
|---|---|
| 254 字节文本 + CRLF | 正常解析 |
| 255 字节文本 + CRLF | 正常解析 |
| 255 字节文本 + CRLF，分两次发送 | 正常解析 |
| 256 字节文本 + CRLF | `ERR LINE_TOO_LONG`，随后可继续处理下一条命令 |

实际结果：

```text
crlf_254=PASS
crlf_255=PASS
crlf_255_fragmented=PASS
crlf_256_recovery=PASS
```

## 测试稳定性修正

集成脚本原先只接受 `STATUS OK`。温度线程可能随机产生 35～40°C 的异常值，此时协议合法响应为 `STATUS WARN:TEMP_HIGH`，导致随机失败。

最终测试已放宽为接受：

```text
STATUS OK
STATUS WARN:TEMP_HIGH
STATUS WARN:TEMP_LOW
```

该调整只修正测试断言，不改变服务器状态计算和温度业务逻辑。

## 最终结论

最终源码通过单元测试、完整集成测试和关键故障场景回归。归档快照可用于复现构建与测试。
