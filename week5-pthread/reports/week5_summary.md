# Week 5 总结：pthread + 同步原语 + 跨进程 IPC
日期：2026-08-20 ~ 2026-08-22
覆盖：线程生命周期 / mutex / rwlock / spinlock / atomic / condvar / 跨进程 pthread + IPC
状态：✅ 全部完成

## 1. 这一周学了什么

| Day | 程序 | 关键 API | 学到的能力 |
|---|---|---|---|
| 1 | `pthread_hello` | `pthread_create` / `join` / `detach` / `exit` | 线程生命周期 + 参数传递 + 退出码 |
| 2 | `race_fix` | `pthread_mutex` + `pthread_once` + **tsan** | 互斥锁 + 死锁（Coffoff）+ 数据竞争检测 |
| 3 | `rwlock_atomic` | `pthread_rwlock` + `pthread_spinlock` + `<stdatomic.h>` | 三种同步原语 + chrono 性能对比 |
| 4 | `condvar_pipeline` | `pthread_cond_wait` + `signal` + `broadcast` | 条件变量 + 环形缓冲 + producer/consumer |
| 5 | `pthread_ipc_bridge` | `pthread_*attr_setpshared` + `setrobust` + shm | **跨进程** pthread + 跨进程 ring buffer |

## 2. 5 天的主线

不是"5 个独立的 pthread 主题"，而是**一条递进的脉络**：

```
线程怎么活（Day 1）
    ↓
线程怎么互斥（Day 2：mutex）
    ↓
线程怎么"读多写少" / lock-free（Day 3：rwlock + atomic）
    ↓
线程怎么等条件成立（Day 4：condvar + ring buffer）
    ↓
线程 + 同步怎么跨进程（Day 5：setpshared + shm）
```

每一层都在解决上一层的边界问题：
- Day 1：单线程能跑
- Day 2：多线程**不撕数据**
- Day 3：多线程**高性能**（rwlock / lock-free）
- Day 4：多线程**等条件**（producer/consumer）
- Day 5：进程间同步（跨进程 pthread + shm）

## 3. 反复出现的 5 个核心概念

### 3.1 同步原语的选择树

```
需要互斥？
├─ 单变量简单操作 → atomic (lock-free)
├─ 复合操作 → mutex
└─ 读多写少 → rwlock

需要等条件成立？
├─ 是 → condvar（必须配 mutex）
└─ 否 → mutex / atomic

需要跨进程？
└─ 是 → mutexattr setpshared + setrobust
```

### 3.2 同步原语三态（mutex / condvar 三态）

pthread mutex 在 futex 层有**三态**（Day 2 总结）：
| futex value | 含义 |
|---|---|
| 0 | mutex free |
| 1 | mutex locked, no waiter |
| 2 | mutex locked, with waiter |

死锁的 strace 签名：两条 mutex futex value=2 同时 WAIT，没 WAKE。

### 3.3 生命周期管理

每个 demo 都涉及创建 / 运行 / 退出三个阶段：

| 阶段 | 关键动作 |
|---|---|
| 创建 | pthread_mutex_init / pthread_cond_init / pthread_create |
| 运行 | lock / unlock / wait / signal |
| 退出 | pthread_mutex_destroy / pthread_cond_destroy / pthread_join / **SIGINT handler 做 cleanup** |

**关键认知**：cleanup 必须做对——少了 destroy 会泄漏内核对象，少了 SIGINT handler 会卡死。

### 3.4 async-signal-safety

pthread 阶段反复撞到这条规则：
- Day 1：handler 里只能翻 `volatile sig_atomic_t` 标志
- Day 2：handler 里不能调 printf / malloc
- Day 3：handler 不能持锁调阻塞 syscall（spinlock）
- Day 5：handler 里用 `write(STDOUT_FILENO, ...)` 不用 printf

`man 7 signal-safety` 是 pthread 阶段必须打印贴在桌边的参考。

### 3.5 边界 vs 性能

| 场景 | 锁选择 | 原因 |
|---|---|---|
| 短持锁 + 高竞争 | mutex | futex 阻塞不浪费 CPU |
| 短持锁 + 无竞争 | spinlock | 避免 futex syscall |
| 短读 + 多读者 | rwlock | 读可并发 |
| 单变量 counter | atomic | lock-free，最快 |
| 等条件成立 | condvar | 唯一选择 |
| 跨进程 | mutex setpshared + ROBUST | 跨进程必备 |

## 4. 5 天踩过的坑（避坑清单汇总）

### 通用类
1. **pthread_exit 传栈变量会失效**：返回值必须指向堆/全局
2. **`&i` 陷阱**：所有线程拿到循环末值
3. **printf 在 SIGINT handler 里**：可能死锁 stdio 锁
4. **mutex 持锁调阻塞 syscall**：其他线程死等你
5. **tsan 必须 `-g`**：否则报告定位不到行号
6. **tsan 不能跟 strace 同时**：混用会乱
7. **strace 看 futex dance**：wait / wake / EAGAIN 是同步标准模式

### pthread 特有
8. **`pthread_join` 不能 join 已 detach 的线程**：EINVAL
9. **`pthread_cond_wait` 必须 while 循环**：伪唤醒 + 多消费者竞争
10. **lost-wakeup 是 tsan 检测不到的 bug**：所有 mutex/condvar 操作都正确但消息丢了
11. **deadlock Coffman 4 条件**：trylock 破坏"持有并等待"
12. **memory_order_relaxed 不建立 happens-before**：counter 可以，producer/consumer 必须用 acquire/release
13. **spinlock 多线程反而比 mutex 慢**：竞争激烈时空转浪费 CPU

### 跨进程特有
14. **`pthread_*attr_setpshared` 忘设**：默认 process-private，跨进程看不到
15. **跨进程 mutex 必须 ROBUST**：owner 崩溃后 mutex 永久死锁
16. **reader 重复 init mutex**：覆盖 writer 的 mutex → 状态错乱
17. **reader 也 unlink shm**：writer 还没退出就 unlink → mmap 断开
18. **reader 卡在 cond_wait**：writer 没写 sentinel 就退出
19. **SIGKILL 跳过 cleanup**：必须靠 cleanup 命令 / 启动脚本兜底

## 5. 知识体系里的位置

Week 5 是 Week 3 (epoll/fork) + Week 4 (IPC) 的**纵向深化**：

```
Week 3: epoll + fork              → 多进程 + 事件驱动 (横向：跨进程)
Week 4: pipe / FIFO / signal / shm → IPC 工具箱      (横向：跨进程)
Week 5: pthread + 同步 + 跨进程 pthread                (纵向：同进程 + 跨进程)
                                ↓
                          Capstone 阶段：
                          epoll + pthread + IPC 混合架构
                          跨进程 pthread + shm 是核心
```

**Week 5 完成后，Capstone 主循环的所有组件都已就位**：
- 多进程架构（Week 3 fork）
- 进程间通信（Week 4 IPC 全套）
- 多线程同步（Week 5 pthread + 同步原语）
- 跨进程 ring buffer（Week 5 Day 5）

## 6. 自我评价

### 做到的
- 5 天 5 个程序，每个都有 strace / tsan 验证 + 学习报告
- Day 1-4 各自发现真 bug 并修复（`&i` 陷阱 / scanf 死循环 / usleep warning / 死锁 / 类型不匹配）
- Day 5 闭环了"跨进程 pthread + sentinel"的完整设计
- 调试方法从"猜"进化到"strace 实测 + tsan 自动检测"
- 知识体系建立：从单线程 → 多线程 → 跨进程

### 没做到的
- 综合项目：5 个 demo 还是"孤立的 demo"，没串成 Capstone 组件的完整工程代码
- 性能调优：没测过不同 cap 容量、不同 N_CONSUMERS 的吞吐差异
- 错误处理：很多 perror 后直接 exit，工程应该 graceful shutdown
- 日志：所有 demo 都是 stdout，工程应该 syslog / 专用日志

## 7. 待改进 / 留作 Week 6+ 的项

### Week 6 综合项目
- 用 Week 1-5 的全部工具搭一个完整的 Capstone 雏形
- 至少包含：epoll + pthread + shm + 信号
- 真实编译 + 跑通 + strace + tsan 验证

### 后续阶段
- lock-free 队列（libuv / DPDK 范畴）
- 线程池框架
- NUMA 亲和性（pthread_setaffinity_np）
- io_uring（Linux 5.1+ 的新异步 IO）

## 8. 与未来学习路线的关系

按你定的路线：
```
Linux系统编程
 ├─ File I/O              ✅ (Week 1-2)
 ├─ Debug工具             ✅ (Week 1-2)
 ├─ fork / epoll           ✅ (Week 3)
 ├─ IPC                    ✅ (Week 4)
 ├─ pthread + 同步         ✅ (Week 5 ← 当前)
 ├─ Socket                 ⏳ (Week 6)
 └─ 网络IO模型 / epoll     ⏳ (Week 6)
        ↓
Linux综合项目                ⏳ (Week 7)
        ↓
操作系统                     (后续)
        ↓
ARM / 交叉编译               (后续)
        ↓
UART / I2C / SPI / CAN       (后续)
        ↓
RTOS                         (后续)
        ↓
车载Linux项目                 (后续)
        ↓
大三暑假实习                  ← 最终目标
```

Week 5 已完成。下一步 Week 6 进入 Socket + 网络IO模型，离 Capstone 更近一步。

## 9. 报告修订记录

- 2026-08-22 初版
- 2026-08-22 用户实测：5 天 5 个程序全部跑通 + 报告完整
- 2026-08-22 Day 4 迭代：1P+2C 设计（用户决策）→ lost-wakeup 在 mutex 序列化下未触发，但代码层面 if 仍是错的
- 2026-08-22 Day 5 迭代：加 sentinel 解决 reader 卡死；SIGINT handler 改 write 替代 printf
- 2026-08-22 Day 5 修复：reader fd 泄漏（g_shm_fd 未存）