/*
 * fifo_chat.c — 命名管道 (FIFO)：两个进程通信
 *
 * Day 2 目标：mkfifo 建一个 FIFO，两个进程（也可以两个终端）通过它收发。
 *   终端 A：./build/fifo_chat sender
 *   终端 B：./build/fifo_chat receiver
 *
 * 关键 API：
 *   mkfifo(path, mode)  在文件系统建一个命名管道（特殊文件，ls -l 看到 p 开头）
 *   open(path, O_RDONLY | O_NONBLOCK)  接收端
 *   open(path, O_WRONLY)               发送端
 *   unlink(path)                       清理
 *
 * 易踩坑：
 *   - open(O_RDONLY) 默认会**阻塞**，直到有 writer open O_WRONLY；
 *     反之亦然。两端互相等 = 死锁
 *   - 解决：接收端先 open + O_NONBLOCK，然后循环 open(O_WRONLY) 直到成功
 *     或用 select/poll 检查 FIFO 是否有 writer
 *   - FIFO 是文件，需要 cleanup（unlink）；不然重启会 EEXIST
 *   - FIFO 是字节流，没有消息边界；多行输入可能一次 read 全拿到
 *
 * 参考 man page:
 *   man 3 mkfifo
 *   man 7 fifo     <-- 总览，必读
 *
 * 编译：cmake --build build
 * 测试（两个终端）：
 *   终端 A: rm -f /tmp/week4_fifo; ./build/fifo_chat receiver
 *   终端 B: ./build/fifo_chat sender
 *   终端 B 输入消息，终端 A 实时显示
 *
 * strace 看：
 *   strace -f -e trace=mkfifo,open,openat,read,write,unlink ./build/fifo_chat receiver
 *
 * 伪代码（sender）：
 *   mkfifo("/tmp/week4_fifo", 0666);
 *   int fd = open("/tmp/week4_fifo", O_WRONLY);   // 阻塞到 receiver 也 open
 *   char buf[256];
 *   while (fgets(buf, sizeof(buf), stdin)) {
 *       write(fd, buf, strlen(buf));
 *   }
 *   close(fd);
 *   unlink("/tmp/week4_fifo");
 *
 * 伪代码（receiver）：
 *   mkfifo("/tmp/week4_fifo", 0666);
 *   int fd = open("/tmp/week4_fifo", O_RDONLY);
 *   char buf[256];
 *   while (1) {
 *       ssize_t n = read(fd, buf, sizeof(buf) - 1);
 *       if (n <= 0) break;
 *       buf[n] = '\0';
 *       printf("recv: %s", buf);
 *   }
 *   close(fd);
 *   unlink("/tmp/week4_fifo");
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#define FIFO_PATH "/tmp/week4_fifo"

static void cleanup(void){
    unlink(FIFO_PATH);
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    atexit(cleanup);
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <sender|receiver>\n", argv[0]);
        return 1;
    }

    if(strcmp(argv[1],"sender")==0){
        unlink(FIFO_PATH);
        if(mkfifo(FIFO_PATH,0644)==-1 && errno!=EEXIST){
            perror("mkfifo");
            return 1;
        }
        int fd = open(FIFO_PATH,O_WRONLY);
        if(fd<0){
            perror("open fifo w");
            return 1;
        }
        // char buf[64];
        // ssize_t rd_num;
        // while((rd_num=(read(STDIN_FILENO,buf,sizeof(buf))))>0){
        //     write(fd, buf, rd_num);

        // }
        // if(rd_num<0){
        //     perror("read stdin");
        // }
        char *buf="hello world";
        write(fd, buf, strlen(buf));
        
        close(fd);//释放管道
        return 0;
    }else if(strcmp(argv[1],"receiver")==0){
        int fd = open(FIFO_PATH, O_RDONLY);
        if(fd<0){
            perror("open fifo r");
            return 1;
        }
        printf("receiver: waiting for sender to open FIFO...\n");
        char buf[64];
        ssize_t n;
        while((n=read(fd,buf,sizeof(buf)))>0){
            write(STDOUT_FILENO,buf,n);
        }

        close(fd);
    }
    else{
        fprintf(stderr, "Usage: %s <sender|receiver>\n", argv[0]);
        return 1;
    }

    return 0;
}