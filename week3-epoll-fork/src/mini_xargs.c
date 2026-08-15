/*
 * mini_xargs.c — 简易 xargs（从 stdin 读参数，每行 fork+exec 一个命令）
 *
 * Day 3 目标：最简版，能跑
 *   echo -e "a\nb\nc" | ./build/mini_xargs echo
 *   → 输出三行 a/b/c
 *
 * Day 4 扩展：
 *   - 加 -n N 参数（每批 N 个参数）
 *   - 处理 waitpid + WEXITSTATUS
 *   - 测试：seq 1 10 | ./build/mini_xargs -n 3 echo
 *
 * 参考 man page:
 *   man 2 fork
 *   man 3 execvp
 *   man 2 waitpid
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>

/* TODO Day 3: 实现 fork + execvp 循环
 *
 * 伪代码：
 *   char *cmd = argv[1];  // 第一个非选项参数是要执行的命令
 *   char line[1024];
 *   while (fgets(line, sizeof(line), stdin)) {
 *       line[strcspn(line, "\n")] = '\0';   // 去换行
 *       pid_t pid = fork();
 *       if (pid == 0) {
 *           // 子进程
 *           char *args[] = { cmd, line, NULL };
 *           execvp(cmd, args);
 *           // exec 失败
 *           fprintf(stderr, "exec failed: %s\n", strerror(errno));
 *           _exit(127);
 *       } else if (pid > 0) {
 *           // 父进程
 *           int status;
 *           waitpid(pid, &status, 0);
 *           // Day 4: 这里加 WEXITSTATUS 检查
 *       } else {
 *           perror("fork");
 *           return 1;
 *       }
 *   }
 *
 * 编译：cmake --build build
 * 测试：
 *   echo -e "a\nb\nc" | ./build/mini_xargs echo
 *   seq 1 10 | ./build/mini_xargs -n 3 echo
 *
 * strace 看：
 *   strace -f -e trace=fork,execve,wait4 echo -e "a\nb\nc" | ./build/mini_xargs echo
 */

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    if(argc<2){
        fprintf(stderr,"Usage: %s <cmd>\n",argv[0]);
        return 1;
    }

    char *cmd = argv[1];
    char line[1024];

    while(1){
        //区分EOF/读错误
        char *ret = fgets(line,sizeof(line),stdin);
        if(ret == NULL){
            if(ferror(stdin)){
                perror("fgetd read error\n");
                return 1;
            }else{
                break;
            }
        }
        //判断是否超长
        size_t len = strlen(line);
        if(len>0 && line[len-1]!='\n'){
            fprintf(stderr,"warning: line too long\n");
            int ch;
            while((ch=getchar())!=EOF && ch!='\n');
            continue;
        }

        line[strcspn(line,"\n")]='\0';

        pid_t pid = fork();
        if(pid<0){
            perror("fork");
            return 1;
        }
        else if(pid==0){
            //=========子进程=========
            char *args[] = {cmd,line,NULL};
            execvp(cmd,args);
            fprintf(stderr,"execvp failed: %s\n",strerror(errno));
            _exit(127);
        }
        else{
            //=========父进程=========
            int status;
            pid_t wret = waitpid(pid,&status,WUNTRACED);
            if(wret == -1){
                perror("waitpid");
                return 1;
            }
            if(WIFEXITED(status)){
                printf("child pid=%d normal exit, code=%d\n", pid, WEXITSTATUS(status));
            }else if(WIFSIGNALED(status)){
                printf("child pid=%d killed by signal %d\n", pid, WTERMSIG(status));
            }else if(WIFSTOPPED(status)){
                printf("child pid=%d stopped by signal %d\n", pid, WSTOPSIG(status));
            }
        }

    }

    return 0;
}