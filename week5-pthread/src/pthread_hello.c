/*
 * pthread_hello.c — pthread 生命周期 + 参数传递 + 退出码
 *
 * Day 1 目标：演示 pthread_create / pthread_join / pthread_detach / pthread_exit +
 *   参数传递陷阱（&i）+ 退出码获取。
 *
 * 设计（按 Day 1 拍板的方案）：
 *   - 5 线程（3 joinable + 2 detached）
 *   - 通用 worker + 行为参数（worker_arg_t）
 *   - 故意演示 "&i 陷阱"（所有线程拿到同一个 i 末值）
 *   - pthread_exit 传 sleep 秒数当退出码，join 时还原
 *
 * 关键 API：
 *   pthread_create(&tid, NULL, worker, arg)  创建线程
 *   pthread_join(tid, &retval)              阻塞等线程退出 + 取退出码
 *   pthread_detach(tid)                     让线程自销（main 不再回收）
 *   pthread_exit((void*)retval)             线程主动退出 + 返回值
 *   pthread_self()                          取自己的 TID（pthread_t 类型）
 *
 * 易踩坑：
 *   - 编译必须 -pthread（CMakeLists 已配 find_package(Threads) + Threads::Threads）
 *   - 传 &loop_var 陷阱：所有线程拿到同一个值（循环结束后的末值）
 *   - worker 里 return NULL 不能传退出码；必须 pthread_exit
 *   - detached 线程 main 退出时被强杀，printf 可能丢 → fflush 兜底
 *   - pthread_t 不能直接 printf，要 %lu 或用 pthread_self() 强转 long
 *
 * 参考 man page：
 *   man 3 pthread_create
 *   man 3 pthread_join
 *   man 3 pthread_detach
 *   man 3 pthread_exit
 *
 * 编译：cmake --build build
 * 测试：./build/pthread_hello
 *
 * 调试：
 *   strace -f -e trace=clone,futex,exit_group,set_robust_list -tt ./build/pthread_hello
 *   top -H -p $(pgrep pthread_hello)
 *   cat /proc/$(pgrep pthread_hello)/status | grep Threads
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <stdint.h>   // intptr_t

#define N_THREADS 5
#define TRAP_THREAD 3

/* ============================================================
 * Part A: worker 参数结构 + 通用 worker 函数
 * ============================================================ */

typedef struct {
    int sleep_sec;
    char *name;
    int behavior_id;
    int need_free;
} worker_arg_t;

static void *trap_worker(void *arg) {
    // int my_id=(int)(intptr_t)arg;
    int *p =(int *)(intptr_t)arg;
    sleep(2);
    // printf("[Trap] thread id = %d (期望 0/1/2 各自不同)\n", my_id);
    printf("[Trap]got value = %d \n",*p);
    return NULL;   
}
// 通用 worker：所有线程都跑这个函数
static void *worker(void *arg) {
    // 1. 强转参数
    worker_arg_t *wa = (worker_arg_t *)arg;

    // 2. 打印开始信息
    // 注意：如果 wa 指向的是 main 的局部变量(loop_var)，这里可能会读到被篡改的数据
    printf("[%s] starting, TID = %lu, behavior_id = %d\n", 
           wa->name, (unsigned long)pthread_self(), wa->behavior_id);

    // 3. 模拟工作耗时
    sleep(wa->sleep_sec);

    // 4. 打印完成信息
    printf("[%s] done after %d sec\n", wa->name, wa->sleep_sec);

    int ret_code = wa->sleep_sec;

    // 安全清理逻辑
    if (wa->need_free) {
        if (wa->name) free(wa->name); // 如果 name 也是 malloc 的
        free(wa);                     // 释放结构体本身
    }
    // 5. 退出并返回秒数作为退出码
    pthread_exit((void *)(intptr_t)(ret_code));
}

/* ============================================================
 * Part B: main
 * ============================================================ */

int main(int argc, char **argv)
{
    (void)argc; (void)argv;

    pthread_t tids[N_THREADS];
    pthread_t trap_tids[TRAP_THREAD];

    printf("=== Starting Threads ===\n");
    int shared_i=0;
    for(int i=0;i<3;i++){
        shared_i=i;
        // pthread_create(&trap_tids[i], NULL, trap_worker, (void *)(intptr_t)i);
        pthread_create(&trap_tids[i], NULL, trap_worker, (void*)&shared_i);
    }
    /* ---------- Part B.1: 创建 5 个线程 ---------- */
    for (int i = 0; i < N_THREADS; i++) {
            
        worker_arg_t *wa = (worker_arg_t *)malloc(sizeof(*wa));
        if (!wa) { perror("malloc"); exit(1); }

        wa->sleep_sec = i + 1;
        
        // 修正 sprintf 用法，使用 snprintf 更安全
        wa->name = (char*)malloc(32);
        if(wa->name) snprintf(wa->name, 32, "Worker-%d", i);
        else wa->name = "Unknown";

        wa->behavior_id = i;
        wa->need_free = 1;
        pthread_create(&tids[i], NULL, worker, wa);
    }

    /* ---------- Part B.2: 设置 Detach ---------- */
    // 后两个线程设为 detached，主线程不等待它们
    for (int i = 3; i < N_THREADS; i++) {
        pthread_detach(tids[i]);
    }

    /* ---------- Part B.3: Join 前 3 个线程 ---------- */
    for (int i = 0; i < 3; i++) {
        void *retval = NULL;
        pthread_join(tids[i], &retval);
        
        int exit_sec = (int)(intptr_t)retval;
        printf("[Main] Thread %d joined, exit_code=%d\n", i, exit_sec);
    }
    for(int i=0;i<3;i++){
        pthread_join(trap_tids[i], NULL);
    }

    /* ---------- Part B.4: 兜底退出 ---------- */
    printf("[Main] Joins done. Exiting...\n");
    fflush(stdout); 
    
    // 给 detached 线程一点时间跑完，避免进程直接退出导致输出丢失
    sleep(2); 
    
    return 0;
}