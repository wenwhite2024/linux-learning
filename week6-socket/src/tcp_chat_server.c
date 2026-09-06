#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>
#include "socket_lib.h"

#define SERVER_PORT 8080
#define BUF_SIZE 1024

typedef struct {
    int fd;
    volatile int running;
    pthread_mutex_t lock;
} conn_ctx_t;

static void stop_conn(conn_ctx_t *ctx) {
    pthread_mutex_lock(&ctx->lock);
    if (ctx->running) {
        ctx->running = 0;
        shutdown(ctx->fd, SHUT_RDWR);
    }
    pthread_mutex_unlock(&ctx->lock);
}

static void *reader_thread(void *arg) {
    conn_ctx_t *ctx = arg;
    char buf[BUF_SIZE];

    while (ctx->running) {
        ssize_t n = recv(ctx->fd, buf, sizeof(buf) - 1, 0);
        if (n == 0) {
            printf("[server] client disconnected\n");
            stop_conn(ctx);
            break;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EBADF || errno == ECONNRESET || errno == EPIPE) {
                printf("[server] connection closed\n");
            } else {
                perror("recv");
            }
            stop_conn(ctx);
            break;
        }
        buf[n] = '\0';
        printf("[client]: %s", buf);
    }
    return NULL;
}

static void *writer_thread(void *arg) {
    conn_ctx_t *ctx = arg;
    char buf[BUF_SIZE];

    while (ctx->running) {
        if (fgets(buf, sizeof(buf), stdin) == NULL) {
            printf("[server] stdin EOF, closing connection\n");
            stop_conn(ctx);
            break;
        }

        size_t total = 0;
        size_t len = strlen(buf);
        while (total < len) {
            ssize_t sent = send(ctx->fd, buf + total, len - total, 0);
            if (sent < 0) {
                if (errno == EINTR) continue;
                perror("send");
                stop_conn(ctx);
                goto out;
            }
            total += sent;
        }
    }
out:
    return NULL;
}

int main(void) {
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
    addr.sin_port = htons(SERVER_PORT);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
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
    int listen_fd = sockfd;
    if (listen_fd < 0) {
        fprintf(stderr, "create_tcp_server failed\n");
        exit(EXIT_FAILURE);
    }
    printf("[server] listening on port %d, waiting for client...\n", SERVER_PORT);

    int client_fd = accept(listen_fd, NULL, NULL);
    if (client_fd < 0) {
        perror("accept");
        close(listen_fd);
        exit(EXIT_FAILURE);
    }
    printf("[server] client connected, fd=%d\n", client_fd);

    conn_ctx_t ctx = {
        .fd = client_fd,
        .running = 1,
        .lock = PTHREAD_MUTEX_INITIALIZER,
    };

    pthread_t rd_tid, wr_tid;
    if (pthread_create(&rd_tid, NULL, reader_thread, &ctx) != 0) {
        perror("pthread_create reader");
        close(client_fd);
        close(listen_fd);
        exit(EXIT_FAILURE);
    }
    if (pthread_create(&wr_tid, NULL, writer_thread, &ctx) != 0) {
        perror("pthread_create writer");
        stop_conn(&ctx);
        pthread_join(rd_tid, NULL);
        close(client_fd);
        close(listen_fd);
        exit(EXIT_FAILURE);
    }

    pthread_join(rd_tid, NULL);
    pthread_join(wr_tid, NULL);

    close(client_fd);
    close(listen_fd);
    printf("[server] chat finished\n");
    return 0;
}
