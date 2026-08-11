/*
 * oob_write.c — 故意越界写，给 ASAN 定位用
 *
 * 编译（普通）: cmake --build build
 *   ./build/oob_write
 *   普通编译可能只是悄悄写坏相邻内存，不一定崩
 *
 * 编译（ASAN）:
 *   gcc -fsanitize=address -g -O0 src/oob_write.c -o /tmp/oob_asan
 *   /tmp/oob_asan
 *
 * ASAN 会精准告诉你哪一行越界写了多少字节
 */

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    int *arr = malloc(5 * sizeof(int));    // 分配 5 个 int
    if (arr == NULL) return 1;

    /* 正常写 */
    for (int i = 0; i < 5; i++) {
        arr[i] = i * 10;
    }

    /* 故意越界写: 第 10 个元素已经超出 5 个 int 的范围 */
    arr[10] = 999;                          // ← 触发 ASAN

    printf("arr[0..4] = ");
    for (int i = 0; i < 5; i++) {
        printf("%d ", arr[i]);
    }
    printf("\n");

    free(arr);
    return 0;
}