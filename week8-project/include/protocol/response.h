#ifndef WEEK8_PROTOCOL_RESPONSE_H
#define WEEK8_PROTOCOL_RESPONSE_H

#include <stddef.h>

#include "command_handler.h"
#include "protocol/protocol.h"

/* 响应层：把结构化业务结果编码为协议文本。 */
int protocol_format_response(const command_result_t *result,
                             char *buffer,
                             size_t buffer_size);

/* 响应层：把解析或校验错误编码为统一错误文本。 */
int protocol_format_error(protocol_status_t status,
                          char *buffer,
                          size_t buffer_size);

#endif /* WEEK8_PROTOCOL_RESPONSE_H */
