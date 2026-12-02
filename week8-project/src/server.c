#define _GNU_SOURCE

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
#define ACCEPT_RETRY_DELAY_MS 100   // accept 资源耗尽后暂停监听的时间
#define CLIENT_INPUT_CAPACITY (PROTOCOL_LINE_MAX + 1) // 额外容纳 CRLF 中的 CR
// 客户端状态（每个连接一个，以单链表组织）
typedef struct client_state{
    int fd;                          // 客户端套接字（非阻塞）
    char input[CLIENT_INPUT_CAPACITY]; // 输入行缓冲：跨多次 recv 累积，按 \n 切分
    size_t input_length;             // input 中已缓冲的字节数
    bool discarding_line;            // 正在丢弃一条超限的行，直到遇到下一个 \n

    char *output;                    // 待发送响应缓冲（堆分配，按需扩容）
    size_t output_length;            // 已入队的响应字节数
    size_t output_sent;              // 其中已发送的字节数
    size_t output_capacity;          // 缓冲当前容量
    bool close_after_flush;          // 响应全部发完后主动关闭连接（如收到 QUIT）
    bool read_closed;                // 对端已关闭读方向，后续只允许发送剩余响应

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

// accept 本轮处理结果
typedef enum{
    ACCEPT_RESULT_COMPLETE=0,  // 当前连接队列已处理完，或错误可在下一轮继续处理
    ACCEPT_RESULT_RETRY,       // 暂时缺少资源，需要暂停监听后重试
    ACCEPT_RESULT_FATAL        // 监听 socket 本身不可用
}accept_result_t;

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
    bool has_pending_output=client->output_sent<client->output_length;
    bool wants_read=!client->close_after_flush&&!client->read_closed;
    if(!wants_read&&!has_pending_output){
        return false;
    }

    uint32_t events=0;
    // 还允许接收新请求
    if(wants_read){
        events|=EPOLLIN|EPOLLRDHUP;
    }
    // 还有响应等待发送
    if(has_pending_output){
        events|=EPOLLOUT;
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
    // 当前已处理到本次 recv() 数据的哪个位置
    size_t source_offset = 0;

    // 处理本次收到的数据，直到数据处理完或连接需要关闭
    while (source_offset < data_length &&
           !client->close_after_flush) {

        // =================================================
        // 1. 超长行丢弃模式
        // =================================================
        if (client->discarding_line) {

            // 当前收到的数据中，寻找换行符
            // 超长命令还没有结束，不能将残留内容当成新命令处理
            const char *newline = memchr(data + source_offset, '\n',
                                        data_length - source_offset);

            // 本次收到的数据中没有换行符
            // 说明超长行仍未结束，继续等待后续数据
            if (newline == NULL) {
                return true;
            }

            // 找到换行符，说明超长行结束
            // 退出丢弃模式，准备处理后面的新命令
            client->discarding_line = false;
            client->partial_since_ms = 0;

            // 跳过超长行及其换行符
            // source_offset 移动到下一条命令的起始位置
            source_offset = (size_t)(newline - data) + 1;

            // 重新进入 while，处理换行符后剩余的数据
            continue;
        }

        // =================================================
        // 2. 将本次 recv() 数据追加到客户端输入缓冲区
        // =================================================

        // input 缓冲区剩余空间
        size_t space = sizeof(client->input) - client->input_length;

        // 本次 recv() 中尚未处理的数据长度
        size_t copy_length = data_length - source_offset;

        // 如果待复制的数据超过缓冲区剩余空间，只复制能放下的部分
        if (copy_length > space) {
            copy_length = space;
        }

        // 追加数据，不能覆盖之前收到的半行数据
        memcpy(client->input + client->input_length,
               data + source_offset,
               copy_length);

        // 更新输入缓冲区当前数据长度
        client->input_length += copy_length;

        // 更新本次 recv() 数据的处理位置
        source_offset += copy_length;

        // =================================================
        // 3. 从 input 缓冲区中提取完整命令
        // =================================================

        // 当前解析到 input 缓冲区的哪个位置
        size_t offset = 0;

        // 只要还有未解析的数据，就继续尝试提取命令
        while (offset < client->input_length) {

            // 临时存放提取出来的一条完整命令
            char line[PROTOCOL_LINE_MAX];

            // 解析器实际消耗的字节数
            size_t consumed = 0;

            // 从 input + offset 开始解析
            // 判断当前数据是完整命令、未完整命令，还是格式错误
            protocol_frame_result_t frame_result =
                protocol_extract_line(client->input + offset,
                                    client->input_length - offset,
                                    line,
                                    sizeof(line),
                                    &consumed);

            // ---------------------------------------------
            // 3.1 数据不完整，暂时无法提取完整命令
            // ---------------------------------------------
            if (frame_result == PROTOCOL_FRAME_PARTIAL) {

                // 当前尚未解析的残留数据长度
                size_t tail_length = client->input_length - offset;

                // 缓冲区已满，但仍没有完整的换行结束符
                // 说明这条命令超出允许长度
                if (tail_length == sizeof(client->input)) {

                    // 将超长错误响应加入输出队列
                    if (!queue_error_response(client,
                                             PROTOCOL_ERR_LINE_TOO_LONG)) {
                        return false;
                    }

                    // 清空输入缓冲区
                    // 这条超长命令剩余部分不再保留
                    client->input_length = 0;

                    // 解析位置归零
                    offset = 0;

                    // 进入丢弃模式，等待这条超长命令的换行符
                    client->discarding_line = true;

                }

                // 当前数据不完整，或者已进入超长行丢弃模式
                // 暂时结束本轮解析
                break;
            }

            // ---------------------------------------------
            // 3.2 解析器没有消耗任何数据
            // ---------------------------------------------
            if (consumed == 0) {
                LOG_ERROR("fd %d: frame parser made no progress", client->fd);

                // 无法继续解析，视为处理失败
                return false;
            }

            // ---------------------------------------------
            // 3.3 命令格式错误或命令超长
            // ---------------------------------------------
            if (frame_result != PROTOCOL_FRAME_COMPLETE) {

                // 根据解析结果确定错误类型
                protocol_status_t status =
                    frame_result == PROTOCOL_FRAME_TOO_LONG
                        ? PROTOCOL_ERR_LINE_TOO_LONG
                        : PROTOCOL_ERR_INVALID_SYNTAX;

                // 将错误响应放入输出队列
                if (!queue_error_response(client, status)) {
                    return false;
                }

                // 跳过当前错误帧，继续处理后面的数据
                offset += consumed;
                continue;
            }

            // =================================================
            // 4. 完整命令进入请求处理管线
            // =================================================

            // 组装处理当前命令所需的上下文
            command_context_t context = {
                .temperature = temperature,
                .config = cfg,
                .client_count = registry->count,
            };

            // 是否需要关闭客户端连接
            bool close_connection = false;

            // 保存当前命令对应的响应
            char response[256];

            // 解析命令、校验参数、执行业务逻辑并生成响应
            int response_length =
                request_pipeline_process_line(line,
                                            &context,
                                            response,
                                            sizeof(response),
                                            &close_connection);

            // 请求处理失败
            if (response_length < 0) {
                LOG_ERROR("fd %d: failed to process command", client->fd);
                return false;
            }

            // 如果产生了响应，将响应放入客户端输出缓冲区
            if (response_length > 0 &&
                !queue_output(client, response, (size_t)response_length)) {
                return false;
            }

            // 当前完整命令已经处理，移动解析位置
            offset += consumed;

            // 如果命令要求关闭连接，则停止处理后续命令
            if (close_connection) {
                client->close_after_flush = true;
                break;
            }
        }

        // =================================================
        // 5. 整理未处理数据，维护半行状态及超时计时
        // =================================================

        // 如果连接没有进入关闭流程
        if (!client->close_after_flush) {

            // 计算 input 缓冲区中尚未处理的数据长度
            size_t remaining = client->input_length - offset;

            // 如果前面已经处理了一部分数据，
            // 将剩余数据移动到缓冲区起始位置
            if (remaining > 0 && offset > 0) {
                memmove(client->input,
                        client->input + offset,
                        remaining);
            }

            // 更新 input 缓冲区有效数据长度
            client->input_length = remaining;

            // 判断客户端是否存在未完成的数据：
            // 1. input 中有半行数据
            // 2. 仍处于超长行丢弃模式
            bool has_partial_input =
                client->input_length > 0 || client->discarding_line;

            // 当前没有未完成数据
            // 清除半行超时计时
            if (!has_partial_input) {
                client->partial_since_ms = 0;

            // 存在未完成数据：
            // 如果本轮已处理过数据（offset > 0），
            // 或此前尚未开始计时，则记录当前收到数据的时间
            } else if (offset > 0 || client->partial_since_ms == 0) {
                client->partial_since_ms = received_at_ms;
            }
        }
    }

    return true;
}
// 读取客户端数据并处理；drain_to_eof 用于挂断事件，确保先读空已到达的数据
static client_io_result_t read_client(client_state_t *client,
                                      const server_config_t *cfg,
                                      temp_state_t *temperature,
                                      const client_registry_t *registry,
                                      bool drain_to_eof)
{
    char buffer[CLIENT_READ_CHUNK];
    for (;;) {
        ssize_t received = recv(client->fd, buffer, sizeof(buffer), 0);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return CLIENT_IO_ACTIVE;   // 非阻塞：当前数据已读完
            }
            LOG_ERROR("recv from fd %d failed: %s",
                      client->fd, strerror(errno));
            return CLIENT_IO_CLOSED;
        }
        if (received == 0) {   // 对端正常关闭
            client->read_closed = true;
            LOG_INFO("Client_fd %d read side closed by peer", client->fd);
            return CLIENT_IO_ACTIVE;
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

        if (!drain_to_eof || client->close_after_flush) {
            return CLIENT_IO_ACTIVE;
        }
    }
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
    if (port < 1 || port > 65535) {
        LOG_ERROR("invalid TCP port: %d", port);
        return -1;
    }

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

// accept 错误是否需要终止监听服务
static bool accept_error_is_fatal(int error)
{
    return error == EBADF ||
           error == EINVAL ||
           error == ENOTSOCK ||
           error == EOPNOTSUPP;
}

// 把监听队列中的连接一次性取空（非阻塞 accept 直到 EAGAIN），逐个非阻塞化并注册进 epoll
static accept_result_t accept_pending_clients(int server_fd,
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
                return ACCEPT_RESULT_COMPLETE;
            }
            if (errno == EINTR) {
                continue;
            }
            int accept_error = errno;
            LOG_ERROR("accept failed: %s", strerror(accept_error));

            // 单个连接在握手阶段中止或协议错误，不影响继续接受其他连接
            if (accept_error == ECONNABORTED || accept_error == EPROTO) {
                continue;
            }
            return accept_error_is_fatal(accept_error)
                       ? ACCEPT_RESULT_FATAL
                       : ACCEPT_RESULT_RETRY;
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
            .events = EPOLLIN | EPOLLRDHUP,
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
    if (cfg == NULL) {
        LOG_ERROR("run_server: cfg is NULL");
        return -1;
    }
    if (running == NULL) {
        LOG_ERROR("run_server: running is NULL");
        return -1;
    }

    int server_result = 0;
    int server_fd = -1;
    int epfd = -1;
    bool temperature_initialized = false;
    client_registry_t registry = {
        .head = NULL,
        .count = 0,
    };

    // 启动温度采集线程；后续任何失败路径都要负责回收已获得的资源
    temp_state_t temp_state;
    if (temperature_init(&temp_state, cfg->temp_interval_ms) != 0) {
        LOG_ERROR("Failed to initialize temperature module");
        server_result = -1;
        goto cleanup;
    }
    temperature_initialized = true;

    if (temperature_start(&temp_state) != 0) {
        LOG_ERROR("Failed to start temperature worker");
        server_result = -1;
        goto cleanup;
    }

    server_fd = create_tcp_server(cfg->port);
    if (server_fd == -1) {
        LOG_ERROR("create_tcp_server failed");
        server_result = -1;
        goto cleanup;
    }

    epfd = epoll_create1(EPOLL_CLOEXEC);
    if (epfd == -1) {
        LOG_ERROR("epoll_create1 failed: %s", strerror(errno));
        server_result = -1;
        goto cleanup;
    }

    // 监听 socket 用 data.ptr == NULL 作标识，与客户端事件（指向 client_state_t）区分
    struct epoll_event server_event = {
        .events = EPOLLIN,
        .data.ptr = NULL,
    };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd, &server_event) == -1) {
        LOG_ERROR("epoll_ctl ADD server_fd failed: %s", strerror(errno));
        server_result = -1;
        goto cleanup;
    }

    struct epoll_event events[MAX_EVENTS];
    bool accept_paused = false;
    uint64_t accept_retry_at_ms = 0;
    LOG_INFO("Server listening on port %d...", cfg->port);

    // 主事件循环：epoll_wait 最长阻塞 250ms，兼顾信号退出和超时清理
    while (*running) {
        int wait_timeout_ms = EPOLL_WAIT_TIMEOUT_MS;
        if (accept_paused) {
            uint64_t now_ms = monotonic_now_ms();
            if (now_ms >= accept_retry_at_ms) {
                if (epoll_ctl(epfd, EPOLL_CTL_ADD, server_fd,
                              &server_event) == -1) {
                    LOG_ERROR("epoll_ctl re-add server_fd failed: %s",
                              strerror(errno));
                    server_result = -1;
                    break;
                }
                accept_paused = false;
            } else {
                uint64_t remaining_ms = accept_retry_at_ms - now_ms;
                if (remaining_ms < (uint64_t)wait_timeout_ms) {
                    wait_timeout_ms = remaining_ms == 0
                                          ? 1
                                          : (int)remaining_ms;
                }
            }
        }

        int ready_count =
            epoll_wait(epfd, events, MAX_EVENTS, wait_timeout_ms);
        if (ready_count == -1) {
            if (errno == EINTR) {
                continue;
            }
            LOG_ERROR("epoll_wait failed: %s", strerror(errno));
            server_result = -1;
            break;
        }

        for (int i = 0; i < ready_count; i++) {
            uint32_t event_flags = events[i].events;
            client_state_t *client = events[i].data.ptr;

            if (client == NULL) {
                // 监听 socket 事件：接入新连接；监听口出错则整体退出
                if (event_flags & EPOLLIN) {
                    accept_result_t accept_result =
                        accept_pending_clients(server_fd, epfd, &registry);
                    if (accept_result == ACCEPT_RESULT_FATAL) {
                        LOG_ERROR("listening socket is no longer usable");
                        server_result = -1;
                        goto cleanup;
                    }
                    if (accept_result == ACCEPT_RESULT_RETRY) {
                        if (epoll_ctl(epfd, EPOLL_CTL_DEL,
                                      server_fd, NULL) == -1) {
                            LOG_ERROR("epoll_ctl DEL server_fd failed: %s",
                                      strerror(errno));
                            server_result = -1;
                            goto cleanup;
                        }
                        accept_paused = true;
                        accept_retry_at_ms =
                            monotonic_now_ms() + ACCEPT_RETRY_DELAY_MS;
                        LOG_WARN("accept resource exhausted, retrying in %dms",
                                 ACCEPT_RETRY_DELAY_MS);
                    }
                }
                if (event_flags & (EPOLLERR | EPOLLHUP)) {
                    LOG_ERROR("listening socket reported an error");
                    server_result = -1;
                    goto cleanup;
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
            bool read_hangup =
                (event_flags & (EPOLLRDHUP | EPOLLHUP)) != 0;
            if (!client->read_closed &&
                (event_flags & (EPOLLIN | EPOLLRDHUP | EPOLLHUP))) {
                // 可读或挂断：先处理输入；挂断时排空已到达的数据
                if (read_client(client, cfg, &temp_state, &registry,
                                read_hangup) ==
                    CLIENT_IO_CLOSED) {
                    remove_client(&registry, epfd, client);
                    active = false;
                }
            }

            if (active && read_hangup) {
                // RDHUP 可能只关闭读方向；保留 EPOLLOUT 以发送剩余响应
                client->read_closed = true;
            }

            if (active &&
                ((event_flags & EPOLLOUT) ||
                 (client->read_closed &&
                  client->output_sent < client->output_length))) {
                // 可写：继续发送积压响应
                if (write_client(client) == CLIENT_IO_CLOSED) {
                    remove_client(&registry, epfd, client);
                    active = false;
                }
            }

            if (active && client->read_closed &&
                client->output_sent >= client->output_length) {
                // 读端已关闭且响应发送完毕，可以安全释放客户端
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

cleanup:
    // 退出回收顺序：客户端连接 → 温度采集线程（含 join）→ 套接字与 epoll fd
    LOG_INFO("Shutting down server...");
    LOG_INFO("Closing %d active client connections...", registry.count);
    while (registry.head != NULL) {
        remove_client(&registry, epfd, registry.head);
    }

    if (temperature_initialized) {
        temperature_stop(&temp_state);
    }
    if (server_fd != -1) {
        close(server_fd);
    }
    if (epfd != -1) {
        close(epfd);
    }

    LOG_INFO("Server stopped.");
    return server_result;
}
