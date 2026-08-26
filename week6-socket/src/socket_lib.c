#include "../include/socket_lib.h"
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define BUF_SIZE 1024

int create_tcp_server(int port){
    int sockfd = socket(AF_INET,SOCK_STREAM,0);
    if(sockfd == -1){
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int opt = 1;
    setsockopt(sockfd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if(bind(sockfd,(struct sockaddr*)&addr,sizeof(addr))<0){
        perror("bind");
        close(sockfd);
        exit(EXIT_FAILURE);
    }
    if(listen(sockfd,10)<0){
        perror("listen");
        close(sockfd);
        exit(EXIT_FAILURE);
    }
    return sockfd;
}

void accept_loop(int listen_fd,conn_handler_t handler){
    while(1){
        int client_fd = accept(listen_fd,NULL,NULL);
        if(client_fd < 0){
            if(errno == EINTR) continue;
            perror("accept");
            continue;
        }
        handler(client_fd);
        close(client_fd);
    }
}

//业务处理函数：只关心收发数据
void echo_handler(int client_fd){
    char buf[BUF_SIZE];
    ssize_t n;

    while((n=recv(client_fd,buf,sizeof(buf),0))>0){
        ssize_t total_send = 0;
        while(total_send<n){
            ssize_t sent = send(client_fd,buf+total_send,n-total_send,0);
            if(sent<0){
                if(errno == EINTR) continue;
                perror("send");
                return;
            }
            total_send += sent;
        }
    }
    if(n == 0) printf("Client disconnected\n");
    else if(n<0&&errno!=EINTR) perror("recv");
}