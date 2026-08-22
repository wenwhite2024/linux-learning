# Week 5 — pthread + 同步原语

> 分支：`feat/week5-pthread`（Week 5 练习用，从 `feat/week4-ipc` 拉新分支）
> 前置：Week 3 (epoll + fork) ✅，Week 4 (pipe/FIFO/signal/shm+sem) ✅

## 为什么 pthread 是 IPC 之后的下一步

IPC 解决**进程间**通信——但同一个进程内多个执行流（线程）共享地址空间，**没有 fd 边界、没有 pipe 边界、没有 EOF**。这把 IPC 的"协议 + 边界"问题换成了"**同步**"问题：
- 线程 A 写到一半，线程 B 读到半成品 → 数据撕裂
- 线程 A 等条件 X，线程 B 设条件 X → lost wakeup（Day 3 signal 那块的同款问题）
- 线程 A 拿锁 1 等锁 2，线程 B 拿锁 2 等锁 1 → 死锁

pthread 阶段的核心就是**和这些同步原语打交道**，同时建立"线程 vs 进程"的边界感。

## 5 天计划

| Day | 程序 | 主题 | 关键 API |
|-----|------|------|----------|
| 1   | `pthread_hello`    | 线程生命周期 + 参数传递 + 退出码 | `pthread_create` `pthread_join` `pthread_detach` `pthread_exit` |
| 2   | `race_fix`         | 共享变量竞态 + 互斥锁 + tsan 入门 | `pthread_mutex_lock/unlock` `pthread_once` `-fsanitize=thread` |
| 3   | `rwlock_atomic`    | 读者写者锁 + 自旋锁 + 原子操作 | `pthread_rwlock_*` `pthread_spin_*` `<stdatomic.h>` |
| 4   | `condvar_pipeline` | 条件变量 + 环形缓冲 + 生产者消费者 | `pthread_cond_wait/signal/broadcast` + 进程内 ring buffer |
| 5   | `pthread_ipc_bridge` | **综合**：pthread 串 Week 3 epoll + Week 4 IPC | pthread mutex + condvar + mmap + 信号 |

每天跑完写一份 `reports/<topic>_day<N>.txt`。

## 为什么是这 5 个主题，不是别的

| 同步原语 | 适用场景 | 局限 |
|----------|---------|------|
| `pthread_mutex` | 通用互斥，**绝大多数场景的首选** | 读写不区分；持锁时阻塞 = 上下文切换代价 |
| `pthread_rwlock` | **读多写少**（配置 / 路由表 / 状态）| 写锁饥饿问题；Linux 实现复杂 |
| `pthread_spinlock` | **持锁时间极短**（us 级）+ 不可睡眠上下文 | 长持锁 = 浪费 CPU；不能在持锁时调阻塞 syscall |
| `pthread_condvar` | **等待条件成立**（队列非空 / 数据到达）| 必须配 mutex；lost wakeup 是常见 bug |
| `<stdatomic.h>` | **lock-free 计数器 / flag** | 复合操作不原子；ABA 问题 |

5 天覆盖 pthread 家族核心 API + 配套同步原语。
**System V 信号量、文件锁 (`flock` / `fcntl`)** 留给综合项目阶段按需引入。

## Day 5 的核心：Capstone 最小可复用组件

Day 5 不是新 API，是**综合**：
- 在 Day 4 mmap_share 的基础上，把**进程内 ring buffer** 升级为**跨进程可见的 ring buffer**
- pthread_mutex 放进共享内存（`pthread_mutexattr_setpshared`）→ 两个进程用同一把锁
- pthread_condvar 同样跨进程
- 主进程 / 子进程通过 mmap + pthread 同步 → 零拷贝高性能数据通路

这是 Capstone 里"reader 子进程写温度 + 主进程读并滤波"的**最小可用骨架**。

## 与之前几周的关系

```
Week 3: epoll + fork              → 多进程 + 事件驱动
Week 4: pipe / FIFO / signal / shm → IPC 工具箱
Week 5: pthread + 同步            → 把"靠进程隔离"换成"靠锁同步"
                                       ↓
                                  Capstone 阶段：epoll + pthread + IPC 混合架构
```

## 边界 / 易踩坑（先把避坑清单写在这里）

### pthread 通用
- **编译要 `-pthread`**：不仅 link 选项，还影响宏定义（`_REENTRANT`）；不加可能编译过但运行崩
- **新线程默认不 joinable = 泄露**：`pthread_detach` 或 `pthread_join` 二选一
- **参数传递陷阱**：`pthread_create` 第 3 个参数传 `&i` 而 `i` 是循环变量 → 所有线程拿到同一个值
- **返回值必须用 `pthread_exit` 传出**，不能用 return 的栈变量

### 锁
- **死锁的 4 个必要条件**（Coffman 条件）：互斥 / 持有并等待 / 不可抢占 / 循环等待。破坏任一即可
- **锁顺序不一致 = 死锁**：A 线程先 L1 后 L2，B 线程先 L2 后 L1 → 必锁死
- **持锁调阻塞 syscall = 别的线程死等你**：mutex 设计原则——**临界区里只做内存操作**
- **`pthread_cond_wait` 必须放在 while 循环里**（不是 if）——伪唤醒 + 多个消费者竞争

### tsan
- **tsan 编译选项**：`-fsanitize=thread -g`（必须有 `-g` 否则报告定位不到行号）
- **tsan 不是 100% 准确**：false positive / false negative 都有；但 95% 场景下它**能抓到你手写 printf 抓不到的竞态**
- **tsan 不能跑 + strace 同时**：tsan 内部用了一些 syscall，strace 混用会乱

## 验收标准

每个程序至少：
1. `cmake --build build` 编译干净（无 warning）
2. 跑出预期输出
3. `strace -f -e trace=clone,futex,exit_group` 验证 pthread 行为
4. Day 2 起 **tsan 跑一遍**（无 data race 报告，或有明确已知 race 的注释）
5. `top -H -p <pid>` 直观确认线程数
6. `reports/<topic>_day<N>.txt` 记录命令、输出、关键认知
7. 代码 review 检查：join vs detach、死锁可能、while vs if、async-signal-safe

## 工具配置

### CMakeLists 选项
```cmake
option(ENABLE_TSAN "Build with ThreadSanitizer (Day 2+)" OFF)
if(ENABLE_TSAN)
    add_compile_options(-fsanitize=thread -g)
    add_link_options(-fsanitize=thread)
endif()
```

### 推荐用法
```bash
cmake -B build -S . -DENABLE_TSAN=ON      # Day 2+
cmake --build build
./build/<program>                          # 跑功能
```

### 调试命令
```bash
strace -f -e trace=clone,futex,set_robust_list,exit_group -tt ./build/<program>
top -H -p <pid>                            # 看线程数和 CPU
cat /proc/<pid>/status | grep Threads      # 看线程数
```

## 不是目标

- 不深入 pthread 内核实现（NPTL / LinuxThreads 历史）
- 不写 lock-free 队列（那是 libuv / DPDK 范畴）
- 不做线程池框架（Capstone 阶段才需要）

