# Day 1: pthread_hello（线程生命周期 + 参数传递 + 退出码）

**日期**：2026-08-20  
**工具**：`pthread_create` / `pthread_join` / `pthread_detach` / `pthread_exit` + strace  
**对象**：`./build/pthread_hello`（实际编译产物 `pthread_demo`）

## 1. 目标

最小可用 pthread demo，覆盖 4 个核心 API + 1 个最经典的入门坑：

| API / 机制 | 验证目标 |
|---|---|
| `pthread_create` | 创建线程；内核层是 `clone(...)` |
| `pthread_join` | 阻塞等线程退出 + 取 `pthread_exit` 传出来的退出码 |
| `pthread_detach` | 让线程自销，main 不 join 也能正常回收 |
| `pthread_exit` | 线程主动退出 + 返回值（用 `(void*)(intptr_t)val` 强转） |
| **`&i` 参数陷阱** | 多线程读同一地址 = 大家都看到循环末值 |

5 线程（3 joinable + 2 detached）+ 3 trap 线程（`&i` 演示）+ 1 个对照实验（`(void*)(intptr_t)i`）。

## 3. 关键代码骨架

### 3.1 worker_arg_t + 通用 worker

```c
typedef struct {
    int sleep_sec;
    char *name;
    int behavior_id;
    int need_free;   // 标记是否需要 worker 自己 free
} worker_arg_t;

static void *worker(void *arg) {
    worker_arg_t *wa = (worker_arg_t *)arg;
    printf("[%s] starting, TID = %lu, behavior_id = %d\n",
           wa->name, (unsigned long)pthread_self(), wa->behavior_id);
    sleep(wa->sleep_sec);
    printf("[%s] done after %d sec\n", wa->name, wa->sleep_sec);

    int ret_code = wa->sleep_sec;
    if (wa->need_free) {            // 生命周期管理：worker 自己决定 free
        if (wa->name) free(wa->name);
        free(wa);
    }
    pthread_exit((void *)(intptr_t)(ret_code));
}
```

### 3.2 `&i` 陷阱 + 对照

```c
/* --- 陷阱版：3 个线程共享 &shared_i --- */
int shared_i = 0;
for (int i = 0; i < 3; i++) {
    shared_i = i;   // 循环结束 = shared_i = 2
    pthread_create(&trap_tids[i], NULL, trap_worker, &shared_i);
}

/* --- 对照版：3 个线程各自拿到 i 的副本 --- */
for (int i = 0; i < 3; i++) {
    pthread_create(&trap_tids[i], NULL, trap_worker, (void *)(intptr_t)i);
}
```

## 4. 关键 syscall / pthread API 角色

| 调用 | 角色 | 易踩坑 |
|---|---|---|
| `pthread_create(&tid, NULL, worker, arg)` | 创建线程 | 返回 0 = 成功；不检查返回值 = 隐藏失败 |
| `pthread_join(tid, &retval)` | 阻塞等 + 取退出码 | join 已 detach 的线程 = EINVAL |
| `pthread_detach(tid)` | 让线程自销 | detach 后不能再 join |
| `pthread_exit((void*)retval)` | 线程主动退出 + 返回值 | retval 必须是稳定的内存（堆/全局），不能是栈 |
| `pthread_self()` | 取 TID | `pthread_t` 不能直接 printf，要 `(unsigned long)` 强转 |

## 5. 内核层：pthread 是 `clone` + `futex`

`pthread_create` 内部 = `clone(CLONE_VM | CLONE_FILES | CLONE_FS | CLONE_SIGHAND | CLONE_THREAD, ...)`。  
`pthread_join` 内部 = `futex(FUTEX_WAIT_BITSET | FUTEX_CLOCK_REALTIME)` 阻塞。  
线程退出时 = `futex(FUTEX_WAKE_PRIVATE)` 唤醒 join。

## 6. strace 看什么

```bash
strace -f -e trace=clone,futex,exit_group,set_robust_list -tt ./build/pthread_demo
```

### 6.1 线程创建 + robust futex 注册

```
14:57:18.837937 set_robust_list(0x78ce4f401a20, 24) = 0    ← 主线程先注册
=== Starting Threads ===
strace: Process 386849 attached                               ← 5 个工作线程
[pid 386849] set_robust_list(0x78ce4efff9a0, 24) = 0
...
[pid 386856] set_robust_list(0x78ce4b7f89a0, 24) = 0       ← 每个线程 1 次
```

**`set_robust_list(head, len)` 是 NPTL 给每个线程设置的 robust futex 列表**：
- 当线程**异常退出**（如 futex 等待中被信号杀死），kernel 会扫描这个列表
- 帮线程清理它持有的 mutex（标记 `FUTEX_OWNER_DIED`）
- 这是 pthread 比裸 clone 安全的关键机制

### 6.2 join 时阻塞 futex

```
[pid 386848] 14:57:18.841434 futex(0x78ce4d7fc990, FUTEX_WAIT_BITSET|FUTEX_CLOCK_REALTIME, 386852, NULL) <unfinished ...>
#   ↑
#   主线程 join Worker-0，阻塞在 futex 上
```

### 6.3 线程退出 + 唤醒

```
[Worker-0] done after 1 sec
[pid 386852] 14:57:19.841764 futex(0x78ce4f400230, FUTEX_WAKE_PRIVATE, 2147483647) = 0
[pid 386852] 14:57:19.841877 +++ exited with 0 +++
[pid 386848] 14:57:19.842030 <... futex resumed>) = 0      ← 主线程从 join 醒来
[Main] Thread 0 joined, exit_code=1
```

### 6.4 glibc stdio 内部锁（trap 线程）

```
[pid 386850] 14:57:20.839494 futex(0x78ce4f205710, FUTEX_WAIT_PRIVATE, 2, NULL) <unfinished ...>
 [Trap] thread id = 2
[pid 386849] 14:57:20.839824 futex(0x78ce4f205710, FUTEX_WAKE_PRIVATE, 1) = 1
...
 [Trap] thread id = 0
```

**这一段 futex 互相 wait/wake 是 glibc 给 printf 加的内部锁**——保证多线程同时 printf 时一行不被截断。  
**EAGAIN 是 futex 抢锁失败的经典返回值**。  
（Day 2 mutex 阶段会显式做这件事。）

## 7. 测试结果

### 7.1 基础输出

```
=== Starting Threads ===
[Worker-0] starting, TID = ..., behavior_id = 0
[Worker-1] starting, TID = ..., behavior_id = 1
[Worker-2] starting, TID = ..., behavior_id = 2
[Worker-3] starting, TID = ..., behavior_id = 3
[Worker-4] starting, TID = ..., behavior_id = 4
[Worker-0] done after 1 sec
[Main] Thread 0 joined, exit_code=1
[Worker-1] done after 2 sec
[Main] Thread 1 joined, exit_code=2
[Worker-2] done after 3 sec
[Main] Thread 2 joined, exit_code=3
[Main] Joins done. Exiting...
[Worker-3] done after 4 sec
[Worker-4] done after 5 sec
```

**观察**：
- 创建顺序：0/1/2/3/4
- 退出顺序：0/1/2/3/4（sleep 时长顺序）
- join 顺序：按 tid 数组顺序（0/1/2），但每个 join 实际等到对应线程完成

### 7.2 `&i` 陷阱 vs 对照实验

**陷阱版**（3 个线程都传 `&shared_i`）：
```
[Trap]got value = 2   ← 三个都是 2
[Trap]got value = 2
[Trap]got value = 2
```

**对照版**（`(void *)(intptr_t)i` 强转）：
```
[Trap] thread id = 1   ← 各自不同（顺序因 sleep 唤醒时机而乱）
[Trap] thread id = 2
[Trap] thread id = 0
```

**结论**：传 int 值 vs 传 int* 是天壤之别。

### 7.3 top -H 验证线程数

第一次跑 `top -H -p $(pgrep pthread_demo)` 抓到 `Threads: 0 total`——**进程已退出**。  
这是 top 时机问题，不是 bug。  
**正确做法**：把 main 末尾 `sleep(2)` 改 `sleep(10)`，另一个终端立刻 `top -H`；或用 `cat /proc/<pid>/status | grep Threads` 在程序运行中抓。  
**待改进**：在 Day 1 完整版里加一个长版本（`./pthread_demo --hold`），便于 top 验证。

## 8. 易踩坑（避坑清单 Day 1 更新）

1. **`&loop_var` 陷阱**：所有线程拿到循环末值，不是自己期望的 i。修法：`(void*)(intptr_t)i` 强转，或 malloc 一份独立内存。
2. **编译必须 `-pthread`**：不仅 link 选项，还定义 `_REENTRANT` 宏，影响 stdio 锁的实现。不加可能编译过但运行崩。
3. **pthread_join 不能 join 已 detach 的线程**：返回 EINVAL。
4. **新线程默认 joinable**：必须 `pthread_join` 或 `pthread_detach` 二选一，**否则线程状态在进程退出后才回收**（不算 leak，但 joinable 状态机不闭环）。
5. **pthread_exit 传栈变量会失效**：返回值必须指向堆/全局/静态。
6. **detached 线程 printf 丢输出**：main 退出时 detached 线程还在跑 → stdio buffer 没机会 flush。**必须 fflush + sleep 兜底**。
7. **pthread_t 不能直接 printf**：要 `(unsigned long)` 强转，否则格式不匹配（pthread_t 在 glibc 是 `unsigned long`，在 musl 是结构体，跨平台更不能用）。
8. **`set_robust_list` 是什么**：NPTL 给每个线程注册的 robust futex 列表，用于线程异常退出时清理它持有的 mutex。Day 2 会再撞到。
9. **glibc printf 自带内部锁**：多线程 printf 不会一行被截断。但**业务数据 race 还是得自己加 mutex**——这是 Day 2 的核心。
10. **futex dance in strace**：strace 看到频繁 `futex(WAIT/WAKE_PRIVATE, 1) = 0/1/-1 EAGAIN`——这是线程间同步的标准模式。

## 9. 关键认知

- **线程 vs 进程**：线程 = `clone(CLONE_VM | CLONE_FILES | ...)`，共享**地址空间 / fd 表 / 信号处理**。进程 = 完全隔离。所以 IPC（fd / shm）解决"跨进程"，pthread 锁（mutex / condvar）解决"跨线程"——两者**机制完全不同**。
- **`(void*)(intptr_t)val` 是 pthread 传值的标准 trick**：pthread_create 第 4 参数只能传 `void*`，要传 int 必须强转 `intptr_t`（**不是 `int`**——int 64 位平台上可能丢高位）。
- **pthread_exit vs return**：worker 里 return 也能让线程退出（带返回值），但 pthread_exit 更明确"我是线程退出"。两者 join 拿到的 retval 含义一样。
- **robust futex 是 NPTL 的安全网**：进程崩溃时如果有线程拿着 mutex，kernel 帮标 `FUTEX_OWNER_DIED`，下个 waiter 看到这个标志就知道"上一个持锁人死了"，自动清理。这是 pthread 阶段 vs 裸 futex 阶段的关键差异。
- **stdin/stdout 是 FILE\*，printf 走 stdio 缓冲**：stdout 在多个线程下有内部锁，**但只锁 FILE\* 内部结构**，不锁你的业务数据。**业务数据 race 必须自己加锁**——这是 Day 2 的入口。

## 10. Capstone 对应

pthread 阶段对应 Capstone 的"**进程内多线程模块**"：

```
┌────────────────────────────────────────────────┐
│           Capstone main daemon (多线程)         │
│                                                │
│  [采集线程]  ──┐                                │
│  [采集线程]  ──┼──> ring buffer ──> [聚合线程]   │
│  [采集线程]  ──┘                  ──> [报警线程] │
│                                       ──> [上报线程] │
│                                                │
│  pthread_mutex  + pthread_condvar 同步         │
│  Week 3 epoll 监听外部事件（按键 / 信号）       │
└────────────────────────────────────────────────┘
```

**Day 1 的产出**：理解"线程是怎么活的"——生命周期 / 参数 / 退出码。  
**Day 2-4 会逐步加锁、加条件变量、加 ring buffer**——Capstone 的多线程骨架成形。
