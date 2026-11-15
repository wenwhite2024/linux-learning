#include "temperature.h"
#include "logger.h"
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>

static int monotonic_deadline_after_ms(int interval_ms, struct timespec *deadline){
    if(clock_gettime(CLOCK_MONOTONIC,deadline)!=0){
        return -1;
    }
    deadline->tv_sec+=interval_ms/1000;
    deadline->tv_nsec+=(long)(interval_ms%1000)*1000000L;
    if(deadline->tv_nsec>=1000000000L){
        deadline->tv_sec++;
        deadline->tv_nsec-=1000000000L;
    }
    return 0;
}

static void wait_for_next_sample(temp_state_t *state,int interval_ms){
    struct timespec deadline;
    if(monotonic_deadline_after_ms(interval_ms,&deadline)!=0){
        LOG_ERROR("clock_gettime failed:%s",strerror(errno));
        atomic_store_explicit(&state->running,false,memory_order_release);
        return;
    }

    pthread_mutex_lock(&state->mtx);
    while(atomic_load_explicit(&state->running,memory_order_acquire)&&!state->interval_changed){
        int result=pthread_cond_timedwait(&state->cv,&state->mtx,&deadline);
        if(result==ETIMEDOUT){
            break;
        }
        if(result!=0){
            LOG_ERROR("pthread_cond_timedwait_failed:%s",strerror(result));
            atomic_store_explicit(&state->running,false,memory_order_release);
            break;
        }
    }
    state->interval_changed=false;
    pthread_mutex_unlock(&state->mtx);
}

//温度采集线程
static void *temperature_worker(void *arg){
    temp_state_t *state = (temp_state_t *)arg;
    float temp = 25.0f;

    while(atomic_load_explicit(&state->running,memory_order_acquire)){
        //随机波动0，5
        float delta = ((float)rand()/RAND_MAX-0.5f)*1.0f;
        temp+=delta;

        //5%概率产生异常值（35-40）
        if(rand()%100<5){
            temp=35.0f+((float)rand()/RAND_MAX)*5.0f;
            LOG_WARN("abnormal temperature %.1f",temp);
        }

        //限制范围20-30
        if(temp<20.0f||temp>30.0f){
            temp=25.0f;//重置
        }

        //更新共享状态
        pthread_mutex_lock(&state->mtx);
        if(!atomic_load_explicit(&state->running,memory_order_acquire)){
            pthread_mutex_unlock(&state->mtx);
            break;
        }
        state->current_temp=temp;
        int interval=state->interval_ms;
        state->interval_changed=0;
        pthread_mutex_unlock(&state->mtx);

        wait_for_next_sample(state,interval);

    }
    return NULL;
}

int temperature_init(temp_state_t *state,int interval_ms){
    if(state==NULL||interval_ms<=0){
        return -1;
    }
    if(pthread_mutex_init(&state->mtx,NULL)!=0){
        return -1;
    }

    pthread_condattr_t cond_attr;
    if(pthread_condattr_init(&cond_attr)!=0){
        pthread_mutex_destroy(&state->mtx);
        return -1;
    }
    // 必须先设置时钟属性再初始化条件变量，否则 CLOCK_MONOTONIC 不生效
    if(pthread_condattr_setclock(&cond_attr,CLOCK_MONOTONIC)!=0||
       pthread_cond_init(&state->cv,&cond_attr)!=0){
        pthread_condattr_destroy(&cond_attr);
        pthread_mutex_destroy(&state->mtx);
        return -1;
    }
    pthread_condattr_destroy(&cond_attr);

    state->current_temp=25.0f;
    state->interval_ms=interval_ms;
    atomic_init(&state->running,false);
    state->interval_changed=0;
    state->thread_started=0;
    
    srand((unsigned int)time(NULL));

    return 0;
}

int temperature_start(temp_state_t *state){
    if(state==NULL||state->thread_started){
        return -1;
    }
    atomic_store_explicit(&state->running,true,memory_order_release);

    if(pthread_create(&state->thread,NULL,temperature_worker,state)!=0){
        atomic_store_explicit(&state->running,false,memory_order_release);
        return -1;
    }

    state->thread_started=1;
    pthread_mutex_lock(&state->mtx);
    int interval=state->interval_ms;
    pthread_mutex_unlock(&state->mtx);
    LOG_INFO("temperature worker started,interval:%dms",interval);
    return 0;
}


float temperature_get(const temp_state_t *state){
    pthread_mutex_lock((pthread_mutex_t *)&state->mtx);
    float temp = state->current_temp;
    pthread_mutex_unlock((pthread_mutex_t *)&state->mtx);
    return temp;
}

void temperature_stop(temp_state_t *state){
    if(state==NULL){
        return;
    }

    atomic_store_explicit(&state->running,false,memory_order_release);
    pthread_mutex_lock(&state->mtx);
    pthread_cond_broadcast(&state->cv);
    pthread_mutex_unlock(&state->mtx);

    if(state->thread_started){
        int result=pthread_join(state->thread,NULL);
        if(result!=0){
            LOG_ERROR("pthread_join failed:%s",strerror(result));
        }

        state->thread_started=0;
    }

    pthread_cond_destroy(&state->cv);
    pthread_mutex_destroy(&state->mtx);
    LOG_INFO("temperature worker stopped");
}

void temperature_set(temp_state_t *state, float temperature_c){
    pthread_mutex_lock(&state->mtx);
    state->current_temp = temperature_c;
    pthread_mutex_unlock(&state->mtx);
    LOG_INFO("temperature set to %.1f", temperature_c);
}

void temperature_set_interval(temp_state_t *state, int interval_ms){
    pthread_mutex_lock(&state->mtx);
    state->interval_ms = interval_ms;
    state->interval_changed = 1;
    pthread_cond_signal(&state->cv);
    pthread_mutex_unlock(&state->mtx);
    LOG_INFO("temperature interval set to %dms", interval_ms);
}


