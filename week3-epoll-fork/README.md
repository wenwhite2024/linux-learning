# week3-epoll-fork

Linux 系统编程 · 第三周：epoll 多路复用 + 多进程模型。

## 为什么这两件事放一起

它们是 Capstone（车载温度传感器）**两个核心机制**：

```
[sensor1] ──┐
[sensor2] ──┼─→ epoll_wait() ─→ 主进程逻辑
[sensor3] ──┘       ↓
                  [阈值越界] ──→ fork() ──→ 子进程 exec 报警命令
```

- **epoll**：替代"一个 fd 一个线程"的笨办法，高效监控 N 个 I/O 源
- **fork+exec**：让主进程不阻塞，子进程独立执行副作用操作（报警、日志、外部命令）

这周不整合成完整 Capstone，**先把这两个机制各自练熟**。

## 2 个项目

| 项目 | 知识点 | 在 Capstone 里的角色 |
|---|---|---|
| `epoll_watch` (`src/epoll_watch.c`) | epoll 三件套 + LT/ET | 多 sensor fd 并发监听 |
| `mini_xargs` (`src/mini_xargs.c`) | fork / exec / waitpid | 触发外部命令（报警、发邮件） |

## 4 天路径

### Day 1：epoll 入门（监控 1 个 fd）
- `man 7 epoll` 读一遍
- 写 `epoll_watch` 看 stdin 一行一停
- strace 看 epoll_wait 的 syscall
- 验收：`reports/epoll_day1.txt` 写"epoll_wait 返回几次、每次拿几个事件"

### Day 2：epoll 多 fd
- 加入 inotify fd，跟 stdin 同时监控
- 加 5 个普通文件 fd（epoll_ctl 循环 add）
- 验收：用一个终端往文件写、一个终端敲 stdin，**都能触发**

### Day 3：fork + exec 基础
- `man 2 fork` / `man 3 exec`
- 写 `mini_xargs echo` （从 stdin 读一行 fork 一个子进程执行 echo）
- strace 看 fork/execve/wait4 的 syscall 序列
- 验收：跑 `echo -e "a\nb\nc" | ./build/mini_xargs echo`，输出 `a b c` 各一行

### Day 4：mini_xargs 完整版
- 加 `-n N` 参数（每批 N 个参数）
- 处理子进程退出码（waitpid + WEXITSTATUS）
- 验收：跑 `seq 1 10 | ./build/mini_xargs -n 3 echo` 看到 1 2 3 / 4 5 6 / 7 8 9 / 10 四批

## 文件结构

```
week3-epoll-fork/
├── README.md                # 本文件
├── CMakeLists.txt           # 构建系统
├── src/
│   ├── epoll_watch.c        # Day 1-2 写
│   └── mini_xargs.c         # Day 3-4 写
├── doc/
│   ├── epoll.md             # Day 1-2 学完填
│   └── fork-exec.md         # Day 3-4 学完填
├── reports/                 # 跑命令的输出留档
└── test/
    └── verify_week3.sh      # 验证两个程序能用
```

## 验收标准

每完成一天要求：
1. ✅ demo 程序能跑
2. ✅ strace 输出已粘到 reports/
3. ✅ doc/<topic>.md 写了一句话用途 + 关键命令清单 + 一个 demo 报告

## 关键技术点（先记着）

### epoll 三件套

```c
int epfd = epoll_create1(0);                      // 创建
epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &event);      // 注册
int n = epoll_wait(epfd, events, MAX, timeout);   // 等待
```

### LT vs ET
- **LT（默认）**：fd 没读完就一直通知（友好）
- **ET**：只通知一次，必须读到 EAGAIN（高效但易丢事件）

### fork 模式

```c
pid_t pid = fork();
if (pid == 0) {
    // 子进程
    execvp(cmd, args);   // 替换镜像
    _exit(127);          // exec 失败
} else {
    // 父进程
    int status;
    waitpid(pid, &status, 0);
}
```

## 这周**不做**什么

- 不整合到 Capstone（路线末端做）
- 不学 POSIX 信号（signal/sigaction 是 Week 4 内容）
- 不学线程（pthread_create 是更晚的内容）
- 不学 LT vs ET 的理论证明（只跑代码看现象）

## 风险

- epoll 在管道 / socket 上的行为略有不同，本周只用文件和 stdin
- fork 子进程继承父 fd，要注意 close-on-exec 标记
- 多进程程序调试比单进程复杂——strace 加 `-f` 跟子进程