#ifndef TEMPERATURE_H
#define TEMPERATURE_H

#include <pthread.h>
#include <stdatomic.h>

#define TEMP_INPUT_MIN (-40.0f)
#define TEMP_INPUT_MAX (150.0f)

typedef struct{
    float current_temp;          //当前温度
    int interval_ms;          //采样间隔
    pthread_mutex_t mtx;          //互斥锁
    pthread_cond_t cv;            //条件变量
    pthread_t thread;             //采集线程
    atomic_bool running;          //线程运行状态
    int interval_changed;        //间隔是否改变
    int thread_started;          //线程是否已启动`
}temp_state_t;

//初始化温度模块：成功返回0；失败返回-1且内部资源已回滚
int temperature_init(temp_state_t *state,int interval_ms);

//启动温度采集线程
int temperature_start(temp_state_t *state);

//停止温度采集线程
void temperature_stop(temp_state_t *state);

//获取当前温度(线程安全)
float temperature_get(const temp_state_t *state);

//设置当前温度(线程安全)
int temperature_set(temp_state_t *state, float temperature_c);

//设置采样间隔(线程安全)
int temperature_set_interval(temp_state_t *state,int interval_ms);

#endif
