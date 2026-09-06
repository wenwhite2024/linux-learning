#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include "server.h"
#include "protocol.h"
#include "temperature.h"
#include "diagnostic.h"
#include "logger.h"

#define MAX_CLIENTS 1024

//每个客户的连接状态
typedef struct{
    char buf[BUF_SIZE];
    int len;
}client_state_t;

//全局数组，用fd作为索引
static client_state_t clients[MAX_CLIENTS];
static int client_fds[MAX_CLIENTS];  // 活跃连接 fd 列表
static int client_count = 0;         // 当前活跃连接数

// 辅助函数：从活跃连接列表中移除 fd
static void remove_client(int fd, int epfd) {
    // 从 epoll 移除
    epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
    
    // 清理 buffer
    clients[fd].len = 0;
    
    // 从 client_fds 数组中移除
    for(int i = 0; i < client_count; i++){
        if(client_fds[i] == fd){
            // 用最后一个元素填补
            client_fds[i] = client_fds[client_count - 1];
            client_count--;
            break;
        }
    }
    
    // 关闭 fd
    close(fd);
}

int set_nonblocking(int fd){
    int flag = fcntl(fd,F_GETFL,0);
    if(flag == -1){
        LOG_ERROR("fcntl(F_GETFL) failed: %s", strerror(errno));
        return -1;
    }
    return fcntl(fd,F_SETFL,flag|O_NONBLOCK);
}

int create_tcp_server(int port){
    int sockfd = socket(AF_INET,SOCK_STREAM,0);
    if(sockfd == -1){
        LOG_ERROR("socket failed: %s", strerror(errno));
        return -1;
    }
    int opt =1;
    setsockopt(sockfd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_port = htons(port);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;

    if(bind(sockfd,(struct sockaddr*)&addr,sizeof(addr))<0){
        LOG_ERROR("bind failed: %s", strerror(errno));
        close(sockfd);
        return -1;
    }

    if(listen(sockfd,10)<0){
        LOG_ERROR("listen failed: %s", strerror(errno));
        close(sockfd);
        return -1;
    }

    return sockfd;
}

int run_server(const server_config_t *cfg, volatile sig_atomic_t *running){
    // 初始化温度模块（使用配置中的参数）
    temp_state_t temp_state;
    if(temperature_init(&temp_state,cfg->temp_interval_ms) != 0){
        LOG_ERROR("Failed to initialize temperature module");
        return -1;
    }
    if(temperature_start(&temp_state) != 0){
        LOG_ERROR("Failed to start temperature worker");
        temperature_stop(&temp_state);
        return -1;
    }

    int server_fd = create_tcp_server(cfg->port);
    if(server_fd == -1){
        LOG_ERROR("create_tcp_server failed");
        temperature_stop(&temp_state);
        return -1;
    }
    int epfd = epoll_create1(0);
    if(epfd == -1){
        LOG_ERROR("epoll_create1 failed: %s", strerror(errno));
        close(server_fd);
        temperature_stop(&temp_state);
        return -1;
    }

    struct epoll_event ev={
        .events = EPOLLIN,
        .data.fd = server_fd,
    };
    if(epoll_ctl(epfd,EPOLL_CTL_ADD,server_fd,&ev) == -1){
        LOG_ERROR("epoll_ctl ADD server_fd failed: %s", strerror(errno));
        close(server_fd);
        close(epfd);
        temperature_stop(&temp_state);
        return -1;
    }

    struct epoll_event events[MAX_EVENTS];
    LOG_INFO("Server listening on port %d...", cfg->port);

    while(*running){
        int nfds = epoll_wait(epfd,events,MAX_EVENTS,1000);
        if(nfds == -1){
            if(errno == EINTR){
                continue;
            }
            LOG_ERROR("epoll_wait failed: %s", strerror(errno));
            break;
        }

        for(int i=0;i<nfds;i++){
            int fd = events[i].data.fd;

            if(fd == server_fd){
                struct sockaddr_in client_addr;
                socklen_t client_addr_len = sizeof(client_addr);
                int client_fd = accept(server_fd,(struct sockaddr*)&client_addr,&client_addr_len);
                if(client_fd == -1){
                    LOG_ERROR("accept failed: %s", strerror(errno));
                    continue;
                }
                //检查fd范围
                if(client_fd >= MAX_CLIENTS){
                    LOG_ERROR("client_fd %d >= MAX_CLIENTS, rejecting", client_fd);
                    close(client_fd);
                    continue;
                }
                //初始化该连接的buffer
                clients[client_fd].len = 0;
                
                // 添加到活跃连接列表
                if(client_count < MAX_CLIENTS){
                    client_fds[client_count++] = client_fd;
                }

                LOG_INFO("New client connected: %s:%d", inet_ntoa(client_addr.sin_addr), ntohs(client_addr.sin_port));
                if(set_nonblocking(client_fd) == -1){
                    LOG_ERROR("set_nonblocking failed: %s", strerror(errno));
                    close(client_fd);
                    continue;
                }
                struct epoll_event ev={
                    .events = EPOLLIN,  // 水平触发（LT）
                    .data.fd = client_fd,
                };
                if(epoll_ctl(epfd,EPOLL_CTL_ADD,client_fd,&ev) == -1){
                    LOG_ERROR("epoll_ctl ADD client_fd failed: %s", strerror(errno));
                    close(client_fd);
                    continue;
                }
            }
            else if(events[i].events & EPOLLIN){
                // 水平触发（LT）：epoll 会在数据未读完时持续通知，
                // 因此每次事件只需 recv 一次，处理当前已到达的数据即可。
                char buf[BUF_SIZE];
                ssize_t n = recv(fd, buf, BUF_SIZE - 1, 0);
                if(n < 0){
                    if(errno == EAGAIN || errno == EWOULDBLOCK){
                        continue; // 无数据可读，等待下次通知
                    }
                    if(errno == EINTR) continue;
                    LOG_ERROR("recv from fd %d failed: %s", fd, strerror(errno));
                    remove_client(fd, epfd);
                    continue;
                }else if(n > 0){
                    client_state_t *cs = &clients[fd];
                    //1.把新数据追加到连接buffer
                    int space = BUF_SIZE - cs->len;
                    if((int)n > space){
                        //buffer overflow,丢弃数据
                        LOG_ERROR("fd = %d: command too long, dropping", fd);
                        cs->len = 0;
                        continue;
                    }
                    memcpy(cs->buf + cs->len, buf, n);
                    cs->len += n;

                    //2.循环解析命令（处理粘包）
                    int offset = 0;
                    int quit = 0;
                    while(offset < cs->len){
                        char cmd[256];
                        int consumed = parse_command(
                            cs->buf + offset, cs->len - offset, cmd, sizeof(cmd)
                        );
                        if(consumed == 0){
                            //半包，等待下次recv
                            break;
                        }

                        if(consumed < 0){
                            //命令过长，丢弃整个buffer
                            LOG_ERROR("fd = %d: command too long, dropping buffer", fd);
                            offset = cs->len;
                            break;
                        }

                        //3处理命令
                        char resp[256];
                        int resp_len = handle_command(cmd, resp, sizeof(resp),
                                                      &temp_state, cfg, client_count);
                        if(resp_len > 0){
                            send(fd, resp, resp_len, 0);
                        }
                        
                        //4.处理QUIT
                        if(strcmp(cmd, "QUIT") == 0){
                            LOG_INFO("Client_fd %d sent QUIT, closing connection", fd);
                            remove_client(fd, epfd);
                            quit = 1;
                            break; //跳出内层解析循环
                        }
                        offset += consumed;
                    }
                    //5.移动剩余数据到buffer开头
                    if(!quit){
                        int remaining = cs->len - offset;
                        if(remaining > 0 && offset > 0){
                            memmove(cs->buf, cs->buf + offset, remaining);
                        }
                        cs->len = remaining;
                    }
                }else{
                    LOG_INFO("Client_fd %d disconnected", fd);
                    remove_client(fd, epfd);
                    continue;
                }
            }
        }
    }

    // 优雅关闭
    LOG_INFO("Shutting down server...");

    // 1. 关闭所有客户端连接
    LOG_INFO("Closing %d active client connections...", client_count);
    while(client_count > 0){
        int fd = client_fds[client_count - 1];
        remove_client(fd, epfd);
    }

    // 2. 停止温度采集线程
    temperature_stop(&temp_state);

    // 3. 关闭监听 socket
    close(server_fd);

    // 4. 关闭 epoll 实例
    close(epfd);

    LOG_INFO("Server stopped.");
    return 0;
}