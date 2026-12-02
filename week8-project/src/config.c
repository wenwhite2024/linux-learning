#include "config.h"
#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>

/* 去除字符串首尾空白，返回去除前导空白后的起始位置 */
static char *trim(char *s)
{
    char *end;

    while (isspace((unsigned char)*s)) {
        s++;
    }

    end = s + strlen(s);

    while (end > s && isspace((unsigned char)end[-1])) {
        end--;
    }

    *end = '\0';
    return s;
}

/* 严格解析 int */
static int parse_int(const char *str, int *out)
{
    char *end;
    long val;

    if (str == NULL || out == NULL) {
        return -1;
    }

    errno = 0;
    val = strtol(str, &end, 10);

    if (end == str || errno == ERANGE) {
        return -1;
    }

    while (isspace((unsigned char)*end)) {
        end++;
    }

    if (*end != '\0') {
        return -1;
    }

    if (val < INT_MIN || val > INT_MAX) {
        return -1;
    }

    *out = (int)val;
    return 0;
}

/* 严格解析 float */
static int parse_float(const char *str, float *out)
{
    char *end;
    float val;

    if (str == NULL || out == NULL) {
        return -1;
    }

    errno = 0;
    val = strtof(str, &end);

    if (end == str || errno == ERANGE || !isfinite(val)) {
        return -1;
    }

    while (isspace((unsigned char)*end)) {
        end++;
    }

    if (*end != '\0') {
        return -1;
    }

    *out = val;
    return 0;
}

/* 设置默认配置 */
void config_set_defaults(server_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }

    cfg->port = 8080;
    cfg->temp_min = 20.0f;
    cfg->temp_max = 30.0f;
    cfg->temp_interval_ms = 1000;
    cfg->client_idle_timeout_ms = 30000;
    cfg->client_partial_timeout_ms = 5000;
    cfg->log_rate_limit_per_second = 100;

    snprintf(cfg->log_file, sizeof(cfg->log_file),
             "%s", "log/server.log");
}

/* 检查配置值及配置项之间的逻辑关系 */
static int config_validate(const server_config_t *cfg)
{
    if (cfg == NULL) {
        return -1;
    }

    if (cfg->port < 1 || cfg->port > 65535) {
        LOG_ERROR("invalid port: %d", cfg->port);
        return -1;
    }

    if (!isfinite(cfg->temp_min) ||
        !isfinite(cfg->temp_max) ||
        cfg->temp_min >= cfg->temp_max) {
        LOG_ERROR("invalid temperature range: %.2f - %.2f",
                  cfg->temp_min, cfg->temp_max);
        return -1;
    }

    if (cfg->temp_interval_ms <= 0) {
        LOG_ERROR("invalid temp_interval_ms: %d",
                  cfg->temp_interval_ms);
        return -1;
    }

    if (cfg->client_idle_timeout_ms <= 0 ||
        cfg->client_partial_timeout_ms <= 0) {
        LOG_ERROR("invalid client timeout configuration");
        return -1;
    }

    if (cfg->log_rate_limit_per_second < 0) {
        LOG_ERROR("invalid log_rate_limit_per_second: %d",
                  cfg->log_rate_limit_per_second);
        return -1;
    }

    if (cfg->log_file[0] == '\0') {
        LOG_ERROR("log_file cannot be empty");
        return -1;
    }

    return 0;
}

int config_load(const char *path, server_config_t *cfg)
{
    server_config_t temp_cfg;
    FILE *fp;
    char line[256];
    int line_number = 0;

    if (path == NULL || cfg == NULL) {
        return -1;
    }

    /* 先在临时结构体中设置默认值 */
    config_set_defaults(&temp_cfg);

    fp = fopen(path, "r");
    if (fp == NULL) {
        LOG_ERROR("config_load: fopen %s failed: %s",
                  path, strerror(errno));
        return -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        char *key;
        char *value;
        char *eq;
        size_t len;

        line_number++;
        len = strlen(line);

        /*
         * 如果缓冲区已满且没有读到换行符，
         * 说明当前配置行可能超长。
         */
        if (len == sizeof(line) - 1 &&
            line[len - 1] != '\n' &&
            !feof(fp)) {
            LOG_ERROR("config line %d is too long", line_number);
            fclose(fp);
            return -1;
        }

        /* 去除首尾空白 */
        key = trim(line);

        /* 跳过空行和注释 */
        if (*key == '\0' || *key == '#') {
            continue;
        }

        /* 查找等号 */
        eq = strchr(key, '=');
        if (eq == NULL) {
            LOG_ERROR("invalid config syntax at line %d",
                      line_number);
            fclose(fp);
            return -1;
        }

        *eq = '\0';

        /* 分别清理 key 和 value */
        key = trim(key);
        value = trim(eq + 1);

        if (*key == '\0' || *value == '\0') {
            LOG_ERROR("empty key or value at line %d",
                      line_number);
            fclose(fp);
            return -1;
        }

        /* 解析配置项 */
        if (strcmp(key, "port") == 0) {
            if (parse_int(value, &temp_cfg.port) != 0) {
                LOG_ERROR("invalid port at line %d", line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "temp_min") == 0) {
            if (parse_float(value, &temp_cfg.temp_min) != 0) {
                LOG_ERROR("invalid temp_min at line %d", line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "temp_max") == 0) {
            if (parse_float(value, &temp_cfg.temp_max) != 0) {
                LOG_ERROR("invalid temp_max at line %d", line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "temp_interval_ms") == 0) {
            if (parse_int(value, &temp_cfg.temp_interval_ms) != 0) {
                LOG_ERROR("invalid temp_interval_ms at line %d",
                          line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "client_idle_timeout_ms") == 0) {
            if (parse_int(value, &temp_cfg.client_idle_timeout_ms) != 0) {
                LOG_ERROR("invalid client_idle_timeout_ms at line %d",
                          line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "client_partial_timeout_ms") == 0) {
            if (parse_int(value, &temp_cfg.client_partial_timeout_ms) != 0) {
                LOG_ERROR("invalid client_partial_timeout_ms at line %d",
                          line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "log_rate_limit_per_second") == 0) {
            if (parse_int(value, &temp_cfg.log_rate_limit_per_second) != 0) {
                LOG_ERROR("invalid log_rate_limit_per_second at line %d",
                          line_number);
                fclose(fp);
                return -1;
            }
        }
        else if (strcmp(key, "log_file") == 0) {
            if (strlen(value) >= sizeof(temp_cfg.log_file)) {
                LOG_ERROR("log_file too long at line %d", line_number);
                fclose(fp);
                return -1;
            }

            strcpy(temp_cfg.log_file, value);
        }
        else {
            LOG_WARN("unknown config key at line %d: %s",
                     line_number, key);
        }
    }

    if (ferror(fp)) {
        LOG_ERROR("error reading config file: %s", path);
        fclose(fp);
        return -1;
    }

    fclose(fp);

    /* 所有配置解析完成后，再进行语义校验 */
    if (config_validate(&temp_cfg) != 0) {
        return -1;
    }

    /* 全部成功，才更新调用者的配置 */
    *cfg = temp_cfg;

    return 0;
}

void config_print(const server_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }

    LOG_INFO("=== Server Configuration ===");
    LOG_INFO("port:                      %d", cfg->port);
    LOG_INFO("temp_min:                  %.2f", cfg->temp_min);
    LOG_INFO("temp_max:                  %.2f", cfg->temp_max);
    LOG_INFO("temp_interval_ms:          %d", cfg->temp_interval_ms);
    LOG_INFO("client_idle_timeout_ms:    %d", cfg->client_idle_timeout_ms);
    LOG_INFO("client_partial_timeout_ms: %d", cfg->client_partial_timeout_ms);
    LOG_INFO("log_rate_limit_per_second: %d", cfg->log_rate_limit_per_second);
    LOG_INFO("log_file:                  %s", cfg->log_file);
    LOG_INFO("============================");
}