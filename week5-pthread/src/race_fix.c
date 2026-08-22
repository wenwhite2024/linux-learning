/*
 * race_fix.c — 数据竞态 + pthread_mutex + pthread_once + 死锁演示
 *
 * Day 2 目标：
 *   - mode=race: 8 线程 × 10000 次 ++，无锁，预期 < 80000（race）
 *   - mode=mutex: 同样 8 × 10000，加 pthread_mutex，预期 = 80000
 *   - mode=once: pthread_once 演示"check-then-init" race 的替代
 *   - mode=deadlock: 死锁场景 + pthread_mutex_trylock 兜底（不死）
 *   - mode=deadlock-real: 真死锁，Ctrl-C 终止
 *
 * 关键 API：
 *   pthread_mutex_lock(&mtx)         阻塞拿锁
 *   pthread_mutex_unlock(&mtx)       释放锁
 *   pthread_mutex_trylock(&mtx)      非阻塞尝试（拿到=0，拿不到=EBUSY）
 *   pthread_once(&once, init_fn)     多线程安全的"一次性初始化"
 *   PTHREAD_MUTEX_INITIALIZER         静态初始化宏
 *   PTHREAD_ONCE_INIT                 pthread_once 静态初始化宏
 *
 * 易踩坑：
 *   - tsan 编译：cmake -B build -S week5-pthread -DENABLE_TSAN=ON
 *   - tsan 必须有 -g（否则报告定位不到行号）
 *   - tsan 不能跟 strace 同时用（混用 strace 输出会乱）
 *   - pthread_mutex_trylock 拿到返回 0，拿不到返回 EBUSY（不是 -1）
 *   - mutex 类型默认 PTHREAD_MUTEX_DEFAULT；递归 / 检错锁留到综合项目
 *
 * 编译（tsan 模式）：
 *   cmake -B build -S week5-pthread -DENABLE_TSAN=ON
 *   cmake --build build
 *
 * 测试：
 *   ./build/race_fix race              # 期望 tsan 报 data race
 *   ./build/race_fix mutex             # 期望 tsan 0 warning，counter = 80000
 *   ./build/race_fix once              # init_once 只打印 1 次
 *   ./build/race_fix deadlock          # trylock 兜底，2 线程都退出
 *   ./build/race_fix deadlock-real     # 真死锁，Ctrl-C 终止
 *
 * 调试：
 *   strace -f -e trace=futex,set_robust_list ./build/race_fix mutex
 *   ↑ 单独跑（不开 tsan），看 mutex 内部是 futex 实现
 *
 * 参考 man page：
 *   man 3 pthread_mutex_lock
 *   man 3 pthread_mutex_trylock
 *   man 3 pthread_once
 */

#define _POSIX_C_SOURCE 200809L


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>

#define N_THREADS         8
#define N_ITERS           10000
#define COUNTER_EXPECTED  (N_THREADS * N_ITERS)   // 80000

static int counter = 0;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;

/* ============================================================
 * mode 1: race — 无锁版本，演示 data race
 * ============================================================ */

static void *inc_race(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        counter++;
    }
    return NULL;
}

/* ============================================================
 * mode 2: mutex — pthread_mutex 修复
 * ============================================================ */

static void *inc_mutex(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_mutex_lock(&mtx);
        counter++;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}

/* ============================================================
 * mode 3: once — pthread_once 一次性初始化
 * ============================================================ */

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static int g_once_inited = 0;

static void init_once(void) {
    g_once_inited++;
    printf("[Init] one-time init count = %d by thread %lu\n", g_once_inited, (unsigned long)pthread_self());

}

static void *worker_once(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_once(&g_once, init_once);
    }
    return NULL;
}

/* ============================================================
 * mode 4: deadlock — 死锁场景 + trylock 兜底
 * ============================================================ */

  static pthread_mutex_t mtx_a = PTHREAD_MUTEX_INITIALIZER;
  static pthread_mutex_t mtx_b = PTHREAD_MUTEX_INITIALIZER;

static void *worker_deadlock(void *arg) {
    int id = (int)(intptr_t)arg;

    //
    if(id==0){
        pthread_mutex_lock(&mtx_a);
        printf("[A] got a, trying b...\n");
        usleep(100000);
        int ret = pthread_mutex_trylock(&mtx_b);
        if(ret==EBUSY){
            printf("[A] b busy, releasing a and giving up\n");
            pthread_mutex_unlock(&mtx_a);
            return NULL;
        }
        pthread_mutex_unlock(&mtx_b);
        pthread_mutex_unlock(&mtx_a);
    }else{
        pthread_mutex_lock(&mtx_b);
        printf("[B] got b, trying a...\n");
        usleep(100000);
        int ret = pthread_mutex_trylock(&mtx_a);
        if(ret==EBUSY){
            printf("[B] b busy, releasing a and giving up\n");
            pthread_mutex_unlock(&mtx_b);
            return NULL;
        }
        pthread_mutex_unlock(&mtx_a);
        pthread_mutex_unlock(&mtx_b);
    }
    return NULL;
}

/* ============================================================
 * mode 5: deadlock-real — 真死锁（Ctrl-C 终止）
 * ============================================================ */

static void *worker_deadlock_real(void *arg) {
    int id = (int)(intptr_t)arg;
    if(id==0){
        pthread_mutex_lock(&mtx_a);
        usleep(100000);
        pthread_mutex_lock(&mtx_b);
        printf("[A] got both\n");
        pthread_mutex_unlock(&mtx_b);
        pthread_mutex_unlock(&mtx_a);
    }else{
        pthread_mutex_lock(&mtx_b);
        usleep(100000);
        pthread_mutex_lock(&mtx_a);
        printf("[B] got both\n");
        pthread_mutex_unlock(&mtx_a);
        pthread_mutex_unlock(&mtx_b);
    }
    return NULL;
}

/* ============================================================
 * main — argv[1] 派发
 * ============================================================ */

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr,
                "Usage: %s {race|mutex|once|deadlock|deadlock-real}\n",
                argv[0]);
        return 1;
    }

    pthread_t tids[N_THREADS];

    /* ---------- mode=race ---------- */
    if (strcmp(argv[1], "race") == 0) {
        printf("=== mode=race (无锁, 预期 < %d) ===\n", COUNTER_EXPECTED);
        for(int i=0;i<N_THREADS;i++){
            pthread_create(&tids[i],NULL,inc_race,NULL);
        }
        for(int i=0;i<N_THREADS;i++){
            pthread_join(tids[i],NULL);
        }
        printf("Final counter = %d (Expected %d)\n",counter,COUNTER_EXPECTED);
    }
    /* ---------- mode=mutex ---------- */
    else if (strcmp(argv[1], "mutex") == 0) {
        printf("=== mode=mutex (加锁, 预期 = %d) ===\n", COUNTER_EXPECTED);
        for(int i=0;i<N_THREADS;i++){
            pthread_create(&tids[i],NULL,inc_mutex,NULL);
        }
        for(int i=0;i<N_THREADS;i++){
            pthread_join(tids[i],NULL);
        }
        printf("Final counter = %d (Expected %d)\n",counter,COUNTER_EXPECTED);
    }
    /* ---------- mode=once ---------- */
    else if (strcmp(argv[1], "once") == 0) {
        printf("=== mode=once (pthread_once 一次性初始化) ===\n");
        for(int i=0;i<N_THREADS;i++){
            pthread_create(&tids[i],NULL,worker_once,NULL);
        }
        for(int i=0;i<N_THREADS;i++){
            pthread_join(tids[i],NULL);
        }
        printf("Final g_once_inited = %d (Expected %d)\n",g_once_inited,N_THREADS);
    }
    /* ---------- mode=deadlock ---------- */
    else if (strcmp(argv[1], "deadlock") == 0) {
        printf("=== mode=deadlock (trylock 兜底, 不会真死) ===\n");
        pthread_create(&tids[0],NULL,worker_deadlock,(void*)(intptr_t)0);
        pthread_create(&tids[1],NULL,worker_deadlock,(void*)(intptr_t)1);

        pthread_join(tids[0],NULL);
        pthread_join(tids[1],NULL);

        printf("Both done safely.\n");
    }
    /* ---------- mode=deadlock-real ---------- */
    else if (strcmp(argv[1], "deadlock-real") == 0) {
        printf("=== mode=deadlock-real (真死锁, Ctrl-C 终止) ===\n");
        fflush(stdout);
        pthread_create(&tids[0],NULL,worker_deadlock_real,(void*)(intptr_t)0);
        pthread_create(&tids[1],NULL,worker_deadlock_real,(void*)(intptr_t)1);

        pthread_join(tids[0],NULL);
        pthread_join(tids[1],NULL);

        printf("You will never see this.\n");
    }
    else {
        fprintf(stderr, "Unknown mode: %s\n", argv[1]);
        return 1;
    }

    return 0;
}