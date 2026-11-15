#ifndef WEEK8_PROTOCOL_PROTOCOL_H
#define WEEK8_PROTOCOL_PROTOCOL_H

#include <stddef.h>

#define PROTOCOL_LINE_MAX 256

typedef enum{
    PROTOCOL_COMMAND_UNKNOWN=0,
    PROTOCOL_COMMAND_GET_TEMP,
    PROTOCOL_COMMAND_GET_STATUS,
    PROTOCOL_COMMAND_DIAG,
    PROTOCOL_COMMAND_SET_INTERVAL,
    PROTOCOL_COMMAND_SET_TEMP,
    PROTOCOL_COMMAND_QUIT
}protocol_command_t;

typedef struct{
    protocol_command_t command;
    int interval_ms;
    float temperature_c;
}protocol_request_t;

typedef enum{
    PROTOCOL_FRAME_PARTIAL=0,
    PROTOCOL_FRAME_COMPLETE=1,
    PROTOCOL_FRAME_TOO_LONG=-1,
    PROTOCOL_FRAME_INVALID=-2
}protocol_frame_result_t;

typedef enum{
    PROTOCOL_STATUS_OK=0,
    PROTOCOL_ERR_UNKNOWN_COMMAND,
    PROTOCOL_ERR_INVALID_SYNTAX,
    PROTOCOL_ERR_INVALID_PARAMETER,
    PROTOCOL_ERR_LINE_TOO_LONG,
    PROTOCOL_ERR_INTERNAL
}protocol_status_t;


/*
 * 从 TCP 字节流中提取一条以 '\n' 结尾的文本帧。
 * 返回值 PROTOCOL_FRAME_PARTIAL 表示当前字节不足，需继续读取。
 * consumed 始终表示本次可安全消费的字节数。
 */
protocol_frame_result_t protocol_extract_line(const char *buffer,
                                              size_t length,
                                              char *line,
                                              size_t line_capacity,
                                              size_t *consumed);

/* 只负责语法解析，不访问业务状态。 */
protocol_status_t protocol_parse_line(const char *line,
                                     protocol_request_t *request);

#endif /* WEEK8_PROTOCOL_PROTOCOL_H */
