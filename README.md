# Linux Learning

这是一个面向 Linux 系统编程、网络服务开发和嵌入式 Linux 方向的学习仓库。
内容从 C 语言与 Linux 基础开始，逐步覆盖文件 I/O、调试工具、epoll、
进程/线程、IPC、Socket，最终完成一个基于 epoll 的车载温度上报与诊断服务。

Week 8 是本仓库的综合项目；前七周分别提供一个可独立运行的最小工程，
用于积累 Capstone 所需的系统调用、并发模型和网络编程能力。

## 学习路线

```text
C / Linux 基础
    │
    ▼
Phase 0  C 指针、内存、字符串、构建与交叉编译
    │
    ▼
Week 1   文件 I/O、dup2、inotify、配置解析
    │
    ▼
Week 2   gdb、strace、Valgrind、AddressSanitizer
    │
    ▼
Week 3   epoll 基础、fork / exec / waitpid
    │
    ▼
Week 4   pipe、FIFO、signal、mmap、POSIX semaphore
    │
    ▼
Week 5   pthread、mutex、rwlock、atomic、condition variable
    │
    ▼
Week 6   TCP / UDP、多客户端、Socket 库抽象
    │
    ▼
Week 7   非阻塞 Socket、epoll TCP server、边界测试
    │
    ▼
Week 8   epoll + pthread + 协议流水线 + 配置/日志/诊断综合项目
    │
    ▼
Week 9   测试方法复盘、Shell / Python 自动化测试
```

## 仓库结构

```text
linux-learning/
├── README.md
├── phase0-c-fundamentals/
│   ├── week1/                 # Linux 基础、硬件排查、Vim、交叉编译
│   └── week2/                 # 指针、malloc、字符串、结构体、日志、配置
├── week1-file-io/             # 文件 I/O 与 inotify
├── week2-debug-tools/         # gdb / strace / valgrind / ASAN 示例
├── week3-epoll-fork/          # epoll 与 fork+exec
├── week4-ipc/                 # pipe / FIFO / signal / mmap+sem
├── week5-pthread/             # 线程与同步原语
├── week6-socket/              # TCP / UDP / Socket 抽象
├── week7-epoll-socket/        # epoll 网络服务器
├── week8-project/             # 车载温度上报与诊断服务
├── week9-review/              # Shell / Python 测试复盘
├── week8-project-final-2026-12-02.zip
└── week8-project-final-2026-12-02.zip.sha256
```

各周保留独立目录和构建入口，方便按主题回看，不要求从仓库根目录统一构建。

## 阶段概览

| 阶段 | 主题 | 主要产物 | 详细文档 |
|---|---|---|---|
| Phase 0 | C 与嵌入式 Linux 基础 | Linux 命令、硬件排查、Vim、交叉编译、指针/内存练习 | `phase0-c-fundamentals/` |
| Week 1 | 文件 I/O | syscall 文件复制、fd 重定向、inotify、配置解析器 | [README](week1-file-io/README.md) |
| Week 2 | 调试工具 | 4 个故障 demo 与 gdb/strace/Valgrind/ASAN 报告 | [README](week2-debug-tools/README.md) |
| Week 3 | epoll + 多进程 | 多 fd 监控、fork/exec、类 xargs 批处理 | [README](week3-epoll-fork/README.md) |
| Week 4 | IPC | pipe、FIFO、信号、mmap 共享内存与信号量 | [README](week4-ipc/README.md) |
| Week 5 | pthread | 生命周期、竞态、锁、原子操作、生产消费模型 | [README](week5-pthread/README.md) |
| Week 6 | Socket | TCP/UDP echo、多客户端、模块化 Socket 库 | [README](week6-socket/README.md) |
| Week 7 | epoll on Socket | 非阻塞 I/O、epoll TCP server、故障边界测试 | [README](week7-epoll-socket/README.md) |
| Week 8 | Capstone | 多客户端温度服务、协议、线程、配置、日志、诊断 | [README](week8-project/README.md) |
| Week 9 | 测试复盘 | Bash 断言、Python `unittest`/subprocess、pytest 练习 | `week9-review/` |

## Week 8 综合项目

Week 8 将前面几周的能力组合成一个可直接运行的 Linux TCP 服务：

- 非阻塞监听 socket 和客户端 socket
- epoll 水平触发事件循环
- 每连接独立输入/输出缓冲
- TCP 半包、粘包、CRLF 和半关闭处理
- 温度采集后台线程
- mutex、condition variable、atomic 同步
- 文本协议分帧、解析、参数校验、业务执行和响应编码
- 配置文件与限流日志
- 空闲连接、半行输入和 accept 资源耗尽处理
- 单元测试和 TCP 集成测试

### 服务架构

```text
TCP Client
    │
    ▼
epoll server
    ├── accept_pending_clients()
    ├── client registry / per-client buffers
    ├── read_client()
    │       └── protocol pipeline
    │             ├── protocol_extract_line()
    │             ├── protocol_parse_line()
    │             ├── protocol_validate_request()
    │             ├── command_handler_execute()
    │             └── protocol_format_response()
    └── write_client()

command_handler
    ├── temperature 模块 + 采集线程
    ├── diagnostic 模块
    └── logger 模块
```

### 协议

| 请求 | 用途 |
|---|---|
| `GET_TEMP` | 获取当前模拟温度 |
| `GET_STATUS` | 获取温度状态 |
| `DIAG` | 获取 CPU、内存、温度和网络诊断 |
| `SET_TEMP <value>` | 设置模拟温度 |
| `SET_INTERVAL <ms>` | 修改温度采样间隔 |
| `QUIT` | 返回 `BYE` 并关闭连接 |

请求以 `\n` 为边界，同时兼容 CRLF。单行命令文本最大 255 字节。

### 构建与运行

```bash
cd week8-project
cmake -S . -B build
cmake --build build --parallel
./build/server config/server.conf
```

默认监听 `8080` 端口。可以从另一个终端验证：

```bash
printf 'SET_TEMP 37.2\nGET_TEMP\nGET_STATUS\nDIAG\nQUIT\n' |
    nc 127.0.0.1 8080
```

### 测试

```bash
cd week8-project
ctest --test-dir build --output-on-failure
bash test/verify_week8.sh
```

最终归档版本通过了：

- 42/42 单元检查
- 16 项 TCP 集成检查
- 100 请求半关闭响应完整性测试
- 254/255/256 字节 LF/CRLF 边界测试
- accept `EMFILE` 退避与资源恢复测试
- 温度模块初始化失败回滚测试

完整证据见：

- [最终归档说明与架构图](week8-project/docs/FINAL_ARCHIVE.md)
- [最终测试报告](week8-project/docs/FINAL_TEST_REPORT.md)
- [学习报告](week8-project/docs/REPORT.md)

## 各周构建

各周使用独立 CMake 工程。可按需进入对应目录构建：

```bash
cd week<N>-*
cmake -S . -B build
cmake --build build --parallel
```

也可以从仓库根目录批量构建 Week 1～8：

```bash
for dir in \
    week1-file-io \
    week2-debug-tools \
    week3-epoll-fork \
    week4-ipc \
    week5-pthread \
    week6-socket \
    week7-epoll-socket \
    week8-project
do
    cmake -S "$dir" -B "$dir/build"
    cmake --build "$dir/build" --parallel
done
```

Week 9 使用 Makefile 和 Python：

```bash
cd week9-review
make test
python3 -m pytest -q
```

## 测试入口

| 阶段 | 命令 |
|---|---|
| Week 1 | `./week1-file-io/test/test_config_parser.sh` |
| Week 2 | `bash week2-debug-tools/test/verify_tools.sh` |
| Week 3 | `bash week3-epoll-fork/test/verify_week3.sh` |
| Week 4 | `bash week4-ipc/test/verify_week4.sh` |
| Week 5 | 按 README 进行功能测试，并可开启 `-DENABLE_TSAN=ON` 检查竞态 |
| Week 6 | 按 README 的 M1～M4 验收项手动启动 server/client |
| Week 7 | `bash week7-epoll-socket/test/verify_week7.sh` |
| Week 8 | `ctest --test-dir week8-project/build` 和 `bash week8-project/test/verify_week8.sh` |
| Week 9 | `make -C week9-review test` 和 Python 测试 |

Week 2 的 Valgrind 等验证依赖本机安装对应工具；缺少可选工具时，以子目录
README 中的说明为准。

## 环境要求

推荐环境：

- Ubuntu / Debian Linux
- GCC 或 Clang，支持 C11
- CMake 3.16+
- GNU Make
- pthread
- Python 3
- `nc`、`strace`、`gdb`、`valgrind`（按实验需要安装）

所有示例以 Linux/POSIX 接口为基础，不保证在 Windows 原生环境运行。

## 编码与工程约定

- C 代码以 C11 和 POSIX API 为主。
- CMake 默认启用 `-Wall -Wextra`；Week 8 额外启用 `-Wpedantic`。
- 系统调用和库函数返回值必须检查，错误路径负责释放已获取资源。
- 网络 fd 使用非阻塞模式，由 epoll 驱动。
- 每连接状态独立管理，避免多个客户端共享输入/输出缓冲。
- 线程退出前必须停止并 join，mutex/condition variable 在无使用者后销毁。
- logger 的关闭由进程入口统一负责。

## 最终交付物

Week 8 最终源码归档：

- [week8-project-final-2026-12-02.zip](week8-project-final-2026-12-02.zip)
- [SHA-256 校验文件](week8-project-final-2026-12-02.zip.sha256)

校验命令：

```bash
sha256sum -c week8-project-final-2026-12-02.zip.sha256
```

## 当前边界

- Phase 0 以学习笔记和独立练习为主，没有统一构建入口。
- Week 8 的温度值由模拟线程产生，诊断中的 CPU/MEM 结果为固定模拟值。
- Week 5/6 主要依靠功能演示和子目录验收清单，尚未全部接入统一自动化测试。
- `week9-review` 是测试方法复盘目录，仍在持续整理。
- 构建目录、运行日志和本地工具输出不参与 Week 8 最终源码归档。

## 后续方向

1. 为 Week 5/6 补齐自动化测试入口。
2. 将各周测试统一到一个根目录脚本。
3. 增加 CI 构建、ASan/UBSan 和 ThreadSanitizer 检查。
4. 使用真实传感器或虚拟设备替换 Week 8 的模拟温度源。
5. 继续补充车载 Linux、ARM 交叉编译和 RTOS 相关内容。
