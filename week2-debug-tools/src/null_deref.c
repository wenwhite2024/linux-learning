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

int main(void){
    int *p = NULL;
    int arr[10];
    for(int i = 0; i < 10; i++){
       arr[i] = i;
       printf("%d\n",arr[i]);    
    }

    *p = 555;
    printf("will not print\n");
    return 0;
}