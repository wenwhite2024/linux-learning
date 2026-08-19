/*
 * mmap_share.c — 共享内存 + POSIX 信号量同步
 *
 * Day 4 目标：两个进程（fork 或两个终端）共享一段内存，POSIX sem 控制访问。
 *   writer: ./build/mmap_share writer
 *   reader: ./build/mmap_share reader
 *
 * 关键 API：
 *   shm_open(name, O_CREAT|O_RDWR, 0666)  POSIX 共享内存对象（/dev/shm/<name>）
 *   ftruncate(fd, SIZE)                     设大小
 *   mmap(NULL, SIZE, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)
 *   sem_open(name, O_CREAT, 0666, init_val)  POSIX 信号量（/dev/shm/<sem-name> 注意没有 .sem 后缀）
 *   sem_wait(sem) / sem_post(sem)            P / V 操作
 *   munmap / close / shm_unlink / sem_unlink / sem_close
 *
 * 易踩坑：
 *   - shm_open / sem_open 链接时要加 -lrt（CMakeLists 已加）
 *   - 共享内存没有原子性。两个进程写同一位置可能撕裂（除非你设计的协议避开）
 *   - shm_unlink 删的是名字，不是内存。已 mmap 的进程仍可访问
 *   - sem_unlink 之后已 sem_open 的进程仍可用，但新 open 会 ENOENT
 *   - 进程异常退出（没 unlink）会留垃圾：重启前 `rm /dev/shm/<name>`
 *
 * 参考 man page:
 *   man 3 shm_open
 *   man 2 mmap
 *   man 3 sem_open
 *   man 7 shm_overview
 *
 * 编译：cmake --build build
 * 测试（两个终端）：
 *   终端 A: ./build/mmap_share writer
 *   终端 B: ./build/mmap_share reader
 *   A 输入数字，B 同步读到并打印
 *
 * 伪代码（writer）：
 *   int fd = shm_open("/week4_share", O_CREAT|O_RDWR, 0666);
 *   ftruncate(fd, sizeof(struct shared));
 *   struct shared *s = mmap(NULL, sizeof(*s), PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
 *   sem_t *sem = sem_open("/week4_sem", O_CREAT, 0666, 1);
 *   while (scanf("%d", &s->value) == 1) {
 *       // 这里如果不用 sem，由 reader 决定何时读
 *       sleep(1);
 *   }
 *   munmap(s, sizeof(*s)); close(fd);
 *   sem_close(sem);
 *
 * 伪代码（reader）：
 *   int fd = shm_open("/week4_share", O_CREAT|O_RDWR, 0666);
 *   ftruncate(fd, sizeof(struct shared));   // 如果已存在不需要
 *   struct shared *s = mmap(...);
 *   sem_t *sem = sem_open("/week4_sem", O_CREAT, 0666, 1);
 *   int last = 0;
 *   while (1) {
 *       sem_wait(sem);
 *       if (s->value != last) { printf("got: %d\n", s->value); last = s->value; }
 *       sem_post(sem);
 *       usleep(100000);
 *   }
 *
 * 退出时清理：
 *   shm_unlink("/week4_share");
 *   sem_unlink("/week4_sem");
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <string.h>
#include <errno.h>

#define SHM_NAME    "/week4_share"
#define SEM_NAME    "/week4_sem"
#define SHM_SIZE    sizeof(struct shared_data)
#define SENTINEL    (-1)    //哨兵：读到-1,代表reader需要退出

// 共享内存中存放的数据
struct shared_data {
    int value;
};

// 健壮版sem_wait：处理被信号中断 EINTR
static int sem_wait_safe(sem_t *sem)
{
    while (sem_wait(sem) == -1) {
        if (errno != EINTR) {
            perror("sem_wait");
            return -1;
        }
    }
    return 0;
}

static void cleanup(void *addr, sem_t *sem, int do_unlink)
{
    if (addr != MAP_FAILED) {
        munmap(addr, SHM_SIZE);
    }
    if (sem != SEM_FAILED) {
        sem_close(sem);
    }
    // 只有writer执行unlink删除内核对象名称
    if (do_unlink) {
        shm_unlink(SHM_NAME);
        sem_unlink(SEM_NAME);
        printf("[Writer] IPC object unlinked\n");
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage:\n"
                        "  %s writer\n"
                        "  %s reader\n", argv[0], argv[0]);
        return 1;
    }

    int is_writer = (strcmp(argv[1], "writer") == 0);
    int fd;
    struct shared_data *shm_ptr = MAP_FAILED;
    sem_t *sem = SEM_FAILED;
    //防御性清理:启动时尝试删除残留IPC对象，防止重复启动
    if(is_writer){
        shm_unlink(SHM_NAME);
        sem_unlink(SEM_NAME);
    }

    // ===================== 1. 打开/创建共享内存 =====================
    if (is_writer) {
        fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);
    } else {
        fd = shm_open(SHM_NAME, O_RDWR, 0);
    }
    if (fd == -1) {
        perror("shm_open");
        return EXIT_FAILURE;
    }

    // 只有writer负责设置共享内存大小
    if (is_writer) {
        if (ftruncate(fd, SHM_SIZE) == -1) {
            perror("ftruncate");
            close(fd);
            return EXIT_FAILURE;
        }
    }

    // ===================== 2. mmap映射 =====================
    shm_ptr = mmap(NULL, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd); // 映射完成，fd可以关闭
    if (shm_ptr == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    

    // ===================== 3. 打开/创建信号量 =====================
    if (is_writer) {
        sem = sem_open(SEM_NAME, O_CREAT, 0666, 1);
    } else {
        sem = sem_open(SEM_NAME, 0);
    }
    if (sem == SEM_FAILED) {
        perror("sem_open");
        cleanup(shm_ptr, sem, 0);
        return EXIT_FAILURE;
    }
    //writer初始化共享内存，避免旧脏数据
    if(is_writer){
        sem_wait_safe(sem);
        shm_ptr->value = 0;
        sem_post(sem);
    }
    if (is_writer) {
        printf("[Writer] running, input integer to write:\n");
        char buf[64];
        while (fgets(buf,sizeof(buf),stdin)!=NULL) {
            int val;
            if(sscanf(buf,"%d",&val)!=1){
                printf("[Writer] invalid input, please input integer\n");
                continue;
            }
            sem_wait_safe(sem);
            shm_ptr->value = val;
            sem_post(sem);
            printf("[Writer] write %d done\n", val);
        }
        //writer正常退出：写入哨兵值，通知reader退出
        printf("[Writer] send sentinel(-1) to reader,prepare exit\n");
        sem_wait_safe(sem);
        shm_ptr->value = SENTINEL;
        sem_post(sem);
        cleanup(shm_ptr, sem, 1);
    } else {
        printf("[Reader] running, waiting data...\n");
        int last_val = 0;
        while (1) {
            sem_wait_safe(sem);
            int cur = shm_ptr->value;
            sem_post(sem);

            if(cur == SENTINEL){
                printf("[Reader] received sentinel(-1),grateful exit\n");
                break;
            }

            if (cur != last_val) {
                printf("[Reader] got new value: %d\n", cur);
                last_val = cur;
            }
            sleep(1); // 轮询间隔，减少CPU占用
        }
        cleanup(shm_ptr, sem, 0);
    }

    return 0;
}