# Day 4: mmap_share（POSIX 共享内存 + POSIX 信号量）
日期：2026-08-19
工具：shm_open(3) / ftruncate(2) / mmap(2) / sem_open(3) / strace
对象：./build/mmap_share [writer|reader]

## 1. 目标

两个独立进程通过 **POSIX 共享内存** 通信，**POSIX 信号量** 同步读写：
- writer 从 stdin 读整数，写入共享内存（带 sem 保护）
- reader 每秒轮询共享内存，发现新值就打印
- writer 退出前写哨兵 `-1`，reader 看到就退出
- 启动时防御性清理残留 IPC 对象

## 2. 关键代码骨架

```c
#define SHM_NAME    "/week4_share"
#define SEM_NAME    "/week4_sem"
#define SHM_SIZE    sizeof(struct shared_data)
#define SENTINEL    (-1)    // 哨兵：reader 收到 -1 就退出

struct shared_data {
    int value;
};

// 健壮版 sem_wait：处理 EINTR
static int sem_wait_safe(sem_t *sem) {
    while (sem_wait(sem) == -1) {
        if (errno != EINTR) { perror("sem_wait"); return -1; }
    }
    return 0;
}

// 集中清理：munmap / sem_close / (writer 才做) shm_unlink + sem_unlink
static void cleanup(void *addr, sem_t *sem, int do_unlink) {
    if (addr != MAP_FAILED)  munmap(addr, SHM_SIZE);
    if (sem != SEM_FAILED)   sem_close(sem);
    if (do_unlink) {
        shm_unlink(SHM_NAME);
        sem_unlink(SEM_NAME);
        printf("[Writer] IPC object unlinked\n");
    }
}

int main(int argc, char **argv) {
    int is_writer = (strcmp(argv[1], "writer") == 0);

    // writer 启动时先 unlink 残留（防 POSIX sem 跨重启卡死）
    if (is_writer) { shm_unlink(SHM_NAME); sem_unlink(SEM_NAME); }

    int fd = is_writer
        ? shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666)
        : shm_open(SHM_NAME, O_RDWR, 0);

    if (is_writer) ftruncate(fd, SHM_SIZE);   // writer 独占设置大小

    struct shared_data *shm_ptr = mmap(NULL, SHM_SIZE,
                                       PROT_READ | PROT_WRITE,
                                       MAP_SHARED, fd, 0);
    close(fd);                                 // mmap 已持有引用，fd 可关

    sem_t *sem = is_writer
        ? sem_open(SEM_NAME, O_CREAT, 0666, 1)
        : sem_open(SEM_NAME, 0);

    if (is_writer) {
        // 初始化清零（防首写 0 漏报）
        sem_wait_safe(sem); shm_ptr->value = 0; sem_post(sem);

        char buf[64];
        while (fgets(buf, sizeof(buf), stdin) != NULL) {
            int val;
            // 关键！sscanf != 1 时才是输入无效，否则是合法输入被丢
            if (sscanf(buf, "%d", &val) != 1) {
                printf("[Writer] invalid input, please input integer\n");
                continue;
            }
            sem_wait_safe(sem);
            shm_ptr->value = val;
            sem_post(sem);
            printf("[Writer] write %d done\n", val);
        }
        // 写哨兵通知 reader 退出
        sem_wait_safe(sem); shm_ptr->value = SENTINEL; sem_post(sem);
        cleanup(shm_ptr, sem, 1);
    } else {
        int last_val = 0;
        while (1) {
            sem_wait_safe(sem);
            int cur = shm_ptr->value;
            sem_post(sem);

            if (cur == SENTINEL) {
                printf("[Reader] received sentinel(-1), grateful exit\n");
                break;
            }
            if (cur != last_val) {
                printf("[Reader] got new value: %d\n", cur);
                last_val = cur;
            }
            sleep(1);
        }
        cleanup(shm_ptr, sem, 0);
    }
}
```

## 3. 关键 syscall / API 角色

| 调用 | 角色 | 易踩坑 |
|---|---|---|
| `shm_open(name, O_CREAT\|O_RDWR, mode)` | 创建/打开 POSIX 共享内存对象 → `/dev/shm/<name>` | 需链 `-lrt`；权限 0666 不要给执行位 |
| `ftruncate(fd, size)` | 设置共享内存大小 | **只有创建者调**；已 mmap 的进程再调不影响 |
| `mmap(NULL, size, PROT_*, MAP_SHARED, fd, 0)` | 映射共享内存到进程地址空间 | MAP_SHARED 关键；mmap 后立即 close(fd) |
| `close(fd)` | 关 mmap 出来的 fd | mmap 已持有引用，**close 是安全的** |
| `sem_open(name, O_CREAT, mode, init_val)` | 创建/打开 POSIX 有名信号量 | glibc 内部会带随机后缀（详见 §5）|
| `sem_wait(sem)` | P 操作 / 减 1，0 时阻塞 | **会被信号中断返回 EINTR**，要循环重试 |
| `sem_post(sem)` | V 操作 / 加 1，唤醒等待者 | 不能让信号量溢出 |
| `munmap(addr, size)` | 解除映射 | 不要漏调，否则进程退出前不会刷 cache |
| `sem_close(sem)` | 关闭本进程的 sem 引用 | 只关引用，不删内核对象 |
| `shm_unlink(name)` / `sem_unlink(name)` | 删内核对象**名字** | 已 open 的 fd 不受影响；不调会留垃圾 |

## 4. 测试结果

### 4.1 正常通信

```
终端 A (writer):
$ ./build/mmap_share writer
[Writer] running, input integer to write:
5
[Writer] write 5 done
1
[Writer] write 1 done
^D                                              ← Ctrl-D EOF
[Writer] send sentinel(-1) to reader, prepare exit
[Writer] IPC object unlinked

终端 B (reader):
$ ./build/mmap_share reader
[Reader] running, waiting data...
[Reader] got new value: 5
[Reader] got new value: 1
[Reader] received sentinel(-1), grateful exit
```

双进程干净退出，sem + shm 都被 unlink。

### 4.2 EOF + 哨兵

writer 收到 stdin EOF → 跳出 while → 写 SENTINEL → cleanup。
reader 看到 SENTINEL → 跳出 while → cleanup。
**这是 Day 2 fifo_chat 残留问题的正解**（Day 2 当时"猜"了 SIGPIPE，实测发现不是；Day 3 学了 SIGINT handler，Day 4 用**哨兵协议**解决跨进程"通知对方退出"）。

### 4.3 防御性 unlink

writer 启动时先 `shm_unlink + sem_unlink`：
- 如果上次正常退出 → unlink 失败（ENOENT），但代码不检查，**不影响后续 O_CREAT**
- 如果上次异常退出残留 → unlink 成功，再 O_CREAT 建新的，避免读旧 sem 卡死

## 5. strace 看什么

### 5.1 writer 启动到退出

```bash
strace -e trace=openat,unlinkat,ftruncate,mmap,munmap,close -f ./build/mmap_share writer
```

```
openat(AT_FDCWD, "/dev/shm/week4_share", O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC, 0666) = 3
#                       ↑ 创建共享内存对象，fd=3
ftruncate(3, 4)                         = 0
#                       ↑ 设置 4 字节（sizeof int）
mmap(NULL, 4, PROT_READ|PROT_WRITE, MAP_SHARED, 3, 0) = 0x775567242000
#                       ↑ MAP_SHARED 关键；映射4字节到地址 0x...42000
close(3)                                = 0
#                       ↑ mmap 已持有引用，关闭 fd（正解）

openat(AT_FDCWD, "/dev/shm/sem.week4_sem", O_RDWR|O_NOFOLLOW|O_CLOEXEC) = -1 ENOENT
#                       ↑ glibc 先按"逻辑名"试，不带 O_CREAT → ENOENT
openat(AT_FDCWD, "/dev/shm/sem.D5mbGO", O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC, 0666) = 3
#                       ↑ glibc 内部用 O_EXCL + 随机后缀创建，避免和其他进程撞名
#                       ↑ ⚠️ 实际文件 ≠ /dev/shm/sem.week4_sem！
mmap(NULL, 32, PROT_READ|PROT_WRITE, MAP_SHARED, 3, 0) = 0x775567241000
close(3)                                = 0

[Writer] running, input integer to write:
5  →  sem_wait → 写 shm → sem_post → printf
1  →  同上
^D
munmap(0x775567242000, 4)               = 0     ← shm 解除映射
munmap(0x775567241000, 32)              = 0     ← sem 解除映射
[Writer] IPC object unlinked
+++ exited with 0 +++
```

### 5.2 reader 启动

```
openat(AT_FDCWD, "/dev/shm/week4_share", O_RDWR|O_NOFOLLOW|O_CLOEXEC) = 3
#                       ↑ reader 直接打开，O_CREAT 不需要（writer 已建）
mmap(NULL, 4, PROT_READ|PROT_WRITE, MAP_SHARED, 3, 0) = 0x7499565ec000
close(3)                                = 0

openat(AT_FDCWD, "/dev/shm/sem.week4_sem", O_RDWR|O_NOFOLLOW|O_CLOEXEC) = 3
#                       ↑ reader 按"逻辑名"打开，glibc 解析到实际文件
mmap(NULL, 32, PROT_READ|PROT_WRITE, MAP_SHARED, 3, 0) = 0x7499565eb000
close(3)                                = 0

[Reader] running, waiting data...
[Reader] got new value: 5
[Reader] got new value: 1
[Reader] received sentinel(-1), grateful exit
munmap(0x7499565ec000, 4)               = 0
munmap(0x7499565eb000, 32)              = 0
+++ exited with 0 +++
```

**关键观察**：reader 用 "逻辑名" `/dev/shm/sem.week4_sem` 打开成功，writer 用 "逻辑名" 创建却落到 `/dev/shm/sem.<random>`。这是 glibc 的内部协议，**对用户透明**——`sem_open("/week4_sem", ...)` 看起来"正常"工作。

## 6. 易踩坑（避坑清单更新）

### 6.1 scanf 死循环（Day 4 第一个修的 bug）

```c
while (scanf("%d", &val) == 1) { ... }  // ❌ 非数字输入 → 死循环
```

**根因**：`scanf` 失败时不消耗坏字符，下次还是撞同一个字符。
**正解**：`fgets(buf, sizeof(buf), stdin)` + `sscanf(buf, "%d", &val)`。
**常见错误**：写条件时**不要把成功条件写反**（这次实操时把 `== 1` 写成了"无效输入"的分支）。

### 6.2 reader 不知道 writer 已退

**Day 4 解法**：哨兵协议——writer 退出前写 SENTINEL，reader 检查并 break。
**对比**：
- Day 2 fifo_chat：reader 不知道 sender 走没走，靠 EOF（写端 close）。
- Day 4 mmap_share：用哨兵值，不需要 close 共享 fd。

**对比的工程意义**：FIFO 的 EOF 机制来自"管道是 fd" 的副作用，shm 没有这种副作用——所以**必须自己设计协议**。

### 6.3 POSIX sem 跨重启残留

如果 writer 上次 Ctrl-C 退出没 unlink → `/dev/shm/sem.<random>` 仍在。下次 writer 启动 `sem_open(O_CREAT)` 看到名字已被占用 → **复用旧 sem**，但旧 sem 的值可能是 0（被 reader 持有未释放）。
**后果**：reader 阻塞 `sem_wait` 永远等不到。

**Day 4 解法**：writer 启动时先 `sem_unlink`（+ `shm_unlink`）清残留。
**生产代码**：通常配合 watchdog / 启动脚本做 `rm -f /dev/shm/sem.*`。

### 6.4 `shm_open` / `sem_open` 要链 `-lrt`

POSIX 共享内存和信号量 API 在 `librt` 里：
```
target_link_libraries(mmap_share rt)
```
否则 `undefined reference to shm_open`。

### 6.5 mmap 后 close(fd) 是安全的

mmap 建立映射后，**fd 可以立即 close**——内核会在 munmap 时才真正释放物理页。不关 fd 会让 fd 表浪费一个 slot；fork 时还会被 child 继承。

### 6.6 `sem_wait` 必须处理 EINTR

```c
while (sem_wait(sem) == -1 && errno == EINTR) {}  // 重试
// 其他错误：perror + return -1
```

任何阻塞 syscall 在信号到达时都可能返回 EINTR。

### 6.7 cleanup() 的 fd 参数是死参数

修过的 code smell：原来 `cleanup(addr, fd, sem, do_unlink)`，fd 总是传 -1。修后只留 `cleanup(addr, sem, do_unlink)`——close 已经在 mmap 后立即做了。

### 6.8 `last_val = 0` 漏报首写 0

POSIX `shm_open` 创建后**内核保证清零**，所以初始 `value=0`。reader 用 `last_val=0` 比较 → 如果首写是 0，cur==last_val，不会打印。
**Day 4 解法**：writer 启动后 `shm_ptr->value = 0`（在 sem 保护下），保持初始为 0；若首写 0，cur==last_val 仍然不打印——这是设计取舍：
- A. 用哨兵区分"无值"和"值为 0"：加 `seq` 字段
- B. 接受首写 0 漏报（demo）
- C. 用 `INT_MIN` 或 `NaN` 当哨兵

## 7. 关键认知

- **共享内存 = 把物理页映射进多个进程的虚拟地址空间**：两个进程 `mmap` 同一 fd（同一文件）→ 内核返回不同虚拟地址，但映射同一物理页 → 一个进程写，另一个立刻看到。**零拷贝**。
- **mmap 没有原子性**：单 `int` 读写在 x86 上是原子的，但**结构体 / 指针** 不保证。多字段写入可能被 reader 看到"半新半旧"。所以**必须配同步原语**（sem / mutex / 自旋锁）。
- **POSIX sem vs System V sem**：本 demo 用 POSIX（`sem_open`，文件 API 风格）。System V 用 `semget/semop`（key + IPC id）。两者在 Capstone 都可能遇到，**面试也常考**。
- **glibc 的 sem_open 实现细节**：`/dev/shm/sem.<random>` 是历史包袱——早期 Linux sem 实现只用文件路径，glibc 为了避免 race condition 加了随机后缀。
- **mmap 后立即 close fd 是 idiomatic 写法**——内核不会真释放物理页，所以不用担心。
- **共享内存和 pipe 的本质区别**：pipe 是 **fd 流**（内核 buffer），shm 是 **内存映射**（虚拟地址）。前者有边界（EOF），后者**没有边界**——必须有协议。

## 8. Capstone 对应

共享内存 + POSIX sem 直接对应 Capstone 的 reader / aggregator 架构：

```
[reader 线程]  --写环形缓冲-->  [mmap shared region]  <--读环形缓冲--  [aggregator 线程]
                                       │
                                  sem 信号量
                                  (pthread_mutex 也行)
```

环形缓冲 vs 单 int：
- 单 int：只能存"最新值"，覆盖历史
- 环形缓冲：保留 N 个历史采样，aggregator 可做滑动平均 / 峰值检测 / 异常报警

**Day 4 的 demo 是骨架**（验证机制），Week 5/6 的 pthread + 同步 + 综合项目会把它填成 Capstone 真实组件。

**实际工程补充**（daemon 必备）：
- sem 用 pthread_mutex 替代（同进程内更高效）
- 跨进程时仍用 POSIX sem 或 `shm + futex`
- 共享内存里加 `magic` 字段（验证对端是否同一份数据）
- 加 `version` 字段（检测协议版本不一致）

## 9. Day 4 改 bug 流水

**写完后用户自查发现的 bug**（按时间序）：
1. `cleanup()` 的 fd 参数是死参数 → 删掉
2. reader 不知道 writer 已退 → 加 SENTINEL 协议
3. writer 启动时残留 IPC → 加防御性 unlink
4. `scanf` 死循环 → 换 `fgets + sscanf`
5. **首写 0 漏报** → writer 启动时初始化 value=0
6. （自查时差点写反条件）`if(sscanf == 1) { print invalid; continue }` → 纠正为 `if(sscanf != 1)`

**自查方法学到的**（写进避坑清单）：
- 条件判断**写完大声读一遍**：成功路径 vs 失败路径是不是反的
- 用 strace 跑一遍完整流程，看每一步 syscall 是不是预期的
- 写完后**故意输入坏数据**测防御逻辑

## 10. Week 4 收尾

Week 4 完成 4 个 IPC 程序：
- Day 1 `pipe_demo`：匿名管道 + fork
- Day 2 `fifo_chat`：命名管道 + 两个无关进程
- Day 3 `signal_demo`：sigaction + 信号标志模式
- Day 4 `mmap_share`：POSIX shm + POSIX sem + 哨兵协议

**共同主线**：
- 所有权（谁创建、谁清理、谁 unlink）
- 同步原语（close 触发 EOF / sem 控制访问）
- strace 验证 syscall 序列
- 协议设计（EOF、SIGNAL、SENTINEL）

**Capstone 骨架已就绪**：epoll（Week 3）+ pipe/FIFO/signal/shm/sem（Week 4）→ 接下来需要 pthread + 同步 + Socket 把它们连起来。

**留作 Week 5 的项**：
- reader 没装 SIGINT handler（虽然 SENTINEL 解决了"正常退出"，但 Ctrl-C 还是要 handler）
- 多生产者 / 多消费者的环形缓冲并发控制
- pthread + shm 共享 vs pthread + 进程内共享的边界
