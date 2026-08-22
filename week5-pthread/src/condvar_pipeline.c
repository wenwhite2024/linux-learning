/*
 * condvar_pipeline.c — 条件变量 + 环形缓冲 + 生产者消费者
 *
 * Day 4 目标：
 *   - mode=spsc: 1P + 1C，演示 ring buffer + condvar 基本工作
 *   - mode=lost-wakeup: 1P + 2C（broadcast + while A vs if B），演示丢消息
 *   - mode=spmc: 1P + 3C，演示 broadcast 惊群
 *   - mode=all: 跑全 + 输出 lost-wakeup 实际损失消息数
 *
 * 关键 API：
 *   pthread_cond_wait(&cond, &mtx)
 *       原子地释放 mtx + 阻塞，被 signal 唤醒后自动重新拿 mtx
 *   pthread_cond_signal(&cond)
 *       唤醒一个等待者
 *   pthread_cond_broadcast(&cond)
 *       唤醒所有等待者（惊群现象）
 *
 * 易踩坑：
 *   - pthread_cond_wait **必须放在 while 循环里**（不是 if）——伪唤醒 + 多消费者竞争
 *   - signal 方向：producer 发 not_empty，consumer 发 not_full
 *   - cond_wait 返回时 mtx 已重新拿住，但**条件可能仍不成立**（其他消费者抢走）
 *   - lost-wakeup 是 tsan 检测不到的 bug（race 在逻辑层而非内存层）
 *   - pthread_cond_broadcast 多消费者场景用，单消费者用 signal（避免惊群）
 *
 * 编译（tsan 模式）：
 *   cmake -B build -S week5-pthread -DENABLE_TSAN=ON
 *   cmake --build build
 *
 * 测试：
 *   ./build/condvar_pipeline spsc          # 1P+1C，验证 ring buffer 同步
 *   ./build/condvar_pipeline lost-wakeup   # broadcast + while vs if 对比
 *   ./build/condvar_pipeline spmc          # 1P+3C，broadcast 惊群
 *   ./build/condvar_pipeline all           # 跑全
 *
 * 参考 man page：
 *   man 3 pthread_cond_wait
 *   man 3 pthread_cond_signal
 *   man 3 pthread_cond_broadcast
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdint.h>
#include <unistd.h>
#include <time.h>

/* ============================================================
 * 数据类型 + Ring buffer 结构
 * ============================================================ */

#define CAP          16      // 环形缓冲容量
#define N_MESSAGES   1000    // producer 要发的总消息数
#define N_CONSUMERS  3       // spmc 模式消费者数量

// 模拟业务逻辑中的数据传递，防止编译器优化
typedef struct {
    int   seq;
    float temp;
    long  ts;
} sample_t;

typedef struct {
    sample_t buf[CAP];
    int head;       // 下一个写位置
    int tail;       // 下一个读位置
    int count;      // 当前元素数（满/空判定用）
    pthread_mutex_t mtx;
    pthread_cond_t  not_full;
    pthread_cond_t  not_empty;
} ring_t;

/* 参数结构：避免之前硬编码 N_MESSAGES / N_CONSUMERS 导致的死锁 bug */
typedef struct {
    ring_t *ring;
    int     total;   // producer: 总共发多少条
} producer_arg_t;

typedef struct {
    ring_t *ring;
    int     target;  // consumer: 收多少条就退出
} consumer_arg_t;

static void ring_init(ring_t *r) {
    r->head = r->tail = r->count = 0;
    pthread_mutex_init(&r->mtx, NULL);
    pthread_cond_init(&r->not_full, NULL);
    pthread_cond_init(&r->not_empty, NULL);
}

static void ring_destroy(ring_t *r) {
    pthread_mutex_destroy(&r->mtx);
    pthread_cond_destroy(&r->not_full);
    pthread_cond_destroy(&r->not_empty);
}

/* ============================================================
 * Producer + Consumer 通用版本
 * ============================================================ */

// Producer（signal 版本）：每发 1 条唤醒 1 个 consumer（spsc 用）
static void *producer_fn(void *arg) {
    producer_arg_t *pa = (producer_arg_t *)arg;
    ring_t *r = pa->ring;
    for (int i = 0; i < pa->total; i++) {
        sample_t s = {
            .seq = i,
            .temp = 20.0f + (float)i / 100.0f,
            .ts = (long)time(NULL),
        };
        pthread_mutex_lock(&r->mtx);
        while (r->count == CAP) {
            pthread_cond_wait(&r->not_full, &r->mtx);
        }
        r->buf[r->head] = s;
        r->head = (r->head + 1) % CAP;
        r->count++;
        pthread_cond_signal(&r->not_empty);
        pthread_mutex_unlock(&r->mtx);
    }
    return NULL;
}

// Producer（broadcast 版本）：每发 1 条唤醒所有 consumer（spmc / lost-wakeup 用）
static void *producer_broadcast_fn(void *arg) {
    producer_arg_t *pa = (producer_arg_t *)arg;
    ring_t *r = pa->ring;
    for (int i = 0; i < pa->total; i++) {
        sample_t s = {
            .seq = i,
            .temp = 20.0f + (float)i / 100.0f,
            .ts = (long)time(NULL),
        };
        pthread_mutex_lock(&r->mtx);
        while (r->count == CAP) {
            pthread_cond_wait(&r->not_full, &r->mtx);
        }
        r->buf[r->head] = s;
        r->head = (r->head + 1) % CAP;
        r->count++;
        pthread_cond_broadcast(&r->not_empty);
        pthread_mutex_unlock(&r->mtx);
    }
    return NULL;
}

// Consumer（while 版，正确）：必须 while 重检 count == 0
static void *consumer_while_fn(void *arg) {
    consumer_arg_t *ca = (consumer_arg_t *)arg;
    ring_t *r = ca->ring;
    int target = ca->target;
    int received = 0;

    while (received < target) {
        pthread_mutex_lock(&r->mtx);
        while (r->count == 0) {                    // ← 必须 while
            pthread_cond_wait(&r->not_empty, &r->mtx);
        }
        sample_t s = r->buf[r->tail];
        (void)s;
        r->tail = (r->tail + 1) % CAP;
        r->count--;
        received++;
        pthread_cond_signal(&r->not_full);
        pthread_mutex_unlock(&r->mtx);
    }
    return (void *)(intptr_t)received;
}

// Consumer（if 版，错误）：lost-wakeup 演示用
static void *consumer_if_fn(void *arg) {
    consumer_arg_t *ca = (consumer_arg_t *)arg;
    ring_t *r = ca->ring;
    int target = ca->target;
    int received = 0;

    while (received < target) {
        pthread_mutex_lock(&r->mtx);
        if (r->count == 0) {                       
            pthread_cond_wait(&r->not_empty, &r->mtx);
        }        
        sample_t s = r->buf[r->tail];
        (void)s;
        r->tail = (r->tail + 1) % CAP;
        r->count--;
        received++;
        pthread_cond_signal(&r->not_full);
        pthread_mutex_unlock(&r->mtx);
    }
    return (void *)(intptr_t)received;
}

// Consumer（broadcast 版）：spmc 用，行为与 consumer_while_fn 相同
// （broadcast 在 producer 侧做；consumer 端 while 循环自然处理）
static void *consumer_broadcast_fn(void *arg) {
    consumer_arg_t *ca = (consumer_arg_t *)arg;
    ring_t *r = ca->ring;
    int target = ca->target;
    int received = 0;

    while (received < target) {
        pthread_mutex_lock(&r->mtx);
        while (r->count == 0) {
            pthread_cond_wait(&r->not_empty, &r->mtx);
        }
        sample_t s = r->buf[r->tail];
        (void)s;
        r->tail = (r->tail + 1) % CAP;
        r->count--;
        received++;
        pthread_cond_signal(&r->not_full);
        pthread_mutex_unlock(&r->mtx);
    }
    return (void *)(intptr_t)received;
}

/* ============================================================
 * mode 1: spsc — 1P + 1C
 * ============================================================ */
static void run_spsc(void) {
    printf("=== mode=spsc (1P + 1C) ===\n");
    ring_t r;
    ring_init(&r);

    producer_arg_t pa = { &r, N_MESSAGES };
    consumer_arg_t ca = { &r, N_MESSAGES };     // 收 N_MESSAGES 条

    pthread_t p_tid, c_tid;
    pthread_create(&p_tid, NULL, producer_fn, &pa);
    pthread_create(&c_tid, NULL, consumer_while_fn, &ca);
    pthread_join(p_tid, NULL);
    void *res;
    pthread_join(c_tid, &res);
    printf("consumer received %d/%d messages\n",
           (int)(intptr_t)res, N_MESSAGES);

    ring_destroy(&r);
}

/* ============================================================
 * mode 2: lost-wakeup — 1P (broadcast) + 2C (while A vs if B)
 * 设计要点：
 *   - producer 用 broadcast（每次唤醒所有 consumer）→ 制造竞争窗口
 *   - 2 个 consumer：A 用 while，B 用 if
 *   - A 抢到锁、读完、解锁后 count=0；B 进入 if 分支不重检，
 *     buf[tail] 读到错位数据 → 丢消息
 * ============================================================ */
static void run_lost_wakeup(void) {
    printf("=== mode=lost-wakeup (1P broadcast + 2C: while A vs if B) ===\n");

    int per = N_MESSAGES / 2;   // 每个 consumer 收 500 条
    int recv_while = 0, recv_if = 0;

    /* --- 第一遍：while 版（正确）--- */
    /* producer total = per，consumer target = per → 双方同步退出，无死锁 */
    {
        ring_t r;
        ring_init(&r);
        producer_arg_t pa = { &r, per };
        consumer_arg_t ca = { &r, per };

        pthread_t p_tid, c_tid;
        pthread_create(&p_tid, NULL, producer_broadcast_fn, &pa);
        pthread_create(&c_tid, NULL, consumer_while_fn, &ca);
        pthread_join(p_tid, NULL);
        void *res;
        pthread_join(c_tid, &res);
        recv_while = (int)(intptr_t)res;

        ring_destroy(&r);
    }

    /* --- 第二遍：if 版（错，启动 2 个消费者互相踩踏）--- */
    {
        ring_t r;
        ring_init(&r);
        producer_arg_t pa = { &r, N_MESSAGES }; // 注意：这里应该是总消息数 N_MESSAGES
        consumer_arg_t ca = { &r, per };        // 每个消费者收一半

        pthread_t p_tid, c1_tid, c2_tid;
        pthread_create(&p_tid, NULL, producer_broadcast_fn, &pa);
        pthread_create(&c1_tid, NULL, consumer_if_fn, &ca); // 消费者 1
        pthread_create(&c2_tid, NULL, consumer_if_fn, &ca); // 消费者 2
        
        pthread_join(p_tid, NULL);
        void *res1, *res2;
        pthread_join(c1_tid, &res1);
        pthread_join(c2_tid, &res2);
        
        // 两个消费者收到的总和
        recv_if = (int)(intptr_t)res1 + (int)(intptr_t)res2;

        ring_destroy(&r);
    }

    /* --- 打印对比 --- */
    printf("\n+----------------------+-----------+\n");
    printf("| Version              | Received  |\n");
    printf("+----------------------+-----------+\n");
    printf("| while (correct)      | %4d/%4d |\n", recv_while, per);
    printf("| if    (lost-wakeup)  | %4d/%4d |\n", recv_if, per);
    printf("+----------------------+-----------+\n");
    printf("Lost %d messages due to if version\n", per - recv_if);
}

/* ============================================================
 * mode 3: spmc — 1P (broadcast) + N_CONSUMERS
 * ============================================================ */
static void run_spmc(void) {
    printf("=== mode=spmc (1P + %dC, broadcast 惊群) ===\n", N_CONSUMERS);

    ring_t r;
    ring_init(&r);
    int per = (N_MESSAGES + N_CONSUMERS - 1) / N_CONSUMERS;   // 334（向上取整）
    int total_send = N_CONSUMERS * per;                       // 1002（确保每个 consumer 收满）

    producer_arg_t pa = { &r, total_send };
    consumer_arg_t cas[N_CONSUMERS];
    pthread_t   p_tid, c_tids[N_CONSUMERS];

    pthread_create(&p_tid, NULL, producer_broadcast_fn, &pa);
    for (int i = 0; i < N_CONSUMERS; i++) {
        cas[i].ring = &r;
        cas[i].target = per;
        pthread_create(&c_tids[i], NULL, consumer_broadcast_fn, &cas[i]);
    }

    int total = 0;
    pthread_join(p_tid, NULL);
    for (int i = 0; i < N_CONSUMERS; i++) {
        void *res;
        pthread_join(c_tids[i], &res);
        int count = (int)(intptr_t)res;
        total += count;
        printf("consumer %d received %d messages\n", i, count);
    }
    printf("total received %d/%d\n", total, total_send);

    ring_destroy(&r);
}

/* ============================================================
 * mode 4: all
 * ============================================================ */

static void run_all(void) {
    run_spsc();
    printf("\n");
    run_lost_wakeup();
    printf("\n");
    run_spmc();
}

/* ============================================================
 * main — argv[1] 派发
 * ============================================================ */

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr,
                "Usage: %s {spsc|lost-wakeup|spmc|all}\n", argv[0]);
        return 1;
    }

    if      (strcmp(argv[1], "spsc") == 0)        run_spsc();
    else if (strcmp(argv[1], "lost-wakeup") == 0) run_lost_wakeup();
    else if (strcmp(argv[1], "spmc") == 0)        run_spmc();
    else if (strcmp(argv[1], "all") == 0)         run_all();
    else {
        fprintf(stderr, "Unknown mode: %s\n", argv[1]);
        return 1;
    }

    return 0;
}