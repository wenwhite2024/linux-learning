# Day 1：阻塞 vs 非阻塞 I/O

## 一、核心定义

**阻塞模式（Blocking）**：
默认模式。`recv()` 发现缓冲区为空时，进程被挂起（`TASK_INTERRUPTIBLE`），让出 CPU，直到有数据到达才唤醒返回。

**非阻塞模式（Non-Blocking）**：
通过 `O_NONBLOCK` 标志设置。`recv()` 发现缓冲区为空时，立即返回 -1，`errno` 设为 `EAGAIN`/`EWOULDBLOCK`（Linux 中两者值相同，都是 11）。本质："不要让我等，没数据就告诉我，我去干别的"。

**EAGAIN / EWOULDBLOCK**：
"资源暂时不可用"，不是致命错误。非阻塞 IO 编程的核心：区分"无数据"（EAGAIN）和"致命错误"（其他 errno）。

## 二、核心 API：fcntl()

`fcntl()` 是修改文件描述符属性的工具。常用命令字：
- `F_GETFL`：获取当前标志位（`O_RDONLY`/`O_WRONLY`/`O_RDWR`/`O_NONBLOCK` 等）
- `F_SETFL`：设置标志位（只能修改 `O_APPEND`、`O_NONBLOCK` 等部分标志）

设置 `O_NONBLOCK` 的正确姿势（三步走）：
```c
1. flag = fcntl(sockfd, F_GETFL, 0);     // 获取当前标志
2. flag |= O_NONBLOCK;                    // 位运算添加
3. fcntl(sockfd, F_SETFL, flag);          // 设置回去
```

清除 `O_NONBLOCK`（恢复阻塞）：
```c
1. flag = fcntl(sockfd, F_GETFL, 0);
2. flag &= ~O_NONBLOCK;                   // 位运算清除
3. fcntl(sockfd, F_SETFL, flag);
```

**关键点**：必须先 `F_GETFL` 获取原有标志，再位运算修改，最后 `F_SETFL` 设置。直接 `F_SETFL` 会覆盖原有标志（如 `O_RDWR`），导致不可预期行为。

## 三、核心代码

```c
// 设置非阻塞
int set_nonblocking(int sockfd) {
    int flag = fcntl(sockfd, F_GETFL, 0);
    if (flag == -1) { perror("fcntl"); return -1; }
    flag |= O_NONBLOCK;
    if (fcntl(sockfd, F_SETFL, flag) == -1) { perror("fcntl F_SETFL"); return -1; }
    return 0;
}

// 恢复阻塞
int set_blocking(int sockfd) {
    int flag = fcntl(sockfd, F_GETFL, 0);
    if (flag == -1) { perror("fcntl"); return -1; }
    flag &= ~O_NONBLOCK;
    if (fcntl(sockfd, F_SETFL, flag) == -1) { perror("fcntl F_SETFL"); return -1; }
    return 0;
}

// 非阻塞 recv 处理
ssize_t n = recv(sockfd, buf, sizeof(buf), 0);
if (n > 0) {
    printf("Received %zd bytes\n", n);
} else if (n == 0) {
    printf("Connection closed by peer\n");
} else {
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
        printf("No data available (EAGAIN). This is normal!\n");
    } else {
        perror("recv failed");
    }
}
```

## 四、strace 验证

```bash
strace -e trace=fcntl,recvfrom ./nonblock_demo
```

关键输出：
```
fcntl(3, F_GETFL)                       = 0x2 (flags O_RDWR)
fcntl(3, F_SETFL, O_RDWR|O_NONBLOCK)    = 0          // 设置非阻塞
recvfrom(3, ..., 1024, 0, NULL, NULL)   = -1 EAGAIN  // 无数据，立即返回
fcntl(3, F_GETFL)                       = 0x802 (flags O_RDWR|O_NONBLOCK)
fcntl(3, F_SETFL, O_RDWR)               = 0          // 恢复阻塞
```

## 五、易错点

**坑 1：fcntl 的 F_GETFL 和 F_SETFL 写反**
- 错误：`int flag = fcntl(sockfd, F_SETFL, 0);`
- 后果：flag 被设为 0，紧接着 `F_SETFL` 会把 `O_RDWR` 覆盖为 `O_RDONLY`
- 修复：获取用 `F_GETFL`，设置用 `F_SETFL`

**坑 2：set_blocking 中设置标志位时误写成 F_GETFL**
- 错误：`fcntl(sockfd, F_GETFL, flag);`
- 后果：非阻塞标志没被清除，socket 仍是非阻塞模式
- 修复：设置必须用 `F_SETFL`

**坑 3：非阻塞 connect 返回 ECONNREFUSED**
- 现象：`connect()` 返回 -1，errno 为 `ECONNREFUSED`
- 原因：本地 8080 端口没有服务监听
- 修复：先启动服务端 `nc -l -p 8080`，再运行客户端

**坑 4：inet_addr 的局限性**
- 问题：无法区分 `255.255.255.255` 和 `INADDR_NONE`，不支持 IPv6
- 修复：改用 `inet_pton(AF_INET, "127.0.0.1", &servaddr.sin_addr)`

## 六、验收标准

- [x] 能解释为什么非阻塞 `recv()` 没数据时返回 -1（不让进程睡眠，立即返回 EAGAIN）
- [x] 能用 `fcntl()` 设置/清除 `O_NONBLOCK`（三步走：F_GETFL → 位运算 → F_SETFL）
- [x] 能处理 EAGAIN 错误码（区分"无数据"和"致命错误"）
