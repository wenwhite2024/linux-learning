#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>

#define SERVER_IP "127.0.0.1"
#define SERVER_PORT 8080
#define BUF_SIZE 1024

int main(){
    
    int client_fd = socket(AF_INET,SOCK_STREAM,0);
    if(client_fd == -1){
        perror("socket");
        exit(1);
    }



    struct sockaddr_in addr;
    memset(&addr,0,sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SERVER_PORT);
    if(inet_pton(AF_INET,SERVER_IP,&addr.sin_addr)<=0){
        perror("inet_pton");
        close(client_fd);
        exit(EXIT_FAILURE);
    }

    if(connect(client_fd,(struct sockaddr*)&addr,sizeof(addr))<0){
        perror("connect");
        close(client_fd);
        exit(EXIT_FAILURE);
    }
    char buf[BUF_SIZE];

    while(fgets(buf,sizeof(buf),stdin)!=NULL){
        size_t total_sent = 0;
        size_t len = strlen(buf);
        while(total_sent<len){
            ssize_t sent = send(client_fd,buf+total_sent,len-total_sent,0);
            if(sent<0){
                if(errno==EINTR){
                    continue;
                }
                perror("send");
                goto cleanup;
            }
            total_sent += sent;
        }

        ssize_t n = recv(client_fd, buf, sizeof(buf)-1, 0);
        if(n==0){
            printf("Server disconnected\n");
            break;
        }
        if(n<0){
            if(errno==EINTR){
                break;
            }
            perror("recv");
            break;
        }
        buf[n]='\0';
        printf("Server: %s", buf);
    }
    cleanup:
    close(client_fd);
    return 0;

}