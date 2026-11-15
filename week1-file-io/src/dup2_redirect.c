#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

static int redirect_stdout(const char *filepath)
{
    int fd = open(filepath, O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (fd == -1) {
        return -1;
    }

    // 关键分支：fd恰好等于stdout(1)，不能dup2、不能close
    if (fd == STDOUT_FILENO) {
        return 0;
    }

    if (dup2(fd, STDOUT_FILENO) == -1) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int main(int argc, char* argv[])
{
    int printed = 0;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i],"-o") == 0){
            if(i+1 >= argc){
                fprintf(stderr,"用法：%s [-o outfile]\n",argv[0]);
                return 1;
            }
            const char *outpath = argv[i+1];
            int ret = redirect_stdout(outpath);
            if(ret == -1){
                fprintf(stderr,"redirect stdout failed: %s\n", strerror(errno));
                return 2;
            }
            i++;
            continue;
        }
        printf("%s\n", argv[i]);
        printed = 1;
    }
    if(printed == 0){
        printf("default message:no text argument given\n");
    }
    return 0;
}

// ## 坑：库缓冲区问题！

// `printf` 是 C 库带缓冲区。
// stdout 指向终端时：**行缓冲**，遇到`\n`就刷写内核。
// stdout 重定向到普通文件：**变成全缓冲**，不会每一行自动刷。

// > 
// > 程序正常 return 退出，libc 会自动 fflush 所有缓冲区，数据落盘没问题。
// > 如果在 dup2 之后、程序退出前调用 `_exit()` / `exit_group()` 直接结束进程（绕过 libc 清理），缓冲区数据会丢失，文件为空。

// ✅修复手段（必要时手动刷）：fflush(stdout);
