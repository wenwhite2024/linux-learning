# Day 1: pipe_demo（匿名管道）
日期：2026-08-17
工具：pipe(2) / fork(2) / read(2) / write(2) / waitpid(2) + strace
对象：./build/pipe_demo

## 1. 目标
匿名管道最简版：父进程写 `"hello from parent\n"`，子进程从管道读出并回写 stdout。
零配置、单向、父子间通信。

## 2. 关键代码骨架

```c
int pipefd[2];
pipe(pipefd);
pid_t pid = fork();
if (pid == 0) {
    // 子进程：关写端，从读端 read
    close(pipefd[1]);
    char buf[64];
    ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
        write(STDOUT_FILENO, buf, n);   // 用 write，不用 printf
    }
    close(pipefd[0]);
    _exit(0);
} else if (pid > 0) {
    // 父进程：关读端，往写端 write
    close(pipefd[0]);
    const char *msg = "hello from parent\n";
    write(pipefd[1], msg, strlen(msg));
    close(pipefd[1]);          // 必须关，不然子进程 read 不返回 EOF
    waitpid(pid, NULL, 0);
}
```

## 3. 关键 syscall 角色

| 调用 | 角色 | 失败处理 |
|------|------|----------|
| `pipe(pipefd)` | 建匿名管道，pipefd[0]=读 pipefd[1]=写 | `perror + return 1` |
| `fork()` | 父子各得一份 pipefd | `< 0` perror + return 1 |
| `close(pipefd[i])` | 关掉**自己不用**的那一端 | — |
| `write(pipefd[1], ...)` | 父写 | `wn == -1` perror + cleanup |
| `read(pipefd[0], ...)` | 子读，EOF = 0 | 循环到 0 或 -1 |
| `waitpid(pid, NULL, 0)` | 父阻塞等子退出，收尸 | — |

## 4. 易踩坑

1. **必须双端 close**：父子各 close 不用的一端。**否则 read 不返回 EOF**，子进程永远阻塞。这是写 pipe 的第一大坑。
2. **管道是字节流，不是消息流**：父分两次 write 可能被子一次 read 全部读出。Capstone 里如果做"按行日志"，要自己加 `\n` 边界协议或换 stdio 文件流。
3. **write 可能被信号打断 (EINTR)**：实际代码应 `while (n != len && errno == EINTR)` 重试。Day 1 简单场景（18 字节一次写完）不会触发，但工业代码要防。
4. **stdio 缓冲 vs syscall 直写**（隐含学习点）：
   - `write(STDOUT_FILENO, ...)` syscall → 立即进 kernel
   - `printf(...)` → 走 FILE* 缓冲，重定向到文件时变全缓冲，进程异常退出 (`_exit`) **不 flush**
   - Day 3 signal handler 强调 "用 write 不用 printf" 就是这个原因

## 5. strace 看什么

```
strace -f -e trace=pipe,read,write,close ./build/pipe_demo
```

节选：
```
[pid N]   pipe([3, 4])                          = 0   ← pipefd[0]=3, [1]=4
[pid M]   write(4, "hello from parent\n", 18)  = 18  ← parent 写
[pid M]   close(4)                              = 0   ← parent 关写端 → 子将读到 EOF
[pid N]   read(3, "hello from parent\n", 64)   = 18  ← 子读
[pid N]   write(1, "hello from parent\n", 18)   = 18  ← 子回写 stdout
[pid N]   read(3, "", 64)                      = 0   ← 子读到 EOF
[pid N]   close(3)                              = 0   ← 子关读端
[pid M]   wait4(N, ...)                                 ← 父 wait
```

两个 pid（N 和 M）= fork 之后的两个进程。**write→close→read→EOF** 这条链是 pipe 最经典的生命周期。

## 6. 关键认知

- **pipe 是 fd 共享的最小单元**：fork 之后两个进程天然拿到同一对 fd。这是后续所有 IPC（fifo / socketpair / eventfd）的内核机制基础。
- **EOF 信号 = 写端 close**：这是 Unix "一切皆文件" 的副作用，关闭写端对读端表现为 EOF。**写端不关 → 永远阻塞**。
- **stdin/stdout/stderr 也是 fd（0/1/2），pipe 是 fd（≥3）**——同一个 `write` syscall 既能写文件也能写管道，区别只在 fd 指向什么。

## 7. Capstone 对应

主采集进程 → logger 子进程的 stdout 重定向：

```
[reader] --pipe--> [logger]
              │
       logger.c: read pipefd → fwrite(logfile)
       logger 是 child，stdout 不直接是终端
       Capstone 里把子进程的 stdout 指向 pipe[1]，父进程从 pipe[0] 读
```

或者反过来：父进程写 pipe[1]（配置/命令），子进程从 pipe[0] 读。Day 1 练的是这个双向通路的"基础版"。

## 8. 易踩坑更新（已加避坑清单）

- 双端必须 close，否则 read 不返回 EOF
- write 要防 EINTR 重试（短写）
- 重定向场景下，printf + _exit 会丢输出，用 write 不用 printf
