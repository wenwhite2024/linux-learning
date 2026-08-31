# Day 2: race_fix（数据竞态 + pthread_mutex + pthread_once + 死锁）

**日期**：2026-08-20  
**工具**：`pthread_mutex` / `pthread_once` / ThreadSanitizer + strace  
**对象**：`./build/race_fix {race|mutex|once|deadlock|deadlock-real}`

## 1. 目标

5 个 mode，覆盖 Day 2 三大主题：

| Mode | 主题 | 关键 API | 预期结果 |
|---|---|---|---|
| `race` | 数据竞态 | （无锁）| tsan 报 race；counter 可能 = 80000 但 tsan 不认 |
| `mutex` | 互斥锁修复 | `pthread_mutex_lock/unlock` | counter = 80000；tsan 0 warning |
| `once` | 一次性初始化 | `pthread_once` | init 只跑 1 次（80000 次调用） |
| `deadlock` | 死锁场景 + trylock 兜底 | `pthread_mutex_trylock` | 2 线程都退出 |
| `deadlock-real` | 真死锁 | `pthread_mutex_lock`（顺序不一致）| 两个 mutex futex 同时挂起 |

## 2. 关键代码骨架

### 2.1 全局资源

```c
static int             counter = 0;
static pthread_mutex_t mtx     = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t mtx_a   = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t mtx_b   = PTHREAD_MUTEX_INITIALIZER;

static pthread_once_t  g_once       = PTHREAD_ONCE_INIT;
static int             g_once_inited = 0;
```

### 2.2 race vs mutex 对比

```c
/* mode=race：无锁，tsan 会报 */
static void *inc_race(void *arg) {
    (void)arg;
    for (int i = 0; i < N_ITERS; i++) {
        counter++;     // 读 + 加 + 写，3 步非原子
    }
    return NULL;
}

/* mode=mutex：pthread_mutex 修复 */
static void *inc_mutex(void *arg) {
    (void)arg;
    for (int i = 0; i < N_ITERS; i++) {
        pthread_mutex_lock(&mtx);
        counter++;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}
```

### 2.3 pthread_once（mode=once）

```c
static void init_once(void) {
    g_once_inited++;
    printf("[Init] one-time init count = %d by thread %lu\n",
           g_once_inited, (unsigned long)pthread_self());
}

static void *worker_once(void *arg) {
    (void)arg;
    for (int i = 0; i < N_ITERS; i++) {
        pthread_once(&g_once, init_once);    // 8 线程 × 10000 次都调，只跑 1 次
    }
    return NULL;
}
```

### 2.4 死锁 + trylock（mode=deadlock / deadlock-real）

```c
/* trylock 兜底版：不死锁 */
static void *worker_deadlock(void *arg) {
    int id = (int)(intptr_t)arg;
    if (id == 0) {
        pthread_mutex_lock(&mtx_a);
        printf("[A] got a, trying b...\n");
        usleep(100000);
        int ret = pthread_mutex_trylock(&mtx_b);
        if (ret == EBUSY) {
            printf("[A] b busy, releasing a and giving up\n");
            pthread_mutex_unlock(&mtx_a);
            return NULL;
        }
        pthread_mutex_unlock(&mtx_b);
        pthread_mutex_unlock(&mtx_a);
    } else {
        pthread_mutex_lock(&mtx_b);
        printf("[B] got b, trying a...\n");
        usleep(100000);
        int ret = pthread_mutex_trylock(&mtx_a);
        if (ret == EBUSY) {
            printf("[B] a busy, releasing b and giving up\n");
            pthread_mutex_unlock(&mtx_b);
            return NULL;
        }
        pthread_mutex_unlock(&mtx_a);
        pthread_mutex_unlock(&mtx_b);
    }
    return NULL;
}

/* 真死锁版：A 拿 a 等 b，B 拿 b 等 a */
static void *worker_deadlock_real(void *arg) {
    int id = (int)(intptr_t)arg;
    if (id == 0) {
        pthread_mutex_lock(&mtx_a);
        usleep(100000);
        pthread_mutex_lock(&mtx_b);     // 卡死
        ...
    } else {
        pthread_mutex_lock(&mtx_b);
        usleep(100000);
        pthread_mutex_lock(&mtx_a);     // 卡死
        ...
    }
}
```

## 3. 关键 pthread API 角色

| API | 角色 | 易踩坑 |
|---|---|---|
| `pthread_mutex_lock(&mtx)` | 阻塞拿锁 | 拿不到就阻塞；持锁调阻塞 syscall = 其他线程死等 |
| `pthread_mutex_unlock(&mtx)` | 释放锁 | 必须由持锁线程释放；跨线程 unlock = UB |
| `pthread_mutex_trylock(&mtx)` | 非阻塞尝试 | 拿到返回 0，拿不到返回 EBUSY（不是 -1）|
| `PTHREAD_MUTEX_INITIALIZER` | 静态初始化 | 仅用于静态/全局 mutex；动态 mutex 用 pthread_mutex_init |
| `pthread_once(&once, fn)` | 多线程安全的"一次性初始化" | 内部用 mutex + flag；替代"check-then-init" race |
| `PTHREAD_ONCE_INIT` | pthread_once 静态初始化 | 同 mutex |

## 4. 死锁的 Coffman 4 条件

| 条件 | 含义 | trylock 破坏了哪个 |
|---|---|---|
| **互斥** | 资源一次只能被一个线程持有 | — |
| **持有并等待** | 持有一个锁的同时等另一个 | ✓ trylock 拿不到就放弃，不阻塞等 |
| **不可抢占** | 锁只能由持锁线程主动释放 | — |
| **循环等待** | A 等 B 的锁，B 等 A 的锁 | — |

**实际工程里破坏"持有并等待"的常见做法**：
- trylock + backoff + retry
- **lock ordering**：强制所有线程按同一顺序加锁（mtx_a → mtx_b）

**lock ordering 是更优解**：不依赖运气（trylock 可能一直抢不到），保证不锁死。

## 5. tsan 实测

### 5.1 mode=race（tsan 报 2 warnings）

```
SUMMARY: ThreadSanitizer: data race race_fix.c:71 in inc_race
  Read of size 4 at 0x... by thread T2:
    #0 inc_race race_fix.c:71
  Previous write of size 4 at 0x... by thread T1:
    #0 inc_race race_fix.c:71
ThreadSanitizer: reported 2 warnings
Final counter = 80000 (Expected 80000)
```

**关键认知**：final counter = 80000 **不等于 race 没发生**。
- x86 强内存模型下 `counter++` 是单条 `inc` 指令，race window 极小
- 在 ARM / RISC-V 弱内存模型上，结果可能差几百到上千
- 多核竞争激烈（>4 核）时 x86 也会丢
- **tsan 的 warning 才是真实证据**——"看起来正确"不是"真的正确"

### 5.2 mode=mutex（tsan 0 warning）

```
=== mode=mutex (加锁, 预期 = 80000) ===
Final counter = 80000 (Expected 80000)
```

tsan 看到 mutex acquire/release 配对 → 认为 happens-before 成立 → 0 warning。

### 5.3 mode=once

```
=== mode=once (pthread_once 一次性初始化) ===
[Init] one-time init count = 1 by thread 139719436396224
Final g_once_inited = 1 (Expected 8)
```

8 线程 × 10000 次都调 `pthread_once`，但 `init_once` 只跑 1 次。

## 6. strace 实测（mutex 内部 = futex dance）

```bash
strace -f -e trace=futex,set_robust_list ./build/race_fix mutex
```

节选：
```
futex(0x5649bae0a0c0, FUTEX_WAIT_PRIVATE, 2, NULL) <unfinished>  ← mutex lock
futex(0x5649bae0a0c0, FUTEX_WAKE_PRIVATE, 1) = 0
futex(0x5649bae0a0c0, FUTEX_WAIT_PRIVATE, 2, NULL) <unfinished>
...
[pid] <... futex resumed>) = -1 EAGAIN                       ← 抢锁失败
futex(0x5649bae0a0c0, FUTEX_WAKE_PRIVATE, 1) = 1               ← 唤醒 1 个 waiter
```

**这是 mutex 内部的 futex dance**：
- value=2 → mutex locked + 1 waiter → 必须 syscall 唤醒
- EAGAIN → futex value 在我检查和等待之间被改了 → 重试
- 0/1/-1 EAGAIN 三种返回是 futex 协议的标准模式

## 7. strace 实测（deadlock-real：死锁证据）

```bash
strace -f -e trace=futex ./build/race_fix deadlock-real
```

Ctrl-C 的那一刻抓到的：
```
[pid 410579] futex(0x7f896e1fe990, FUTEX_WAIT_BITSET|..., 410581, NULL) <unfinished>
                              ↑ main 在 pthread_join worker B

[pid 410581] futex(0x55b2e924a040, FUTEX_WAIT_PRIVATE, 2, NULL) <unfinished>
                              ↑ worker B 等 mtx_a，futex value=2（locked + waiter）

[pid 410582] futex(0x55b2e924a080, FUTEX_WAIT_PRIVATE, 2, NULL)
                              ↑ worker A 等 mtx_b，futex value=2（locked + waiter）
^C
```

**两个 mutex futex 同时挂起，value 都 = 2，没有任何 WAKE——死锁的教科书证据**。

## 8. futex value 三态（glibc NPTL mutex 实现）

| futex value | 含义 |
|---|---|
| 0 | mutex free |
| 1 | mutex locked, no waiter（轻量级 CAS 路径）|
| 2 | mutex locked, **with waiter**（必须 syscall 唤醒）|

**死锁时两条 mutex value 都 = 2**：都有 waiter 挂着，但没人会 unlock → waiter 永远不醒。

## 9. 测试结果汇总

| Mode | counter | tsan warnings | 状态 |
|---|---|---|---|
| `race` | 80000（运气）| 2 | race 仍发生；不能靠结果判断 |
| `mutex` | 80000 | 0 | ✅ 修复 |
| `once` | g_once_inited = 1 | 0 | ✅ 8 线程只 init 1 次 |
| `deadlock` | — | 0 | ✅ trylock 兜底，2 线程退出 |
| `deadlock-real` | — | — | ✅ 死锁（futex WAIT × 2 挂起） |

## 10. 易踩坑（避坑清单 Day 2 更新）

1. **结果对 ≠ 无 race**：tsan 说有就有；x86 race window 小不代表 ARM 上没事
2. **mutex 持锁调阻塞 syscall = 性能灾难**：其他线程死等你；临界区只放纯内存操作
3. **mutex 跨线程 unlock = UB**：必须由持锁线程 unlock
4. **trylock 返回 EBUSY 不是 -1**：errno 不是 errno，是返回值
5. **pthread_once 不是"只跑一次就完"**：init 函数跑完后 `g_once` 仍然可用，但不会再调 init
6. **lock ordering 优于 trylock**：trylock 靠运气，可能一直抢不到；ordering 强制顺序，不依赖运气
7. **tsan 必须有 -g**：否则报告定位不到行号（"??:0"）
8. **tsan 不能跟 strace 同时**：内部 syscall 混用会乱；分开两遍跑
9. **futex value = 2 是 deadlock 的 strace 签名**：两条 mutex 同时 value=2 + 没 WAKE = 死锁
10. **stdin/stdout 的内部 futex 不是死锁的一部分**：看到 0x7fff... 地址的 futex 是 stdio 锁，不是业务锁

## 11. 关键认知

- **pthread_mutex 是 NPTL 在用户态实现的 futex lock**：mutex 三态（0/1/2）对应"无锁 / 锁了无 waiter / 锁了有 waiter"，状态机清晰
- **tsan 是 pthread 阶段瑞士军刀**：靠 happens-before 分析，不是靠概率跑
- **lock ordering 是工程首选**：比 trylock + retry 更可预测
- **mutex 不是性能优化，mutex 是正确性工具**：race window 小不代表对
- **死锁的 strace 特征**：两条 mutex futex value=2 同时 WAIT，没 WAKE
- **pthread_once 是 pthread 阶段一次性初始化标准答案**：替代容易出错的 "check-then-init"

## 12. Capstone 对应

mutex / pthread_once / lock ordering 直接对应 Capstone 的多线程模块：

| pthread 阶段学到的 | Capstone 应用 |
|---|---|
| `pthread_mutex` | 共享 ring buffer 的写 / 读互斥 |
| `pthread_once` | 单例资源（log fd / config 句柄）一次性初始化 |
| **lock ordering** | 多 ring buffer 多线程避免死锁 |
| **tsan** | Capstone 编译默认开 tsan，自动检测 race |

**真工程里 mutex 的取舍**：
- 持锁时间 < 1μs：mutex 没问题
- 持锁时间 > 10μs：考虑 rwlock / seqlock / lock-free（Day 3-4 会涉及）
- 持锁时间 > 100μs：考虑拆锁 / 异步队列

## 13. Day 3 预习

`rwlock_atomic`：rwlock + spinlock + atomic。

| 原语 | 适用场景 | 局限 |
|---|---|---|
| `pthread_rwlock` | **读多写少**（配置 / 状态 / 路由表）| 写锁饥饿；Linux 实现复杂 |
| `pthread_spinlock` | **持锁极短**（us 级）+ 不可睡眠上下文 | 长持锁 = 浪费 CPU；不能持锁调阻塞 syscall |
| `<stdatomic.h>` | **lock-free 计数器 / flag** | 复合操作不原子；ABA 问题 |

Day 3 会：
- 用 chrono 计时，对比 mutex vs rwlock vs spinlock vs atomic 的性能差异
- 演示 "spinlock 持锁调 sleep" 会发生什么
- 演示 atomic_fetch_add / compare_exchange_weak 写 lock-free 计数器
- 验证：如果 spinlock 持锁 sleep，其他 spin 在该 CPU 上的线程会**空转 100% CPU**

## 14. 报告修订记录

- 2026-08-20 初版
- 2026-08-20 用户实测：5 mode 全跑通；tsan 报 2 race；strace 抓到死锁 futex value=2 × 2
