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

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>
#include <limits.h>

#define MAX_ARG_BUF 1024
#define DEFAULT_N 1

static int run_command(char *args[]){
    pid_t pid = fork();
    if(pid<0){
        perror("fork");
        return -1;
    }
    else if(pid==0){
        execvp(args[0],args);
        fprintf(stderr,"execvp failed: %s\n",strerror(errno));
        _exit(127);
    }
    else{
        int status;
        pid_t wret = waitpid(pid,&status,WUNTRACED);
        if(wret == -1){
            perror("waitpid");
            return -1;
        }
        if(WIFEXITED(status)){
            int code = WEXITSTATUS(status);
            printf("child pid=%d normal exit, code=%d\n", pid, code);
            return code;
        }else if(WIFSIGNALED(status)){
            int sig = WTERMSIG(status);
            printf("child pid=%d killed by signal %d\n", pid, sig);
            return 128+sig;
        }else if(WIFSTOPPED(status)){
            int sig = WSTOPSIG(status);
            printf("child pid=%d stopped by signal %d\n", pid,sig);
            return 128+sig;
        }
    }
    return 1;
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    int n = DEFAULT_N;
    int opt_idx = 1;
    int final_rc = 0;//聚合退出码
    //=======1. 解析 -n 参数=========
    while(opt_idx<argc && argv[opt_idx][0]=='-'){
        if(strcmp(argv[opt_idx],"-n")==0){
            if(opt_idx+1>=argc){
                fprintf(stderr,"error: -n requires an argument\n");
                return 1;
            }
            char *endptr = NULL;
            long val = strtol(argv[opt_idx + 1], &endptr, 10);
            // 严格校验：必须全部是数字
            if (*endptr != '\0' || val <= 0 || val > INT_MAX) {
                fprintf(stderr, "error: -n requires a positive integer\n");
                return 1;
            }
            n = (int)val;
            if(n>MAX_ARG_BUF-2){
                fprintf(stderr,"error: -n requires a value less than %d\n",MAX_ARG_BUF-2);
                return 1;
            }

            opt_idx += 2;
        }else{
            fprintf(stderr,"error: unknown option: %s\n",argv[opt_idx]);
            return 1;
        }
    }

    //opt_idx 指向[cmd]
    if(opt_idx>=argc){
        fprintf(stderr,"Usage: %s [-n N] <cmd>\n",argv[0]);
        return 1;
    }

    char *cmd = argv[opt_idx];
    char *args[MAX_ARG_BUF];
    int arg_cnt = 0;
    args[arg_cnt++] = cmd;
    char line[1024];

    while(1){
        //区分EOF/读错误
        char *ret = fgets(line,sizeof(line),stdin);
        if(ret == NULL){
            if(ferror(stdin)){
                perror("fgets read error\n");
                for(int i=1;i<arg_cnt;i++)
                    free(args[i]);
                return 1;
            }
            break; //EOF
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
        char *p = strdup(line);
        if(!p){
            perror("strdup");
            for(int i=1;i<arg_cnt;i++)
                free(args[i]);
            return 1;
        }
        args[arg_cnt++] = p;
        //f防止数组越界
        if(arg_cnt-1>=MAX_ARG_BUF-1){
            fprintf(stderr,"error: too many arguments\n");
            break;
        }
        //判断是否需要执行
        if(arg_cnt-1>=n){
            args[arg_cnt] = NULL;
            int rc = run_command(args);
            if(rc>final_rc){
                final_rc = rc;
            }
            for(int i=1;i<arg_cnt;i++){
                free(args[i]);
            }
            arg_cnt = 1;
        }
        
    }
    //===========EFO后残留参数==========
    if(arg_cnt>1){
        args[arg_cnt] =NULL;
        int rc = run_command(args);
        if(rc>final_rc){
            final_rc = rc;
        }
        for(int i=1;i<arg_cnt;i++){
            free(args[i]);
        }
    }

    return final_rc;
}