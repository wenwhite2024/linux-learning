#ifndef WEEK8_REQUEST_PIPELINE_H
#define WEEK8_REQUEST_PIPELINE_H

#include <stdbool.h>
#include <stddef.h>

#include "command_handler.h"

/*
 * 单条请求流水线：
 * 请求 -> 解析 -> 合法性检查 -> 业务处理 -> 响应
 *
 * 返回响应字节数；-1 表示参数或输出缓冲区错误。
 */
int request_pipeline_process_line(const char *line,
                                  const command_context_t *context,
                                  char *response,
                                  size_t response_size,
                                  bool *close_connection);

#endif /* WEEK8_REQUEST_PIPELINE_H */
