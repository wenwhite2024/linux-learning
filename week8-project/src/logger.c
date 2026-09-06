#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>

static FILE *g_log_fp = NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_console_only = 0;

static const char *level_to_string(log_level_t level) {
    switch (level) {
        case LOG_LEVEL_DEBUG: return "DEBUG";
        case LOG_LEVEL_INFO:  return "INFO";
        case LOG_LEVEL_WARN:  return "WARN";
        case LOG_LEVEL_ERROR: return "ERROR";
        default:              return "UNKNOWN";
    }
}

// 创建日志目录（支持路径如 logs/server.log）
static int mkdir_for_file(const char *filepath) {
    char path[256];
    strncpy(path, filepath, sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';

    char *last_slash = strrchr(path, '/');
    if (!last_slash) return 0;

    *last_slash = '\0';
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int logger_init(const char *filepath) {
    pthread_mutex_lock(&g_log_mutex);
    if (g_log_fp) {
        fclose(g_log_fp);
        g_log_fp = NULL;
    }

    if (filepath == NULL) {
        g_console_only = 1;
        pthread_mutex_unlock(&g_log_mutex);
        return 0;
    }

    if (mkdir_for_file(filepath) != 0) {
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    g_log_fp = fopen(filepath, "a");
    if (!g_log_fp) {
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    g_console_only = 0;
    pthread_mutex_unlock(&g_log_mutex);
    return 0;
}

void logger_close(void) {
    pthread_mutex_lock(&g_log_mutex);
    if (g_log_fp) {
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
    g_console_only = 1;
    pthread_mutex_unlock(&g_log_mutex);
}

void log_message(log_level_t level, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);//localtime 的线程安全版本
    char time_str[32];
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_now);

    pthread_mutex_lock(&g_log_mutex);
    const char *level_str = level_to_string(level);
    fprintf(stderr, "[%s] [%s] %s\n", time_str, level_str, buf);
    if (g_log_fp) {
        fprintf(g_log_fp, "[%s] [%s] %s\n", time_str, level_str, buf);
        fflush(g_log_fp);
    }
    pthread_mutex_unlock(&g_log_mutex);
}
