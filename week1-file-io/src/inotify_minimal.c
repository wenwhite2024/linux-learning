#include <stdio.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define EVENT_BUF_SIZE (1024*(sizeof(struct inotify_event) + 16))

int main() {
    // 1. inotify_init() → ifd
    int ifd = inotify_init();
    if(ifd == -1) {
        perror("inotify_init");
        return 1;
    }

    // 2. 打开或创建目标文件（确保存在）
    //    open("/tmp/inotify_test.txt", O_CREAT, 0644); close();
    int fd = open("/tmp/inotify_test.txt", O_CREAT, 0644);
    if(fd==-1){
        perror("open");
        close(ifd);
        
        return 1;
    }
    close(fd);
    // 3. inotify_add_watch → wd
    //IN_MODIFY:监控文件被修改
    int wd = inotify_add_watch(ifd,"/tmp/inotify_test.txt",IN_MODIFY);
    if(wd == -1){
        perror("inotify_add_watch");
        close(ifd);
        return 1;
    }

    // 4. printf("watching... 在另一个终端 echo x >> /tmp/inotify_test.txt\n");
    printf("watching... 在另一个终端 echo x >> /tmp/inotify_test.txt\n");
    //事件缓冲区
    char buf[EVENT_BUF_SIZE];
    // 5. while(1) { read 事件；遍历事件；打印 }
    while(1){
        ssize_t n = read(ifd,buf,sizeof(buf));
        if(n==-1){
            if(errno==EINTR)
            {
                continue;
            }
            perror("read inotify");
            break;
        }
        //遍历缓冲区里所有inotify_event事件
        char *p=buf;
        while(p<buf+n){
            struct inotify_event *ev=(struct inotify_event *)p;
            printf("事件 mask=0x%x ",ev->mask);
            if(ev->mask & IN_MODIFY){
                printf("文件发生修改\n");
            }
            //移动到下一个事件
            p+=sizeof(struct inotify_event)+ev->len;
        }

    }
    close(ifd);
    return 0;
}
