#include "protocol.h"
#include "diagnostic.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

int parse_command(const char *buf,int len,char *cmd,int cmd_size){
    //查找第一个 ‘\n’ 
    const char *p = (const char *)memchr(buf,'\n',len);
    if(p == NULL){
        //没有找到换行：半包，返回0,等待下次recv 
        return 0;
    }

    //命令长度，不包含'\n'
    int cmd_len = p-buf;

    //缓冲区不够命令
    if(cmd_len >= cmd_size){
        return -1;
    }

    //去除 \r（telnet 发送 \r\n）
    int actual_len = cmd_len;
    if(actual_len > 0 && buf[actual_len - 1] == '\r'){
        actual_len--;
    }

    //拷贝命令，不拷贝\n和\r
    memcpy(cmd,buf,actual_len);
    cmd[actual_len] = '\0';

    //返回总共消耗字节数（命令 + '\n'）
    return cmd_len + 1;
    
}

int handle_command(const char *cmd,char *resp,int resp_size,
                   temp_state_t *temp_state, const server_config_t *cfg, int client_count){
    if(strcmp(cmd,"GET_TEMP") == 0){
        //获取实时温度
        float temp = temperature_get(temp_state);
        return snprintf(resp,resp_size,"TEMP %.1f\n",temp);
    }else if(strcmp(cmd,"QUIT") == 0){
        return snprintf(resp,resp_size,"BYE\n");
    }else if(strcmp(cmd,"GET_STATUS") == 0){
        return snprintf(resp,resp_size,"STATUS OK\n");
    }else if(strcmp(cmd,"DIAG") == 0){
        diagnostic_input_t in = {
            .temp_state = temp_state,
            .cfg = cfg,
            .client_count = client_count,
            .client_warn_threshold = 100,
        };
        diagnostic_run(&in, resp, resp_size);
        return (int)strlen(resp);
    }else if(strncmp(cmd,"SET_INTERVAL",12)==0){
        const char *interval_str = cmd + 13;  // 跳过 "SET_INTERVAL "
        int interval = atoi(interval_str);
        if(interval > 0){
            temperature_set_interval(temp_state,interval);
            return snprintf(resp,resp_size,"OK INTERVAL %d\n",interval);
        }else{
            return snprintf(resp,resp_size,"ERR INVALID_PARAM\n");
        }
    }else{
        return snprintf(resp,resp_size,"ERR UNKNOWN_CMD\n");
    }
}