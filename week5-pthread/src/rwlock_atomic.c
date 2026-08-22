/*
 * rwlock_atomic.c — pthread_rwlock + pthread_spinlock + <stdatomic.h>
 *
 * Day 3 目标：3 种高级同步原语 + 性能对比（chrono 计时）。
 *
 * 4 个 mode：
 *   - rwlock: 5 读者 + 1 写者，读可并发，chrono 对比 mutex
 *   - spinlock: 短临界区 + chrono 对比 mutex
 *   - atomic: atomic_int counter + chrono 对比 mutex / spinlock
 *   - all: 一次性跑 3 种 + 输出性能对比表
 *
 * 关键 API：
 *   pthread_rwlock_init(&rw, NULL)
 *   pthread_rwlock_rdlock(&rw)     读锁（可并发）
 *   pthread_rwlock_wrlock(&rw)     写锁（独占）
 *   pthread_rwlock_unlock(&rw)     释放（不论读锁还是写锁）
 *
 *   pthread_spin_init(&sp, PTHREAD_PROCESS_PRIVATE)
 *   pthread_spin_lock(&sp)         自旋等（不睡眠）
 *   pthread_spin_unlock(&sp)
 *
 *   #include <stdatomic.h>
 *   atomic_int counter = 0;
 *   atomic_fetch_add(&counter, 1)   原子 +1，返回旧值
 *   atomic_load(&counter)           原子读
 *   atomic_store(&counter, val)     原子写
 *
 * 易踩坑：
 *   - 编译必须 -pthread
 *   - pthread_spinlock 在 Linux glibc 有，musl / macOS 可能没有
 *   - pthread_spin_lock **不能持锁调阻塞 syscall**（会浪费 CPU）
 *   - rwlock 在写多读少时**比 mutex 更慢**（rwlock 实现复杂）
 *   - atomic 只对"单变量简单操作"原子；复合操作不原子
 *   - chrono 用 steady_clock，不用 system_clock（受系统时间影响）
 *
 * 编译（tsan 模式，验证 atomic / rwlock 的 happens-before）：
 *   cmake -B build -S week5-pthread -DENABLE_TSAN=ON
 *   cmake --build build
 *
 * 测试：
 *   ./build/rwlock_atomic rwlock      # chrono 对比 mutex
 *   ./build/rwlock_atomic spinlock    # chrono 对比 mutex
 *   ./build/rwlock_atomic atomic      # chrono 对比 mutex / spinlock
 *   ./build/rwlock_atomic all         # 跑全 + 输出对比表
 *
 * 参考 man page：
 *   man 3 pthread_rwlock
 *   man 3 pthread_spinlock
 *   https://en.cppreference.com/w/c/atomic
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdint.h>
#include <stdatomic.h>     // C11 原子操作
#include <time.h>          // clock_gettime 用于 chrono 替代
#include <unistd.h>

/* ============================================================
 * chrono 简易版（用 clock_gettime(CLOCK_MONOTONIC) 替代 C++ chrono）
 * ============================================================ */
struct timespec ts_now(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts;
}

static double ts_diff_sec(struct timespec t1,struct timespec t2){
    return (t2.tv_sec-t1.tv_sec)+(t2.tv_nsec-t1.tv_nsec)/1e9;
}

/* ============================================================
 * 全局共享资源
 * ============================================================ */

#define N_READERS     5
#define N_ITERS       10000

//全局变量
static long counter_mutex =0;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static long counter_rwlock = 0;
static pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
static long counter_spin = 0;
static pthread_spinlock_t sp ;//静态初始化用 PTHREAD_SPINKLOCK_INITIALIZER。不存在，必须pthread_spin_init


static atomic_long counter_atomic = 0;

/* ============================================================
 * mode 1: rwlock — 5 读者 + 1 写者
 * ============================================================ */

// 读者 worker：每个读者读 counter_rwlock 一次，验证它能被并发持读锁
static void *reader_worker(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_rwlock_rdlock(&rw);
        long val = counter_rwlock;
        (void)val;
        pthread_rwlock_unlock(&rw);
    }
    return NULL;
}

// 写者 worker：1 个写者，每轮写一次
static void *writer_worker(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_rwlock_wrlock(&rw);
        counter_rwlock++;
        pthread_rwlock_unlock(&rw);
    }
    return NULL;
}

// 同样的代码但用 mutex（用于对比 rwlock）
static void *reader_worker_mutex(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_mutex_lock(&mtx);
        long val = counter_mutex;
        (void)val;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}

static void *writer_worker_mutex(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS;i++){
        pthread_mutex_lock(&mtx);
        counter_mutex++;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}

// 运行 rwlock 和 mutex 的 worker，返回耗时秒数
static double bench_rwlock(int use_mutex) {
    struct timespec t1 = ts_now();
    pthread_t tids[N_READERS+1];
    for(int i=0;i<N_READERS;i++)
        pthread_create(&tids[i],NULL,use_mutex?reader_worker_mutex:reader_worker,NULL);//创建N_READERS 读者
    
    pthread_create(&tids[N_READERS],NULL,use_mutex?writer_worker_mutex:writer_worker,NULL);//创建1 写者
    
    for(int i=0;i<N_READERS+1;i++)
        pthread_join(tids[i],NULL);
    
    struct timespec t2 = ts_now();
    return ts_diff_sec(t1,t2);
}

/* ============================================================
 * mode 2: spinlock — 短临界区
 * ============================================================ */

// 临界区只有 counter_spin++，极短
static void *inc_spin(void *arg) {
    (void)arg;
    for(int i=0;i<N_ITERS*10;i++){
        pthread_spin_lock(&sp);
        counter_spin++;
        pthread_spin_unlock(&sp);
    }
    return NULL;
}

// mutex 版本（对比）
static void *inc_mutex_short(void *arg) {
    (void)arg;
    for (int i = 0; i < N_ITERS * 10; i++) {
        pthread_mutex_lock(&mtx);
        counter_mutex++;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}
//运行spinlock 和 mutex 的 worker，返回耗时秒数
static double bench_spinlock(void) {
    struct timespec t1=ts_now();
    pthread_spin_init(&sp,PTHREAD_PROCESS_PRIVATE);
    pthread_t tids[N_READERS];
    for(int i=0;i<N_READERS;i++)
        pthread_create(&tids[i],NULL,inc_spin,NULL);
    
    for(int i=0;i<N_READERS;i++)
        pthread_join(tids[i],NULL);
    // pthread_t tids;
    // pthread_create(&tids, NULL, inc_spin, NULL);
    // pthread_join(tids, NULL);

    pthread_spin_destroy(&sp);
    struct timespec t2=ts_now();
    return ts_diff_sec(t1,t2);
}

static double bench_mutex_short(void) {
    struct timespec t1=ts_now();
    // pthread_mutex_init(&mtx, NULL);
    pthread_t tids[N_READERS];
    for(int i=0;i<N_READERS;i++)
        pthread_create(&tids[i],NULL,inc_mutex_short,NULL);
    
    for(int i=0;i<N_READERS;i++)
        pthread_join(tids[i],NULL);
    
    pthread_mutex_destroy(&mtx);
    struct timespec t2=ts_now();
    return ts_diff_sec(t1,t2);
}

    /* ============================================================
    * mode 3: atomic — lock-free counter
    * ============================================================ */

    // lock-free counter
    static void *inc_atomic(void *arg) {
        (void)arg;
        for(int i=0; i < N_ITERS * 10; i++){
            // 使用 memory_order_relaxed 提升性能，因为这里只是单纯计数，不需要严格的同步顺序,单纯 counter 累加，不需要 happens-before顺序
            atomic_fetch_add_explicit(&counter_atomic, 1, memory_order_relaxed);
        }
        return NULL;
    }

    static double bench_atomic(void) {
        struct timespec t1 = ts_now();
        
        // atomic_init(&counter_atomic, 0);

        pthread_t tids[N_READERS];

        for(int i = 0; i < N_READERS; i++) {
            pthread_create(&tids[i], NULL, inc_atomic, NULL);
        }

        for(int i = 0; i < N_READERS; i++) {
            pthread_join(tids[i], NULL);
        }
        
        struct timespec t2 = ts_now();

        return ts_diff_sec(t1, t2);
    }

/* ============================================================
 * mode 4: all — 一次性跑 3 种，输出对比表
 * ============================================================ */

static void run_all(void) {
    printf("============================================================\n");
    printf(" Performance comparison (smaller is better)\n");
    printf("============================================================\n");
    
    double t_rwlock = bench_rwlock(0);     // rwlock 版本
    double t_mutex  = bench_rwlock(1);     // 同样代码换 mutex
    double t_spin   = bench_spinlock();
    double t_mtx_s  = bench_mutex_short();
    double t_atomic = bench_atomic();
    
    printf("| Lock type          | Time (sec) | Notes            |\n");
    printf("|--------------------|------------|------------------|\n");
    printf("| rwlock (5R+1W)     | %8.3f   | 读可并发         |\n", t_rwlock);
    printf("| mutex  (5R+1W)     | %8.3f   | 全串行           |\n", t_mutex);
    printf("| spinlock (短临界区)| %8.3f   | 持锁极短         |\n", t_spin);
    printf("| mutex  (短临界区)  | %8.3f   |                  |\n", t_mtx_s);
    printf("| atomic_long        | %8.3f   | lock-free        |\n", t_atomic);
}

/* ============================================================
 * main — argv[1] 派发
 * ============================================================ */

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s {rwlock|spinlock|atomic|all}\n", argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "rwlock") == 0) {
        printf("=== mode=rwlock (5R+1W) ===\n");
        double t_rwlock = bench_rwlock(0);
        double t_mutex  = bench_rwlock(1);
        printf("rwlock time: %.3f sec\n", t_rwlock);
        printf("mutex  time: %.3f sec\n", t_mutex);
    }
    else if (strcmp(argv[1], "spinlock") == 0) {
        printf("=== mode=spinlock (短临界区) ===\n");
        double t_spin  = bench_spinlock();
        double t_mtx_s = bench_mutex_short();
        printf("spinlock time: %.3f sec\n", t_spin);
        printf("mutex    time: %.3f sec\n", t_mtx_s);
    }
    else if (strcmp(argv[1], "atomic") == 0) {
        printf("=== mode=atomic (lock-free counter) ===\n");
        double t_atomic = bench_atomic();
        double t_spin   = bench_spinlock();
        double t_mtx_s  = bench_mutex_short();
        
        printf("atomic   time: %.3f sec\n", t_atomic);
        printf("spinlock time: %.3f sec\n", t_spin);
        printf("mutex    time: %.3f sec\n", t_mtx_s);
    }
    else if (strcmp(argv[1], "all") == 0) {
        run_all();
    }
    else {
        fprintf(stderr, "Unknown mode: %s\n", argv[1]);
        return 1;
    }

    return 0;
}
