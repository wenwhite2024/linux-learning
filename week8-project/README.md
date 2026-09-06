# Week 8 — 综合项目：车载温度上报 + 诊断服务

> 前置：Week 1-7 全部完成 ✅
> 定位：Linux 系统编程阶段的第一个**综合能力节点**

## 为什么需要 Week 8

Week 1-7 已经覆盖了文件 IO、进程、IPC、pthread、Socket、epoll、调试工具。但每个 week 都是**孤立的小 demo**——没有一个项目需要同时使用所有这些技术。

Week 8 的目标不是学新 API，而是把之前学的东西**串起来**：

```text
Week 1-7 的碎片知识
      ↓
  一个完整的软件系统
      ↓
  第一次证明自己能用底层能力构建完整项目
```

## 项目概述

做一个 **Linux 网络服务模拟器**，模拟车载系统的温度上报和诊断功能。

### 架构

```text
             TCP Client (telnet / 自写客户端)
                 │
                 ▼
        ┌─────────────────┐
        │   epoll Server  │  ← Week 7: epoll + 非阻塞 IO
        └────────┬────────┘
                 │
        ┌────────┴────────┐
        ▼                 ▼
   Temperature        Diagnostic
     Module              Module
        │                 │
        │  pthread        │  pthread
        │  mutex          │  mutex
        ▼                 ▼
   Shared State (ring buffer / 全局状态)
        │
        └── Week 5: pthread_ipc_bridge 的简化版
```

### 技术栈映射

| 技术 | 在项目中的角色 |
|------|---------------|
| File I/O (Week 1) | 日志写入、配置文件读取 |
| Process / fork (Week 3) | daemon 化（可选） |
| IPC (Week 4) | 共享内存存储温度数据（可选） |
| pthread (Week 5) | 温度采集线程 + 诊断线程 |
| mutex / condvar (Week 5) | 共享状态同步 |
| Socket (Week 6) | TCP 服务端 |
| epoll (Week 7) | 事件循环，管理多个 client |
| Debug (Week 2) | GDB / strace / ASAN / Valgrind 调试 |
| CMake / Git | 工程化构建和版本管理 |

## 应用层协议设计

TCP 是字节流，没有消息边界。应用必须自己定义消息边界。

采用简单的 **文本协议**（`\n` 分隔）：

### 请求格式

```text
GET_TEMP\n       → 查询当前温度
GET_STATUS\n     → 查询系统状态
DIAG\n           → 执行诊断
SET_INTERVAL <ms>\n  → 设置温度采集间隔
QUIT\n           → 断开连接
```

### 响应格式

```text
TEMP 25.6\n      → 当前温度
STATUS OK\n      → 系统正常
STATUS WARN:TEMP_HIGH\n  → 温度过高告警
DIAG CPU:OK MEM:OK TEMP:OK NET:OK\n  → 诊断结果
BYE\n            → 确认断开
ERR UNKNOWN_CMD\n  → 未知命令
```

**重点练习**：
- 处理半包（recv 只收到部分命令）
- 处理粘包（recv 一次收到多条命令）
- 处理 partial send（send 只发出部分数据）

## 5 阶段开发计划

### Stage 1：最小服务器（复用 Week 7）

**目标**：把 `epoll_tcp_server` 搬过来，能接受多个 client 连接。

**文件**：
```text
src/
├── main.c          ← 入口
└── server.c        ← epoll 事件循环
```

**验收**：
- [ ] 多个 client 能同时连接
- [ ] client 断开不影响其他 client
- [ ] 无 fd 泄漏

---

### Stage 2：应用层协议解析

**目标**：实现命令解析和响应，替代 echo。

**新增文件**：
```text
src/
├── protocol.c      ← 命令解析 + 响应生成
└── protocol.h
```

**核心逻辑**：
```c
// 从 buffer 中提取一条完整命令（以 \n 为界）
// 处理半包：buffer 中没有 \n，继续 recv
// 处理粘包：buffer 中有多个 \n，逐条处理
int parse_command(const char *buf, int len, char *cmd, int cmd_size);
```

**验收**：
- [ ] 能解析 `GET_TEMP\n`、`QUIT\n` 等命令
- [ ] 能处理半包（分两次发送 `GET_T` + `EMP\n`）
- [ ] 能处理粘包（一次发送 `GET_TEMP\nGET_STATUS\n`）
- [ ] 未知命令返回 `ERR UNKNOWN_CMD\n`

---

### Stage 3：Temperature Module

**目标**：独立线程模拟温度采集，定期更新共享状态。

**新增文件**：
```text
src/
├── temperature.c   ← 温度采集线程
└── temperature.h
```

**核心逻辑**：
```c
// 共享状态
typedef struct {
    float current_temp;
    pthread_mutex_t mtx;
} temp_state_t;

// 采集线程：每 interval_ms 更新一次温度
void *temperature_worker(void *arg);

// 温度模拟：在 20-30 之间随机波动
// 偶尔制造异常值（>35 触发告警）
```

**验收**：
- [ ] `GET_TEMP` 返回实时温度
- [ ] 温度在合理范围内波动
- [ ] 多线程访问共享状态无竞态（用 mutex 保护）
- [ ] 用 TSAN 检测无 data race

---

### Stage 4：Diagnostic Module

**目标**：实现诊断功能，检查系统各模块状态。

**新增文件**：
```text
src/
├── diagnostic.c    ← 诊断逻辑
└── diagnostic.h
```

**诊断项**：
```text
CPU: OK（检查负载）
MEM: OK（检查内存使用）
TEMP: OK / WARN（检查温度是否超标）
NET: OK（检查连接数）
```

**故意制造异常**：
- 温度 > 35 → `TEMP:WARN`
- 连接数 > 100 → `NET:WARN`

**验收**：
- [ ] `DIAG` 返回各模块状态
- [ ] 温度异常时 `TEMP:WARN`
- [ ] 正常路径 + 异常路径都有日志

---

### Stage 5：工程化

**目标**：把代码组织成正式项目结构，加入日志、配置、测试。

**最终目录结构**：
```text
week8-project/
├── include/
│   ├── server.h
│   ├── protocol.h
│   ├── temperature.h
│   ├── diagnostic.h
│   └── logger.h
├── src/
│   ├── main.c
│   ├── server.c
│   ├── protocol.c
│   ├── temperature.c
│   ├── diagnostic.c
│   └── logger.c
├── config/
│   └── server.conf      ← 端口、温度范围、采集间隔
├── test/
│   ├── test_protocol.c  ← 协议解析单元测试
│   └── verify_week8.sh  ← 集成测试脚本
├── CMakeLists.txt
└── README.md
```

**新增文件**：
```text
src/
└── logger.c        ← 日志模块（写文件 + 控制台）
```

**验收**：
- [ ] CMake 多文件项目编译通过
- [ ] 配置文件可读取（Week 1: File I/O）
- [ ] 日志输出到文件和控制台
- [ ] 自动测试脚本覆盖主要场景
- [ ] Git 提交历史清晰（每个 Stage 一个 commit）

## 退出标准

Week 8 不按天数算，按**能力达标**算：

### 系统能力

- [ ] 能独立启动 TCP server
- [ ] epoll 管理多个 client
- [ ] 一个 client 异常断开不影响其他 client
- [ ] 正确处理 `EAGAIN` / `EINTR`
- [ ] 正确处理 partial recv / send
- [ ] 没有明显 fd 泄漏（用 `lsof` 验证）

### C / 并发

- [ ] 温度数据由独立线程产生
- [ ] 多线程访问共享状态时正确同步
- [ ] 能解释 mutex 为什么存在
- [ ] 能用 GDB 定位一次人为制造的竞态/内存错误

### 网络协议

- [ ] 能解释 TCP 为什么没有消息边界
- [ ] 自己设计简单应用层协议
- [ ] 能处理半包 / 粘包

### 工程能力

- [ ] CMake 多文件项目
- [ ] Git 提交历史清晰
- [ ] 有 README
- [ ] 有自动测试脚本
- [ ] 能用 GDB / strace / ASAN / Valgrind 调试

### 最重要的一条

> **关掉 AI 和参考代码后，你能向别人从 `main()` 开始解释整个程序的数据流和控制流。**

做到这里，Week 8 才算真正完成。

## 后续路线

Week 8 完成后，不要马上冲 ARM。建议下一阶段：

```text
Week 1-7: Linux 系统编程
      ↓
Week 8: 综合项目 ★
      ↓
  ┌──────────────┐
  ↓              ↓
OS 原理      Linux 工程化
  └──────┬───────┘
         ↓
   ARM 体系结构
         ↓
   交叉编译工具链
         ↓
     开发板 ★
         ↓
 GPIO / UART / I2C / SPI
         ↓
       CAN
         ↓
      RTOS
         ↓
  Embedded Linux
         ↓
 驱动 / BSP / Device Tree
         ↓
 车载 Linux / 汽车软件
```

`★` 是真正的能力节点，不是"第几周"。
