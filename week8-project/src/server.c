#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

#include <fcntl.h>
#include <time.h>
#include "server.h"
#include "protocol/protocol.h"
#include "protocol/response.h"
#include "request_pipeline.h"
#include "temperature.h"
#include "logger.h"

#define MAX_CLIENTS 1024            // 最大并发客户端数
#define CLIENT_READ_CHUNK BUF_SIZE  // 每次 recv 读取的最大字节数
#define MAX_PENDING_OUTPUT 1024     // 单个客户端待发送响应的缓冲上限（字节）
#define EPOLL_WAIT_TIMEOUT_MS 250   // epoll_wait 阻塞上限，保证周期性检查退出标志与超时清理
// 客户端状态（每个连接一个，以单链表组织）
typedef struct client_state{
    int fd;                          // 客户端套接字（非阻塞）
    char input[PROTOCOL_LINE_MAX];   // 输入行缓冲：跨多次 recv 累积，按 \n 切分
    size_t input_length;             // input 中已缓冲的字节数
    bool discarding_line;            // 正在丢弃一条超限的行，直到遇到下一个 \n

    char *output;                    // 待发送响应缓冲（堆分配，按需扩容）
    size_t output_length;            // 已入队的响应字节数
    size_t output_sent;              // 其中已发送的字节数
    size_t output_capacity;          // 缓冲当前容量
    bool close_after_flush;          // 响应全部发完后主动关闭连接（如收到 QUIT）

    uint64_t last_activity_ms;       // 最近一次收发活动的时间戳（用于空闲超时）
    uint64_t partial_since_ms;       // 半行输入的起始时间（用于半行超时），无半行时为 0
    struct client_state *next;       // 单链表指针
}client_state_t;
// 客户端注册表：所有活动连接的单链表
typedef struct{
    client_state_t *head;   // 链表头
    int count;              // 当前连接数
}client_registry_t;
// 客户端IO结果
typedef enum{
    CLIENT_IO_ACTIVE=0,   // 连接保持
    CLIENT_IO_CLOSED      // 连接需要关闭
}client_io_result_t;

// 刷新结果
typedef enum{
    FLUSH_DRAINED=0,    // 待发送数据已全部发出
    FLUSH_PENDING,      // 内核缓冲已满，等下次 EPOLLOUT 继续发
    FLUSH_ERROR         // 发送出错，需要关闭连接
}flush_result_t;

// 获取当前时间戳，毫秒精度
static uint64_t monotonic_now_ms(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0){
        return 0;
    }
    return (uint64_t)ts.tv_sec*1000U+(uint64_t)ts.tv_nsec/1000000U;
}

// 添加客户端到注册表
static void registry_add(client_registry_t *registry,client_state_t *client){
    client->next=registry->head;
    registry->head=client;
    registry->count++;
}

// 从注册表中移除客户端
static void remove_client(client_registry_t *registry,
                          int epfd,
                          client_state_t *client)
{
    if (client == NULL) {
        return;
    }

    // 先从 epoll 兴趣集中摘除；fd 已失效（ENOENT/EBADF）视为无害
    if (epoll_ctl(epfd, EPOLL_CTL_DEL, client->fd, NULL) == -1 &&
        errno != ENOENT && errno != EBADF) {
        LOG_WARN("epoll_ctl DEL client_fd %d failed: %s",
                 client->fd, strerror(errno));
    }

    client_state_t **link = &registry->head;   // 用二级指针在链表中定位并摘除该节点
    while (*link != NULL && *link != client) {
        link = &(*link)->next;
    }
    if (*link == client) {
        *link = client->next;
        registry->count--;
    }

    close(client->fd);
    free(client->output);
    free(client);
}


// 按客户端当前状态更新 epoll 关注事件（有积压响应关注 EPOLLOUT，否则关注读）
static bool update_client_interest(int epfd,client_state_t *client){
    uint32_t events=0;
    bool has_pending_output=client->output_sent<client->output_length;
    if(has_pending_output){
        events=EPOLLOUT;
    }
    if(!client->close_after_flush){
        events|=EPOLLIN;
    }

    if(events==0){
        return false;
    }

    struct epoll_event event={
        .events=events,
        .data.ptr=client
    };
    if(epoll_ctl(epfd,EPOLL_CTL_MOD,client->fd,&event)==-1){
        LOG_ERROR("epoll_ctl MOD client_fd %d failed: %s",client->fd,strerror(errno));
        return false;
    }
    return true;
}

// 把响应数据追加到客户端发送缓冲；超过上限或分配失败返回 false
static bool queue_output(client_state_t *client,
                         const char *data,
                         size_t length)
{
    if (length == 0) {
        return true;
    }

    size_t pending = client->output_length - client->output_sent;
    if (client->output_sent > 0) {
        // 已发送部分前移压缩，腾出缓冲空间
        memmove(client->output,
                client->output + client->output_sent,
                pending);
        client->output_length = pending;
        client->output_sent = 0;
    }

    if (length > MAX_PENDING_OUTPUT - pending) {
        LOG_WARN("fd %d: pending response buffer limit reached", client->fd);
        return false;
    }

    size_t required = pending + length;
    if (required > client->output_capacity) {
        // 指数扩容：256 字节起步翻倍，封顶 MAX_PENDING_OUTPUT
        size_t new_capacity = client->output_capacity == 0
                                  ? 256
                                  : client->output_capacity;
        while (new_capacity < required) {
            if (new_capacity > MAX_PENDING_OUTPUT / 2) {
                new_capacity = MAX_PENDING_OUTPUT;
                break;
            }
            new_capacity *= 2;
        }

        char *new_output = realloc(client->output, new_capacity);
        if (new_output == NULL) {
            LOG_ERROR("fd %d: failed to grow response buffer", client->fd);
            return false;
        }
        client->output = new_output;
        client->output_capacity = new_capacity;
    }

    memcpy(client->output + client->output_length, data, length);
    client->output_length += length;
    return true;
}


// 尽力把待发送缓冲发完；非阻塞 send，内核缓冲满则返回 FLUSH_PENDING 等下次 EPOLLOUT
static flush_result_t flush_client_output(client_state_t *client){
    while(client->output_sent<client->output_length){
        ssize_t sent=send(client->fd,client->output+client->output_sent,
        client->output_length-client->output_sent,MSG_NOSIGNAL);
        //防止对端关闭后触发SIGPIPE杀掉进程
        if(sent>0){
            client->output_sent+=(size_t)sent;
            client->last_activity_ms=monotonic_now_ms();
            continue;
        }
        if(sent==0){
            LOG_ERROR("fd %d: send() returned 0",client->fd);
            return FLUSH_ERROR;
        }
        if(errno==EAGAIN||errno==EWOULDBLOCK){
            return FLUSH_PENDING;
        }
        if(errno==EINTR)
            continue;
        
        LOG_ERROR("fd %d: send() failed: %s",client->fd,strerror(errno));
        return FLUSH_ERROR;
    }

    client->output_length=0;
    client->output_sent=0;
    return FLUSH_DRAINED;

}
// 格式化一条协议错误响应并入队
static bool queue_error_response(client_state_t *client,
                                 protocol_status_t status)
{
    char response[64];
    int length = protocol_format_error(status, response, sizeof(response));
    return length > 0 &&
           queue_output(client, response, (size_t)length);
}

// 处理一次 recv 到的数据：与历史缓冲拼接，按行切分后逐行交给协议层
// 返回 false 表示处理出错，应关闭该连接
static bool process_client_input(client_state_t *client,
                                 const server_config_t *cfg,
                                 temp_state_t *temperature,
                                 const client_registry_t *registry,
                                 const char *data,
                                 size_t data_length,
                                 uint64_t received_at_ms)
{
    size_t source_offset = 0;

    while (source_offset < data_length &&
           !client->close_after_flush) {
        if (client->discarding_line) {
            // 丢弃模式：跳过超限行残留内容，直到下一个换行符
            const char *newline = memchr(data + source_offset, '\n',
                                         data_length - source_offset);
            if (newline == NULL) {
                return true;
            }
            client->discarding_line = false;
            source_offset = (size_t)(newline - data) + 1;
            continue;
        }

        size_t space = sizeof(client->input) - client->input_length;
        size_t copy_length = data_length - source_offset;
        if (copy_length > space) {
            copy_length = space;
        }

        memcpy(client->input + client->input_length,
               data + source_offset,
               copy_length);
        client->input_length += copy_length;
        source_offset += copy_length;

        size_t offset = 0;
        while (offset < client->input_length) {
            char line[PROTOCOL_LINE_MAX];
            size_t consumed = 0;
            protocol_frame_result_t frame_result =
                protocol_extract_line(client->input + offset,
                                      client->input_length - offset,
                                      line,
                                      sizeof(line),
                                      &consumed);

            if (frame_result == PROTOCOL_FRAME_PARTIAL) {
                size_t tail_length = client->input_length - offset;
                if (tail_length == sizeof(client->input)) {
                    // 缓冲塞满仍无换行符：报 LINE_TOO_LONG 并进入丢弃模式
                    if (!queue_error_response(client,
                                              PROTOCOL_ERR_LINE_TOO_LONG)) {
                        return false;
                    }
                    client->input_length = 0;
                    offset = 0;
                    client->discarding_line = true;
                }
                break;
            }

            if (consumed == 0) {
                LOG_ERROR("fd %d: frame parser made no progress", client->fd);
                return false;
            }

            if (frame_result != PROTOCOL_FRAME_COMPLETE) {
                protocol_status_t status =
                    frame_result == PROTOCOL_FRAME_TOO_LONG
                        ? PROTOCOL_ERR_LINE_TOO_LONG
                        : PROTOCOL_ERR_INVALID_SYNTAX;
                if (!queue_error_response(client, status)) {
                    return false;
                }
                offset += consumed;
                continue;
            }

            // 组装命令上下文，交给请求管线解析执行
            command_context_t context = {
                .temperature = temperature,
                .config = cfg,
                .client_count = registry->count,
            };
            bool close_connection = false;
            char response[256];
            int response_length =
                request_pipeline_process_line(line,
                                              &context,
                                              response,
                                              sizeof(response),
                                              &close_connection);
            if (response_length < 0) {
                LOG_ERROR("fd %d: failed to process command", client->fd);
                return false;
            }
            if (response_length > 0 &&
                !queue_output(client, response, (size_t)response_length)) {
                return false;
            }

            offset += consumed;

            if (close_connection) {
                client->close_after_flush = true;
                break;
            }
        }

        if (!client->close_after_flush) {
            // 把未消费的半行数据移到缓冲头部，并维护半行起始时间
            size_t remaining = client->input_length - offset;
            if (remaining > 0 && offset > 0) {
                memmove(client->input,
                        client->input + offset,
                        remaining);
            }
            client->input_length = remaining;

            bool has_partial_input =
                client->input_length > 0 || client->discarding_line;
            if (!has_partial_input) {
                client->partial_since_ms = 0;
            } else if (offset > 0 || client->partial_since_ms == 0) {
                client->partial_since_ms = received_at_ms;
            }
        }
    }

    return true;
}

// EPOLLIN 就绪：读取客户端数据并处理；返回是否需要关闭连接
static client_io_result_t read_client(client_state_t *client,
                                      const server_config_t *cfg,
                                      temp_state_t *temperature,
                                      const client_registry_t *registry)
{
    char buffer[CLIENT_READ_CHUNK];
    ssize_t received = recv(client->fd, buffer, sizeof(buffer), 0);
    if (received < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return CLIENT_IO_ACTIVE;   // 非阻塞：暂无数据或被信号打断，不算错误
        }
        LOG_ERROR("recv from fd %d failed: %s",
                  client->fd, strerror(errno));
        return CLIENT_IO_CLOSED;
    }
    if (received == 0) {   // 对端正常关闭
        LOG_INFO("Client_fd %d disconnected", client->fd);
        return CLIENT_IO_CLOSED;
    }

    uint64_t received_at_ms = monotonic_now_ms();
    client->last_activity_ms = received_at_ms;

    if (!process_client_input(client, cfg, temperature, registry,
                              buffer, (size_t)received,
                              received_at_ms)) {
        return CLIENT_IO_CLOSED;
    }

    flush_result_t flush_result = flush_client_output(client);
    if (flush_result == FLUSH_ERROR) {
        return CLIENT_IO_CLOSED;
    }
    if (flush_result == FLUSH_DRAINED && client->close_after_flush) {
        LOG_INFO("Client_fd %d closed after response flush", client->fd);
        return CLIENT_IO_CLOSED;
    }
    return CLIENT_IO_ACTIVE;
}

// EPOLLOUT 就绪：继续发送积压的响应数据
static client_io_result_t write_client(client_state_t *client)
{
    flush_result_t flush_result = flush_client_output(client);
    if (flush_result == FLUSH_ERROR) {
        return CLIENT_IO_CLOSED;
    }
    if (flush_result == FLUSH_DRAINED && client->close_after_flush) {
        LOG_INFO("Client_fd %d closed after response flush", client->fd);
        return CLIENT_IO_CLOSED;
    }
    return CLIENT_IO_ACTIVE;
}

// 将 fd 设置为非阻塞模式（epoll 事件驱动的前提）
int set_nonblocking(int fd)
{
    int flag = fcntl(fd, F_GETFL, 0);
    if (flag == -1) {
        LOG_ERROR("fcntl(F_GETFL) failed: %s", strerror(errno));
        return -1;
    }
    if (fcntl(fd, F_SETFL, flag | O_NONBLOCK) == -1) {
        LOG_ERROR("fcntl(F_SETFL) failed: %s", strerror(errno));
        return -1;
    }
    return 0;
}

// 创建非阻塞 TCP 监听套接字：SO_REUSEADDR + O_NONBLOCK + bind + listen
int create_tcp_server(int port)
{
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd == -1) {
        LOG_ERROR("socket failed: %s", strerror(errno));
        return -1;
    }

    int opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR,
                   &opt, sizeof(opt)) == -1) {
        LOG_ERROR("setsockopt(SO_REUSEADDR) failed: %s", strerror(errno));
        close(sockfd);
        return -1;
    }

    if (set_nonblocking(sockfd) == -1) {
        close(sockfd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_port = htons((uint16_t)port);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        LOG_ERROR("bind failed: %s", strerror(errno));
        close(sockfd);
        return -1;
    }

    if (listen(sockfd, SOMAXCONN) == -1) {
        LOG_ERROR("listen failed: %s", strerror(errno));
        close(sockfd);
        return -1;
    }

    return sockfd;
}

// 把监听队列中的连接一次性取空（非阻塞 accept 直到 EAGAIN），逐个非阻塞化并注册进 epoll
static void accept_pending_clients(int server_fd,
                                   int epfd,
                                   client_registry_t *registry)
{
    for (;;) {
        struct sockaddr_in client_addr;
        socklen_t client_addr_length = sizeof(client_addr);
        int client_fd =
            accept(server_fd,
                   (struct sockaddr *)&client_addr,
                   &client_addr_length);
        if (client_fd == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            if (errno == EINTR) {
                continue;
            }
            LOG_ERROR("accept failed: %s", strerror(errno));
            return;
        }

        if (registry->count >= MAX_CLIENTS) {
            LOG_WARN("client limit %d reached, rejecting fd %d",
                     MAX_CLIENTS, client_fd);
            close(client_fd);
            continue;
        }

        client_state_t *client = calloc(1, sizeof(*client));
        if (client == NULL) {
            LOG_ERROR("failed to allocate client state");
            close(client_fd);
            continue;
        }
        client->fd = client_fd;
        client->last_activity_ms = monotonic_now_ms();

        if (set_nonblocking(client_fd) == -1) {
            close(client_fd);
            free(client);
            continue;
        }

        struct epoll_event event = {
            .events = EPOLLIN,
            .data.ptr = client,
        };
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, client_fd, &event) == -1) {
            LOG_ERROR("epoll_ctl ADD client_fd %d failed: %s",
                      client_fd, strerror(errno));
            close(client_fd);
            free(client);
            continue;
        }

        /* 状态只在 socket 和 epoll 都注册成功后才进入全局连接表。 */
        registry_add(registry, client);

        char address[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &client_addr.sin_addr,
                      address, sizeof(address)) == NULL) {
            strncpy(address, "unknown", sizeof(address) - 1);
            address[sizeof(address) - 1] = '\0';
        }
        LOG_INFO("New client connected: %s:%d",
                 address, ntohs(client_addr.sin_port));
    }
}

// 遍历连接表清理超时客户端：空闲超时与半行输入超时使用不同的阈值和计时起点
static void sweep_timed_out_clients(client_registry_t *registry,
                                    int epfd,
                                    const server_config_t *cfg)
{
    uint64_t now_ms = monotonic_now_ms();
    if (now_ms == 0) {
        return;
    }

    client_state_t *client = registry->head;
    while (client != NULL) {
        client_state_t *next = client->next;   // 先缓存后继，remove_client 会释放当前节点
        bool has_partial_input =
            client->input_length > 0 || client->discarding_line;
        int timeout_ms = has_partial_input
                             ? cfg->client_partial_timeout_ms
                             : cfg->client_idle_timeout_ms;
        uint64_t timeout_start_ms =
            has_partial_input ? client->partial_since_ms
                              : client->last_activity_ms;

        if (timeout_ms > 0 && timeout_start_ms > 0 &&
            now_ms >= timeout_start_ms &&
            now_ms - timeout_start_ms >= (uint64_t)timeout_ms) {
            LOG_WARN("Client_fd %d timed out after %dms (%s)",
                     client->fd, timeout_ms,
                     has_partial_input ? "partial input" : "idle");
            remove_client(registry, epfd, client);
        }

        client = next;
    }
}

// 服务器主循环：epoll 事件驱动
// *running 由 SIGINT 处理函数清零，循环退出后统一回收资源
int run_server(const server_config_t *cfg, volatile sig_atomic_t *running)
{
    // 启动温度采集线程；后续任何失败路径都要负责回收已获得的资源
    temp_state_t temp_state;
    if (temperature_init(&temp_state, cfg->temp_interval_ms) != 0) {
        LOG_ERROR("Failed to initialize temperature module");
        return -1;
    }
    if (temperature_start(&temp_state) != 0) {
        LOG_ERROR("Failed to start temperature worker");
        temperature_stop(&temp_state);
        return -1;
    }

    int server_fd = create_tcp_server(cfg->port);
    if (server_fd == -1) {
        LOG_ERROR("create_tcp_server failed");
        temperature_stop(&temp_state);
        return -1;
    }

    int epfd = epoll_create1(EPOLL_CLOEXEC);
    if (epfd == -1) {
        LOG_ERROR("epoll_create1 failed: %s", strerror(errno));
        close(server_fd);
        temperature_stop(&temp_state);
        return -1;
    }

    // 监听 socket 用 data.ptr == NULL 作标识，与客户端事件（指向 client_state_t）区分
    struct epoll_event server_event = {
        .events = EPOLLIN,
        .data.ptr = NULL,
    };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &server_event) == -1) {
        LOG_ERROR("epoll_ctl ADD server_fd failed: %s", strerror(errno));
        close(server_fd);
        close(epfd);
        temperature_stop(&temp_state);
        return -1;
    }

    client_registry_t registry = {
        .head = NULL,
        .count = 0,
    };
    struct epoll_event events[MAX_EVENTS];
    LOG_INFO("Server listening on port %d...", cfg->port);

    // 主事件循环：epoll_wait 最长阻塞 250ms，兼顾信号退出和超时清理
    while (*running) {
        int ready_count =
            epoll_wait(epfd, events, MAX_EVENTS, EPOLL_WAIT_TIMEOUT_MS);
        if (ready_count == -1) {
            if (errno == EINTR) {
                continue;
            }
            LOG_ERROR("epoll_wait failed: %s", strerror(errno));
            break;
        }

        for (int i = 0; i < ready_count; i++) {
            uint32_t event_flags = events[i].events;
            client_state_t *client = events[i].data.ptr;

            if (client == NULL) {
                // 监听 socket 事件：接入新连接；监听口出错则整体退出
                if (event_flags & EPOLLIN) {
                    accept_pending_clients(server_fd, epfd, &registry);
                }
                if (event_flags & (EPOLLERR | EPOLLHUP)) {
                    LOG_ERROR("listening socket reported an error");
                    *running = 0;
                }
                continue;
            }

            if (event_flags & EPOLLERR) {
                // 出错连接直接移除
                LOG_ERROR("Client_fd %d reported EPOLLERR", client->fd);
                remove_client(&registry, epfd, client);
                continue;
            }

            bool active = true;   // 本连接在本轮处理后是否仍然存活
            if (event_flags & EPOLLIN) {
                // 可读：处理输入，返回 CLOSED 则从注册表移除
                if (read_client(client, cfg, &temp_state, &registry) ==
                    CLIENT_IO_CLOSED) {
                    remove_client(&registry, epfd, client);
                    active = false;
                }
            }

            if (active && (event_flags & EPOLLOUT)) {
                // 可写：继续发送积压响应
                if (write_client(client) == CLIENT_IO_CLOSED) {
                    remove_client(&registry, epfd, client);
                    active = false;
                }
            }

            if (active && (event_flags & EPOLLHUP) &&
                !(event_flags & (EPOLLIN | EPOLLOUT))) {
                // 对端挂断且本轮无读写事件：移除
                LOG_INFO("Client_fd %d closed by peer", client->fd);
                remove_client(&registry, epfd, client);
                active = false;
            }

            // 根据本轮处理结果刷新 epoll 关注事件
            if (active &&
                !update_client_interest(epfd, client)) {
                remove_client(&registry, epfd, client);
            }
        }

        sweep_timed_out_clients(&registry, epfd, cfg);   // 每轮末尾统一清理超时连接
    }

    // 退出回收顺序：客户端连接 → 温度采集线程（含 join）→ 套接字与 epoll fd
    LOG_INFO("Shutting down server...");
    LOG_INFO("Closing %d active client connections...", registry.count);
    while (registry.head != NULL) {
        remove_client(&registry, epfd, registry.head);
    }

    temperature_stop(&temp_state);
    close(server_fd);
    close(epfd);

    LOG_INFO("Server stopped.");
    return 0;
}
