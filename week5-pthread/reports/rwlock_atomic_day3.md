# Day 3: rwlock_atomic（pthread_rwlock + pthread_spinlock + <stdatomic.h>）

**日期**：2026-08-21  
**工具**：`pthread_rwlock` / `pthread_spinlock` / `atomic_fetch_add` + chrono（clock_gettime）  
**对象**：`./build/rwlock_atomic {rwlock|spinlock|atomic|all}`

## 1. 目标

4 个 mode，覆盖 3 种高级同步原语 + 性能对比：

| Mode | 主题 | 关键 API |
|---|---|---|
| `rwlock` | 5 读者 + 1 写者，读可并发 | `pthread_rwlock_rdlock` / `wrlock` / `unlock` |
| `spinlock` | 短临界区 + 性能边界测试 | `pthread_spin_lock` / `unlock` |
| `atomic` | lock-free counter | `atomic_fetch_add_explicit(..., memory_order_relaxed)` |
| `all` | 一次性跑 3 种 + 输出对比表 | 上面三者 |

**核心目标不是"哪个最快"，而是理解"什么时候用什么"**。

## 2. 关键代码骨架

### 2.1 chrono 替代（clock_gettime）

```c
struct timespec ts_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);   // ← 必须 CLOCK_MONOTONIC，不受系统时间影响
    return ts;
}

static double ts_diff_sec(struct timespec t1, struct timespec t2) {
    return (t2.tv_sec - t1.tv_sec) + (t2.tv_nsec - t1.tv_nsec) / 1e9;
}
```

### 2.2 三种原语的对比 worker

```c
/* rwlock 读者 */
static void *reader_worker(void *arg) {
    for (int i = 0; i < N_ITERS; i++) {
        pthread_rwlock_rdlock(&rw);
        long val = counter_rwlock;
        (void)val;
        pthread_rwlock_unlock(&rw);
    }
    return NULL;
}

/* spinlock 短临界区 */
static void *inc_spin(void *arg) {
    for (int i = 0; i < N_ITERS * 10; i++) {
        pthread_spin_lock(&sp);
        counter_spin++;
        pthread_spin_unlock(&sp);
    }
    return NULL;
}

/* atomic lock-free counter */
static void *inc_atomic(void *arg) {
    for (int i = 0; i < N_ITERS * 10; i++) {
        atomic_fetch_add_explicit(&counter_atomic, 1, memory_order_relaxed);
        // ↑ 用 relaxed 而非 seq_cst：单纯 counter 不需要 happens-before
    }
    return NULL;
}
```

## 3. 关键 API 对比

| API | 锁类型 | 持锁行为 | 适用场景 |
|---|---|---|---|
| `pthread_mutex_lock` | 普通 mutex | 拿不到就 futex 阻塞（睡眠）| **通用首选** |
| `pthread_rwlock_rdlock` | 读锁（可并发）| 拿不到就 futex 阻塞 | **读多写少 + 读持锁时间长** |
| `pthread_rwlock_wrlock` | 写锁（独占）| 拿不到就 futex 阻塞 | 同上 |
| `pthread_spin_lock` | 自旋锁 | 拿不到就**空转 CPU** | **持锁极短 + 无竞争**（us 级） |
| `atomic_fetch_add` | 无锁原子 | 单条 CAS 指令 | **单纯 counter / flag** |

## 4. 性能实测（5R+1W, 短临界区）

### 4.1 `mode=rwlock` 反直觉的结果

```
rwlock time: 0.042 sec    ← 读可并发
mutex  time: 0.035 sec    ← 全串行，反而快 20%！
```

**为什么？** rwlock 不是"读可并发就一定快"。看临界区里做什么：

| 临界区工作 | rwlock 优势 | mutex 优势 |
|---|---|---|
| **纯读一个 long**（本 demo）| rdlock/wrlock/unlock 三次调用的开销 > "读一个 long"本身 | ✅ mutex 简单 |
| **读 + 重计算**（如解析 config 100μs）| ✅ 5 读者并发 = 5 倍加速 | mutex 全串行 |
| **写多读少** | rwlock writer 饥饿 | ✅ mutex 公平 |

**rwlock 真正赢的场景**是"读持锁时间足够长"：
```c
pthread_rwlock_rdlock(&rw);
usleep(100);              // 100μs 重活
long val = counter_rwlock;
pthread_rwlock_unlock(&rw);
```

### 4.2 `mode=spinlock` 单线程 vs 多线程

```
[5 线程]
spinlock: 0.225 sec    ← 5 线程竞争 spinlock = 大量空转
mutex:    0.252 sec

[1 线程]
spinlock: 0.018 sec    ← 单线程无竞争，纯 CAS
mutex:    0.280 sec    ← 单线程也要 futex syscall
```

**spinlock 的适用边界**：

| 场景 | 胜者 | 原因 |
|---|---|---|
| **无竞争**（1 线程）| spinlock 15 倍快 | 完全不进 kernel，纯用户态 CAS |
| **激烈竞争**（N 线程 ≥ CPU核数）| mutex 略胜 | spinlock 浪费 CPU 在空转 |

**临界点**：持锁时间 < 1μs 且竞争少 → spinlock；否则 mutex。

### 4.3 `mode=atomic` lock-free 完胜

```
atomic   : 0.017 sec    ← lock-free
spinlock : 0.220 sec
mutex    : 0.259 sec
```

**为什么 atomic 比 spinlock 还快**：
- spinlock 在多线程下会**空转**
- atomic 用单条 `lock xadd` 指令，**完全不阻塞、不空转**
- 多线程同时 atomic_fetch_add，硬件层排队，**没有锁**

**atomic 的局限**：只能做"单变量简单操作"。复合操作（`counter++` 然后 `if (counter > 100)`）不原子。

### 4.4 `mode=all` 综合对比

```
| Lock type          | Time (sec) | Notes            |
|--------------------|------------|------------------|
| rwlock (5R+1W)     |    0.042   | 读可并发         |
| mutex  (5R+1W)     |    0.035   | 全串行           |
| spinlock (短临界区)|    0.209   | 持锁极短         |
| mutex  (短临界区)  |    0.284   |                  |
| atomic_long        |    0.018   | lock-free        |
```

**注意**：表里 mutex 0.284 是 5 线程短临界区（spinlock 同条件），rwlock 0.035 是 5R+1W——**线程数和工作不同**，横向对比要小心。

## 5. memory_order 选择

`atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed)` —— **为什么用 relaxed？**

| memory_order | 同步语义 | 性能 |
|---|---|---|
| `relaxed` | 仅原子性，无同步 | **最快** |
| `acquire` / `release` | 建立 happens-before | 中 |
| `seq_cst` | 全序，最强 | **最慢** |

**本 demo 用 relaxed 对**：单纯 counter 累加，**没有别的线程需要"看到"counter 的中间值**。换 seq_cst 反而强制全序，性能下降 5-10 倍。

**什么时候必须用 seq_cst**：
- producer/consumer 模式（write 必须 release，read 必须 acquire）
- mutex / condvar 内部用的就是 acquire/release

## 6. tsan 验证（0 warning）

tsan 编译模式跑 4 个 mode：**0 warning**。

| Mode | tsan 行为 |
|---|---|
| rwlock | ✅ 0 warning（pthread_rwlock_lock/unlock 建立 happens-before）|
| spinlock | ✅ 0 warning |
| atomic | ✅ 0 warning（relaxed 也是原子，tsan 接受）|
| all | ✅ 0 warning |

**对比 Day 2 race mode**：直接 `counter++` 没锁，tsan 报 2 warnings。

## 7. strace 看什么（用户未贴，预期如下）

```bash
strace -f -e trace=futex ./build/rwlock_atomic spinlock   # 单线程
# 预期：完全无 futex syscall（spinlock 是纯用户态 CAS）

strace -f -e trace=futex ./build/rwlock_atomic mutex      # 短临界区 5线程
# 预期：大量 futex(WAIT_PRIVATE) / futex(WAKE_PRIVATE) dance
```

**spinlock 的 strace 应该是干净的 futex 输出**——这是它"不进 kernel"的证据。

## 8. 关键认知

- **mutex 是通用首选**：90% 场景用 mutex 就对了
- **rwlock 赢在"读持锁时间长"**：临界区里只读一个 long 时反而输
- **spinlock 赢在"无竞争 + 持锁极短"**：有竞争立刻换 mutex
- **atomic 赢在"lock-free"**：但只能做单变量简单操作
- **memory_order 决定性能**：relaxed 适合 counter / flag，acquire/release 适合 mutex / condvar
- **chrono 必须 CLOCK_MONOTONIC**：CLOCK_REALTIME 受系统时间调整影响，测时间差会乱

## 9. 易踩坑（避坑清单 Day 3 更新）

1. **rwlock 不是"读可并发就一定快"**：临界区里只读一个 long 时，rwlock 比 mutex 慢
2. **spinlock 持锁调阻塞 syscall = CPU 100%**：必须持锁时间 < 1μs
3. **spinlock 多线程无优势**：5 线程竞争 spinlock 比 mutex 还慢（空转浪费）
4. **atomic 只能单变量简单操作**：`counter++` 原子，`if (counter > 100 && flag)` 不原子
5. **memory_order_relaxed 不建立 happens-before**：counter 可以，但 producer/consumer 必须用 acquire/release
6. **`pthread_spinlock` 在 musl / macOS 不一定有**：可移植代码用 `__atomic_*` 内置或 volatile + CAS
7. **chrono 用 CLOCK_MONOTONIC，不用 CLOCK_REALTIME**：受系统时间影响
8. **`PTHREAD_SPINLOCK_INITIALIZER` 不存在**：spinlock 必须 `pthread_spin_init`
9. **rwlock 写锁容易饥饿**：glibc 实现 reader-preference，写者频繁时考虑 `PTHREAD_RWLOCK_PREFER_WRITER_NP`

## 10. Capstone 对应

| pthread 阶段学到的 | Capstone 应用 |
|---|---|
| `pthread_mutex` | ring buffer 读写互斥 |
| `pthread_rwlock` | 配置 / 路由表 / 状态查询（读多写极少） |
| `pthread_spinlock` | 进程内极短临界区（us 级 counter） |
| `<stdatomic.h>` | 采样计数器、上报计数器 |

**Capstone 主循环的同步策略**：
- **采样计数**（每次 sensor 读 +1）→ `atomic_fetch_add`（lock-free）
- **ring buffer 读写**→ `pthread_mutex` + 条件变量
- **配置查询**（极少写）→ `pthread_rwlock`
- **绝对不用 spinlock**（Capstone 是 daemon 不是高频内核模块）

## 11. Day 4 预习

`condvar_pipeline`：条件变量 + 环形缓冲 + 生产者消费者。

核心机制：
- `pthread_cond_wait(&cond, &mutex)`：**原子地释放 mutex + 阻塞**等待 cond signal
- `pthread_cond_signal(&cond)`：唤醒**一个**等待者
- `pthread_cond_broadcast(&cond)`：唤醒**所有**等待者（惊群）
- `pthread_cond_wait` **必须放在 while 循环里**——伪唤醒 + 多消费者竞争

要踩的坑：
- **`pthread_cond_wait` 必须 while 循环**（不是 if）——Day 1 的 `&i` 陷阱是 pthread 版"lost wakeup"
- **signal vs broadcast**：单消费者用 signal（避免惊群），多消费者用 broadcast
- **环形缓冲空/满判定**：size 字段 vs 留空槽位 vs 头尾距离
- **mutex 与 condvar 是一对**：condvar 必须在持锁状态下 wait，signal 在持锁状态下发

Day 4 是 pthread 阶段最复杂的一天——管道通信 + 同步原语 + 边界判定全用上。

## 12. 报告修订记录

- 2026-08-21 初版
- 2026-08-21 用户实测：4 mode 全跑；tsan 0 warning
- 反直觉发现：mutex 比 rwlock 在 5R+1W + 短读时更快
- 反直觉发现：spinlock 单线程 15 倍快于 mutex，但多线程几乎无差

## 附：编译 warning 修复建议

race_fix.c 编译时出现：
```
warning: implicit declaration of function 'usleep'
```

**原因**：`usleep` 在 POSIX 2008 被废弃，`_POSIX_C_SOURCE 200809L` 不再暴露它。

**修法**（任选一）：
- A. 文件顶部加 `#define _DEFAULT_SOURCE`（在 `_POSIX_C_SOURCE` 之前）
- B. 改用 `nanosleep({"0", 100000000}, NULL)`
- C. 加 `#define _XOPEN_SOURCE 500`

A 是兼容性最好的写法，建议加在 `_POSIX_C_SOURCE` 之前。
