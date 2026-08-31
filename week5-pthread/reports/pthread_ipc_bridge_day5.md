# Day 5: pthread_ipc_bridge（pthread + IPC 跨进程 ring buffer）

**日期**：2026-08-22  
**工具**：`shm_open` + `mmap(MAP_SHARED)` + `pthread_mutex/condvar` 跨进程 + sentinel  
**对象**：`./build/pthread_ipc_bridge {writer|reader|cleanup}`

## 1. 目标

Week 5 综合——把 Day 1-4 的 pthread 工具 + Week 4 的 mmap + POSIX shm 串成跨进程 ring buffer。这是 Capstone 阶段的核心组件。

3 个 mode：
| Mode | 角色 | 关键操作 |
|---|---|---|
| `writer` | 模拟 sensor reader 写采样 | shm_open + ftruncate + mmap + init mutex/condvar + 写 sentinel + unlink |
| `reader` | 模拟 aggregator 读并打印 | shm_open（无 O_CREAT）+ mmap + magic 验证 + 检测 sentinel 退出 |
| `cleanup` | 清 /dev/shm 残留 | shm_unlink |

## 2. 跨进程 pthread 的关键设置

**默认的 pthread_mutex / condvar 是 process-private 的**——不同进程看不到同一把锁。必须显式 `setpshared(PROCESS_SHARED)`：

```c
pthread_mutexattr_t ma;
pthread_mutexattr_init(&ma);
pthread_mutexattr_setpshared(&ma, PTHREAD_PROCESS_SHARED);
pthread_mutexattr_setrobust(&ma, PTHREAD_MUTEX_ROBUST);   // 跨进程必须 ROBUST
pthread_mutex_init(&r->mtx, &ma);
pthread_mutexattr_destroy(&ma);

pthread_condattr_t ca;
pthread_condattr_init(&ca);
pthread_condattr_setpshared(&ca, PTHREAD_PROCESS_SHARED);
pthread_cond_init(&r->not_full, &ca);
pthread_cond_init(&r->not_empty, &ca);
pthread_condattr_destroy(&ca);
```

## 3. Sentinel 模式（跨进程优雅退出）

reader 不知道 writer 什么时候退出。如果 reader 只靠 `pthread_cond_wait(&not_empty)`，**writer 退出后 reader 永远等下去**。

**修法**：writer 写完最后一条数据后，写一个**特殊 sentinel**（`seq=-1`），reader 检测到就退出。

```c
// writer 末尾
sample_t poison_pill = { .seq = -1, .temp = 0.0f, .ts = time(NULL) };
safe_mutex_lock(&mtx);
while (count == CAP) pthread_cond_wait(&not_full, &mtx);
buf[head] = poison_pill;
head = (head + 1) % CAP;
count++;
pthread_cond_signal(&not_empty);
pthread_mutex_unlock(&mtx);
// 然后 shm_unlink + cleanup + 退出

// reader 读到数据后检查
sample_t s = buf[tail];
tail = (tail + 1) % CAP;
count--;
pthread_cond_signal(&not_full);
pthread_mutex_unlock(&mtx);

if (s.seq == -1) {
    printf("[Reader] got sentinel, exiting\n");
    running = 0;   // 跳出 while 循环
}
```

**这是 Day 4 lost-wakeup 的"对偶版本"**：
- Day 4：if vs while 决定 consumer 能否正确读到
- Day 5：sentinel 决定 consumer 能否**知道 producer 退出**

## 4. async-signal-safe 的 SIGINT handler

**早期版本**：
```c
static void on_sigint_writer(int sig) {
    (void)sig;
    shm_unlink(SHM_NAME);
    cleanup_on_exit();
    printf("[Writer]SIGINT caught,clean up\n");   // ← printf 在 signal handler 里！
    _exit(0);
}
```

**问题**：printf 不是 async-signal-safe。如果 SIGINT 打断了一个 stdio 操作（持着 stdio 锁），handler 里再 printf 会**死锁**。早期版本能跑通是运气好——打断的是 `usleep`。

**正确版本**（用 `write`）：
```c
static void on_sigint_writer(int sig) {
    (void)sig;
    signal(SIGINT, SIG_DFL);     // 恢复默认，防止信号嵌套
    shm_unlink(SHM_NAME);
    cleanup_on_exit();
    const char msg[] = "[Writer] SIGINT, cleaned\n";
    write(STDOUT_FILENO, msg, sizeof(msg) - 1);   // write 是 async-signal-safe
    _exit(0);
}
```

## 5. 测试结果

### 5.1 writer + reader 并发跑

```bash
# 终端 A
./build/pthread_ipc_bridge writer
# 终端 B./build/pthread_ipc_bridge reader
```

输出（节选）：
```
[Writer] starting, PID = ...
[Writer] Shared memory ready.Producing 100 messages...
[Writer] Produced seq = 0
...
[Writer] Produced seq = 99
[Writer] All data sent. Sending sentinel (-1) to notify reader...
[Writer] exited

[Reader] starting, PID = ...
[Reader] Shared memory ready.Consuming messages...
[Reader] got seq = 0,temp = 20.0,ts = ...
...
[Reader] got seq = 99,temp = 29.9,ts = ...
[Reader] got sentinel, exiting...
```

**关键观察**：
- ✅ 跨进程 mutex / condvar 同步成功，reader读到的数据**完整无撕裂**
- ✅ sentinel 触发 reader 自动退出（不需要 Ctrl-C）
- ✅ writer 主动 unlink + cleanup，**无 shm 残留**

### 5.2 writer Ctrl-C 中途退出

```bash
# 终端 A
./build/pthread_ipc_bridge writer
# ^C（writer 跑到一半）
```

输出：
```
^C[Writer]SIGINT caught,exited(unlinked shm)
```

- ✅ SIGINT handler 走 `on_sigint_writer`（unlink + cleanup）
- ⚠️ reader（如果还在跑）会卡在 `pthread_cond_wait(&not_empty)`，因为 writer 没写 sentinel

**这是设计权衡**：Ctrl-C 终止 = 异常退出，不写 sentinel。reader 只能 Ctrl-C 退出或等超时。

### 5.3 SIGKILL 强杀

```bash
kill -9 $(pgrep -f 'pthread_ipc_bridge writer')
```

- ❌ SIGKILL 不能被捕获，writer 的 `on_sigint_writer` 不会跑
- ⚠️ shm 残留在 /dev/shm
- ✅ `./build/pthread_ipc_bridge cleanup` 手动清理

## 6. Robust mutex（处理 owner 崩溃）

```c
static int safe_mutex_lock(pthread_mutex_t *mtx) {
    int rc = pthread_mutex_lock(mtx);
    if (rc == EOWNERDEAD) {
        // 之前持有 mutex 的进程崩溃了 → 接管
        pthread_mutex_consistent(mtx);
        printf("[Bridge] recovered from dead owner\n");
    } else if (rc != 0) {
        fprintf(stderr, "mutex_lock: %s\n", strerror(rc));
    }
    return 0;
}
```

**怎么测**：
```bash
# 终端 A
./build/pthread_ipc_bridge writer &
# 终端 B./build/pthread_ipc_bridge reader &
# 等 writer 写了几条后，模拟崩溃
kill -9 $(pgrep -f 'pthread_ipc_bridge writer')
# reader 下次 lock 会收到 EOWNERDEAD，打印 "recovered from dead owner"
```

**本次没跑这个测试**（kill -9 需要单独的验证 session），代码已就绪。

## 7. 关键认知

- **`pthread_*attr_setpshared(PROCESS_SHARED)` 是跨进程 pthread 的前提**：忘设 = 不同进程看不到同一把锁
- **跨进程 mutex 必须 ROBUST**：owner 崩溃后 mutex 不能永久死锁，否则另一个进程 `lock` 永远阻塞
- **POSIX shm 是 tmpfs 文件**：`/dev/shm/<name>` 在 tmpfs 里。shm_unlink 立即移除 name，但 inode 残留直到所有 refcount 归零
- **sentinel 是跨进程"退出信号"的标准模式**：Day 4 lost-wakeup 的对偶——Day 4 是"consumer 如何正确读"，Day 5 是"consumer 如何知道 producer 退出"
- **SIGINT handler 只能调 async-signal-safe 函数**：printf 不是；write 是。man 7 signal-safety 是铁律
- **SIGKILL 不能被捕获**：任何"我退出时做 cleanup"的代码都依赖信号捕获，SIGKILL 直接绕过 → 外部 watchdog / 启动脚本兜底
- **跨进程 tsan 检测不到**：tsan 只看进程内 happens-before。跨进程 race 要靠正确代码 + 仔细 review
- **writer / reader 不应同时 unlink**：writer 退出时 unlink，reader 不 unlink。否则 writer 退出后 reader mmap 被断开

## 8. 易踩坑（避坑清单 Day 5 更新）

1. **`pthread_mutexattr_setpshared` 忘设**：默认 process-private，跨进程看不到
2. **跨进程 mutex 没设 ROBUST**：owner 进程崩溃后 mutex 永久死锁
3. **reader 重复 init mutex**：覆盖 writer 的 mutex → 状态错乱（writer 唯一初始化）
4. **reader 也 unlink shm**：writer 还没退出就 unlink → mmap 断开
5. **SIGINT handler 调 printf**：可能死锁 stdio 锁。用 `write(STDOUT_FILENO, ...)`
6. **reader 卡在 `pthread_cond_wait`**：writer 没写 sentinel 就退出。加 sentinel 是标准做法
7. **SIGKILL 跳过 cleanup**：必须靠 cleanup 命令 / 启动脚本兜底
8. **shm_open 缺 O_CREAT / O_RDWR**：reader 必须 `O_RDWR` 无 `O_CREAT`，否则会创建新 shm
9. **ftruncate 必须 writer 调**：reader 不要重复调（如果 size 已对）
10. **magic 字段验证**：不同进程用相同 SHM_NAME 时防"attach 到错的 shm"

## 9. Capstone 对应

Day 5 是 Week 5 的产出闭环，对应 Capstone 的核心组件：

```
[采集子进程]  ──writer──> [mmap shared ring buffer]  ──reader──> [主进程 aggregator]
                              │
                         pthread_mutex (process-shared)
                         pthread_condvar (process-shared)
                         sentinel = writer_done
```

**Capstone 真实工程补充**：
- 共享内存加 `int writer_pid` + `long writer_heartbeat`，reader 检测 writer 是否还活着
- mutex 全部 ROBUST，任意进程崩溃都能接管
- 退出路径：所有进程都装 SIGINT handler（async-signal-safe）+ 双 sentinel
- 启动脚本：`rm -f /dev/shm/week5_bridge` + `mkdir -p /var/run/capstone`
- watchdog：systemd 监控 + 自动重启

## 10. Week 5 收尾

Day 1-5 全程覆盖 pthread 家族核心 API + 跨进程扩展。下一步是 Week 6 综合项目（用上 Week 1-5 的全部工具）。

## 11. 报告修订记录

- 2026-08-22 初版
- 2026-08-22 用户实测：writer + reader 并发跑 100 条 + sentinel → reader 自动退出，无残留
- 2026-08-22 用户迭代：加 sentinel 解决 reader 卡死；SIGINT handler 改 write 替代 printf
- 2026-08-22 用户修复：reader fd 泄漏（未在 g_shm_fd 存）
- 已知限制：writer Ctrl-C 中途退出 → reader 卡死（异常退出路径无 sentinel）
