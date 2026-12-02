#include "protocol/protocol.h"
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define TEMP_INPUT_MIN (-40.0f)
#define TEMP_INPUT_MAX (150.0f)

static bool is_blank(char ch)
{
    return ch == ' ' || ch == '\t';
}

static void skip_blanks(const char **cursor)
{
    while (is_blank(**cursor)) {
        ++(*cursor);
    }
}

static bool token_equals(const char *token, size_t length,
                        const char *expected)
{
    size_t expected_length = strlen(expected);

    return length == expected_length &&
           strncmp(token, expected, expected_length) == 0;
}

// 从 buffer 中提取一行，返回提取结果和消耗的字节数
protocol_frame_result_t protocol_extract_line(
    const char *buffer,
    size_t length,
    char *line,
    size_t line_capacity,
    size_t *consumed)
{
    if (buffer == NULL || line == NULL ||
        consumed == NULL || line_capacity == 0) {
        return PROTOCOL_FRAME_INVALID;
    }

    *consumed = 0;

    const char *newline = memchr(buffer, '\n', length);

    if (newline == NULL) {
        if (memchr(buffer, '\0', length) != NULL) {
            // 含 NUL 的非法帧：整体消费并报错
            *consumed = length;
            return PROTOCOL_FRAME_INVALID;
        }

        // 无换行符：半帧，等待更多数据
        *consumed = length;
        return PROTOCOL_FRAME_PARTIAL;
    }

    // 计算原始帧长度，包含换行符
    size_t line_length = (size_t)(newline - buffer);
    *consumed = line_length + 1;

    // 检查命令文本是否含有非法 NUL
    if (memchr(buffer, '\0', line_length) != NULL) {
        return PROTOCOL_FRAME_INVALID;
    }

    // 去除 CRLF 中的 CR
    if (line_length > 0 && buffer[line_length - 1] == '\r') {
        --line_length;
    }

    // 预留一个字节存储字符串结束符 '\0'
    if (line_length >= line_capacity) {
        return PROTOCOL_FRAME_TOO_LONG;
    }

    // 复制命令文本
    memcpy(line, buffer, line_length);
    line[line_length] = '\0';

    return PROTOCOL_FRAME_COMPLETE;
}

protocol_status_t protocol_parse_line(
    const char *line,
    protocol_request_t *request)
{
    if (line == NULL || request == NULL) {
        return PROTOCOL_ERR_INTERNAL;
    }

    // 初始化请求，防止残留数据
    memset(request, 0, sizeof(*request));
    request->command = PROTOCOL_COMMAND_UNKNOWN;

    const char *cursor = line;

    skip_blanks(&cursor);

    if (*cursor == '\0') {
        return PROTOCOL_ERR_INVALID_SYNTAX;
    }

    // 提取命令名称
    const char *name_start = cursor;

    while (*cursor != '\0' && !is_blank(*cursor)) {
        ++cursor;
    }

    size_t name_length = (size_t)(cursor - name_start);

    skip_blanks(&cursor);

    bool has_argument = *cursor != '\0';

    // 不需要参数的命令
    if (token_equals(name_start, name_length, "GET_TEMP")) {
        request->command = PROTOCOL_COMMAND_GET_TEMP;
        return has_argument ? PROTOCOL_ERR_INVALID_SYNTAX
                          : PROTOCOL_STATUS_OK;
    }

    if (token_equals(name_start, name_length, "GET_STATUS")) {
        request->command = PROTOCOL_COMMAND_GET_STATUS;
        return has_argument ? PROTOCOL_ERR_INVALID_SYNTAX
                          : PROTOCOL_STATUS_OK;
    }

    if (token_equals(name_start, name_length, "DIAG")) {
        request->command = PROTOCOL_COMMAND_DIAG;
        return has_argument ? PROTOCOL_ERR_INVALID_SYNTAX
                          : PROTOCOL_STATUS_OK;
    }

    if (token_equals(name_start, name_length, "QUIT")) {
        request->command = PROTOCOL_COMMAND_QUIT;
        return has_argument ? PROTOCOL_ERR_INVALID_SYNTAX
                          : PROTOCOL_STATUS_OK;
    }

    // 识别需要参数的命令
    bool is_set_interval =
        token_equals(name_start, name_length, "SET_INTERVAL");

    bool is_set_temp =
        token_equals(name_start, name_length, "SET_TEMP");

    if (!is_set_interval && !is_set_temp) {
        return PROTOCOL_ERR_UNKNOWN_COMMAND;
    }

    // SET_INTERVAL 和 SET_TEMP 必须提供参数
    if (!has_argument) {
        return PROTOCOL_ERR_INVALID_SYNTAX;
    }

    // 提取参数 token
    const char *argument_start = cursor;

    while (*cursor != '\0' && !is_blank(*cursor)) {
        ++cursor;
    }

    const char *argument_end = cursor;

    // 不允许出现多个参数
    skip_blanks(&cursor);

    if (*cursor != '\0') {
        return PROTOCOL_ERR_INVALID_SYNTAX;
    }

    char *number_end = NULL;
    errno = 0;

    // 解析采样间隔
    if (is_set_interval) {
        long interval = strtol(argument_start, &number_end, 10);

        if (number_end != argument_end ||
            errno == ERANGE ||
            interval < INT_MIN ||
            interval > INT_MAX ||
            interval <= 0) {
            return PROTOCOL_ERR_INVALID_PARAMETER;
        }

        request->command = PROTOCOL_COMMAND_SET_INTERVAL;
        request->interval_ms = (int)interval;

        return PROTOCOL_STATUS_OK;
    }

    // 解析温度参数
    float temperature = strtof(argument_start, &number_end);

    if (number_end != argument_end ||
        errno == ERANGE ||
        !isfinite(temperature) ||
        temperature < TEMP_INPUT_MIN ||
        temperature > TEMP_INPUT_MAX) {
        return PROTOCOL_ERR_INVALID_PARAMETER;
    }

    request->command = PROTOCOL_COMMAND_SET_TEMP;
    request->temperature_c = temperature;

    return PROTOCOL_STATUS_OK;
}