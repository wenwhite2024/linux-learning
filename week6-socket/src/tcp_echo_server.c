#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include "socket_lib.h"


int main(){
    int port = 8080;
    int listen_fd = create_tcp_server(port);
    printf("TCP Echo Server listening on port %d...\n",port);
    int client_fd = accept(listen_fd,NULL,NULL);
    if(client_fd<0){
        perror("accept");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    echo_handler(client_fd);
    close(client_fd);

    printf("M1 Server:Task completed,shutting down...\n");
    close(listen_fd);
    return 0;

}