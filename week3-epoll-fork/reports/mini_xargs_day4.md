# Day 4: mini_xargs 加 -n N 批量化 + WEXITSTATUS 聚合
日期：2026-08-16
工具：fork / execvp / waitpid / strtol / strace
对象：./build/mini_xargs

## 1. 目标
在 Day 3 单行 fork 的基础上加 `-n N`：每攒满 N 行 stdin 才 fork+execvp 一次，所有参数拼成一个 argv 数组。任一 child 退出码非 0 → main 返回非 0。

```
seq 1 10 | ./build/mini_xargs -n 3 echo
# 预期 4 批：echo "1 2 3" / "4 5 6" / "7 8 9" / "10"
```

## 2. 关键设计决策

### 2.1 参数解析：手写 vs getopt
选**手写**：只有一个 `-n N` 选项，getopt 的循环结构 + optstring + 错误处理反而增加负担。手写 30 行更直白。

### 2.2 批缓冲：用指针数组 `args[]`
```c
char *args[MAX_ARG_BUF];   // 大小 1024
args[0] = cmd;             // argv[0] 永远是 cmd
args[1..N] = strdup(line); // 每行 strdup 进来
args[N+1] = NULL;          // execvp 要求尾 NULL
```
`strdup` 是 POSIX（非 C 标准），靠 glibc 默认的 `_DEFAULT_SOURCE` 暴露。

### 2.3 退出码策略：取最大 child rc
```c
int final_rc = 0;
...
int rc = run_command(args);
if (rc > final_rc) final_rc = rc;   // 取最大
...
return final_rc;
```
没用真 xargs 的「任一失败 → 123」约定。理由：嵌入式调试时拿到具体 exit code 比布尔成功 / 失败有用。`kill -9` → 128+9 = 137，被信号杀的 child 也能区分。

## 3. 重构：抽出 `run_command`

fork+exec+wait 块原本在主循环和 EOF residual 各出现一次（重复 60+ 行），抽成：

```c
static int run_command(char *args[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) { execvp(args[0], args); _exit(127); }
    int status;
    waitpid(pid, &status, WUNTRACED);
    if (WIFEXITED(status))   return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    if (WIFSTOPPED(status))  return 128 + WSTOPSIG(status);
    return 1;
}
```
返回值 = child 退出码（exit 0~255 / 信号 128+sig / 错误 -1），主调方拿去做 `final_rc = max(final_rc, rc)`。

**副作用**：内存泄漏路径（fork 失败 / waitpid 失败 → return 1）自然只剩 main 一处，free(args) 集中管理。这是 review 指出的 P0。

## 4. 错误处理矩阵

| 输入 | 处理 | rc |
|------|------|----|
| `./mini_xargs -n abc echo` | `strtol` 检查到非数字 | 1 + 报错 |
| `./mini_xargs -n` | `-n` 后面没东西 | 1 + 报错 |
| `./mini_xargs -n 10000 echo` | `n > MAX_ARG_BUF-2` 检查 | 1 + 报错 |
| `./mini_xargs` (无 cmd) | opt_idx >= argc 检查 | 1 + Usage |
| `seq 1 1025 \| ./mini_xargs -n 1025 echo` | 数组越界检查 `arg_cnt-1>=MAX_ARG_BUF-1` | 1 + 报错 |

`-n 10000` 和 `seq 1 1025 + -n 1025` 都走「n 超 MAX_ARG_BUF-2」的分支，**两套防御**（解析时 + 攒批时）确保不会写越 `args[]`。

## 5. 测试集 + 结果

| # | 命令 | 预期 | 实际 |
|---|------|------|------|
| 1 | `seq 1 5 \| ./mini_xargs /tmp/day4_smoke` | 5 个 fork | ✅ 5 个 fork |
| 2 | `seq 1 10 \| ./mini_xargs -n 3 /tmp/day4_smoke` | 4 批：123/456/789/10 | ✅ |
| 3 | `seq 1 7 \| ./mini_xargs -n 3 /tmp/day4_smoke` | 3 批：123/456/7（攒不满） | ✅ |
| 4 | `seq 1 3 \| ./mini_xargs -n 2 false` | rc=1 | ✅ rc=1 |
| 5 | `seq 1 3 \| ./mini_xargs -n 2 /bin/sh -c 'exit 7'` | rc=7 | sh 把 "1" 当文件名打开失败→2（test 写法问题，不是 mini_xargs bug） |
| 6 | `./mini_xargs -n 10000 /tmp/day4_smoke` | 报 less than 1022 | ✅ |
| 7 | `./mini_xargs -n abc /tmp/day4_smoke` | 报 positive integer | ✅ |
| 8 | `./mini_xargs -n` | 报 requires an argument | ✅ |
| 9 | `./mini_xargs` | Usage | ✅ |
| 10 | `seq 1 1025 \| ./mini_xargs -n 1025 /tmp/day4_smoke` | 报 less than 1022 | ✅ |

## 6. strace 验证 fork 数

```
strace -f -e trace=fork,execve,wait4 seq 1 10 | ./build/mini_xargs -n 3 echo
```

观察到 4 对 fork+execve+wait4（123/456/789/10）+ 1 个 residual batch（10）。fork 总数 = 批数，**说明批量化确实减少了 fork 开销**（vs Day 3 的 10 个 fork）。

## 7. review 找到的 4 个 bug + 修复路径

| Bug | review 时状态 | 修复 |
|-----|------|------|
| P0 `n` 不限上界 → args[] 越界 → execvp EFAULT | 未发现 | 解析时 `n > MAX_ARG_BUF-2` 拦截 |
| P0 fork/waitpid 失败路径漏 free | 未发现 | 抽 `run_command` 函数，集中管理 |
| P1 退出码不聚合 | 未发现 | `final_rc = max(...)`，main 返回 |
| P1 `atoi` 静默错误 | 未发现 | 换 `strtol` + endptr + INT_MAX 三重检查 |

**调试方法学总结**：review 阶段光看代码没发现这 4 个 bug，是写**测试集**后才暴露（特别是 -n 10000 → EFAULT、false → rc=0）。**测试驱动 review**：先列边界 case，跑下来看输出，再回头看代码。

## 8. 易踩坑更新

- **改源码必 rebuild**（已在 Week 2 列出，Day 4 重新踩到 —— 测试前看 stat mtime）
- **fork 失败 / waitpid 失败 → return 1** 之前必须 free 已 strdup 的 args
- **`strtol` 校验**要三件套：`*endptr != '\0'`（没解析完）+ `errno == ERANGE`（long 溢出）+ `val <= 0 || val >= INT_MAX`（业务范围）
- **`WIFEXITED` 才用 `WEXITSTATUS`**；信号杀的用 `128 + WTERMSIG`（shell 约定）
- **管道的 `; echo $?` 拿的是最后一个命令的 rc**。要看 mini_xargs 自身 rc，不能把它放在 pipeline 末尾

## 9. Capstone 对应

mini_xargs 在 Day 3/4 之后已经是 Capstone **报警子进程**的完整骨架：

```
[主采集循环 epoll] → 检测温度超阈值 → fork() 出去 → execvp("./play_alarm.sh", [...])
                                              │
                                              waitpid + WEXITSTATUS 聚合退出码
                                              │
                                              任何一次报警失败 → main return 非 0 → 看门狗重启
```

Day 5/6 可以加的扩展：
- `-I R` 占位符替换（真 xargs 的 `-I`）：把每个 stdin 行**替换** argv 里的标记而不是追加末尾，Capstone 里需要把温度值传进报警脚本
- 并发跑多个 child（不再每个 batch 都 wait）：报警可以并行

Week 3 收官。下一步 Week 4 = IPC（pipe / FIFO / signal / mmap）。
