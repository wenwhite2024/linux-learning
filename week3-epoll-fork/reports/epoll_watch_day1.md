# Day 1: epoll_watch 单 fd (stdin)
日期：2026-08-14
工具：epoll（内核机制）+ strace 验证
对象：./build/epoll_watch

## 1. 目标
epoll 三件套打通：epoll_create1 → epoll_ctl ADD → epoll_wait 循环。
最小化场景只监控 STDIN_FILENO 一个 fd，回显用户输入。

注：本次提交的代码实际把 Day 1+2 一起合在 88893c9，本报告按"先做单 fd、再做多 fd"两步拆开描述。

## 2. 关键代码骨架

```c
int epfd = epoll_create1(0);
struct epoll_event ev = { .events = EPOLLIN, .data.fd = STDIN_FILENO };
epoll_ctl(epfd, EPOLL_CTL_ADD, STDIN_FILENO, &ev);

struct epoll_event events[MAX_EVENTS];
while (1) {
    int n = epoll_wait(epfd, events, MAX_EVENTS, 1000);
    if (n > 0) {
        for (int i = 0; i < n; i++) {
            if (events[i].data.fd == STDIN_FILENO) {
                char buf[1024];
                ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
                if (r > 0) write(STDOUT_FILENO, buf, r);
            }
        }
    }
}
```

## 3. 三个 syscall 的角色

| syscall | 角色 | 失败模式 |
|---------|------|----------|
| epoll_create1(0) | 在内核建一个 epoll 实例，返回 fd | 罕见；fd 用完 |
| epoll_ctl ADD | 把目标 fd 注册到 epoll 实例，关联 events mask | EINVAL（fd 不是 epoll 支持的）/ EEXIST（重复 add）|
| epoll_wait | 阻塞/超时等待事件，返回就绪的 events | EINTR（被信号打断，要 continue）|

注意 `epoll_wait` 的 `MAX_EVENTS` 不是监听 fd 数上限，是**单次返回数组容量**。真正能监听多少 fd 由内核 `max_user_instances` / `max_user_watches` 限制（`/proc/sys/fs/epoll/*`）。

## 4. 易踩坑（Day 1 已踩 / 已记入避坑清单）

1. **Claude bash 的 stdin 不是 TTY**：`epoll_ctl ADD STDIN_FILENO` 在 Claude 环境会 EPERM（环境特性，非代码 bug）。需要真终端或在脚本里 `</dev/null`/`echo` 喂数据。
2. **epoll_wait 必须处理 EINTR**：被信号打断要 `continue`，不能当错误退出。
3. **perror 必须放在 `if (xxx == -1)` 分支里**，不能无条件调用。

## 5. strace 验证

```
strace -e trace=epoll_wait,read,write ./build/epoll_watch
```

预期看到（终端输入一行时）：
```
epoll_wait(4, [{EPOLLIN, {fd=0}}], 10, 1000) = 1
read(0, "hello\n", 1024)                   = 6
write(1, "hello\n", 6)                     = 6
epoll_wait(4, ...
```

确认 `epoll_wait` 真的在等、`read/write` 是 epoll 唤醒后才发生。

## 6. 关键认知

- **epoll 是"准备好"通知，不是"到达"通知**。`EPOLLIN` 表示 fd 现在可读，不代表数据已经完整到达 —— `read` 仍可能返回小于请求的长度（短读）。
- **EPOLLIN vs EPOLLOUT vs EPOLLERR/EPOLLHUP** 是事件 mask，按位或。Day 1 用 `EPOLLIN` 一种就够；Day 2 加入多 fd 后必须**正向写过滤**：先查 ERR/HUP（要不要 close），再查 EPOLLIN（要不要 read）。

## 7. Capstone 对应

单 fd epoll 是 Capstone 未来"监控一个数据源"的最小单元。但车载温度程序要监听**多个 thermal_zone 文件 + 串口 + 配置变更通知**，单 fd 不够用 —— Day 2 的多 fd 扩展才是 Capstone 的形态。
