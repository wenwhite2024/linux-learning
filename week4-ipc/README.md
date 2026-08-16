# Week 4 — IPC (进程间通信)

> 分支：`feat/week4-ipc`（Week4 练习用，master 保留每周合并节点）

## 为什么 IPC 是 Linux 后台开发的核心

嵌入式 Linux 系统的多进程架构几乎必有 IPC：
- 主进程读 sensor → 子进程 logger 写日志（pipe）
- 配置工具 → 主进程 reload config（FIFO / signal）
- 多 reader 线程 → aggregator（mmap / shm）
- 父子进程同步（sem / signal）
- 网络上报（socket，下下周）

JD 列出 IPC 全套：管道 / FIFO / 信号 / 共享内存 / 消息队列 / 信号量 / socket。
Week 4 覆盖前 4 个 + POSIX 信号量；消息队列和 System V IPC 留给 Week 5/6 选学。

## 4 天计划

| Day | 程序 | 主题 | 关键 syscall / API |
|-----|------|------|---------------------|
| 1   | `pipe_demo` | 匿名管道（fork 后父子共享） | `pipe(2)` `read` `write` |
| 2   | `fifo_chat` | 命名管道（两个无关进程通信） | `mkfifo(3)` `open(O_RDONLY, O_WRONLY)` |
| 3   | `signal_demo` | 信号安装 + 处理 | `sigaction(2)` `kill(2)` `pause(3)` |
| 4   | `mmap_share` | 共享内存 + POSIX 信号量同步 | `mmap(2)` `MAP_SHARED` `sem_open(3)` |

每天跑完写一份 `reports/<topic>_day<N>.txt`。

## 为什么是这 4 个 IPC，不是一上来就 socket

| IPC | 优势 | 局限 |
|-----|------|------|
| 匿名 pipe | 内核自动建，父子继承，零配置 | 只能 fork 场景；字节流无消息边界 |
| FIFO | 跨进程、文件 API 风格 | 全双工需开两个；阻塞 open 可能死锁 |
| signal | 异步事件，进程控制（stop / cont / kill） | 信息量极小（一个 int）；handler 不能调不安全函数 |
| mmap | 零拷贝；可像内存一样读写 | 需自己同步；System V shm 需手动 ftok |
| socket | 跨主机、灵活 | 协议 + 字节序 + 阻塞/非阻塞，复杂度最高 |

socket 推到 Week 5/6 单独学（"Linux 网络编程" 一块）。

## 与 Capstone 的对应

参考 [`../capstone-project.md`](../capstone-project.md)（如不存在见 memory）。

各程序在车载温度程序里的角色：

| 程序 | Capstone 角色 |
|------|---------------|
| `pipe_demo`   | 主采集 fork logger 子进程，把 stdout 通过 pipe 重定向给 logger |
| `fifo_chat`   | 外部诊断工具通过 FIFO 给主进程下"立即采样"命令 |
| `signal_demo` | SIGHUP → 重读 config；SIGCHLD → 收尸报警子进程；SIGINT → 优雅退出 |
| `mmap_share`  | reader 把温度值写到 mmap ring buffer，aggregator 从同一 buffer 读 |

到 Week 4 结束时，Capstone 主循环的 IPC 骨架就基本成形：epoll + 多进程 + 多 IPC。

## 边界 / 易踩坑（先把避坑清单写在这里）

- **匿名 pipe 必须双端 close**：父子各 close 不用的 fd，否则 read 不返回 EOF
- **FIFO open 阻塞**：两端都打开前会阻塞。用 `O_NONBLOCK` 解决（Day 2 会涉及）
- **signal handler 不能调 printf 等非 async-signal-safe 函数**：用 `write(2, ...)` 或设置标志 + 主循环检查
- **mmap 同步**：两个进程看到的是同一个物理页，但**没有原子性**。要么靠 sem，要么靠单写多读协议
- **`shm_open` 需要链接 `-lrt`**：POSIX 共享内存 API 在 `librt` 里

## 验收标准

每个程序至少：
1. `cmake --build build` 编译干净（无 warning）
2. 跑出预期输出（参考各文件头注释的"测试"段）
3. `strace` 验证关键 syscall 被调用
4. `reports/<topic>_day<N>.txt` 记录命令、输出、关键认知
5. 代码 review 检查：错误处理、fd 泄漏、信号安全、POSIX 合规

## 不是目标

- 不实现完整 IPC 库（libipc / zeromq 等）
- 不深入内核源码（除非 debug 必需）
- 不做 System V IPC（msgget/semget/shmat 等）—— Week 5 选学