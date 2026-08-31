# Day 2: fifo_chat（命名管道 / FIFO）
日期：2026-08-17
工具：mkfifo(3) / open(2) / read(2) / write(2) / unlink(2) / strace
对象：./build/fifo_chat

## 1. 目标
mkfifo 建一个 FIFO，两个进程（两个终端）通过它收发。
```
终端 A: rm -f /tmp/week4_fifo; ./build/fifo_chat receiver
终端 B: ./build/fifo_chat sender
```

## 2. 关键设计决策

### 2.1 单文件 argv 派发 sender/receiver
`strcmp(argv[1], "sender")` / `strcmp(argv[1], "receiver")` 二选一。两个终端跑同一份二进制，只传 mode。FIFO_PATH / cleanup / atexit 只一份。

### 2.2 sender 启时 unlink + mkfifo
```c
unlink(FIFO_PATH);                          // 清掉旧 FIFO（ENOENT 不算错）
if (mkfifo(FIFO_PATH, 0644) == -1 && errno != EEXIST) { perror; return; }
int fd = open(FIFO_PATH, O_WRONLY);          // 阻塞到 receiver 也 open
```
**为什么 sender 不在 END unlink**：原本想靠 `atexit(cleanup)` 兜底，**实际跑出来失效**——Ctrl-C 终止的进程 atexit 不触发，FIFO 残留。

### 2.3 receiver 启动顺序
`open(FIFO_PATH, O_RDONLY)` 阻塞等 writer 出现。**FIFO 文件必须先存在**（sender 先 mkfifo），否则 ENOENT 立刻失败。

### 2.4 receiver 加 "waiting" 提示
```c
int fd = open(FIFO_PATH, O_RDONLY);          // 阻塞
printf("receiver: waiting for sender to open FIFO...\n");  // open 后再打
```
让用户知道 receiver 已经活着、在等 sender。

## 3. 关键 syscall 角色

| 调用 | 角色 | 易踩坑 |
|------|------|--------|
| `mkfifo(path, mode)` | 建 FIFO 文件 | EEXIST 已有；权限权限 |
| `open(path, O_RDONLY)` | receiver 阻塞到 writer | **FIFO 必须先存在**（ENOENT） |
| `open(path, O_WRONLY)` | sender 阻塞到 reader | 阻塞到对端 open |
| `read/write` | 字节流，**无消息边界** | 多行拼一次 read；要按行自己加 \n 协议 |
| `close(fd)` | 写端关闭 → 读端 read 返回 0（EOF） | **写端不关 → reader 永远阻塞** |
| `unlink(path)` | 删 FIFO 名 | 已 mmap/open 的 fd 不受影响 |

## 4. 测试结果

| Case | 命令 | 结果 |
|------|------|------|
| receiver 先启 | `./fifo_chat receiver` | `open fifo r: No such file or directory` —— ENOENT（正确行为） |
| sender 先启 + receiver | 两终端跑 | 阻塞在 open → 通信 → Ctrl-C 退出 |
| cleanup | 跑完 `ls /tmp/week4_fifo` | **FIFO 残留**（atexit 没跑） |

**核心结论**：通信 OK；cleanup 失效。

## 5. bug 调试实录

### 5.1 FIFO 残留根因
sender / receiver 被 Ctrl-C 杀掉 → atexit 钩子**不触发**（POSIX：atexit 只对正常 exit() 生效，不对信号终止生效）→ `cleanup()` 没跑 → unlink 没做。

**修法选择**：
- A 方案：双方启动时 unlink（最小改动，留作 Day 2 选项）
- B 方案：signal(SIGINT, handler) { unlink; _exit(0); } —— 这是 **Day 3 的核心**，等 Day 3 学完回来给 fifo_chat 升级
- C 方案：接受残留，每次手 `rm -f`（学习期可接受）

**Day 2 报告记 A 不做**，留给 Day 3 当 signal 的实实战应用例。

### 5.2 `write` 警告
`--clean-first` 编译暴露 3 处 `write` 返回值未检查：
- `pipe_demo.c:79` child 用 write 回显
- `fifo_chat.c:97` sender 写 FIFO
- `fifo_chat.c:116` receiver 写 stdout

未修。Day 2 不影响功能，但**意味着 pipe 破裂 SIGPIPE 时程序静默吞错**——配合下面这条更重要。

### 5.3 sender-only 行为实测（修正之前的猜想）

**之前（错）的猜想**：
> sender 无无接收 → 第一次 write 触发 SIGPIPE → atexit 不跑 → FIFO 残留

**实测修正**：
```
$ echo "msg-A" | ./build/fifo_chat sender
$ echo "rc=$?"
rc=0     ← 这里 sender 实际上**阻塞在 open()**
```

sender 只身跑（无 receiver）→ `open(FIFO_PATH, O_WRONLY)` 阻塞等 reader，**永远碰不到 write**。**SIGPIPE 永远不会产生**（它的触发条件是"open 已成功 + write 时 无 reader"，不是"全程无 reader"）。sender 永远挂起，rc=0 只能来自上次跑测试时后台残留的 receiver。

**SIGPIPE 真正触发场景**（Day 2 chat 几乎碰不到）：
- sender 已 open 成功 → reader 中途关 fd → sender 后续 write 才触发 SIGPIPE
- 多 writer 场景，某个 writer 关 → 其他 writer SIGPIPE
- socket 写已关闭对端（write to closed socket）

**Day 2 sender-only 的真问题 = 永久挂起**，不是 SIGPIPE：
- 用户 Ctrl-C 终止 bash pipeline → sender 收到 SIGINT → atexit 跳过 → FIFO 残留
- 或者 sender 进程无人 kill 永久挂着

**修法选择**：
- 加 timeout：`open(O_WRONLY | O_NONBLOCK)` 失败重试 或 alarm() 超时
- 信号清理：`signal(SIGINT, handler) { unlink; _exit(0); }` —— Day 3 学
- 接受挂起：Day 2 学习期可接受；真工程不允许

**signal(SIGPIPE, SIG_IGN)` 仍然值得加**（防御性，配合 write 返回值检查）。**不是 Day 2 FIFO 残留的根因**，留到 Day 3 一并装上。

### 5.4 教训（写进避坑清单）

**"推测 syscall 行为" ≠ "实测 syscall 行为"**。

Day 2 写报告时我**没实际跑 sender-only 就推测会触发 SIGPIPE**，导致 5.3 节整个分析错位（结论虽然"加 SIG_IGN"方向对，但理由错的）。

调试信号 / syscall / 异常路径的**正确流程**：
1. strace 看完整 syscall 序列（哪一步阻塞、哪一步返回错误码）
2. 看进程状态（`ps -o pid,stat,wchan`）—— 阻塞在哪个 syscall 一目了然
3. 再据此推断根因

不能直接"我觉得应该是 SIGPIPE"。

## 6. 易踩坑（加进避坑清单）

1. **open FIFO 默认两端都阻塞**：sender 等 receiver，receiver 等 sender。"对端不来" = 永久阻塞。生产代码要 O_NONBLOCK + 重试 或加超时。
2. **atexit 不被信号终止触发**：Ctrl-C / SIGTERM / SIGKILL 都不触发 atexit。想要"任何退出都清理"必须用 signal handler。
3. **写 FIFO 无 reader 触发 SIGPIPE**：默认杀进程。要么忽略 SIGPIPE，要么 `MSG_NOSIGNAL` (Linux send 专用，write 没有)，要么保证 reader 在。
4. **FIFO 是字节流不是消息流**：两次 write 可能一次 read 拿到。按行协议要自己加 `\n` 边界（或用 stdio 的 fgets/fprintf）。
5. **FIFO 是文件**：必须 cleanup 不 unlink；进程异常退出（kill -9 / SIGKILL）会留垃圾，需要外部 watchdog 或开机脚本清理。

## 7. strace 看

```
strace -f -e trace=mkfifo,open,openat,read,write,unlink ./build/fifo_chat sender
```

预期看到：
```
mkfifo("/tmp/week4_fifo", 0644)         = 0     ← sender 建 FIFO
open("/tmp/week4_fifo", O_WRONLY)        = ...   ← 阻塞
...                                      ...
write(N, "msg\n", 4)                    = 4     ← sender 写 FIFO
read(3, "msg\n", 64)                    = 4     ← receiver 读
...                                      ...
close(N)                                = 0
unlink("/tmp/week4_fifo")               = 0     ← 仅当正常退出
```

**注意**：如果信号杀死 sender / receiver，**最后那个 unlink 不会出现在 strace**（因为没跑）。

## 8. Capstone 对应

FIFO 是 Capstone 里"外部诊断工具 → 主进程"的通道：

```
[诊断上位机] --FIFO /tmp/cmd--> [主采集进程]
                                    │
                            读到命令字符串 → 解析 → fork 子进程执行
```

或者反过来：主进程 → 报警管道 → 报警服务进程。比 SIGUSR1 信号量更大（整段字符串），比 socket 简单（不走协议）。

实际工程里 Capstone 不会用 FIFO（嵌入式多走 netlink / 字符设备 ioctl），**但 FIFO 是面试 IPC 必考**。

## 9. Day 3 预习

Day 3 = signal_demo.c，会装 SIGUSR1 / SIGCHLD / SIGINT handler。届时回头修 fifo_chat：
- 加 SIGINT handler 做 unlink + 退出（Day 2 FIFO 残留的真根因）
- 加 SIGPIPE 忽略（防御性，配合 write 返回值检查）
- 修 3 个 write 警告

把 fifo_chat 当 signal 的"实战应用层"练。

## 10. 报告修订记录

- 2026-08-17 初版
- 2026-08-17 用户实测验证：sender-only 不会触发 SIGPIPE，sender 阻塞在 open → 修正 5.3 节；新增 5.4 节强调"实测 > 推测"
