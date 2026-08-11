/*
 * null_deref.c — 故意触发空指针解引用，给 gdb 定位用
 *
 * 编译：cmake --build build
 * 复现：./build/null_deref
 * 预期：SIGSEGV (signal 11)
 *
 * gdb 调试：
 *   gdb -tui ./build/null_deref
 *   (gdb) run
 *   Program received signal SIGSEGV, Segmentation fault.
 *   (gdb) backtrace
 *   (gdb) print ptr
 *   (gdb) print *ptr
 */

#include <stdio.h>

static void trigger(int depth) {
    int *ptr = NULL;        // ← 故意: 指针永远是 NULL
    *ptr = depth;           // ← 触发 SIGSEGV
    printf("you will never see this: %d\n", *ptr);
}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    trigger(42);
    return 0;
}