#include <stdio.h>

//1.全局变量：存放在【全局/静态区，整个程序运行期间都存在
int global_var = 100;

//2.设备状态监控函数
//参数status是一个指针（存放地址，占用4或8字节）
void device_monitor(int *status){
    //3.static局部变量，不放在栈区，第一次调用时初始化，函数推出不销毁
    static int call_count =0;
    call_count++;

    //4.局部变量：存放在【栈区】，函数退出后自动销毁
    int local_temp =0;
    printf(">>>设备被调用了%d次\n",call_count );
    printf(">>>局部变量local_temp的地址：%p\n",(void*)&local_temp);

    //5.核心：通过指针修改外部变量
    //status里面存的是主函数中device——status的地址
    *status =call_count;
    
}

int main(){
    //6.局部变量：存放在【栈区】
    int device_status =0;
    char huge_array[10 * 1024 * 1024];
    printf("主函数中device_status的地址：%p\n",(void*)&device_status);
    printf("---------------------------------\n");
    //7.传入地址（地址传递）
    device_monitor(&device_status);

    printf("第1次调用后，主函数状态：%d\n",device_status);
    printf("---------------------------------\n");
    device_monitor(&device_status);
    printf("第2次调用后，主函数状态：%d\n",device_status);

    return 0;
}