# Day 3: mini_xargs 最简版（每行一 fork）
日期：2026-08-15
工具：fork / execvp / waitpid + strace
对象：./build/mini_xargs

## 1. 目标
实现一个最简 xargs：从 stdin 每读一行就 fork+exec 一个子进程跑指定命令。最简版每行单独 fork（Day 4 才加 -n N 批量化）。

```
echo -e "a\nb\nc" | ./build/mini_xargs echo
# 预期输出三行 a / b / c（外加子进程状态日志）
```

## 2. 关键代码骨架

```c
char *cmd = argv[1];
char line[1024];
while (fgets(line, sizeof(line), stdin)) {
    line[strcspn(line, "\n")] = '\0';
    pid_t pid = fork();
    if (pid == 0) {
        char *args[] = { cmd, line, NULL };
        execvp(cmd, args);
        fprintf(stderr, "execvp failed: %s\n", strerror(errno));
        _exit(127);
    } else if (pid > 0) {
        int status;
        waitpid(pid, &status, 0);
        if (WIFEXITED(status))
            printf("child pid=%d normal exit, code=%d\n", pid, WEXITSTATUS(status));
        else if (WIFSIGNALED(status))
            printf("child pid=%d killed by signal %d\n", pid, WTERMSIG(status));
    } else {
        perror("fork");
        return 1;
    }
}
return 0;
```

## 3. fork/exec/waitpid 的"为什么"

| 调用 | 角色 | 失败处理 |
|------|------|----------|
| `fork()` | 复制当前进程，返回子 pid；父子都从 fork 返回处继续 | `<0` perror + return 1 |
| `execvp()` | 子进程替换自己的程序镜像为 cmd | 失败要在子进程里 `_exit(127)`，**不能 exit()** |
| `waitpid(pid, &st, 0)` | 父进程阻塞回收指定子进程 | `<0` perror |

**为什么 exec 失败用 `_exit(127)` 而非 `exit(127)`**：`exit()` 会刷新 stdio 缓冲区 + 调 atexit 钩子。子进程 fork 后继承了父进程的 FILE* 缓冲区，父进程之后还要 printf 子进程状态。子进程 exec 失败时如果 `exit()`，会触发父进程缓冲区的"假 flush"，输出顺序乱掉。`_exit()` 直接 _exit syscall，不动 stdio —— 这是 POSIX 给 fork+exec 子进程的标准做法。

**为什么 127**：shell 约定"command not found"的退出码。

## 4. 调试实录（这次最有教学价值的部分）

### 4.1 第一个 bug：`==` 写成赋值
```c
line[strcspn(line,"\n")] == '\0';   // 编译过、运行也"看起来"对 —— 双换行
```
比较不是赋值。echo 会输出 `a\n\n b\n\n c\n\n`。编译过 + 运行过 ≠ 正确。

### 4.2 第二个 bug（更隐蔽）：循环体里多写了一次 fgets
```c
while (fgets(line, sizeof(line), stdin)) {   // 读一次
    char *ret = fgets(line, sizeof(line), stdin);   // 又读一次！覆盖前者
    if (ret == NULL) { ... break; }
    ...
}
```
**症状**：`seq 1 5` 只输出 `2、4`（偶数行）；`echo -e "a\nb\nc"` 只输出 `b`。规律是**每隔一行丢一行**。

**调试路径**：
1. 数字规律 → 怀疑"读两次"
2. 数循环体里 fgets 出现次数 → 确认重复
3. 删除第二次 fgets → 正常

**教训**：看到"`seq` 输出偶数行"这种"半个对"的 bug，第一反应应该是"读 / 写偏移有重复"，而不是去查 fork 逻辑。

## 5. strace 验证

```
strace -f -e trace=fork,execve,wait4 \
    bash -c 'echo -e "a\nb\nc" | ./build/mini_xargs echo'
```

节选：
```
fork() = 442097          # mini_xargs fork 第一个 child
execve("/usr/bin/echo", ["echo", "a"], ...) = 0
wait4(442097, ...) = 442097   # 父进程回收

fork() = 442098
execve("/usr/bin/echo", ["echo", "b"], ...) = 0
wait4(442098, ...) = 442098

fork() = 442099
execve("/usr/bin/echo", ["echo", "c"], ...) = 0
wait4(442099, ...) = 442099
```

每个 fork 出去的 child 都有一个对应的 wait4。**真 xargs 为了并发不会这么顺序等** —— Day 4 会做批量化（一次 fork 跑 N 个参数）。

### 5.1 顺便看到的 PATH 搜索
每个 child 的 execve 之前会有一串"失败"的 execve 尝试（`~/.jdks/.../echo`、`miniconda3/bin/echo`、`/usr/local/.../echo`...）—— 这是 `execvp` 按 `$PATH` **顺序搜索**同名可执行文件。`execv` 不做 PATH 搜索，路径必须是绝对或相对。

## 6. 已知未做（Day 4 / 留坑）

1. **stdout 缓冲**：管道场景下 stdout 是全缓冲，`printf("child pid=...")` 会卡在用户态缓冲区，直到 main 返回才冲出来。`seq 1 10` 时 echo 输出在前、pid 日志在后，看起来像 fork 顺序乱，其实只是缓冲。要实时输出加 `setvbuf(stdout, NULL, _IOLBF, 0)`。
2. **fgets 行长限制没保护**：>1023 字节的行会越界写。Day 3 输入是 echo/seq 没事，Day 4 要用真实日志测得补。
3. **WIFSTOPPED 没处理**：被 SIGSTOP 停住的 child 走不到任何分支。
4. **没有 -n N 参数**：Day 4 任务。

## 7. Capstone 对应

mini_xargs 是 Capstone **"报警动作进程化"** 的练习：
- 主采集循环检测到温度超阈值 → `fork()` 出去跑 `play_alarm.sh`
- 用 `waitpid` 等子进程结束 → 拿退出码判断报警脚本是否成功
- 不阻塞主循环（Day 4 的 -n 思路）→ 多报警并发

week1 的 `inotify_minimal` 负责"温度突变通知"，本周的 mini_xargs 负责"通知触发后怎么 spawn 子任务"。两条积木线将来在 Capstone 主循环里汇合。

## 8. 易踩坑汇总（已加避坑清单）

- perror 必须在 `if (xxx == -1)` 分支里
- exec 失败用 `_exit(127)` 不是 `exit(127)`
- 循环里 syscall 的副作用要数清楚（fgets 会推进文件位置）
- `==` 和 `=` 编译都不报错 —— 写完要逐行检查逻辑
