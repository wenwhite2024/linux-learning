#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define LOOP_COUNT 1000000

int main(){
    clock_t start,end;
    double stack_time,heap_time;

    //===================1.栈区分配测试===================
    start=clock();
    for(int i=0;i<LOOP_COUNT;i++){
        char buffer[1024];//1KB栈内存
        buffer[0]='A';//防止编译器优化掉这个变量
    }
    end=clock();
    stack_time=(double)(end-start)/CLOCKS_PER_SEC*1000;//转换为毫米

    //===================2.堆区分配测试===================
    start=clock();
    for(int i=0;i<LOOP_COUNT;i++){
        char *ptr=(char*)malloc(1024);//1KB堆内存
        if(ptr==NULL){
            ptr[0]='A';
            free(ptr);//模拟高频分配场景
        }
    }
    end=clock();
    heap_time=(double)(end-start)/CLOCKS_PER_SEC*1000;

    //===================3.打印结果===================
    printf("Stack time: %.2f ms\n",stack_time);
    printf("Heap time: %.2f ms\n",heap_time);
    printf("Heap is %.2f times slower than Stack\n",heap_time/stack_time);
}