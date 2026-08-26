#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>

#define SERVER_IP "127.0.0.1"
#define PORT 8080
#define BUF_SIZE 1024

int main(){
    //1.创建 UDP Socket
    int sockfd = socket(AF_INET,SOCK_DGRAM,0);
    //2.准备服务器地址
    struct sockaddr_in server_addr;
    memset(&server_addr,0,sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    inet_pton(AF_INET,SERVER_IP,&server_addr.sin_addr);

    char buf[BUF_SIZE];
    //3.交叉循环
    while(fgets(buf,BUF_SIZE,stdin)!=NULL){
        sendto(sockfd,buf,strlen(buf),0,(struct sockaddr*)&server_addr,sizeof(server_addr));

        ssize_t n = recvfrom(sockfd,buf,BUF_SIZE-1,0,NULL,NULL);
        if(n<0){
            if(errno == EINTR) continue;
            perror("recvfrom");
            break;
        }
        buf[n] = '\0';
        printf("Server:%s",buf);
    }

    close(sockfd);
    return 0;

}