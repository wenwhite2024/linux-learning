#include "temperature.h"
#include "logger.h"
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>

//温度采集线程
static void *temperature_worker(void *arg){
    temp_state_t *state = (temp_state_t *)arg;
    float temp = 25.0f;//初始温度

    while(state->running){
        //随机波动0.5
        float delta = ((float)rand()/RAND_MAX - 0.5f)*1.0f;
        temp+= delta;

        //5%概率产生异常值（35-40）
        if(rand()%100 < 5){
            temp = 35.0f + ((float)rand()/RAND_MAX)*5.0f;
            LOG_WARN("abnormal temperature %.1f", temp);
        }

        //限制范围20-30（异常值除外）
        if(temp < 20.0f || temp > 30.0f){
            temp = 25.0f;//重置
        }

        //更新共享状态
        // 写温度
        pthread_mutex_lock(&state->mtx);
        state->current_temp = temp;
        pthread_mutex_unlock(&state->mtx);

        // 读间隔
        pthread_mutex_lock(&state->mtx);
        int interval = state->interval_ms;
        pthread_mutex_unlock(&state->mtx);

        //休眠interval_ms毫秒
        struct timespec ts = {
            .tv_sec = interval / 1000,
            .tv_nsec = (interval % 1000) * 1000000L,
        };
        nanosleep(&ts, NULL);
    }
    return NULL;
}

int temperature_init(temp_state_t *state,int interval_ms){
    if(pthread_mutex_init(&state->mtx,NULL) !=0){
        return -1;
    }
    state->current_temp = 25.0f;
    state->interval_ms = interval_ms;
    state->running = 0;

    //初始化随机数种子
    srand((unsigned int)time(NULL));

    return 0;
}

int temperature_start(temp_state_t *state){
    pthread_t tid;
    state->running = 1;

    if(pthread_create(&tid,NULL,temperature_worker,state)!=0){
        state->running = 0;
        return -1;
    }

    //分离线程，避免内存泄露
    pthread_detach(tid);
    LOG_INFO("temperature worker started, interval=%dms", state->interval_ms);
    return 0;
}

void temperature_stop(temp_state_t *state){
    state->running = 0;
    //等待线程退出
    struct timespec ts = { .tv_sec = 0, .tv_nsec = 500 * 1000000L };
    nanosleep(&ts, NULL);
    pthread_mutex_destroy(&state->mtx);
    LOG_INFO("temperature worker stopped");
}

float temperature_get(const temp_state_t *state){
    pthread_mutex_lock((pthread_mutex_t *)&state->mtx);
    float temp = state->current_temp;
    pthread_mutex_unlock((pthread_mutex_t *)&state->mtx);
    return temp;
}

void temperature_set_interval(temp_state_t *state, int interval_ms){
    pthread_mutex_lock(&state->mtx);
    state->interval_ms = interval_ms;
    pthread_mutex_unlock(&state->mtx);
    LOG_INFO("temperature interval set to %dms", interval_ms);
}


