#ifndef DIAGNOSTIC_H
#define DIAGNOSTIC_H

#include "temperature.h"
#include "config.h"

typedef enum{
    DIAGNOSTIC_OK=0,
    DIAGNOSTIC_WARN
}diagnostic_status_t;

typedef struct{
    diagnostic_status_t cpu;
    diagnostic_status_t memory;
    diagnostic_status_t temperature;
    diagnostic_status_t network;
}diagnostic_report_t;

typedef struct{
    const temp_state_t *temp_state;     //温度状态
    const server_config_t *cfg;         //服务器配置
    int client_count;                   //客户端数量
    int client_warn_threshold;          //客户端警告阈值
}diagnostic_input_t;

// 执行诊断，返回结构化结果；协议文本由响应层生成
void diagnostic_run(const diagnostic_input_t *input,
                    diagnostic_report_t *report);

#endif // DIAGNOSTIC_H
