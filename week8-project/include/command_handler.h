#ifndef WEEK8_COMMAND_HANDLER_H
#define WEEK8_COMMAND_HANDLER_H

#include "config.h"
#include "diagnostic.h"
#include "protocol/protocol.h"
#include "temperature.h"

typedef enum {
    SYSTEM_STATUS_OK = 0,
    SYSTEM_STATUS_WARN_TEMP_HIGH,
    SYSTEM_STATUS_WARN_TEMP_LOW
} system_status_t;

typedef enum {
    COMMAND_RESULT_OK = 0,
    COMMAND_RESULT_CLOSE,
    COMMAND_RESULT_INTERNAL_ERROR
} command_result_status_t;

typedef enum {
    COMMAND_OUTCOME_NONE = 0,
    COMMAND_OUTCOME_TEMPERATURE,
    COMMAND_OUTCOME_SYSTEM_STATUS,
    COMMAND_OUTCOME_DIAGNOSTIC,
    COMMAND_OUTCOME_INTERVAL,
    COMMAND_OUTCOME_TEMPERATURE_SET
} command_outcome_t;

typedef struct {
    command_result_status_t status;
    command_outcome_t outcome;
    union {
        float temperature_c;
        system_status_t system_status;
        diagnostic_report_t diagnostic;
        int interval_ms;
    } data;
} command_result_t;

typedef struct {
    temp_state_t *temperature;
    const server_config_t *config;
    int client_count;
} command_context_t;

/*
 * 业务处理层：输入已校验请求，输出结构化结果。
 * 该层不生成任何协议文本。
 */
void command_handler_execute(const protocol_request_t *request,
                             const command_context_t *context,
                             command_result_t *result);

#endif /* WEEK8_COMMAND_HANDLER_H */
