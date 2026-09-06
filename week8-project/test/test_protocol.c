#include "protocol.h"
#include "logger.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char *name) {
    if (cond) {
        g_pass++;
        printf("[PASS] %s\n", name);
    } else {
        g_fail++;
        printf("[FAIL] %s\n", name);
    }
}

int main(void) {
    logger_init(NULL); // 测试只输出到控制台

    char cmd[256];
    int consumed;

    // 1. 基础命令解析
    consumed = parse_command("GET_TEMP\n", 9, cmd, sizeof(cmd));
    check(consumed == 9 && strcmp(cmd, "GET_TEMP") == 0, "parse GET_TEMP");

    // 2. 处理 \r\n（telnet 风格）
    consumed = parse_command("QUIT\r\n", 6, cmd, sizeof(cmd));
    check(consumed == 6 && strcmp(cmd, "QUIT") == 0, "parse QUIT with \\r\\n");

    // 3. 半包：没有换行
    consumed = parse_command("GET_TE", 6, cmd, sizeof(cmd));
    check(consumed == 0, "partial packet returns 0");

    // 4. 粘包：多条命令
    const char *multi = "GET_TEMP\nGET_STATUS\n";
    int offset = 0;
    int total = (int)strlen(multi);
    consumed = parse_command(multi + offset, total - offset, cmd, sizeof(cmd));
    check(consumed == 9 && strcmp(cmd, "GET_TEMP") == 0, "sticky packet first cmd");
    offset += consumed;
    consumed = parse_command(multi + offset, total - offset, cmd, sizeof(cmd));
    check(consumed == 11 && strcmp(cmd, "GET_STATUS") == 0, "sticky packet second cmd");

    // 5. 命令过长（超过 cmd_size 且以 \n 结尾）
    char long_cmd[1024];
    memset(long_cmd, 'A', sizeof(long_cmd) - 1);
    long_cmd[sizeof(long_cmd) - 2] = '\n';
    long_cmd[sizeof(long_cmd) - 1] = '\0';
    consumed = parse_command(long_cmd, sizeof(long_cmd) - 1, cmd, sizeof(cmd));
    check(consumed < 0, "over-long command returns error");

    // 6. handle_command 基本响应
    temp_state_t temp_state;
    server_config_t cfg = { .port = 8080, .temp_min = 20.0f, .temp_max = 30.0f, .temp_interval_ms = 1000 };
    temperature_init(&temp_state, 1000);

    char resp[256];
    int len;

    len = handle_command("GET_TEMP", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strncmp(resp, "TEMP ", 5) == 0, "handle GET_TEMP");

    len = handle_command("QUIT", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strcmp(resp, "BYE\n") == 0, "handle QUIT");

    len = handle_command("GET_STATUS", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strcmp(resp, "STATUS OK\n") == 0, "handle GET_STATUS");

    len = handle_command("UNKNOWN", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strcmp(resp, "ERR UNKNOWN_CMD\n") == 0, "handle UNKNOWN");

    len = handle_command("SET_INTERVAL 500", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strcmp(resp, "OK INTERVAL 500\n") == 0, "handle SET_INTERVAL");

    len = handle_command("SET_INTERVAL -1", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strcmp(resp, "ERR INVALID_PARAM\n") == 0, "handle SET_INTERVAL invalid");

    // 7. DIAG 响应格式
    len = handle_command("DIAG", resp, sizeof(resp), &temp_state, &cfg, 0);
    check(len > 0 && strncmp(resp, "DIAG CPU:OK MEM:OK TEMP:", 24) == 0, "handle DIAG format");

    // 8. NET:WARN 当连接数超过阈值
    len = handle_command("DIAG", resp, sizeof(resp), &temp_state, &cfg, 101);
    check(len > 0 && strstr(resp, "NET:WARN") != NULL, "handle DIAG NET:WARN");

    temperature_stop(&temp_state);
    logger_close();

    printf("\n=== Result: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
