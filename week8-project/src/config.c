#include "config.h"
#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>

//去除行尾空白（\r\n 和空格）
static void trim_right(char *s){
    int len=strlen(s);
    while(len>0 &&(s[len-1]=='\n'||s[len-1]=='\r'||s[len-1]==' '||s[len-1]=='\t'))
    {
        s[--len]='\0';
    }
}

int config_load(const char *path,server_config_t *cfg){
    //默认设置
    cfg->port=8080;
    cfg->temp_min=20.0;
    cfg->temp_max=30.0;
    cfg->temp_interval_ms=1000;
    cfg->client_idle_timeout_ms=30000;
    cfg->client_partial_timeout_ms=5000;
    cfg->log_rate_limit_per_second=100;
    strncpy(cfg->log_file,"/log/server.log",sizeof(cfg->log_file)-1);
    cfg->log_file[sizeof(cfg->log_file)-1]='\0';

    FILE *fp=fopen(path,"r");
    if(!fp){
        LOG_ERROR("config_load:fopen %s failed:%s",path,strerror(errno));
        return -1;
    }

    char line[256];
    while(fgets(line,sizeof(line),fp)){
        trim_right(line);

        //跳过空行和注释
        if(line[0]=='\0'||line[0]=='#') continue;

        //查找“=”
        char *eq=strchr(line,'=');
        if(!eq) continue;

        *eq='\0';
        char *key=line;
        char *value=eq+1;

        //去除key尾部和空白
        int key_len = strlen(key);
        while(key_len>0&&isspace((unsigned char)key[key_len-1])){
            key[--key_len]='\0';
        }

        //去除value前导空白
        while(isspace((unsigned char)*value)) value++;

        //解析配置项
        if(strcmp(key,"port")==0){
            cfg->port=atoi(value);
        }else if(strcmp(key,"temp_min")==0){
            cfg->temp_min=atof(value);
        }else if(strcmp(key,"temp_max")==0){
            cfg->temp_max=atof(value);
        }else if(strcmp(key,"temp_interval_ms")==0){
            cfg->temp_interval_ms=atoi(value);
        }
        else if(strcmp(key,"client_idle_timeout_ms")==0){
            cfg->client_idle_timeout_ms=atoi(value);
        }
        else if(strcmp(key,"client_partial_timeout_ms")==0){
            cfg->client_partial_timeout_ms=atoi(value);
        }
        else if(strcmp(key,"log_rate_limit_per_second")==0){
            cfg->log_rate_limit_per_second=atoi(value);
        }
        else if(strcmp(key,"log_file")==0){
            strncpy(cfg->log_file,value,sizeof(cfg->log_file)-1);
            cfg->log_file[sizeof(cfg->log_file)-1]='\0';
        }
    };
    fclose(fp);
    return 0;

}


void config_print(const server_config_t *cfg){
    LOG_INFO("=== Server Configuration ===");
    LOG_INFO("port:             %d", cfg->port);
    LOG_INFO("temp_min:         %.2f", cfg->temp_min);
    LOG_INFO("temp_max:         %.2f", cfg->temp_max);
    LOG_INFO("temp_interval_ms: %d", cfg->temp_interval_ms);
    LOG_INFO("client_idle_timeout_ms:    %d", cfg->client_idle_timeout_ms);
    LOG_INFO("client_partial_timeout_ms: %d", cfg->client_partial_timeout_ms);
    LOG_INFO("log_rate_limit_per_second: %d", cfg->log_rate_limit_per_second);
    LOG_INFO("log_file:         %s", cfg->log_file);
    LOG_INFO("============================");
}
