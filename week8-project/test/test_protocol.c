#include "command_handler.h"
#include "logger.h"
#include "protocol/protocol.h"
#include "protocol/validator.h"
#include "request_pipeline.h"
#include "temperature.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond,const char *name){
	if(cond){
		g_pass++;
		printf("[PASS] %s\n",name);
	}else{
		g_fail++;
		printf("[FAIL] %s\n",name);
	}
}

static size_t make_frame(char *buffer,size_t payload_length,int use_crlf){
	memset(buffer,'A',payload_length);
	if(use_crlf){
		buffer[payload_length++]='\r';
		buffer[payload_length++]='\n';
		return payload_length;
	}
	buffer[payload_length++]='\n';
	return payload_length;
}

static int process_line(const char *line,const command_context_t *context,
					char *response,size_t response_size,bool *close_connection){
	return request_pipeline_process_line(line,context,response,response_size,close_connection);
					
}
int main(void) {
	logger_init(NULL);

	char line[PROTOCOL_LINE_MAX];
	size_t consumed=0;
	protocol_frame_result_t frame_result;
	protocol_request_t request;
	protocol_status_t status;

	//1.字节流分帧
	frame_result = protocol_extract_line("GET_TEMP\n", 9, line, sizeof(line), &consumed);
	check(frame_result==PROTOCOL_FRAME_COMPLETE&&consumed==9&&strcmp(line,"GET_TEMP")==0,
        "extract GET_TEMP frame");
	
	frame_result = protocol_extract_line("QUIT\r\n", 6, line, sizeof(line), &consumed);
	check(frame_result==PROTOCOL_FRAME_COMPLETE&&consumed==6 &&strcmp(line,"QUIT")==0,
        "extract talnet-style frame");

	frame_result = protocol_extract_line("GET_TE\n", 6, line, sizeof(line), &consumed);
	check(frame_result==PROTOCOL_FRAME_PARTIAL&&consumed==6,
        "partical frame waits for more bytes");
	const char *multi="GET_TEMP\nGET_STATUS\n";
	size_t total = strlen(multi);
	frame_result=protocol_extract_line(multi,total,line,sizeof(line),&consumed);
	check(frame_result==PROTOCOL_FRAME_COMPLETE&&consumed==9&&strcmp(line,"GET_TEMP")==0,
	    "sticky packet first frame");

	frame_result=protocol_extract_line(multi+consumed,total-consumed,line,sizeof(line),&consumed);
	check(frame_result==PROTOCOL_FRAME_COMPLETE&&consumed==11&&strcmp(line,"GET_STATUS")==0,
	    "sticky packet second frame");
	
    char long_line[400];
    memset(long_line, 'A', sizeof(long_line) - 1);
    long_line[sizeof(long_line) - 1] = '\n';
    frame_result = protocol_extract_line(
        long_line, sizeof(long_line), line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_TOO_LONG &&
          consumed == sizeof(long_line),
          "over-long frame reports error and is consumed");

    char boundary_frame[300];
    size_t boundary_length;

    boundary_length = make_frame(boundary_frame, 254, 0);
    frame_result = protocol_extract_line(
        boundary_frame, boundary_length, line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_COMPLETE &&
          consumed == boundary_length &&
          strlen(line) == 254,
          "254-byte LF frame is accepted");

    boundary_length = make_frame(boundary_frame, 255, 0);
    frame_result = protocol_extract_line(
        boundary_frame, boundary_length, line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_COMPLETE &&
          consumed == boundary_length &&
          strlen(line) == 255,
          "255-byte LF frame is accepted");

    boundary_length = make_frame(boundary_frame, 256, 0);
    frame_result = protocol_extract_line(
        boundary_frame, boundary_length, line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_TOO_LONG &&
          consumed == boundary_length,
          "256-byte LF frame is rejected");

    boundary_length = make_frame(boundary_frame, 254, 1);
    frame_result = protocol_extract_line(
        boundary_frame, boundary_length, line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_COMPLETE &&
          consumed == boundary_length &&
          strlen(line) == 254,
          "254-byte CRLF frame is accepted");

    boundary_length = make_frame(boundary_frame, 255, 1);
    frame_result = protocol_extract_line(
        boundary_frame, boundary_length, line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_COMPLETE &&
          consumed == boundary_length &&
          strlen(line) == 255,
          "255-byte CRLF frame is accepted");

    const char embedded_nul[] = {'G', 'E', 'T', '\0', 'X', '\n'};
    frame_result = protocol_extract_line(
        embedded_nul, sizeof(embedded_nul),
        line, sizeof(line), &consumed);
    check(frame_result == PROTOCOL_FRAME_INVALID &&
          consumed == sizeof(embedded_nul),
          "embedded NUL frame is rejected and consumed");

    // 2. 语法解析
    status = protocol_parse_line("GET_TEMP", &request);
    check(status == PROTOCOL_STATUS_OK &&
          request.command == PROTOCOL_COMMAND_GET_TEMP,
          "parse GET_TEMP");

    status = protocol_parse_line("GET_STATUS", &request);
    check(status == PROTOCOL_STATUS_OK &&
          request.command == PROTOCOL_COMMAND_GET_STATUS,
          "parse GET_STATUS");

    status = protocol_parse_line("DIAG", &request);
    check(status == PROTOCOL_STATUS_OK &&
          request.command == PROTOCOL_COMMAND_DIAG,
          "parse DIAG");

    status = protocol_parse_line("SET_TEMP 37.2", &request);
    check(status == PROTOCOL_STATUS_OK &&
          request.command == PROTOCOL_COMMAND_SET_TEMP &&
          fabsf(request.temperature_c - 37.2f) < 0.001f,
          "parse SET_TEMP 37.2");

    status = protocol_parse_line("SET_INTERVAL 500", &request);
    check(status == PROTOCOL_STATUS_OK &&
          request.command == PROTOCOL_COMMAND_SET_INTERVAL &&
          request.interval_ms == 500,
          "parse SET_INTERVAL 500");

    status = protocol_parse_line("SET_TEMP", &request);
    check(status == PROTOCOL_ERR_INVALID_SYNTAX,
          "missing SET_TEMP argument is invalid syntax");

    status = protocol_parse_line("SET_TEMP abc", &request);
    check(status == PROTOCOL_ERR_INVALID_PARAMETER,
          "non-numeric SET_TEMP argument is invalid parameter");

    status = protocol_parse_line("SET_TEMP 1e9999", &request);
    check(status == PROTOCOL_ERR_INVALID_PARAMETER,
          "out-of-range floating-point literal is rejected");

    status = protocol_parse_line("SET_TEMP nan", &request);
    check(status == PROTOCOL_ERR_INVALID_PARAMETER,
          "non-finite SET_TEMP argument is rejected");

    status = protocol_parse_line(
        "SET_INTERVAL 999999999999999999999999", &request);
    check(status == PROTOCOL_ERR_INVALID_PARAMETER,
          "overflowing integer argument is rejected");

    status = protocol_parse_line("UNKNOWN_CMD", &request);
    check(status == PROTOCOL_ERR_UNKNOWN_COMMAND,
          "unknown command is rejected by parser");

    // 3. 合法性检查
    request.command = PROTOCOL_COMMAND_SET_TEMP;
    request.temperature_c = 37.2f;
    check(protocol_validate_request(&request) == PROTOCOL_STATUS_OK,
          "validate SET_TEMP 37.2");

    request.temperature_c = PROTOCOL_TEMP_MAX_C + 1.0f;
    check(protocol_validate_request(&request) ==
              PROTOCOL_ERR_INVALID_PARAMETER,
          "reject temperature above sensor range");

    request.command = PROTOCOL_COMMAND_SET_INTERVAL;
    request.interval_ms = PROTOCOL_INTERVAL_MIN_MS - 1;
    check(protocol_validate_request(&request) ==
              PROTOCOL_ERR_INVALID_PARAMETER,
          "reject interval below minimum");

    // 4. 端到端请求流水线与响应
    temp_state_t temp_state;
    server_config_t cfg = {
        .port = 8080,
        .temp_min = 20.0f,
        .temp_max = 30.0f,
        .temp_interval_ms = 1000,
    };
    temperature_init(&temp_state, 1000);

    command_context_t context = {
        .temperature = &temp_state,
        .config = &cfg,
        .client_count = 0,
    };

    char resp[256];
    int len;
    bool close_connection = false;

    len = process_line("GET_TEMP", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strncmp(resp, "TEMP ", 5) == 0, "handle GET_TEMP");

    len = process_line("GET_STATUS", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "STATUS OK\n") == 0, "handle GET_STATUS");

    len = process_line("SET_INTERVAL 500", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "OK INTERVAL 500\n") == 0, "handle SET_INTERVAL");

    len = process_line("SET_INTERVAL -1", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "ERR INVALID_PARAM\n") == 0, "handle SET_INTERVAL invalid");

    len = process_line("SET_TEMP 37.2", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "OK TEMP 37.2\n") == 0,
          "handle SET_TEMP");
    check(fabsf(temperature_get(&temp_state) - 37.2f) < 0.001f,
          "SET_TEMP updates business state");

    len = process_line("GET_STATUS", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "STATUS WARN:TEMP_HIGH\n") == 0,
          "GET_STATUS reports high temperature");

    len = process_line("DIAG", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strncmp(resp, "DIAG CPU:OK MEM:OK TEMP:", 24) == 0, "handle DIAG format");
    check(strstr(resp, "TEMP:WARN") != NULL,
          "DIAG reports high temperature");

    context.client_count = 101;
    len = process_line("DIAG", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strstr(resp, "NET:WARN") != NULL, "handle DIAG NET:WARN");

    len = process_line("UNKNOWN", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "ERR UNKNOWN_CMD\n") == 0, "handle UNKNOWN");

    len = process_line("GET_TEMP extra", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "ERR INVALID_SYNTAX\n") == 0,
          "handle extra argument");

    len = process_line("QUIT", &context, resp, sizeof(resp),
                       &close_connection);
    check(len > 0 && strcmp(resp, "BYE\n") == 0 && close_connection,
          "handle QUIT and request close");

    temperature_stop(&temp_state);

    temp_state_t invalid_interval_state;
    check(temperature_init(&invalid_interval_state, 0) == -1,
          "temperature rejects a non-positive interval");

    temp_state_t worker_state;
    check(temperature_init(&worker_state, 60000) == 0 &&
          temperature_start(&worker_state) == 0,
          "temperature worker starts with a long interval");
    temperature_stop(&worker_state);
    check(!atomic_load_explicit(&worker_state.running, memory_order_acquire),
          "temperature worker stops and is joined");

    logger_close();

    printf("\n=== Result: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
