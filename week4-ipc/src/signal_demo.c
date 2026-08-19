/*
 * signal_demo.c — 信号处理（sigaction + 常见信号）
 *
 * Day 3 目标：安装信号处理器，处理 SIGUSR1（用户自定义）+ SIGCHLD（子进程死亡）
 *   + SIGINT（Ctrl-C，优雅退出）。
 *
 * 关键 API：
 *   sigaction(signum, &act, &oldact)  安装 / 查询信号处理器
 *   kill(pid, signum)                  发送信号给进程
 *   raise(signum)                      发信号给自己
 *   pause()                            阻塞到任意信号到达
 *
 * 易踩坑（很重要！）：
 *   - signal handler 里**只能调 async-signal-safe 函数**：
 *     write / read / _exit / kill / pause  都可以
 *     printf / fprintf / malloc / exit / strlen 都不行（man 7 signal-safety）
 *   - 安全的做法：handler 只设一个 volatile sig_atomic_t 标志，
 *     主循环检查标志后用 printf 输出
 *   - SIGCHLD 默认行为是忽略；但子进程死亡后不 waitpid 会变僵尸
 *   - SIGINT 默认终止进程；handler 里要安排优雅退出（关 fd + 退出循环）
 *   - 用 sigaction 不用 signal：signal() 在不同 Unix 上语义不一致（System V / BSD）
 *
 * 参考 man page:
 *   man 2 sigaction
 *   man 7 signal         <-- 信号总览，必读
 *   man 7 signal-safety  <-- async-signal-safe 函数列表
 *
 * 编译：cmake --build build
 * 测试：
 *   终端 A: ./build/signal_demo    （启动主循环）
 *   终端 B: kill -USR1 <pid>      （触发 SIGUSR1 handler）
 *          kill -INT <pid>        （触发 SIGINT 优雅退出）
 *
 * 伪代码：
 *   static volatile sig_atomic_t got_usr1 = 0;
 *   static volatile sig_atomic_t got_chld = 0;
 *
 *   void on_usr1(int s) { (void)s; got_usr1 = 1; }
 *   void on_chld(int s) { (void)s; got_chld = 1; }
 *   void on_int(int s)  { (void)s; _exit(0); }   // 或设个 stop 标志
 *
 *   int main() {
 *       struct sigaction sa = {0};
 *       sa.sa_handler = on_usr1; sigemptyset(&sa.sa_mask);
 *       sigaction(SIGUSR1, &sa, NULL);
 *       sa.sa_handler = on_chld;
 *       sigaction(SIGCHLD, &sa, NULL);
 *       sa.sa_handler = on_int;
 *       sigaction(SIGINT, &sa, NULL);
 *
 *       while (1) {
 *           pause();
 *           if (got_usr1) { printf("got SIGUSR1\n"); got_usr1 = 0; }
 *           if (got_chld) { waitpid(-1, NULL, WNOHANG); got_chld = 0; }
 *       }
 *   }
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <errno.h>
//信号标志
static volatile sig_atomic_t g_got_usr1 = 0;
static volatile sig_atomic_t g_got_chld = 0;
static volatile sig_atomic_t g_need_exit = 0;

//信号处理函数
void handler_usr1(int sig) {
    (void)sig;
    g_got_usr1 = 1;
}
void handler_chld(int sig){
    (void)sig;
    g_got_chld = 1;
}
void handler_int(int sig){
    (void)sig;
    g_need_exit = 1;
}
//统一封装信号注册函数
static void setup_signal(void){
    struct sigaction sa;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    //注册信号处理函数
    sa.sa_handler = handler_usr1;
    if(sigaction(SIGUSR1, &sa,NULL)){
        perror("sigaction");
        exit(EXIT_FAILURE);
    }
    
    sa.sa_handler = handler_chld;
    if(sigaction(SIGCHLD, &sa,NULL)){
        perror("sigaction");
        exit(EXIT_FAILURE);
    }
    sa.sa_handler = handler_int;
    if(sigaction(SIGINT, &sa,NULL)){
        perror("sigaction");
        exit(EXIT_FAILURE);
    }

}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    setup_signal();
    pid_t pid;

    printf("Main Process PID = %d\n",getpid());
    printf("Tips:\n");
    printf("    Ctrl+C   -> SIGINT\n");
    printf("    kill -USR1 %d -> SIGUSR1\n",getpid());
    printf("    Will create a child process(sleep 4s then exit\n\n");

    //创建子进程
    pid = fork();
    if(pid <0){
        perror("fork");
        return EXIT_FAILURE;
    }

    if(pid == 0){
        //===========子进程===========
        printf("[Child] pid = %d running ...\n",getpid());
        sleep(4);
        printf("[Child] exit\n");
        fflush(stdout);
        _exit(EXIT_SUCCESS);
    }

    //=========主进程=========
    // ========== 警告：while+pause 存在lost wakeup竞态条件 ==========
    while(!g_need_exit){
        pause();//阻塞，等待信道抵达,收到信号后pause返回-1,errno = EINTR
        //处理SIGUSR1
        if(g_got_usr1){
            printf("[Main] Received SIGUSR1!\n");
            g_got_usr1 = 0;
        }
        //处理SIGCHLD
        if(g_got_chld){
            int wstatus;
            while(waitpid(-1,&wstatus,WNOHANG)>0){
                if(WIFEXITED(wstatus)){
                    printf("[Main] Child process exited with status %d\n",WEXITSTATUS(wstatus));
                }else if(WIFSIGNALED(wstatus)){
                    printf("[Main] Child process killed by signal %d\n",WTERMSIG(wstatus));
                }
                
            }
            g_got_chld = 0;
        }
    }
    //优雅退出
    printf("[Main] exit\n");
    return 0;
}