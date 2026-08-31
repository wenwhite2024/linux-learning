    #include <stdio.h>
    #include <stdlib.h>
    #include <unistd.h>
    #include <sys/types.h>
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <string.h>
    #include <fcntl.h>
    #include <errno.h>

    //设置文件描述符为非阻塞模式
    int set_nonblocking(int sockfd){
        int flag = fcntl(sockfd,F_GETFL,0);
        if(flag == -1){
            perror("fcntl");
            return -1;
        }
        flag|=O_NONBLOCK;
        if(fcntl(sockfd,F_SETFL,flag)==-1){
            perror("fcntl F_SETFL failed");
            return -1;
        }

        return 0;
    }

    //清除文件描述符的非阻塞标志
    int set_blocking(int sockfd){
        int flag = fcntl(sockfd,F_GETFL,0);
        if(flag == -1){
            perror("fcntl");
            return -1;
        }
        flag&=~O_NONBLOCK;
        if(fcntl(sockfd,F_SETFL,flag)==-1){
            perror("fcntl F_SETFL failed");
            return -1;
        }

        return 0;
    }

    int main(){
        int sockfd;
        struct sockaddr_in servaddr;
        char buf[1024];

        //1.创建TCP socket
        sockfd = socket(AF_INET, SOCK_STREAM, 0);
        if(sockfd == -1){
            perror("socket");
            exit(EXIT_FAILURE);
        }

        //2.设置socket为非阻塞模式
        if(set_nonblocking(sockfd)==-1){
            close(sockfd);
            exit(EXIT_FAILURE);
        }
        printf("[INFO]Socket is now in NON-BLOCKING mode.\n");

        //配置服务器地址
        memset(&servaddr,0,sizeof(servaddr));
        servaddr.sin_family = AF_INET;
        servaddr.sin_port = htons(8080);
        if(inet_pton(AF_INET,"127.0.0.1",&servaddr.sin_addr)<0){
            perror("inet_pton");
            close(sockfd);
            exit(EXIT_FAILURE);
        }

        //尝试连接
        if(connect(sockfd,(struct sockaddr*)&servaddr,sizeof(servaddr))==-1){
            if(errno!=EINPROGRESS){
                perror("connect failed\n");
                close(sockfd);
                exit(EXIT_FAILURE);
            }
            printf("[INFO]Connection in progress..\n");

        }//为了简化演示，没有使用实际工程需要的select/poll等连接

        //3.尝试非阻塞读取
        printf("[INFO]Trying non-blocking recv()...\n");
        ssize_t n = recv(sockfd,buf,sizeof(buf),0);
        if(n>0){
            printf("[RECV]Received %zd bytes:%.*s\n",n,(int)n,buf);
        }else if(n==0){
            printf("[RECV]Connection closed by peer\n");
        }else{
            if(errno == EAGAIN||errno == EWOULDBLOCK){
                printf("[RECV] No data avaliable right now (EAGAIN).this is normal in non-blocking mode!\n");
            }else{
                perror("recv failed");
            }
        }

        //4.切换回阻塞模式
        if(set_blocking(sockfd)==0){
            printf("[INFO]Socket is now in BLOCKING mode.\n");
        }
        close(sockfd);
        return 0;
    }