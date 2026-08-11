/*
 * mem_leak.c — 故意泄漏内存，给 valgrind 定位用
 *
 * 编译：cmake --build build
 * 复现：./build/mem_leak
 *
 * valgrind 调试：
 *   valgrind --leak-check=full --show-leak-kinds=all ./build/mem_leak
 *
 * 预期输出会看到:
 *   definitely lost: N bytes in M blocks
 *   指向 trigger_leak() 里的 malloc 行
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trigger_leak(int n) {
    /* 故意泄漏: malloc 之后没有 free */
    for (int i = 0; i < n; i++) {
        char *buf = malloc(64);                // ← 故意泄漏
        if (buf == NULL) {
            fprintf(stderr, "malloc failed\n");
            return;
        }
        memset(buf, 'A', 63);
        buf[63] = '\0';
        /* 这里应该 free(buf); */
    }
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    trigger_leak(5);
    printf("done. now check valgrind output.\n");
    return 0;
}