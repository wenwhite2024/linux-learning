/*
 * pthread_ipc_bridge.c — pthread + IPC 跨进程 ring buffer
 *
 * Day 5 目标（综合）：把 Day 1-4 的 pthread + Week 4 的 mmap 串成跨进程 ring buffer。
 *
 * 3 个 mode：
 *   - writer: 主进程，模拟 sensor reader 写采样
 *   - reader: 独立进程，模拟 aggregator 读并打印
 *   - cleanup: 清 /dev/shm 残留
 *
 * 关键 API（Day 5 新学）：
 *   pthread_mutexattr_t ma;
 *   pthread_mutexattr_init(&ma);
 *   pthread_mutexattr_setpshared(&ma, PTHREAD_PROCESS_SHARED);
 *   pthread_mutexattr_setrobust(&ma, PTHREAD_MUTEX_ROBUST);
 *   pthread_mutex_init(&mtx, &ma);
 *   pthread_mutexattr_destroy(&ma);
 *
 *   pthread_condattr_t ca;
 *   pthread_condattr_init(&ca);
 *   pthread_condattr_setpshared(&ca, PTHREAD_PROCESS_SHARED);
 *   pthread_cond_init(&cond, &ca);
 *   pthread_condattr_destroy(&ca);
 *
 *   int rc = pthread_mutex_lock(&mtx);
 *   if (rc == EOWNERDEAD) {
 *       pthread_mutex_consistent(&mtx);   // 接管之前死掉的进程持有的 mutex
 *   }
 *
 * 跨进程共享内存：
 *   shm_open("/week5_bridge", O_CREAT|O_RDWR, 0666)
 *   ftruncate(fd, sizeof(shared_ring_t))
 *   mmap(NULL, sizeof(...), PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)
 *
 * 易踩坑：
 *   - pthread_mutex/condvar **必须** pthread_*attr_setpshared(PROCESS_SHARED)
 *     否则不同进程看不到同一把锁
 *   - 跨进程 mutex 必须 ROBUST，否则 owner 进程崩溃后 mutex 永久死锁
 *   - writer 只初始化一次（reader 启动时假定 writer 已初始化过）
 *   - reader 的 SIGINT handler 必须 sem_close + cleanup（否则 mutex 状态残留）
 *   - tsan 检测不到跨进程 happens-before
 *
 * 编译（必须 -lrt）：
 *   cmake -B build -S week5-pthread
 *   cmake --build build
 *
 * 测试：
 *   # 终端 A：
 *   ./build/pthread_ipc_bridge writer
 *
 *   # 终端 B：
 *   ./build/pthread_ipc_bridge reader
 *
 *   # Ctrl-C 退出后清理：
 *   ./build/pthread_ipc_bridge cleanup
 *
 * 参考 man page：
 *   man 3 pthread_mutexattr_setpshared
 *   man 3 pthread_mutexattr_setrobust
 *   man 3 pthread_mutex_consistent
 *   man 3 pthread_condattr_setpshared
 *   man 3 shm_open
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>

/* ============================================================
===  配置常量
============================================================ */

#define SHM_NAME "/week5_bridge"
#define SEM_NAME "/week5_bridge_sem" //用于扩展
#define CAP 16
#define N_MESSAGES 100
#define MAGIC 0x12345678

typedef struct {
    int seq;
    float temp;
    long ts;
}sample_t;

typedef struct{
    sample_t buf[CAP];
    int head;
    int tail;
    int count;
    int magic; //验证magic

    pthread_mutex_t mtx;
    pthread_cond_t not_full;
    pthread_cond_t not_empty;
}shared_ring_t;

/* ============================================================
===  全局：让 SIGINT handler 能 cleanup
============================================================ */

static shared_ring_t *g_ring = NULL;
static int g_shm_fd = -1;

static void cleanup_on_exit(void){
    if(g_ring&&g_ring!=MAP_FAILED){
        munmap(g_ring,sizeof(*g_ring));
        g_ring=NULL;
    }
    if(g_shm_fd>=0){
        close(g_shm_fd);
        g_shm_fd=-1;
    }
}

//SIGINT handler :writer 退出时做完整cleanup(unlink_shm)
static void on_sigint_writer(int sig){
    (void)sig;
    shm_unlink(SHM_NAME);
    cleanup_on_exit();
    const char msg[]="[Writer]SIGINT caught,exited(unlinked shm)\n";
    write(STDOUT_FILENO,msg,sizeof(msg)-1);
    _exit(0);
}
//SIGINT handler :reader 退出时只清理自己的mmap,
static void on_sigint_reader(int sig){
    (void)sig;
    cleanup_on_exit();
    const char msg[]="[Reader]SIGINT caught,exited\n";
    write(STDOUT_FILENO,msg,sizeof(msg)-1);
    _exit(0);
}

/* ============================================================
===  共享 ring buffer 初始化（writer 调用，reader 只 attach）
============================================================ */

static int shared_ring_init_new(shared_ring_t *r) {

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setpshared(&ma,PTHREAD_PROCESS_SHARED);
    pthread_mutexattr_setrobust(&ma,PTHREAD_MUTEX_ROBUST);
    int rc = pthread_mutex_init(&r->mtx,&ma);
    pthread_mutexattr_destroy(&ma);
    if(rc!=0){
        fprintf(stderr,"mutex_init: %s\n",strerror(rc));
        return -1;
    }

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setpshared(&ca,PTHREAD_PROCESS_SHARED);
    rc = pthread_cond_init(&r->not_full,&ca);
    rc = pthread_cond_init(&r->not_empty,&ca);
    pthread_condattr_destroy(&ca);

    r->head = r->tail= r->count =0;
    r->magic = MAGIC;
    return 0;
}

/* ============================================================
===  Robust mutex 安全 lock（处理 EOWNERDEAD）
============================================================ */

static int safe_mutex_lock(pthread_mutex_t *mtx) {
    int rc = pthread_mutex_lock(mtx);
    if(rc == EOWNERDEAD){
        pthread_mutex_consistent(mtx);
        printf("[Bridge] recovered from dead owner\n");
    }else if(rc!=0){
        fprintf(stderr,"mutex_lock: %s\n",strerror(rc));
    }
    return 0;
}

/* ============================================================
===  Mode 1: writer — 主进程，模拟 reader 写采样
============================================================ */

static void run_writer(void) {
    printf("[Writer] starting, PID = %d\n", getpid());

    signal(SIGINT, on_sigint_writer);  // Ctrl-C 时清理
    //1.创建共享内存
    g_shm_fd = shm_open(SHM_NAME,O_RDWR|O_CREAT,0666);
    if(g_shm_fd<0){
        perror("shm_open");
        exit(1);
    }
    //2.设置大小
    if(ftruncate(g_shm_fd,sizeof(shared_ring_t))==-1){
        perror("ftruncate");
        exit(1);
    }
    //3.映射到内存
    g_ring = mmap(NULL,sizeof(shared_ring_t),PROT_READ|PROT_WRITE,MAP_SHARED,g_shm_fd,0);
    if(g_ring==MAP_FAILED){
        perror("mmap");
        exit(1);
    }
    //4.初始化同步原语
    if(shared_ring_init_new(g_ring)==-1){
        exit(1);
    }

    printf("[Writer] Shared memory ready.Producing %d messages...\n",N_MESSAGES);

    //5.生产循环
    for(int i=0;i<N_MESSAGES;i++){
        sample_t s = {
            .seq =i,
            .temp = 20.0f+i/10.0f,
            .ts = time(NULL)
        };
        safe_mutex_lock(&g_ring->mtx);
        //等待缓冲区空位
        while(g_ring->count==CAP){
            pthread_cond_wait(&g_ring->not_full,&g_ring->mtx);
        }
        //写入数据
        g_ring->buf[g_ring->head]=s;
        g_ring->head = (g_ring->head+1)%CAP;
        g_ring->count++;

        printf("[Writer] Produced seq = %d\n",s.seq);

        //通知消费者
        pthread_cond_signal(&g_ring->not_empty);
        pthread_mutex_unlock(&g_ring->mtx);

        usleep(500000);//模拟耗时操作，睡0.5s
    }

    //2.发送Sentinel:seq=-1
    printf("[Writer] All data sent. Sending sentinel (-1) to notify reader...\n");
    sample_t poison_pill = { .seq = -1, .temp = 0.0f, .ts = time(NULL) };

    safe_mutex_lock(&g_ring->mtx);
    while(g_ring->count==CAP){
        pthread_cond_wait(&g_ring->not_full,&g_ring->mtx);
    }
    g_ring->buf[g_ring->head]=poison_pill;
    g_ring->head = (g_ring->head+1)%CAP;
    g_ring->count++;
    pthread_cond_signal(&g_ring->not_empty);
    pthread_mutex_unlock(&g_ring->mtx);

    //正常退出
    shm_unlink(SHM_NAME);
    cleanup_on_exit();
    printf("[Writer] exited\n");
    return;
}

/* ============================================================
===  Mode 2: reader — 独立进程，模拟 aggregator 读并打印
============================================================ */

static void run_reader(void) {
    printf("[Reader] starting, PID = %d\n", getpid());

    signal(SIGINT, on_sigint_reader);  // Ctrl-C 时只退出，不 unlink

    //1.打开已有的共享内存对象
    int fd = shm_open(SHM_NAME,O_RDWR,0);
    g_shm_fd = fd;
    if(fd<0){
        perror("[Reader]shm_open");
        exit(1);
    }
    //2.映射到内存
    g_ring = mmap(NULL,sizeof(shared_ring_t),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(g_ring==MAP_FAILED){
        perror("[Reader]mmap");
        close(fd);
        exit(1);
    }
    //3.检查magic
    if(g_ring->magic!=MAGIC){
        fprintf(stderr,"[Reader] magic mismatch\n");
        close(fd);
        munmap(g_ring,sizeof(*g_ring));
        g_ring=NULL;
        exit(1);
    }

    printf("[Reader] Shared memory ready.Consuming messages...\n");
    int running = 1;

    //4.消费循环
    while(running){
        safe_mutex_lock(&g_ring->mtx);//安全加锁

        while(g_ring->count ==0){
            pthread_cond_wait(&g_ring->not_empty,&g_ring->mtx);
        }
        //临界区开始：读取数据并更新状态
        sample_t s =g_ring->buf[g_ring->tail];
        g_ring->tail = (g_ring->tail+1)%CAP;
        g_ring->count--;

        pthread_cond_signal(&g_ring->not_full);//通知writer已有空位
        pthread_mutex_unlock(&g_ring->mtx);//解锁
        if(s.seq==-1){
            printf("[Reader] got sentinel, exiting...");
            running=0;
        }else{
            printf("[Reader] got seq = %d,temp = %.1f,ts = %ld\n",s.seq,s.temp,s.ts);
        }
    }
    cleanup_on_exit();
}

/* ============================================================
===  Mode 3: cleanup — 清残留
============================================================ */

static void run_cleanup(void) {
    printf("[Cleanup] removing %s\n", SHM_NAME);
    shm_unlink(SHM_NAME);
    printf("[Cleanup] done\n");
}

/* ============================================================
===  main — argv[1] 派发
============================================================ */

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr,
                "Usage: %s {writer|reader|cleanup}\n", argv[0]);
        return 1;
    }

    if      (strcmp(argv[1], "writer") == 0)  run_writer();
    else if (strcmp(argv[1], "reader") == 0)  run_reader();
    else if (strcmp(argv[1], "cleanup") == 0) run_cleanup();
    else {
        fprintf(stderr, "Unknown mode: %s\n", argv[1]);
        return 1;
    }

    return 0;
}