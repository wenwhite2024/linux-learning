#include <stdio.h>
#include <signal.h>
#include "config.h"
#include "server.h"
#include "logger.h"

// 全局运行标志，SIGINT handler 设为 0
volatile sig_atomic_t g_running = 1;

static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

int main(int argc, char *argv[]) {
    // 加载配置
    const char *conf_path = "config/server.conf";
    if (argc > 1) {
        conf_path = argv[1];
    }

    server_config_t cfg;

    /* 先初始化默认配置 */
    config_set_defaults(&cfg);

    /* 配置文件成功加载后覆盖默认值 */
    if (config_load(conf_path, &cfg) != 0) {
        fprintf(stderr,
                "Failed to load config from %s, using defaults\n",
                conf_path);
    }
    // 初始化日志（配置加载后即可使用）
    if (logger_init(cfg.log_file) != 0) {
        fprintf(stderr, "Failed to initialize logger, using console only\n");
    }
    logger_set_rate_limit(cfg.log_rate_limit_per_second);

    LOG_INFO("=== Week 8: 车载温度上报 + 诊断服务 ===");
    config_print(&cfg);

    // 注册 SIGINT handler
    struct sigaction sa;
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    // 启动服务器（传入配置和运行标志指针）
    int ret = run_server(&cfg, &g_running);

    LOG_INFO("Server exited with code %d", ret);
    logger_close();
    return ret;
}
