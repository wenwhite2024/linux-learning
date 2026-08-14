/*
 * epoll_watch.c — 用 epoll 监控 stdin（Day 1 起点，Day 2 扩展为多 fd）
 *
 * Day 1 目标：单 fd（stdin），epoll_wait 拿到事件就 read+print
 *
 * Day 2 扩展：
 *   - 把 inotify fd 也加进 epoll
 *   - epoll_ctl 循环 add 多个普通文件 fd
 *   - 一个终端往文件写、一个终端敲 stdin，都能触发
 *
 * 参考 man page:
 *   man 2 epoll_create1
 *   man 2 epoll_ctl
 *   man 2 epoll_wait
 *   man 7 epoll   <-- 总览，必读
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

/* TODO Day 1: 补全 epoll 三件套的调用
 *
 * 1. epoll_create1(0) → epfd
 * 2. epoll_ctl(epfd, EPOLL_CTL_ADD, STDIN_FILENO, &event)  // 监听 stdin
 *    struct epoll_event event = { .events = EPOLLIN, .data.fd = STDIN_FILENO };
 * 3. while (1) {
 *       int n = epoll_wait(epfd, events, MAX_EVENTS, 1000);  // 1秒超时
 *       if (n > 0) {
 *           for (i = 0; i < n; i++) {
 *               if (events[i].data.fd == STDIN_FILENO) {
 *                   char buf[1024];
 *                   ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
 *                   if (r > 0) write(STDOUT_FILENO, buf, r);
 *               }
 *           }
 *       }
 *   }
 *
 * 编译：cmake --build build
 * 测试：./build/epoll_watch
 *       （然后在终端随便敲一行，应该回显）
 *
 * strace 看：
 *   strace -e trace=epoll_wait,read,write ./build/epoll_watch
 */

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    fprintf(stderr, "epoll_watch: TODO - 实现见文件头注释\n");
    return 1;
}