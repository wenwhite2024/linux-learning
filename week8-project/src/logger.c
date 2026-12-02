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

static FILE *g_log_fp = NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

#define LOG_LEVEL_COUNT 4
#define LOG_RATE_WINDOW_MS 1000

typedef struct {
    uint64_t window_start_ms;
    unsigned emitted;
    unsigned suppressed;
} log_rate_state_t;

static log_rate_state_t g_rate_states[LOG_LEVEL_COUNT];
static int g_rate_limit = 100;

/* 日志级别转换为字符串 */
static const char *level_to_string(log_level_t level)
{
    switch (level) {
    case LOG_LEVEL_DEBUG:
        return "DEBUG";
    case LOG_LEVEL_INFO:
        return "INFO";
    case LOG_LEVEL_WARN:
        return "WARN";
    case LOG_LEVEL_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

/* 获取单调时钟毫秒数 */
static uint64_t monotonic_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }

    return (uint64_t)ts.tv_sec * 1000 +
           (uint64_t)ts.tv_nsec / 1000000U;
}

/* 输出一条日志 */
static void write_log_line(const char *time_str,
                           log_level_t level,
                           const char *message)
{
    const char *level_str = level_to_string(level);

    fprintf(stderr, "[%s] [%s] %s\n",
            time_str, level_str, message);

    if (g_log_fp != NULL) {
        fprintf(g_log_fp, "[%s] [%s] %s\n",
                time_str, level_str, message);

        fflush(g_log_fp);
    }
}

/* 创建单个目录，目录已存在时视为成功 */
static int mkdir_one(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }

    return 0;
}

/* 递归创建日志文件所在目录 */
static int mkdir_for_file(const char *filepath)
{
    char path[512];
    size_t len;
    char *last_slash;

    if (filepath == NULL || filepath[0] == '\0') {
        return -1;
    }

    len = strlen(filepath);

    if (len >= sizeof(path)) {
        return -1;
    }

    memcpy(path, filepath, len + 1);

    last_slash = strrchr(path, '/');

    /* 路径中没有斜杠，不需要创建目录 */
    if (last_slash == NULL) {
        return 0;
    }

    /* 只保留父目录路径 */
    *last_slash = '\0';

    /* 根目录下的文件，不需要创建父目录 */
    if (path[0] == '\0') {
        return 0;
    }

    /*
     * 逐级创建目录。
     * 例如 data/logs/server.log：
     * 先创建 data，再创建 data/logs。
     */
    for (char *p = path + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';

            if (mkdir_one(path) != 0) {
                return -1;
            }

            *p = '/';
        }
    }

    /* 创建最后一级父目录 */
    if (mkdir_one(path) != 0) {
        return -1;
    }

    return 0;
}

int logger_init(const char *filepath)
{
    pthread_mutex_lock(&g_log_mutex);

    /* 关闭之前打开的日志文件 */
    if (g_log_fp != NULL) {
        fclose(g_log_fp);
        g_log_fp = NULL;
    }

    /* NULL 表示只输出到控制台 */
    if (filepath == NULL) {
        pthread_mutex_unlock(&g_log_mutex);
        return 0;
    }

    if (filepath[0] == '\0') {
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    if (mkdir_for_file(filepath) != 0) {
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    g_log_fp = fopen(filepath, "a");

    if (g_log_fp == NULL) {
        pthread_mutex_unlock(&g_log_mutex);
        return -1;
    }

    pthread_mutex_unlock(&g_log_mutex);
    return 0;
}

void logger_close(void)
{
    pthread_mutex_lock(&g_log_mutex);

    if (g_log_fp != NULL) {
        fclose(g_log_fp);
        g_log_fp = NULL;
    }

    pthread_mutex_unlock(&g_log_mutex);
}

void logger_set_rate_limit(int max_messages_per_second)
{
    pthread_mutex_lock(&g_log_mutex);

    g_rate_limit = max_messages_per_second;

    memset(g_rate_states, 0, sizeof(g_rate_states));

    pthread_mutex_unlock(&g_log_mutex);
}

void log_message(log_level_t level, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;

    if (fmt == NULL) {
        return;
    }

    va_start(ap, fmt);

    int written = vsnprintf(buf, sizeof(buf), fmt, ap);

    va_end(ap);

    if (written < 0) {
        snprintf(buf, sizeof(buf), "%s", "log formatting failed");
    }

    /* 获取现实时间，用于日志显示 */
    time_t now = time(NULL);
    struct tm tm_now;
    char time_str[32];

    if (localtime_r(&now, &tm_now) == NULL ||
        strftime(time_str, sizeof(time_str),
                 "%Y-%m-%d %H:%M:%S", &tm_now) == 0) {
        snprintf(time_str, sizeof(time_str), "%s", "unknown-time");
    }

    pthread_mutex_lock(&g_log_mutex);

    /* 非法日志级别统一按 ERROR 处理 */
    if (level < LOG_LEVEL_DEBUG || level > LOG_LEVEL_ERROR) {
        level = LOG_LEVEL_ERROR;
    }

    int level_index = (int)level;
    log_rate_state_t *state = &g_rate_states[level_index];

    uint64_t now_ms = monotonic_now_ms();

    /* 单调时钟获取失败时，不执行限流 */
    if (now_ms == 0) {
        write_log_line(time_str, level, buf);
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }

    /* 检查是否进入新的限流窗口 */
    if (state->window_start_ms == 0 ||
        now_ms - state->window_start_ms >= LOG_RATE_WINDOW_MS) {

        unsigned suppressed = state->suppressed;

        state->window_start_ms = now_ms;
        state->emitted = 0;
        state->suppressed = 0;

        /* 汇报上一个窗口被抑制的日志数量 */
        if (suppressed > 0) {
            char summary[128];

            snprintf(summary, sizeof(summary),
                     "logger rate limit suppressed %u messages in the last second",
                     suppressed);

            write_log_line(time_str, level, summary);
            state->emitted++;
        }
    }

    /* 判断是否超过限流阈值 */
    if (g_rate_limit <= 0 ||
        state->emitted < (unsigned int)g_rate_limit) {

        write_log_line(time_str, level, buf);
        state->emitted++;

    } else {
        state->suppressed++;
    }

    pthread_mutex_unlock(&g_log_mutex);
}