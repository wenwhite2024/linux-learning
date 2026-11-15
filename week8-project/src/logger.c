#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>

static FILE *g_log_fp=NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

#define LOG_LEVEL_COUNT 4
#define LOG_RATE_WINDOW_MS 1000

typedef struct{
    uint64_t window_start_ms;
    unsigned emitted;
    unsigned suppressed;
}log_rate_state_t;

static log_rate_state_t g_rate_states[LOG_LEVEL_COUNT];
static int g_rate_limit = 100; //默认每秒最多输出100条日志

static const char *level_to_string(log_level_t level){
    switch(level){
    case LOG_LEVEL_DEBUG: return "DEBUG";
    case LOG_LEVEL_INFO: return "INFO";
    case LOG_LEVEL_WARN: return "WARN";     
    case LOG_LEVEL_ERROR: return "ERROR";
    default: return "UNKNOWN";
    }
}

static uint64_t monotonic_now_ms(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0){
        return 0;
    }
    return (uint64_t)ts.tv_sec*1000+(uint64_t)ts.tv_nsec/1000000U;
}

static void write_log_line(const char *time_str,log_level_t level,
    const char *message){
        const char *level_str=level_to_string(level);
        fprintf(stderr,"[%s] [%s] %s\n",time_str,level_str,message);
        if(g_log_fp){
            fprintf(g_log_fp,"[%s] [%s] %s\n",time_str,level_str,message);
            fflush(g_log_fp);

        }
    }

//创建日志目录
static int mkdir_for_file(const char *filepath){
    char path[256];
    strncpy(path,filepath,sizeof(path)-1);
    path[sizeof(path)-1]='\0';

    char *last_slash=strrchr(path,'/');
    if(!last_slash){
        return 0;
    }

    *last_slash='\0';
    if(mkdir(path,0755)!=0 && errno!=EEXIST){
        return -1;
    }
    return 0;
}

int logger_init(const char *filepath){
    pthread_mutex_lock(&g_log_mutex);
    if(g_log_fp){
        fclose(g_log_fp);
        g_log_fp=NULL;
    }

    if(filepath==NULL){
        pthread_mutex_unlock(&g_log_mutex);
        return 0;
    }
    
    if(mkdir_for_file(filepath)!=0){
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    g_log_fp=fopen(filepath,"a");
    if(!g_log_fp){
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    pthread_mutex_unlock(&g_log_mutex);
    return 0;
}

void logger_close(void){
    pthread_mutex_unlock(&g_log_mutex);
    if(g_log_fp){
        fclose(g_log_fp);
        g_log_fp=NULL;
    }
    pthread_mutex_unlock(&g_log_mutex);
}

void logger_set_rate_limit(int max_messages_per_second){
    pthread_mutex_lock(&g_log_mutex);
    g_rate_limit=max_messages_per_second;
    memset(g_rate_states,0,sizeof(g_rate_states));
    pthread_mutex_unlock(&g_log_mutex);
}


void log_message(log_level_t level,const char *fmt,...){
    char buf[1024];
    va_list ap;
    va_start(ap,fmt);
    vsnprintf(buf,sizeof(buf),fmt,ap);
    va_end(ap);

    time_t now=time(NULL);
    struct tm tm_now;
    localtime_r(&now,&tm_now);
    char time_str[32];
    strftime(time_str,sizeof(time_str),"%Y-%m-%d %H:%M:%S",&tm_now);

    pthread_mutex_lock(&g_log_mutex);

    int level_index=(int)level;
    if(level_index<0||level_index>=LOG_LEVEL_COUNT)
    {
        level_index=LOG_LEVEL_ERROR;
    }
    log_rate_state_t *state=&g_rate_states[level_index];

    uint64_t now_ms=monotonic_now_ms();
    if(now_ms==0){
        write_log_line(time_str,level,buf);
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }

    if(state->window_start_ms==0||
       now_ms-state->window_start_ms>=LOG_RATE_WINDOW_MS){
        unsigned suppressed=state->suppressed;
        state->window_start_ms=now_ms;
        state->emitted=0;
        state->suppressed=0;

        if(suppressed>0){
        char summary[128];
        snprintf(summary,sizeof(summary),
            "logger rate limit suppressed %u messages in the last second",
            suppressed);
        write_log_line(time_str,level,summary);
        state->emitted++;
        }
    }

    if(g_rate_limit<=0||state->emitted<(unsigned int)g_rate_limit){
        write_log_line(time_str,level,buf);
        state->emitted++;
    }else{
        state->suppressed++;
    };

    pthread_mutex_unlock(&g_log_mutex);

}