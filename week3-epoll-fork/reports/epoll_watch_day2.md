# Day 2: epoll_watch 多 fd (stdin + inotify)
日期：2026-08-14
提交：88893c9 feat(week3): epoll_watch multi-fd with stdin+inotify
工具：epoll + inotify

## 1. 目标
在 Day 1 单 fd（stdin）基础上，加入 inotify 监控 `/tmp/epoll_watch.txt` 的 IN_MODIFY 事件。**一个 epoll 实例同时管两个完全不同类型的 fd**。

## 2. 架构变化

```
                    epoll_wait
                        │
                  ┌─────┴─────┐
                  │           │
            STDIN_FILENO   inotify_fd
              (键盘输入)    (文件修改事件)
```

epoll 是 fd 类型无关的 —— 它不关心是 pipe / socket / inotify / signalfd，只要 `poll()` 语义支持。**这就是为什么 epoll 能成为 Linux 一切 IO 多路复用的核心**。

## 3. 关键代码增量

### 3.1 inotify 三件套
```c
int inotify_fd = inotify_init();                            // 1. 创建 inotify 实例
int wd = inotify_add_watch(inotify_fd, "/tmp/...", IN_MODIFY); // 2. 加 watch
// inotify_fd 也加入 epoll —— 这才让 inotify 能被 epoll_wait 唤醒
epoll_ctl(epfd, EPOLL_CTL_ADD, inotify_fd, &ev);
```

`inotify_init` 返回的 fd 本身可读可 poll，**它就是一个 fd**，这是它能塞进 epoll 的根本原因。读它 = 拿到一串 `struct inotify_event`。

### 3.2 多 fd 路由
epoll_wait 返回的 events 数组里每个 `events[i].data.fd` 是当初 add 时塞进去的标识。在循环里用 fd 区分来源：
```c
if (fd == STDIN_FILENO)        { /* read + echo */ }
else if (fd == inotify_fd)     { /* 解析 inotify_event */ }
```

### 3.3 inotify 事件解析（变长记录）
inotify 的 read 返回的是**多个 `inotify_event` 紧凑排列**，每个 event 后面挂变长的 `name[]`（文件名）。解析用指针推进：
```c
char *ptr = buf;
while (ptr < buf + nr) {
    struct inotify_event *ie = (struct inotify_event *)ptr;
    // ie->mask 是事件类型，ie->len 是 name[] 长度
    ptr += sizeof(struct inotify_event) + ie->len;
}
```

### 3.4 事件过滤（正向写）
```c
uint32_t rev = events[i].events;
if (rev & (EPOLLERR | EPOLLHUP)) { /* 错误/挂起，跳过本轮 */ continue; }
if (!(rev & EPOLLIN))            { /* 不是可读事件，跳过 */ continue; }
// 再按 fd 分支
```

**为什么先 ERR/HUP 再 EPOLLIN**：ERR/HUP 是异常，要先识别再处理；EPOLLIN 是常规入口，分支前置会遮蔽异常。**逻辑正向写，别用 else-if 链掩盖**。

## 4. 验证

终端 A：
```
./build/epoll_watch
```
终端 B：
```
echo test >> /tmp/epoll_watch.txt
```

终端 A 应输出 `[inotify] mask = 0x... 文件发生修改：/tmp/...`。同时终端 A 输入"hello"应回显"hello"。

## 5. strace 看什么

```
strace -e trace=epoll_wait,read,inotify_add_watch ./build/epoll_watch
```

预期：
```
inotify_init()                          = 3
inotify_add_watch(3, "/tmp/epoll_watch.txt", IN_MODIFY) = 1
epoll_ctl(4, EPOLL_CTL_ADD, 0, ...)     = 0      // stdin
epoll_ctl(4, EPOLL_CTL_ADD, 3, ...)     = 0      // inotify_fd
epoll_wait(4, ...) = 1 -> {fd=0, EPOLLIN}        // 键盘敲键
read(0, "x", 1)
epoll_wait(4, ...) = 1 -> {fd=3, EPOLLIN}        // 另一个终端 echo 触发
read(3, ...)                                  // 拿到 inotify_event
```

## 6. 关键认知

- **epoll 通用性**：一切"有 fd 的对象"都能加入 epoll。这是 Linux 网络服务器（socket）、信号处理（signalfd）、定时器（timerfd）统一的根因。
- **变长记录解析**：inotify_event 跟 dirent、ifreq 一样是"header + trailing var"，解析模板都是 `ptr += sizeof(header) + header.len`。
- **事件过滤顺序很关键**：先 ERR/HUP 再 EPOLLIN，否则会被 else-if 链掩盖，出 bug 时排查困难。

## 7. Capstone 对应

多 fd epoll 是 Capstone"主采集循环"的雏形：
- `inotify_fd` 监听 `thermal_zone*/temp` 文件变更 → 温度突变事件
- 多个 `epoll_ctl ADD` 普通文件 fd → 周期 poll 各 sensor
- 串口 fd / signalfd 之后可以无缝加进来

下一步 Day 3 切到 mini_xargs 把"fork+exec"练熟，未来 Capstone 的报警子进程（如 fork 出去跑 `play_alarm.sh`）就要用 fork/exec/waitpid 三件套。
