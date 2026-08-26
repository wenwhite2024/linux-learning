#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>

#define PORT 8080
#define BUF_SIZE 1024

int main(){
    //1.创建 UDP Socket
    int sockfd = socket(AF_INET,SOCK_DGRAM,0);
    //2.绑定地址
    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = INADDR_ANY;//监听所有网卡
    bind(sockfd,(struct sockaddr *)&addr,sizeof(addr));


    char buf[BUF_SIZE];
    struct sockaddr_in client_addr;
    
    //3.循环接收并回显
    while(1){
        socklen_t client_addr_len = sizeof(client_addr);
        ssize_t n = recvfrom(sockfd,buf,sizeof(buf),0,
        (struct sockaddr*)&client_addr,&client_addr_len);

        if(n<0){
            if(errno == EINTR) continue;
            perror("recvfrom");
            break;
        }
        sendto(sockfd,buf,n,0,(struct sockaddr*)&client_addr,client_addr_len);

    }

    close(sockfd);
    return 0;


}
