#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <sys/epoll.h>
#include <fcntl.h>
#include <unistd.h>

#define MAX_EVENTS 1024
#define BUF_SIZE 1024
#define PORT 8080

//设置文件描述符为非阻塞模式
int set_nonblocking(int fd){
    int flag = fcntl(fd,F_GETFL,0);
    if(flag == -1){
        perror("fcntl F_GETFL");
        return -1;
    }
    return fcntl(fd,F_SETFL,flag|O_NONBLOCK);
}

//创建tcp服务器
int create_tcp_server(int port){
    int server_fd = socket(AF_INET,SOCK_STREAM,0);
    if(server_fd == -1){
        perror("socket");
        return -1;
    }
    int opt = 1;
    if(setsockopt(server_fd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof(opt)) == -1){
        perror("setsockopt");
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if(bind(server_fd,(struct sockaddr*)&addr,sizeof(addr)) == -1){
        perror("bind");
        close(server_fd);
        return -1;
    }

    if(listen(server_fd,10) == -1){
        perror("listen");
        close(server_fd);
        return -1;
    }
    return server_fd;

}

int main(){
    int server_fd = create_tcp_server(PORT);
    int epfd = epoll_create1(0);
    if(epfd == -1){
        perror("epoll_create1");
        return 1;
    }

    struct epoll_event ev = {
        .events = EPOLLIN,
        .data.fd = server_fd,
    };
    //epoll_ctl 添加监听事件 server_fd 读事件
    if(epoll_ctl(epfd,EPOLL_CTL_ADD,server_fd,&ev)== -1){
        perror("epoll_ctl");
        return 1;
    }

    struct epoll_event events[MAX_EVENTS];
    printf("Epoll tcp server started on port %d\n",PORT);

    //核心事件
    while(1){
        int nfds = epoll_wait(epfd,events,MAX_EVENTS,-1);
        if(nfds == -1){
            if(errno == EINTR) continue;
            perror("epoll_wait");
            break;
        }

        for(int i = 0;i<nfds;i++){
            int fd = events[i].data.fd;
            //处理新客户连接
            if(fd == server_fd){
                struct sockaddr_in client_addr;
                socklen_t addr_len = sizeof(client_addr);
                int client_fd = accept(server_fd,(struct sockaddr*)&client_addr,&addr_len);
                if(client_fd == -1){
                    perror("accept");
                    continue;
                }
                printf("New client connected:%s:%d\n",inet_ntoa(client_addr.sin_addr),ntohs(client_addr.sin_port));
                set_nonblocking(client_fd);
                ev.data.fd = client_fd;
                ev.events = EPOLLIN;
                if(epoll_ctl(epfd,EPOLL_CTL_ADD,client_fd,&ev) == -1){
                    perror("epoll_ctl");
                    close(client_fd);
                    continue;
                }
            }
            //已有客户端发送数据
            else if(events[i].events & EPOLLIN){
                char buf[BUF_SIZE];
                while(1){
                    ssize_t n = recv(fd,buf,BUF_SIZE-1,0);
                    if(n<0){
                        if(errno == EAGAIN || errno == EWOULDBLOCK) break;
                        if(errno == EINTR) continue;
                        perror("recv");
                        close(fd);
                        epoll_ctl(epfd,EPOLL_CTL_DEL,fd,NULL);
                        break;
                    }else if(n>0){
                        buf[n] = '\0';
                        printf("Received from fd=%d:%s\n",fd,buf);
                        ssize_t sent = send(fd,buf,n,0);
                        if(sent < 0){
                            perror("send");
                            close(fd);
                            epoll_ctl(epfd,EPOLL_CTL_DEL,fd,NULL);
                            break;
                        }else if(sent < n){
                            //部分发送
                            printf("Warning: partial send %zd/%zd\n",sent,n);
                        }
                    }else{
                        printf("Client disconnected fd = %d\n",fd);
                        close(fd);
                        epoll_ctl(epfd,EPOLL_CTL_DEL,fd,NULL);
                        break;
                    }
                }
            }
        }
    }
    close(server_fd);//服务器关闭，关闭监听套接字
    close(epfd);
    return 0;

}