#ifndef TEMPERATURE_H
#define TEMPERATURE_H

#include <pthread.h>

//温度状态(共享)
typedef struct{
    float current_temp;
    int interval_ms;    //采样间隔，单位毫秒
    pthread_mutex_t mtx; //互斥锁  
    volatile int running; //线程运行标志
}temp_state_t;

//初始化温度模块
int temperature_init(temp_state_t *state,int interval_ms);

//启动温度采集线程
int temperature_start(temp_state_t *state);

//停止温度采集线程
void temperature_stop(temp_state_t *state);

//获取当前温度(线程安全)
float temperature_get(const temp_state_t *state);

//设置采样间隔(线程安全)
void temperature_set_interval(temp_state_t *state,int interval_ms);

#endif