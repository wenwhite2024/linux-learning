/*
 * syscalls_demo.c — 完整 syscall 序列，给 strace 跟踪用
 *
 * 编译：cmake --build build
 * 复现：./build/syscalls_demo /tmp/syscalls_demo_output.txt
 *
 * strace 调试：
 *   strace -e trace=open,read,write,close ./build/syscalls_demo /tmp/out.txt
 *   strace -c ./build/syscalls_demo /tmp/out.txt    # 统计模式
 *   strace -f -e trace=clone,execve ./build/syscalls_demo /tmp/out.txt  # 子进程相关
 *
 * 第一次看到这个输出时会很震惊——你的 C 代码其实就在调这一堆 syscall。
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define BUF_SIZE 256

static int do_copy(const char *src, const char *dst) {
    int fd_in = open(src, O_RDONLY);
    if (fd_in == -1) {
        fprintf(stderr, "open(%s) failed: %s\n", src, strerror(errno));
        return -1;
    }

    int fd_out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd_out == -1) {
        fprintf(stderr, "open(%s) failed: %s\n", dst, strerror(errno));
        close(fd_in);
        return -1;
    }

    char buf[BUF_SIZE];
    ssize_t n;
    while ((n = read(fd_in, buf, BUF_SIZE)) > 0) {
        if (write(fd_out, buf, n) != n) {
            fprintf(stderr, "write failed\n");
            close(fd_in);
            close(fd_out);
            return -1;
        }
    }

    if (n == -1) {
        fprintf(stderr, "read failed: %s\n", strerror(errno));
        close(fd_in);
        close(fd_out);
        return -1;
    }

    close(fd_in);
    close(fd_out);
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <src> <dst>\n", argv[0]);
        return 1;
    }

    if (do_copy(argv[1], argv[2]) != 0) {
        return 2;
    }

    printf("copy %s -> %s done\n", argv[1], argv[2]);
    return 0;
}