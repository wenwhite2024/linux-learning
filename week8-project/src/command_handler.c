#include "command_handler.h"
#include <string.h>

// 执行命令
void command_handler_execute(const protocol_request_t *request,
                           const command_context_t *context,
                           command_result_t *result)
{
    if (result == NULL) {
        return;
    }

    memset(result, 0, sizeof(*result));

    if (request == NULL || context == NULL ||
        context->temperature == NULL || context->config == NULL) {
        result->status = COMMAND_RESULT_INTERNAL_ERROR;
        return;
    }

    switch (request->command) {
    case PROTOCOL_COMMAND_GET_TEMP:
        result->outcome = COMMAND_OUTCOME_TEMPERATURE;
        result->data.temperature_c =
            temperature_get(context->temperature);
        return;

    case PROTOCOL_COMMAND_GET_STATUS: {
        float temperature = temperature_get(context->temperature);

        result->outcome = COMMAND_OUTCOME_SYSTEM_STATUS;

        if (temperature > context->config->temp_max) {
            result->data.system_status = SYSTEM_STATUS_WARN_TEMP_HIGH;
        } else if (temperature < context->config->temp_min) {
            result->data.system_status = SYSTEM_STATUS_WARN_TEMP_LOW;
        } else {
            result->data.system_status = SYSTEM_STATUS_OK;
        }
        return;
    }

    case PROTOCOL_COMMAND_DIAG: {
        diagnostic_input_t input = {
            .temp_state = context->temperature,
            .cfg = context->config,
            .client_count = context->client_count,
            .client_warn_threshold = 100,
        };

        result->outcome = COMMAND_OUTCOME_DIAGNOSTIC;
        diagnostic_run(&input, &result->data.diagnostic);
        return;
    }

    case PROTOCOL_COMMAND_SET_INTERVAL:
        if (temperature_set_interval(context->temperature,
                                   request->interval_ms) != 0) {
            result->status = COMMAND_RESULT_INTERNAL_ERROR;
            return;
        }

        result->outcome = COMMAND_OUTCOME_INTERVAL;
        result->data.interval_ms = request->interval_ms;
        return;

    case PROTOCOL_COMMAND_SET_TEMP:
        if (temperature_set(context->temperature,
                           request->temperature_c) != 0) {
            result->status = COMMAND_RESULT_INTERNAL_ERROR;
            return;
        }

        result->outcome = COMMAND_OUTCOME_TEMPERATURE_SET;
        result->data.temperature_c = request->temperature_c;
        return;

    case PROTOCOL_COMMAND_QUIT:
        result->status = COMMAND_RESULT_CLOSE;
        return;

    case PROTOCOL_COMMAND_UNKNOWN:
        result->status = COMMAND_RESULT_INTERNAL_ERROR;
        return;
    }

    result->status = COMMAND_RESULT_INTERNAL_ERROR;
}