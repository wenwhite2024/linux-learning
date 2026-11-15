#ifndef LOGGER_H
#define LOGGER_H

#include <stdarg.h>
#include <stddef.h>

typedef enum{
    LOG_LEVEL_DEBUG,
    LOG_LEVEL_INFO,
    LOG_LEVEL_WARN,
    LOG_LEVEL_ERROR,
}log_level_t;

//初始化日志模块，filepath 为日志文件路径，传NULL则只输出到控制台
int logger_init(const char* filepath);

//关闭日志文件
void logger_close(void);

// 设置每种日志级别每秒最多输出的条数；<=0 表示不限制
void logger_set_rate_limit(int max_messages_per_second);

//输出日志（线程安全）
void log_message(log_level_t level,const char* fmt,...);

//便捷宏
#define LOG_DEBUG(...) log_message(LOG_LEVEL_DEBUG,__VA_ARGS__)
#define LOG_INFO(...) log_message(LOG_LEVEL_INFO,__VA_ARGS__)
#define LOG_WARN(...) log_message(LOG_LEVEL_WARN,__VA_ARGS__)
#define LOG_ERROR(...) log_message(LOG_LEVEL_ERROR,__VA_ARGS__)

#endif //LOGGER_H
