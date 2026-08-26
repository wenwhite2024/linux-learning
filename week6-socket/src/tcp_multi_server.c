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
    int server_fd = create_tcp_server(port);
    printf("TCP Echo Server listening on port %d...\n", port);
    accept_loop(server_fd,echo_handler);
    close(server_fd);//服务器关闭，关闭监听套接字
    return 0;

}
