#ifndef SERVER_H
#define SERVER_H

#include <signal.h>
#include "config.h"

#define MAX_EVENTS 10
#define BUF_SIZE 1024

//设置非阻塞模式
int set_nonblocking(int fd);

//创建TCP服务器
int create_tcp_server(int port);

//启动epoll事件循环
int run_server(const server_config_t *cfg, volatile sig_atomic_t *running);

#endif //SERVER_H
