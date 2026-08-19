# Week 4 总结：Linux IPC 全家桶
日期：2026-08-17 ~ 2026-08-19
覆盖：pipe / FIFO / signal / POSIX shm + POSIX sem
状态：✅ 全部完成

## 1. 这一周学了什么

| Day | 程序 | 关键 syscall | IPC 模型 |
|---|---|---|---|
| 1 | `pipe_demo` | `pipe(2)` `fork(2)` `read/write` | 匿名管道（fd 共享） |
| 2 | `fifo_chat` | `mkfifo(3)` `open(O_RDONLY/WRONLY)` | 命名管道（文件系统路径） |
| 3 | `signal_demo` | `sigaction(2)` `kill(1)` `pause(3)` | 异步事件 + handler 标志模式 |
| 4 | `mmap_share` | `mmap(2)` `MAP_SHARED` `sem_open(3)` | 共享内存 + 信号量同步 |

## 2. 四天的主线

不是"四个独立 IPC"，而是**一条递进的脉络**：

```
fd 共享（pipe）
  ↓  跨进程化
文件路径化（FIFO）
  ↓  异步化
事件通知（signal）
  ↓  内存化
零拷贝共享（shm + sem）
```

每一层都在解决上一层的能力短板：
- pipe 只能 fork → FIFO 跨进程
- FIFO 是字节流 → signal 加异步事件通知
- pipe/FIFO 数据要拷贝 → shm 零拷贝

## 3. 反复出现的 5 个核心概念

### 3.1 所有权（who creates / who cleans）

| Day | 创建者 | 清理者 |
|---|---|---|
| 1 pipe | kernel 自动（`pipe()`）| 双方各自 close 不用的一端 |
| 2 FIFO | sender（`mkfifo`）| sender（`unlink`）；Ctrl-C 时 atexit 不跑 → **残留问题** |
| 3 signal | 进程自己（`sigaction`）| handler 主动恢复或主循环收尾 |
| 4 shm/sem | writer（`shm_open O_CREAT` / `sem_open O_CREAT`）| writer（`shm_unlink` / `sem_unlink`）|

**结论**：每个 IPC 都得回答"谁负责创建、谁负责清理"。默认约定：**创建者清理**。

### 3.2 边界（EOF / SIGNAL / SENTINEL）

进程间通信必须解决"对方什么时候来、什么时候走"：

| Day | "对方来了" | "对方走了" |
|---|---|---|
| 1 pipe | 不阻塞（一直 open）| 写端 close → 读端 EOF |
| 2 FIFO | `open()` 阻塞等对端 | 写端 close → 读端 EOF |
| 3 signal | handler 立刻跑 | 无显式概念（信号是事件不是流）|
| 4 shm | 无显式概念（一直 mmap）| 写哨兵 `-1`，reader 检测 |

### 3.3 同步原语

- Day 1-2：靠 `close` 触发 EOF（隐式同步）
- Day 3：靠 signal（异步事件）
- Day 4：靠 POSIX sem（显式互斥）

**Week 5 的主线**：把"靠 close 同步"换成"靠 mutex/condvar 同步"——pthread 阶段。

### 3.4 strace-driven 调试

四天全部靠 strace 验证 syscall 序列：
- Day 1：`pipe, read, write, close` 看 EOF 链路
- Day 2：`mkfifo, open, read, write, unlink` 看 FIFO 生命周期
- Day 3：`rt_sigaction, clone, wait4` 看信号 + 子进程清理
- Day 4：`shm_open, mmap, sem_open` 看共享内存映射

**调试方法学已固化为肌肉记忆**：猜 → strace → 对比预期 → 修正。

### 3.5 async-signal-safety

- Day 3：handler 不能调 `printf` / `malloc`——只能写 `volatile sig_atomic_t`
- Day 4：`sem_wait` 要处理 EINTR（也是信号相关）
- 这条原则贯穿所有阻塞 syscall

## 4. 4 天踩过的坑（避坑清单汇总）

### 通用类

1. **stdin/stdout/stderr 是 fd (0/1/2)，pipe/shm 也是 fd**——同一个 syscall 既能写文件又能写管道
2. **`_exit` 不 flush stdio buffer**——调试输出可能丢
3. **atoi / scanf 死循环**——非数字输入不会被消耗
4. **printf 在多进程 / handler 里不安全**——要么改 write，要么翻标志 + 主循环
5. **atexit 不被信号触发**——Ctrl-C / SIGTERM 都不跑 atexit

### IPC 特有

6. **pipe / FIFO 必须双端 close**——否则 read 永远阻塞
7. **FIFO 默认两端 open 都阻塞**——生产代码要 O_NONBLOCK + 重试或 alarm
8. **signal handler 里不能调非 async-signal-safe 函数**
9. **SIGCHLD 信号合并**——handler 只跑一次，waitpid 必须 while > 0 循环
10. **pause() 与标志位之间有 lost-wakeup race**（理论漏洞，实操 demo 撞不上）
11. **mmap 没有原子性**——必须配同步原语
12. **POSIX sem 跨重启残留**——writer 启动时防御性 unlink
13. **shm_open / sem_open 链 `-lrt`**
14. **mmap 后 close(fd) 是 idiomatic 写法**
15. **glibc 的 sem_open 实际创建 `/dev/shm/sem.<random>`**——逻辑名 ≠ 实际文件

## 5. 知识体系里的位置

Week 4 完成后，Capstone 主循环的 IPC 骨架已成形：

```
┌────────────────────────────────────────────┐
│           Capstone main process             │
│  ┌──────────┐  ┌─────────┐  ┌──────────┐   │
│  │ epoll    │  │ signal  │  │ pthread  │   │
│  │ (Week3)  │  │ (Week4) │  │ (Week5)  │   │
│  └──────────┘  └─────────┘  └──────────┘   │
│       ↓              ↓            ↓        │
│  ┌──────────────────────────────────────┐  │
│  │  pipe / FIFO / shm / sem / socket    │  │
│  │  (Week4 / Week6)                     │  │
│  └──────────────────────────────────────┘  │
└────────────────────────────────────────────┘
```

**已就位**：epoll + 多进程 + 多 IPC
**待补**：pthread 同步 + Socket + 网络 IO 模型 + 综合项目

## 6. 仍待解决的开放问题

### 6.1 SIGINT 处理尚未统一

- `signal_demo` 装了 SIGINT handler，优雅退出 ✅
- `fifo_chat` 装了 SIGINT + unlink ✅（Day 2 末尾升级）
- `mmap_share` 装了 SENTINEL 协议 ✅（writer 退出通知 reader）
- **但 mmap_share 的 reader 没装 SIGINT handler**——Ctrl-C 时直接死，sem 引用靠 kernel 自动清理（可接受）

### 6.2 单生产者/单消费者限制

mmap_share 是 1 writer + 1 reader。
**真工程**：多生产者（多个 sensor reader 线程）+ 多消费者（aggregator + alarm 线程）。
→ Week 5 pthread + 同步阶段需要解决

### 6.3 System V IPC 完全没碰

- SysV shm（`shmget` / `shmat` / `shmctl`）
- SysV sem（`semget` / `semop` / `semctl`）
- SysV msg（`msgget` / `msgsnd` / `msgrcv`）

Week 4 README 明确写了"不深入"，Week 5/6 选学。

## 7. 自我评价

### 做到的
- 4 天 4 个程序，每个都有 strace 验证 + 学习报告
- 每个程序至少发现 1 个真 bug 并修复
- 调试方法从"猜"进化到"strace 实测"
- 知识体系建立：从单 IPC → IPC 家族 → 与 epoll/pthread/Socket 的连接

### 没做到的
- 综合项目：4 个 demo 还是"孤立的 demo"，没串成 Capstone 组件
- pthread 同步：所有同步都用 sem/进程方式，没用 mutex/condvar
- 网络：完全没碰 socket（按计划下放到 Week 6）
- 性能测量：没测过 pipe vs shm 吞吐差异

## 8. 进入 Week 5

Week 5 主题：**pthread + 同步原语**（mutex / condvar / rwlock / 自旋锁）

需要建立的认知：
- 线程 vs 进程：地址空间共享 vs 隔离
- 同步原语家族：mutex / rwlock / condvar / 自旋锁 / 信号量
- pthread_create / pthread_join / pthread_detach
- 死锁、活锁、饥饿
- 线程安全 vs 可重入

具体计划见下周 README（待写）。

## 9. 报告修订记录

- 2026-08-19 初版