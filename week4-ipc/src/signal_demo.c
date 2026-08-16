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

#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    fprintf(stderr, "signal_demo: TODO - 见文件头注释\n");
    return 1;
}