#ifndef SOCKET_LIB_H
#define SOCKET_LIB_H
#include <sys/socket.h>
//业务处理函数的类型定义
typedef void (*conn_handler_t)(int client_fd);

//创建TCP服务端并绑定端口，返回listen_fd
int create_tcp_server(int port);

//进入无限accept循环，每连上一个客户端，就调用handler处理
void accept_loop(int listen_fd, conn_handler_t conn_handler);

//业务处理函数：只关心收发数据
void echo_handler(int client_fd);

#endif