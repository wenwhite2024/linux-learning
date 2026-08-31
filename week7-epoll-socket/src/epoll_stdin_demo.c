#include <stdio.h>
#include <sys/epoll.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>

#define MAX_EVENTS 10
#define EPOLL_TIMEOUT_MS 5000

// 设置文件描述符为非阻塞模式
int set_nonblocking(int fd) {
    int flag = fcntl(fd, F_GETFL, 0);
    if (flag == -1) {
        perror("fcntl F_GETFL");
        return -1;
    }
    if (fcntl(fd, F_SETFL, flag | O_NONBLOCK) == -1) {
        perror("fcntl F_SETFL");
        return -1;
    }
    return 0;
}

// LT 模式：监控 stdin
void run_lt_mode() {
    printf("\n=== LT (Level Triggered) 模式 ===\n");
    printf("epoll_wait 超时: %d ms\n", EPOLL_TIMEOUT_MS);
    printf("LT 模式：只要 stdin 有数据，每次 epoll_wait 都会通知\n");
    printf("输入内容测试（Ctrl+D 退出）：\n");

    int epfd = epoll_create1(0);
    if (epfd == -1) {
        perror("epoll_create1");
        return;
    }

    // LT 模式也需要设置非阻塞，避免 read 阻塞
    if (set_nonblocking(STDIN_FILENO) == -1) {
        close(epfd);
        return;
    }

    struct epoll_event ev = {
        .events = EPOLLIN,  // LT 模式（默认）
        .data.fd = STDIN_FILENO,
    };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, STDIN_FILENO, &ev) == -1) {
        perror("epoll_ctl ADD stdin");
        close(epfd);
        return;
    }

    struct epoll_event events[MAX_EVENTS];
    while (1) {
        int n = epoll_wait(epfd, events, MAX_EVENTS, EPOLL_TIMEOUT_MS);
        if (n == -1) {
            if (errno == EINTR) continue;
            perror("epoll_wait");
            break;
        } else if (n == 0) {
            printf("[TIMEOUT] epoll_wait 超时，继续等待...\n");
            continue;
        }

        for (int i = 0; i < n; i++) {
            if (events[i].events & EPOLLIN) {
                char buf[1024];
                ssize_t r = read(STDIN_FILENO, buf, sizeof(buf) - 1);
                if (r > 0) {
                    buf[r] = '\0';
                    printf("[LT READ] 读到 %zd bytes: %s", r, buf);
                } else if (r == 0) {
                    printf("[EOF] stdin 关闭 (Ctrl+D)\n");
                    goto exit_lt;
                } else if (r == -1) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        // LT 模式：EAGAIN 表示本次读完了，下次 epoll_wait 还会通知
                        continue;
                    }
                    if (errno == EINTR) continue;
                    perror("read stdin");
                    goto exit_lt;
                }
            }
        }
    }
exit_lt:
    // 恢复 stdin 为阻塞模式
    int flag = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flag & ~O_NONBLOCK);
    close(epfd);
}

// ET 模式：监控 stdin
void run_et_mode() {
    printf("\n=== ET (Edge Triggered) 模式 ===\n");
    printf("epoll_wait 超时: %d ms\n", EPOLL_TIMEOUT_MS);
    printf("ET 模式：只在 stdin 状态变化时通知一次，必须循环 read 到 EAGAIN\n");
    printf("输入内容测试（Ctrl+D 退出）：\n");

    int epfd = epoll_create1(0);
    if (epfd == -1) {
        perror("epoll_create1");
        return;
    }

    // ET 模式必须设置非阻塞
    if (set_nonblocking(STDIN_FILENO) == -1) {
        close(epfd);
        return;
    }

    struct epoll_event ev = {
        .events = EPOLLIN | EPOLLET,  // ET 模式
        .data.fd = STDIN_FILENO,
    };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, STDIN_FILENO, &ev) == -1) {
        perror("epoll_ctl ADD stdin");
        close(epfd);
        return;
    }

    struct epoll_event events[MAX_EVENTS];
    while (1) {
        int n = epoll_wait(epfd, events, MAX_EVENTS, EPOLL_TIMEOUT_MS);
        if (n == -1) {
            if (errno == EINTR) continue;
            perror("epoll_wait");
            break;
        } else if (n == 0) {
            printf("[TIMEOUT] epoll_wait 超时，继续等待...\n");
            continue;
        }

        for (int i = 0; i < n; i++) {
            if (events[i].events & EPOLLIN) {
                // ET 模式：必须循环 read 到 EAGAIN
                while (1) {
                    char buf[6];  // 故意设小，测试多次 read
                    ssize_t r = read(STDIN_FILENO, buf, sizeof(buf) - 1);
                    if (r > 0) {
                        buf[r] = '\0';
                        printf("[ET READ] 读到 %zd bytes: %s", r, buf);
                    } else if (r == 0) {
                        printf("[EOF] stdin 关闭 (Ctrl+D)\n");
                        goto exit_et;
                    } else if (r == -1) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            // ET 模式关键：读到 EAGAIN 表示数据已读完
                            break;
                        }
                        if (errno == EINTR) continue;
                        perror("read stdin");
                        goto exit_et;
                    }
                }
            }
        }
    }
exit_et:
    // 恢复 stdin 为阻塞模式
    int flag = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flag & ~O_NONBLOCK);
    close(epfd);
}

int main() {
    printf("epoll stdin demo: 对比 LT vs ET 模式\n");
    printf("=====================================\n");

    // 先运行 LT 模式
    run_lt_mode();

    // 再运行 ET 模式
    run_et_mode();

    printf("\n=== 完成 ===\n");
    return 0;
}
