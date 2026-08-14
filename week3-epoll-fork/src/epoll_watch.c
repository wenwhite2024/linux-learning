/*
 * epoll_watch.c — 用 epoll 监控 stdin（Day 1 起点，Day 2 扩展为多 fd）
 *
 * Day 1 目标：单 fd（stdin），epoll_wait 拿到事件就 read+print
 *
 * Day 2 扩展：
 *   - 把 inotify fd 也加进 epoll
 *   - epoll_ctl 循环 add 多个普通文件 fd
 *   - 一个终端往文件写、一个终端敲 stdin，都能触发
 *
 * 参考 man page:
 *   man 2 epoll_create1
 *   man 2 epoll_ctl
 *   man 2 epoll_wait
 *   man 7 epoll   <-- 总览，必读
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <fcntl.h>

#define MAX_EVENTS 10
#define EPOLL_TIMEOUT_MS 1000
#define INOTIFY_BUF_SIZE (1024 * (sizeof(struct inotify_event) + 16))
#define TARGET_FILE "/tmp/epoll_watch.txt"

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    //1.创建 epoll
    int epfd = epoll_create1(0);
    if (epfd == -1) {
        perror("epoll_create1");
        return 1;
    }
    //2.添加 stdin 到 epoll
    struct epoll_event event_watch ={.events = EPOLLIN, .data.fd = STDIN_FILENO};
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, STDIN_FILENO, &event_watch) == -1) {
        perror("epoll_ctl ADD stdin");
        close(epfd);
        return 1;
    }
    //3.初始化 inotify,监控目标文件
    int inotify_fd = inotify_init();
    if(inotify_fd ==-1){
        perror("inotify_init");
        close(epfd);
        return 1;
    }
    //确保文件存在
    int tmpfd = open(TARGET_FILE,O_CREAT,0644);
    if(tmpfd == -1){
        perror("open target file");
        close(inotify_fd);
        close(epfd);
        return 1;
    }
    close(tmpfd);
    //监控IN_MODIFY 文件修改事件
    int wd = inotify_add_watch(inotify_fd,TARGET_FILE,IN_MODIFY);
    if(wd ==-1){
        perror("inotify_add_watch");
        close(inotify_fd);
        close(epfd);
        return 1;
    }
    //4.添加 inotify_fd 到 epoll
    event_watch.events = EPOLLIN;
    event_watch.data.fd = inotify_fd;
    if(epoll_ctl(epfd,EPOLL_CTL_ADD,inotify_fd,&event_watch)==-1){
        perror("epoll_ctl ADD inotify_fd");
        close(inotify_fd);
        close(epfd);
        return 1;
    }
    printf("running:\n");
    printf("    1.当前终端键盘输入 -> stdin回显\n");
    printf("    2.在另一个终端执行： echo test >> "TARGET_FILE" -> 触发文件修改事件\n");
    printf("------------------------------------------\n");

    struct epoll_event events[MAX_EVENTS];
    char inotify_buf[INOTIFY_BUF_SIZE];
    //5.循环事件
    while(1){
        int n = epoll_wait(epfd, events, MAX_EVENTS, EPOLL_TIMEOUT_MS);
        if(n == -1){
            if(errno == EINTR)
                continue;
            perror("epoll_wait");
            break;
        }else if(n == 0){
            // printf("epoll_wait timeout\n");
            continue;
        }
        for(int i=0;i<n;i++){
            uint32_t rev = events[i].events;
            int fd = events[i].data.fd;
            if(rev& (EPOLLERR|EPOLLHUP)){
                fprintf(stderr,"fd %d error/hang up\n",fd);
                continue;
            }
            if(!(rev & EPOLLIN)){
                continue;
            }
            if(fd == STDIN_FILENO){
                //处理标准输入
                char buf[1024];
                ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
                if(r > 0) {
                    ssize_t w = write(STDOUT_FILENO, buf, r);
                    if(w == -1){
                        if(errno== EPIPE) goto exit_loop;
                        perror("write stdout");
                    }
                    
                }else if(r == 0) {
                    printf("stdin closed,exit.\n");
                    goto exit_loop;
                }else if(r == -1){
                    if(errno == EINTR)
                        continue;
                    perror("read stdin");
                    goto exit_loop;
                }
                
            }else if(fd == inotify_fd){
                //处理 inotify 文件事件
                ssize_t nr = read(inotify_fd,inotify_buf,sizeof(inotify_buf));
                if(nr <= 0){
                    if(errno == EINTR)
                        continue;
                    perror("read inotify_fd");
                    goto exit_loop;
                }
                char *ptr = inotify_buf;
                while(ptr < inotify_buf + nr){
                    struct inotify_event *ie = (struct inotify_event *)ptr;
                    printf("[inotify] mask = 0x%x",ie->mask);
                    if(ie->mask & IN_MODIFY){
                        printf("文件发生修改：" TARGET_FILE "\n");
                    }
                    ptr += sizeof(struct inotify_event) + ie->len;
                }
            }else{
                printf("unknown fd %d\n",fd);
            }
        }
    }
    exit_loop:
    if(inotify_fd != -1){
        inotify_rm_watch(inotify_fd,wd);
        close(inotify_fd);
    }
    close(epfd);
    return 0;
}