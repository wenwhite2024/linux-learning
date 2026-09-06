#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>
#include "temperature.h"
#include "config.h"

//解析命令：从buf提取一条完整的命令
int parse_command(const char *buf,int len,char *cmd,int cmd_size);

//处理命令：执行命令，并将结果写入resp
//client_count 用于诊断模块 NET 状态判断
int handle_command(const char *cmd,char *resp,int resp_size,
                   temp_state_t *temp_state, const server_config_t *cfg, int client_count);

#endif