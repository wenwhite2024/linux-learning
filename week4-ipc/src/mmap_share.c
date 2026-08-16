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

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    if (argc < 2) {
        fprintf(stderr, "Usage: %s <writer|reader>\n", argv[0]);
        return 1;
    }

    fprintf(stderr, "mmap_share: TODO - 见文件头注释（注意 -lrt 已在 CMakeLists 链接）\n");
    return 1;
}