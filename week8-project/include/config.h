#ifndef CONFIG_H
#define CONFIG_H

// 服务器配置结构体
typedef struct 
{
    int port;
    float temp_min;
    float temp_max;
    int temp_interval_ms;
    int client_partial_timeout_ms;
    int client_idle_timeout_ms;
    int log_rate_limit_per_second;
    char log_file[256];
}server_config_t;


// 从文件加载配置，失败返回 -1
int config_load(const char *path, server_config_t *cfg);

// 打印配置（调试用）
void config_print(const server_config_t *cfg);

#endif // CONFIG_H
