#include "request_pipeline.h"

#include "logger.h"
#include "protocol/response.h"
#include "protocol/validator.h"

#include <string.h>

int request_pipeline_process_line(const char *line,
                                  const command_context_t *context,
                                  char *response,
                                  size_t response_size,
                                  bool *close_connection)
{
    if (line == NULL || context == NULL || response == NULL ||
        close_connection == NULL || response_size == 0) {
        return -1;
    }

    *close_connection = false;
    
    protocol_request_t request;
    protocol_status_t status = protocol_parse_line(line, &request);
    if (status != PROTOCOL_STATUS_OK) {
        LOG_WARN("protocol parse failed: status=%d, line_length=%zu",
                 (int)status, strlen(line));
        return protocol_format_error(status, response, response_size);
    }

    status = protocol_validate_request(&request);
    if (status != PROTOCOL_STATUS_OK) {
        LOG_WARN("protocol validation failed: status=%d, line_length=%zu",
                 (int)status, strlen(line));
        return protocol_format_error(status, response, response_size);
    }

    command_result_t result;
    command_handler_execute(&request, context, &result);

    *close_connection = result.status == COMMAND_RESULT_CLOSE;
    return protocol_format_response(&result, response, response_size);
}
