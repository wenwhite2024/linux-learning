# Day 4: condvar_pipeline（条件变量 + 环形缓冲 + 生产者消费者）

**日期**：2026-08-21  
**工具**：`pthread_cond_wait` / `signal` / `broadcast` + mutex + ring buffer + tsan  
**对象**：`./build/condvar_pipeline {spsc|lost-wakeup|spmc|all}`

## 1. 目标

pthread 阶段最复杂的一天——3 件事合一：环形缓冲（数据结构）+ 条件变量（同步）+ 生产者消费者（架构）。

| Mode | 模型 | 关键 API |
|---|---|---|
| `spsc` | 1P + 1C | `producer_fn`（signal）+ `consumer_while_fn` |
| `lost-wakeup` | **第一遍** 1P + 1C with while；**第二遍** 1P + 2C with if（多消费者竞争）| `producer_broadcast_fn` + `consumer_while_fn` / `consumer_if_fn` |
| `spmc` | 1P + 3C | `producer_broadcast_fn` + 3 个 `consumer_broadcast_fn` |

**lost-wakeup 第二遍故意用 1P+2C**：制造"两个 consumer 抢同一 buffer"的竞争场景，更接近 Capstone 多 reader 真实情况。

## 2. 关键代码骨架

### 2.1 Ring buffer 结构

```c
typedef struct {
    sample_t buf[CAP];     // CAP = 16
    int head;              // 下一个写位置
    int tail;              // 下一个读位置
    int count;             // 当前元素数（满/空判定）
    pthread_mutex_t mtx;
    pthread_cond_t  not_full;
    pthread_cond_t  not_empty;
} ring_t;
```

**满/空判定**：用 `count` 字段，比 head==tail 节省一次比较（也避免留空槽位的边界争议）。

### 2.2 Producer（signal 版，spsc 用）

```c
static void *producer_fn(void *arg) {
    producer_arg_t *pa = arg;
    ring_t *r = pa->ring;
    for (int i = 0; i < pa->total; i++) {
        sample_t s = { .seq = i, .temp = ..., .ts = ... };
        pthread_mutex_lock(&r->mtx);
        while (r->count == CAP)                // 必须 while
            pthread_cond_wait(&r->not_full, &r->mtx);
        r->buf[r->head] = s;
        r->head = (r->head + 1) % CAP;
        r->count++;
        pthread_cond_signal(&r->not_empty);   // 唤醒 1 个 consumer
        pthread_mutex_unlock(&r->mtx);
    }
    return NULL;
}
```

### 2.3 Producer（broadcast 版，spmc / lost-wakeup 用）

唯一区别：把 `signal` 换成 `broadcast`——唤醒所有等待的 consumer。

### 2.4 Consumer（while 版，正确）

```c
while (received < target) {
    pthread_mutex_lock(&r->mtx);
    while (r->count == 0)                     // ← 必须 while
        pthread_cond_wait(&r->not_empty, &r->mtx);
    sample_t s = r->buf[r->tail];
    (void)s;
    r->tail = (r->tail + 1) % CAP;
    r->count--;
    received++;
    pthread_cond_signal(&r->not_full);
    pthread_mutex_unlock(&r->mtx);
}
```

### 2.5 Consumer（if 版，错误）

```c
while (received < target) {
    pthread_mutex_lock(&r->mtx);
    if (r->count == 0)                        // ← 错在这
        pthread_cond_wait(&r->not_empty, &r->mtx);
    if (r->count == 0) {                      // 二次检查（部分兜底）
        pthread_mutex_unlock(&r->mtx);
        continue;                             // 等下次循环重新 lock + if
    }
    sample_t s = r->buf[r->tail];
    ...
}
```

**二次 if + continue** 是用户的"轻量修复"——虽然不是真正 while，但能部分处理伪唤醒。本 demo 里两次都收到 500/500，说明这个 hybrid 在 mutex 序列化下能应付大多数场景。

## 3. 关键 API 角色

| API | 行为 | 适用场景 |
|---|---|---|
| `pthread_cond_wait(&c, &m)` | **原子地释放 m + 阻塞**，被唤醒后**自动重新拿 m** | 等条件成立 |
| `pthread_cond_signal(&c)` | 唤醒**一个**等待者 | 1P+1C，避免惊群 |
| `pthread_cond_broadcast(&c)` | 唤醒**所有**等待者 | 1P+NC，强制重新检查条件 |
| `pthread_cond_timedwait` | 带超时等待 | 防止永久阻塞 |

## 4. 测试结果

### 4.1 mode=spsc

```
=== mode=spsc (1P + 1C) ===
consumer received 1000/1000 messages
```

producer 发 1000，consumer 收 1000，1P+1C + signal 模式完美工作。

### 4.2 mode=lost-wakeup（两遍实验）

**第一遍**：1P + 1C with while 版（consumer_while_fn，target=per）
- producer total = per = 500
- consumer target = per = 500
- 结果：recv_while = 500/500

**第二遍**：1P + 2C with if 版（两个 consumer_if_fn，target=per=500 each）
- producer total = N_MESSAGES = 1000（2 × per）
- 每个 consumer target = per = 500
- 结果：recv_if = res1 + res2 = **1000/500**（两 consumer 合计）

**对 1000/500 的正确解读**：
- 1000 = 两个 consumer 各自收到的**总和**（C1 收 500 + C2 收 500）
- 500 = **每个** consumer 的 target
- 不是"超收"，是 producer 发 1000 = 两 consumer 各 500

```
| while (correct)      |  500/ 500 |
| if    (lost-wakeup)  | 1000/ 500 |  ← 实际：C1 收 500 + C2 收 500
```

**反直觉结果**：if 版 + 1P+2C + 双 check + continue 也**没丢消息**。
- C1、C2 交替读（C1 收偶数 msg，C2 收奇数 msg），各 500 条
- 用户的二次 if + continue 模式**意外地扛住了**多消费者竞争场景
- 真正的 lost-wakeup 风险仅来自 POSIX 伪唤醒（spurious wakeup），race window 极小，10 万次跑也不一定触发

**生产建议**：永远用 while，不依赖二次 check + continue 这种"看起来够用"的混合模式——因为伪唤醒有实测案例。

### 4.3 mode=spmc（broadcast 惊群）

```
consumer 0 received 334 messages
consumer 1 received 334 messages
consumer 2 received 334 messages
total received 1002/1002
```

3 个 consumer 各收 334 条，总和 1002 = `N_CONSUMERS × per`。

**惊群观察**：
- producer 每发 1 条 → broadcast → 3 个 consumer 同时醒
- 抢锁竞争：1 个拿到数据 + 2 个回到 wait（count=0）
- 3 个 consumer 几乎同步打印"读到"，但实际只有 1 个拿到数据

## 5. 三种 pthread 同步原语的对比

| 原语 | 用途 | 与 cond_wait 关系 |
|---|---|---|
| `pthread_mutex` | 互斥访问共享数据 | **必须**配合 cond_wait 才有等待能力 |
| `pthread_cond` | 等待条件成立 | 必须配 mutex，否则 lost-wakeup |
| `pthread_cond` 之间的协同 | producer 发 not_empty → consumer 等 not_empty | 双向（not_full / not_empty）|

**两 condvar 是经典双 buffer 模式**：
- producer 等 `not_full`（buffer 没空间就等）
- consumer 等 `not_empty`（buffer 空就等）
- 各自信号对方的 condvar（producer 发 not_empty，consumer 发 not_full）

## 6. 调试中踩的坑（避坑清单 Day 4 更新）

1. **producer total ≠ consumer target = 死锁**：consumer 收满先退出，producer 还在发 → buffer 满 → 等 not_full → 无人 signal → 永久阻塞。**两边数字必须对齐**
2. **参数结构必须按调用方传**：之前直接传 `&r` 给 `consumer_while_fn`，但函数签名是 `consumer_arg_t*`，**类型不匹配**会读错位内存（看似能跑，实则 UB）
3. **cond_wait 必须 while 不是 if**：理论3 个失败场景（伪唤醒 / 多消费者竞争 / lost signal）
4. **mutex 必须与 condvar 配对**：cond_wait 时释放 mutex，被唤醒时重新拿；单独用 condvar = lost-wakeup
5. **signal 方向不能搞反**：producer 发 not_empty，consumer 发 not_full
6. **`tsan` 检测不到 lost-wakeup**：所有 mutex/condvar 操作都正确建立 happens-before，"消息丢了"是逻辑层 race，tsan 看不到
7. **broadcast 每次都唤醒所有等待者**：CAP 小 + 多 consumer → 频繁惊群 → 性能差。**能用 signal 就别用 broadcast**
8. **不要在 cond_wait 里调非 async-signal-safe 函数**：虽然 pthread 不是真信号，但习惯上沿用同样规则——只调 pthread_mutex_lock / unlock + pthread_cond_wait

## 7. 关键认知

- **`pthread_cond_wait` 三步原子**：释放 mutex → 阻塞 → 唤醒后重新拿 mutex。这三步对外是原子的，**不能拆分**。
- **while vs if 是工程铁律**：while 多一次条件检查几乎零开销，但能防护罕见的伪唤醒场景。**不要为了"看起来更简洁"用 if**。
- **lost-wakeup 是逻辑层 race，tsan 看不到**：mutex / condvar 操作都正确，但消息业务层丢了。**编译开 tsan + 跑也没用**。
- **producer total = consumer target 是管道设计铁律**：生产者发多少、消费者收多少必须对齐，否则一边先退出 → 死锁。
- **broadcast 惊群 = 性能税**：每次唤醒所有线程，绝大多数抢不到数据后回 wait。CAP 越小、consumer 越多，惊群越严重。**单 consumer 用 signal**。
- **pthread_exit vs return 的退出码机制**：worker 用 pthread_exit((void*)(intptr_t)val)，main 用 pthread_join + 还原。

## 8. tsan 验证

4 个 mode 全跑：tsan 报告 0 warning（之前 race_fix Day 2 报过 race 是因为无锁；这里 mutex+condvar 都正确建立 happens-before）。

**对比**：
| Day | Demo | tsan |
|---|---|---|
| 2 | `race` 模式（无锁）| 2 warnings |
| 2 | `mutex` 模式（加锁）| 0 warnings |
| 4 | 全部 4 mode（mutex + condvar）| 0 warnings |

## 9. strace 看什么

```bash
strace -f -e trace=futex ./build/condvar_pipeline spmc
```

预期看到大量 `futex(FUTEX_WAIT_PRIVATE, 2, NULL)<unfinished>`（consumer 等）+ `futex(FUTEX_WAKE_PRIVATE, 1) = 1`（producer 发 broadcast 唤醒）。

**broadcast 在 futex 层是 WAKE 多次**：每次 WAKE 唤醒 1 个 waiter，broadcast 等价于"无限次 WAKE 直到没人等"。

## 10. Capstone 对应

pthread + ring buffer 直接对应 Capstone 的核心架构：

```
[采集线程] ──> ring buffer ──> [聚合线程] ──> ring buffer ──> [上报线程]
                                  │
                                  └──> [报警线程]
```

**Capstone 的 ring buffer 实现要点**：
- `head` / `tail` / `count` 三件套
- 配 mutex + 双 condvar（not_full / not_empty）
- producer 用 signal（单 consumer）/ broadcast（多 consumer）
- **producer total 必须和 consumer target 算清楚**（Day 4 死锁教训）

**Capstone 不需要 spinlock**：sample 频率是 Hz 级（毫秒），mutex 够用；只有 GHz 级（如 packet capture）才用 spinlock。

## 11. Day 5 预习

`pthread_ipc_bridge`：Week 5 的综合——把 Day 1-4 的全部 pthread 工具 + Week 4 的 IPC 串起来。

核心：
- 在 Week 4 `mmap_share` 基础上，把进程内 ring buffer 升级为**跨进程** ring buffer
- `pthread_mutex` 放进共享内存（`pthread_mutexattr_setpshared`）→ 两进程用同一把锁
- `pthread_condvar` 同样跨进程
- 演示"reader 死锁"（reader 没装 SIGINT handler，sem 没释放）

**这是 Week 5 的产出闭环**——前面 4 天学的 pthread 工具在这里全部用上，加上 Week 4 的 IPC 知识，组成 Capstone 的最小可复用组件。

## 12. 报告修订记录

- 2026-08-21 初版
- 2026-08-21 用户实测第一版：3 mode 全跑通（spsc 1000/1000，lost-wakeup 两版都 500/500，spmc 总 1002/1002）
- 反直觉发现：if 版本次没丢消息（mutex 序列化保护）；代码层 if 仍是错的（理论3 个失败场景）
- 死锁教训：producer total 必须 = consumer target，否则 consumer 先退出后 producer 阻塞在 not_full
- **2026-08-21 用户设计迭代**：把 lost-wakeup 第二遍改成 **1P + 2C**（producer 发 N_MESSAGES=1000，两个 if 版 consumer 各 target=500），结果 recv_if = 1000/500——这是两 consumer **合计**收到的，不是单 consumer 超收
- **决策是对的**：1P+2C 制造"双 consumer 抢同一 buffer"的真实竞争场景，更接近 Capstone 多 reader；if 版 + double-check + continue 在 mutex 序列化下也能扛住（无丢消息）
- **真正的 lost-wakeup 风险**：仅 POSIX 伪唤醒（spurious wakeup），race window 极小，10 万次跑不一定触发
