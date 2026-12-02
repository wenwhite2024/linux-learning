#include "protocol/response.h"

#include <stdarg.h>
#include <stdio.h>

//将格式化字符串写入buffer，返回写入的字节数，如果写入的字节数超过buffer_size，则返回-1
static int write_response(char *buffer,
                          size_t buffer_size,
                          const char *format,
                          ...)
{
    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer, buffer_size, format, args);
    va_end(args);

    if (written < 0 || (size_t)written >= buffer_size) {
        return -1;
    }
    return written;
}


static const char *diagnostic_status_text(diagnostic_status_t status)
{
    switch (status) {
    case DIAGNOSTIC_OK:
        return "OK";
    case DIAGNOSTIC_WARN:
        return "WARN";
    default:
        return "UNKNOWN";
    }
}

int protocol_format_response(const command_result_t *result,
                             char *buffer,
                             size_t buffer_size)
{
    if (result == NULL || buffer == NULL || buffer_size == 0) {
        return -1;
    }

    switch (result->status) {
    case COMMAND_RESULT_OK:
        break;

    case COMMAND_RESULT_CLOSE:
        return write_response(buffer, buffer_size, "BYE\n");

    case COMMAND_RESULT_INTERNAL_ERROR:
        return protocol_format_error(PROTOCOL_ERR_INTERNAL,
                                buffer, buffer_size);

    default:
        return protocol_format_error(PROTOCOL_ERR_INTERNAL,
                                buffer, buffer_size);
    }

    switch (result->outcome) {
    case COMMAND_OUTCOME_TEMPERATURE:
        return write_response(buffer, buffer_size, "TEMP %.1f\n",
                              result->data.temperature_c);

    case COMMAND_OUTCOME_TEMPERATURE_SET:
        return write_response(buffer, buffer_size, "OK TEMP %.1f\n",
                              result->data.temperature_c);

    case COMMAND_OUTCOME_INTERVAL:
        return write_response(buffer, buffer_size, "OK INTERVAL %d\n",
                              result->data.interval_ms);

    case COMMAND_OUTCOME_SYSTEM_STATUS:
        switch (result->data.system_status) {
        case SYSTEM_STATUS_WARN_TEMP_HIGH:
            return write_response(buffer, buffer_size,
                                  "STATUS WARN:TEMP_HIGH\n");
        case SYSTEM_STATUS_WARN_TEMP_LOW:
            return write_response(buffer, buffer_size,
                                  "STATUS WARN:TEMP_LOW\n");
        case SYSTEM_STATUS_OK:
            return write_response(buffer, buffer_size, "STATUS OK\n");
        }
        break;

    case COMMAND_OUTCOME_DIAGNOSTIC: {
        const diagnostic_report_t *report = &result->data.diagnostic;
        return write_response(
            buffer, buffer_size,
            "DIAG CPU:%s MEM:%s TEMP:%s NET:%s\n",
            diagnostic_status_text(report->cpu),
            diagnostic_status_text(report->memory),
            diagnostic_status_text(report->temperature),
            diagnostic_status_text(report->network));
    }

    case COMMAND_OUTCOME_NONE:
        break;
    }

    return protocol_format_error(PROTOCOL_ERR_INTERNAL, buffer, buffer_size);
}

int protocol_format_error(protocol_status_t status,
                          char *buffer,
                          size_t buffer_size)
{
    if (buffer == NULL || buffer_size == 0) {
        return -1;
    }

    switch (status) {
    case PROTOCOL_ERR_UNKNOWN_COMMAND:
        return write_response(buffer, buffer_size, "ERR UNKNOWN_CMD\n");
    case PROTOCOL_ERR_INVALID_SYNTAX:
        return write_response(buffer, buffer_size, "ERR INVALID_SYNTAX\n");
    case PROTOCOL_ERR_INVALID_PARAMETER:
        return write_response(buffer, buffer_size, "ERR INVALID_PARAM\n");
    case PROTOCOL_ERR_LINE_TOO_LONG:
        return write_response(buffer, buffer_size, "ERR LINE_TOO_LONG\n");
    case PROTOCOL_ERR_INTERNAL:
        return write_response(buffer, buffer_size, "ERR INTERNAL\n");
    case PROTOCOL_STATUS_OK:
        break;
    }

    return write_response(buffer, buffer_size, "ERR INTERNAL\n");
}
