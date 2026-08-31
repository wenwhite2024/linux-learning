# Day 3: signal_demo（信号处理：sigaction + SIGUSR1/SIGCHLD/SIGINT）
日期：2026-08-18
工具：sigaction(2) / kill(1) / pause(3) / waitpid(2) / strace
对象：./build/signal_demo

## 1. 目标

最小可用的信号处理 demo：
- 主进程装 SIGUSR1（自定义）/ SIGCHLD（子进程死亡）/ SIGINT（Ctrl-C）三个 handler
- 主进程 fork 一个 4 秒后 `_exit(0)` 的子进程
- 主循环 pause() 等信号，handler 只翻 `volatile sig_atomic_t` 标志，主循环里 printf
- 收到 SIGCHLD → waitpid(-1, WNOHANG) 收尸
- 收到 SIGINT → 优雅退出

## 2. 关键代码骨架

```c
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

static volatile sig_atomic_t g_got_usr1 = 0;
static volatile sig_atomic_t g_got_chld = 0;
static volatile sig_atomic_t g_need_exit = 0;

static void handler_usr1(int sig) { (void)sig; g_got_usr1 = 1; }
static void handler_chld(int sig) { (void)sig; g_got_chld = 1; }
static void handler_int (int sig) { (void)sig; g_need_exit = 1; }

static void setup_signal(void) {
    struct sigaction sa;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sa.sa_handler = handler_usr1; sigaction(SIGUSR1, &sa, NULL);
    sa.sa_handler = handler_chld; sigaction(SIGCHLD, &sa, NULL);
    sa.sa_handler = handler_int;  sigaction(SIGINT , &sa, NULL);
}
```

子进程：
```c
if (pid == 0) {
    printf("[Child] pid = %d running ...\n", getpid());
    sleep(4);
    printf("[Child] exit\n");
    _exit(EXIT_SUCCESS);
}
```

主循环：
```c
while (!g_need_exit) {
    pause();
    if (g_got_usr1) { printf("[Main] Received SIGUSR1!\n"); g_got_usr1 = 0; }
    if (g_got_chld) {
        int wstatus;
        while (waitpid(-1, &wstatus, WNOHANG) > 0) {
            printf("[Main] Successfully reclaimed a child process!\n");
        }
        g_got_chld = 0;
    }
}
```

## 3. 关键 syscall / 信号机制

| 项 | 角色 | 易踩坑 |
|---|---|---|
| `sigaction(signum, &act, NULL)` | 安装 / 查询 handler；POSIX 标准 | 返回值应检查 |
| `kill(pid, signum)` / `raise()` | 发信号 | 普通用户只能给同 uid 进程发 |
| `pause()` | 阻塞到**任意**信号到达 | 不受 SA_RESTART 影响，永远返回 -1 + EINTR |
| `waitpid(-1, &s, WNOHANG)` | 非阻塞收尸，配合 SIGCHLD 标志 | `while > 0` 循环收多个；用 `WIFEXITED` / `WEXITSTATUS` 解码 |
| `fork()` 返回 `clone(..., SIGCHLD, ...)` | kernel 承诺 child 死时给 parent 发 SIGCHLD | 这是 SIGCHLD 的来源 |
| `volatile sig_atomic_t` | handler ↔ 主循环的标志 | handler 里**只能写这种类型的全局变量**才安全 |

## 4. 三大原则（写进脑子）

### 4.1 async-signal-safety
handler 里**只能调** async-signal-safe 函数（`man 7 signal-safety`）：
- ✅ `write` / `read` / `_exit` / `kill` / `pause` / `sigaction`
- ❌ `printf` / `fprintf` / `malloc` / `exit` / `strlen` / 任何 stdio

**安全模式**：handler 只翻 `volatile sig_atomic_t` 标志，主循环检查后再 printf / fprintf。demo 里 `handler_usr1/chld/int` 全是这个套路。

### 4.2 handler 自身不能被自己的信号重入
默认行为：进入 handler 时，**当前信号自动加入进程的 signal mask**，handler 跑完才解除。所以同一个信号不会重入 handler；但**不同信号**之间没有这个保护。

### 4.3 不用 `signal()`，用 `sigaction()`
`signal()` 在 System V 和 BSD 上语义不一致（System V: handler 跑完 handler 不重置；BSD: 重置）。`sigaction()` 是 POSIX 标准、语义确定。

## 5. strace 看什么

```bash
strace -e trace=rt_sigaction,clone,wait4,exit_group -f ./build/signal_demo
```

实际抓到（已加批注）：
```
rt_sigaction(SIGUSR1, {sa_handler=0x...c2a9, sa_mask=[],
                       sa_flags=SA_RESTORER|SA_RESTART,
                       sa_restorer=0x737867845330}, NULL, 8) = 0
rt_sigaction(SIGCHLD, {sa_handler=0x...c2c1, ...}) = 0
rt_sigaction(SIGINT , {sa_handler=0x...c2d9, ...}) = 0
#                                              ↑
#                              sa_restorer 是 glibc 自动塞的 trampoline（用户→内核跳板）
#                              SA_RESTART 是你显式设的

clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|SIGCHLD,
      child_tidptr=0x...) = 17790
#                            ↑
#                flags 里带 SIGCHLD → kernel 承诺 child 退时给 parent 发 SIGCHLD

[pid 17790] exit_group(0)               = ?       ← child _exit(0) 实际触发的 syscall
[pid 17790] +++ exited with 0 +++

--- SIGCHLD {si_signo=SIGCHLD, si_code=CLD_EXITED, si_pid=17790,
             si_uid=1000, si_status=0, si_utime=0, si_stime=0} ---
#    ↑
#    strace 顺手打出的 siginfo：si_code=CLD_EXITED 是子进程正常退出；
#    si_status=0 就是 child 的 exit code

wait4(-1, [{WIFEXITED(s) && WEXITSTATUS(s) == 0}], WNOHANG, NULL) = 17790
#                  ↑
#      strace 直接把 wstatus 解成宏：WIFEXITED 真、WEXITSTATUS==0

wait4(-1, 0x7fff..., WNOHANG, NULL) = -1 ECHILD (没有子进程)
#                                  ↑
#            while 循环条件不满足，循环退出
```

## 6. 测试结果

| Case | 操作 | 结果 |
|---|---|---|
| 启动 | `./build/signal_demo` | 打印 PID + Tips；fork 后 child 4 秒退出；父 waitpid 收尸；继续 pause |
| Ctrl-C | 进程在 pause 时按 ^C | 收到 SIGINT → `g_need_exit=1` → 跳出循环 → `[Main] exit` |
| `kill -USR1 <pid>` | 另终端发 | `[Main] Received SIGUSR1!` |
| `kill -INT <pid>` | 等同 Ctrl-C | 同上 |

## 7. 易踩坑（避坑清单更新）

1. **handler 调 printf → UB**：handler 里如果调 printf，可能死锁 stdio 锁、或在多线程程序里直接段错误。必须翻标志 + 主循环处理。demo 已经做对。
2. **SIGCHLD handler 不 waitpid → 僵尸**：
   - 默认 `SIGCHLD` 行为是忽略；handler 若只翻标志不 waitpid，child 进 Z 状态。
   - demo 里 handler 翻标志 + 主循环 `waitpid(..., WNOHANG)` 收尸，**两者缺一不可**。
3. **`waitpid` 必须用 `while > 0` 循环收**：
   - SIGCHLD 在 kernel 里会**合并**（同一信号的 pending 实例只保留一个），即便 N 个 child 同时死，handler 只跑一次。
   - 单次 waitpid 可能漏收。demo 用了循环，正确。
4. **`WIFEXITED` / `WEXITSTATUS` 解码 wstatus**：
   - demo 里 wstatus 被收下但没用上。下一步优化点。
5. **handler 死循环 + 标志没复位 → 忙等**：
   - demo 在主循环里复位标志。正确。
6. **`sigaction` 返回值不检查**：
   - 工程代码应检查 `== 0`。
7. **stdio buffer 在 `_exit` 前没 flush（隐藏 bug）**：
   - 子进程 `printf("[Child] exit\n"); _exit(EXIT_SUCCESS);` 里的 "[Child] exit" **可能丢**——`_exit` 不 flush stdio buffer。修法：调 `fflush(stdout)` 再 `_exit`，或直接 `write(STDOUT_FILENO, ...)`（async-signal-safe）。
   - **本 demo 默认终端行缓冲，运气好没丢**；重定向到文件（块缓冲）必丢。
   - 当前**保留此 bug 作为学习记录**，等熟练信号后再回头修。
8. **pause() 与标志位的 lost-wakeup race（理论漏洞）**：
   - 时序：主循环检查 `!g_need_exit` → 还没调 `pause()` 时 SIGCHLD 到达 → handler 翻标志 → `pause()` 永久阻塞（信号已被消费过）。
   - 本 demo child sleep 4 秒、parent 几乎立刻进 pause()，实际撞不上。
   - **正路**：用 `sigsuspend()` 把"检查标志 + 阻塞"做成原子；或 self-pipe / eventfd。
   - 当前**保留此漏洞**作为对信号机制的深入理解锚点；熟练后改 `sigsuspend` 版本。

## 8. SA_RESTART 语义澄清

`SA_RESTART` 影响哪些阻塞 syscall？

| syscall | SA_RESTART 后被信号打断时 | 备注 |
|---|---|---|
| `read` / `write`（普通 fd） | 自动重启 | ✅ |
| `accept` | 自动重启 | ✅（server 必备）|
| `recv` / `send` / `recvfrom` / `sendto` | 自动重启 | ✅ |
| `pause` | **永远返回 -1 + EINTR** | ❌ SA_RESTART 不影响 |
| `sleep` / `nanosleep` | **永远返回剩余时间 + EINTR** | ❌ |
| `waitpid(pid, ..., 0)` 阻塞模式 | **不被 SA_RESTART 重启** | ❌ |

man 原文：`pause`、`sleep` 不在 restart 名单里。**想要"信号唤醒 → 立刻处理"**反而不能给它们加 SA_RESTART；本 demo 给 SIGUSR1/CHLD/INT 都加了 SA_RESTART，但 pause() 该被 EINTR 唤醒还是会被唤醒，跟 SA_RESTART 无关。

## 9. 关键认知

- **handler 是被 kernel "插入"到用户态执行的**：从你代码看是函数调用，从内核看是一次栈切换（通过 sa_restorer trampoline）。这就是为什么 handler 里不能调非 async-signal-safe 函数——栈切换时锁状态可能不一致。
- **`volatile sig_atomic_t` 的两个修饰缺一不可**：`volatile` 防止编译器优化（保证每次读写内存）；`sig_atomic_t` 保证读写是原子的（int 类型在所有 POSIX 平台都原子）。
- **flag 模式 vs self-pipe**：本 demo 是 flag 模式，理论有 lost-wakeup。生产 daemon 几乎都用 self-pipe 或 eventfd——把信号转成 fd 可读事件喂给主循环的 select/poll/epoll。这也是为什么 signal 在高性能服务器里最终被 libev/libuv 替代。
- **SIGCHLD 是 kernel 通过 `clone(..., SIGCHLD, ...)` 承诺的**：不是 handler 自己产生的；如果不注册 handler，child 死时 parent 收 SIGCHLD 默认行为是忽略 → 但 child 进 zombie 状态直到 parent `wait()`。
- **`wait4` 是 `waitpid` 的底层 syscall**：man waitpid 实际指向 wait4。strace 显示 `wait4` 而不是 `waitpid`。

## 10. Capstone 对应

信号在 Capstone 里的角色（不是装饰，是骨架）：

| 信号 | 作用 | 工程细节 |
|---|---|---|
| `SIGHUP` | 重新加载配置（车载温采里：远程升级配置后通知 daemon 重读）| handler 里只设 `reload_flag`，主循环检查后重读文件 + 重新初始化 sensor |
| `SIGCHLD` | 收尸报警子进程 / OTA 子进程 | handler + `waitpid(..., WNOHANG)` 循环 |
| `SIGINT` / `SIGTERM` | 优雅退出：刷 buffer / 关 fd / 写"正常下线"日志 | 不能直接 `_exit`，要给主循环收尾的机会 |
| `SIGPIPE` | 写端对端已关的 pipe/socket | 必须 `signal(SIGPIPE, SIG_IGN)` 或 `MSG_NOSIGNAL`，否则 daemon 被一根断网线打死 |
| `SIGUSR1` / `SIGUSR2` | 自定义事件（dump 状态 / 进入 debug 模式） | handler 只设标志，主循环处理 |

**实际工程补充**（不只是 demo）：
- `signal(SIGPIPE, SIG_IGN)` 必须在 daemon 启动最早装；fifo_chat Day 2 已留 TODO，本 Day 把这个补上：
  ```c
  // fifo_chat.c 启动时：
  signal(SIGPIPE, SIG_IGN);   // 配合 write 返回值检查
  ```
- 车载 daemon 通常还装 `SIGUSR1` 当"现场 dump 状态"触发（出问题现场抓现场）。

## 11. Day 4 预习

`mmap_share`：共享内存 + POSIX 信号量同步。

核心机制：
- `mmap(NULL, size, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)`
- 两个进程 `open` 同一文件 → mmap 同一段物理页 → 零拷贝共享
- 写入方：`memcpy(shared_buf, &data, sizeof(data)); sem_post(sem);`
- 读取方：`sem_wait(sem); memcpy(&data, shared_buf, sizeof(data));`

要踩的坑：
- 父子 vs 无亲：用同一文件名约定（`/tmp/week4_share.bin`），谁先创建 / 何时 unlink
- 同步：mmap 没有原子性，必须配 sem；本 demo 用 POSIX named sem（`sem_open`）
- `shm_open` 需链接 `-lrt`
- 跨进程可见：MAP_SHARED 是关键；MAP_PRIVATE 改了也不通知别人
- 删除：`munmap` + `close` + `shm_unlink`（POSIX）或 `shmctl(IPC_RMID)`（System V）

可串的 Capstone 场景：reader 把温度值写到 mmap ring buffer，aggregator 从同一 buffer 读出来做滤波 / 上报。**比 pipe 快**（零拷贝）、比 socket 简单（不走协议），**比 signal 信息量大**（整段结构体而不是一个 int）。

## 12. 报告修订记录

- 2026-08-18 初版
