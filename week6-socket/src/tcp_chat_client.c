#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <pthread.h>

#define SERVER_IP "172.19.13.157"
#define SERVER_PORT 7070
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
            printf("[client] server disconnected\n");
            stop_conn(ctx);
            break;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EBADF || errno == ECONNRESET || errno == EPIPE) {
                printf("[client] connection closed\n");
            } else {
                perror("recv");
            }
            stop_conn(ctx);
            break;
        }
        buf[n] = '\0';
        printf("[server]: %s", buf);
    }
    return NULL;
}

static void *writer_thread(void *arg) {
    conn_ctx_t *ctx = arg;
    char buf[BUF_SIZE];

    while (ctx->running) {
        if (fgets(buf, sizeof(buf), stdin) == NULL) {
            printf("[client] stdin EOF, closing connection\n");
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
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SERVER_PORT);
    if (inet_pton(AF_INET, SERVER_IP, &addr.sin_addr) <= 0) {
        perror("inet_pton");
        close(fd);
        exit(EXIT_FAILURE);
    }
    bind(fd, (struct sockaddr *)&addr, sizeof(addr));

    struct sockaddr_in dest_addr;
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &dest_addr.sin_addr);

    if (connect(fd, (struct sockaddr *)&dest_addr, sizeof(dest_addr)) < 0) {
        perror("connect");
        close(fd);
        exit(EXIT_FAILURE);
    }
    printf("[client] connected to %s:%d\n", SERVER_IP, SERVER_PORT);

    conn_ctx_t ctx = {
        .fd = fd,
        .running = 1,
        .lock = PTHREAD_MUTEX_INITIALIZER,
    };

    pthread_t rd_tid, wr_tid;
    if (pthread_create(&rd_tid, NULL, reader_thread, &ctx) != 0) {
        perror("pthread_create reader");
        close(fd);
        exit(EXIT_FAILURE);
    }
    if (pthread_create(&wr_tid, NULL, writer_thread, &ctx) != 0) {
        perror("pthread_create writer");
        stop_conn(&ctx);
        pthread_join(rd_tid, NULL);
        close(fd);
        exit(EXIT_FAILURE);
    }

    pthread_join(rd_tid, NULL);
    pthread_join(wr_tid, NULL);

    close(fd);
    printf("[client] chat finished\n");
    return 0;
}
