/*
 * pipe_demo.c — 匿名管道：父写子读
 *
 * Day 1 目标：用 pipe(2) 建一个匿名管道，fork 后父子各关一端，
 *   父进程写 "hello from parent\n"，子进程读出来打印。
 *
 * 关键 API：
 *   pipe(int pipefd[2])
 *     pipefd[0] = 读端，pipefd[1] = 写端
 *   fork() 后子进程继承 pipefd
 *   read(pipefd[0], ...)、write(pipefd[1], ...)
 *
 * 易踩坑：
 *   - 父子都必须 close 不用的一端（父 close pipefd[0]，子 close pipefd[1]），
 *     否则 read 永远阻塞（EOF 不会来）
 *   - 管道是字节流，无消息边界。多次 write 会被合并到一次 read 里
 *   - 管道容量有限（ulimit -p，默认 64 KiB × N），写满后 write 阻塞
 *   - 父子并发调度下，可能子进程先跑；这不是 bug，但要理解
 *
 * 参考 man page:
 *   man 2 pipe
 *   man 7 pipe     <-- 总览，必读
 *
 * 编译：cmake --build build
 * 测试：./build/pipe_demo
 *       预期父进程打印 "parent: wrote ... bytes"
 *       预期子进程打印 "child: got: hello from parent"
 *
 * strace 看：
 *   strace -f -e trace=pipe,read,write,close ./build/pipe_demo
 *
 * 伪代码：
 *   int pipefd[2];
 *   pipe(pipefd);
 *   pid_t pid = fork();
 *   if (pid == 0) {
 *       // 子进程：关写端，读读端
 *       close(pipefd[1]);
 *       char buf[64];
 *       ssize_t n = read(pipefd[0], buf, sizeof(buf));
 *       buf[n] = '\0';
 *       printf("child: got: %s\n", buf);
 *       close(pipefd[0]);
 *       _exit(0);
 *   } else {
 *       // 父进程：关读端，写写端
 *       close(pipefd[0]);
 *       const char *msg = "hello from parent\n";
 *       write(pipefd[1], msg, strlen(msg));
 *       close(pipefd[1]);
 *       waitpid(pid, NULL, 0)
 * 
 *   }
 */

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>


int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    int pipefd[2];
    if(pipe(pipefd) == -1){
        perror("pipe");
        return 1;
    }
    pid_t pid = fork();
    if(pid == 0){
        close(pipefd[1]);
        char buf[64];
        ssize_t n ;
        printf("child: start read...\n");
        while((n = read(pipefd[0],buf,sizeof(buf))) > 0){
            write(STDOUT_FILENO,buf,n);
        }
        
        if(n == -1){
            perror("read");
        }        
        close(pipefd[0]);
        _exit(0);

    }else if(pid > 0){
        close(pipefd[0]);
        const char *msg = "hello from parent\n";
        ssize_t wn = write(pipefd[1],msg,strlen(msg));
        if(wn == -1){
            perror("write");
            close(pipefd[1]);
            return 1;
        }
        printf("parent: wrote %zd bytes\n",wn);
        close(pipefd[1]);
        waitpid(pid,NULL,0);

    }else {
        perror("fork");
        return 1;
    }
    return 0;
}