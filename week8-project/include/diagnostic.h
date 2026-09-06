#ifndef DIAGNOSTIC_H
#define DIAGNOSTIC_H

#include <stdio.h>
#include "temperature.h"
#include "config.h"

//诊断模块输入
typedef struct{
    const temp_state_t *temp_state; //温度模块状态
    const server_config_t *cfg;     //服务器配置
    int client_count;                //当前活跃连接数
    int client_warn_threshold;       //NET WARN阈值
}diagnostic_input_t;

//执行诊断，结果写入out（包含换行）
void diagnostic_run(const diagnostic_input_t *in,char *out,size_t out_size);

#endif // DIAGNOSTIC_H