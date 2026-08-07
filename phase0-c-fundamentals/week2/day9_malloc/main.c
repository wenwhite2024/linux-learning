#include<stdio.h>
#include<stdlib.h>

//1.定义传感器数据结构
typedef struct {
    int id;
    float temperature;
}SensorData;

int main(){
    int sensor_count =0;
    SensorData *sensor_array=NULL;//初始化防止野指针

    //2.模拟动态接入传感器
    while(1){
        printf("请输入传感器ID和温度（输入-1退出):");

        SensorData temp_data;
        if(scanf("%d %f",&temp_data.id,&temp_data.temperature)!=2){
            while(getchar()!='\n');//清理输入缓冲区
            continue;
        }
        if(temp_data.id==-1) break;

        //3.核心：动态扩容
        //realloc：重新分配内存。
        SensorData *new_array = (SensorData *)realloc(sensor_array,(sensor_count+1)*sizeof(SensorData));

        //4.防御性编程：检查realloc是否成功
        if(new_array==NULL){
            printf("!!!内存分配失败，系统内存可能耗尽！\n");
            break;
        }

        sensor_array=new_array;//更新指针指向新内存
        sensor_array[sensor_count]=temp_data;//存入新数据
        sensor_count++;
        printf(">>>成功缓存第%d个传感器数据\n",sensor_count);

    }

    //5.打印有缓存的数据
    printf("\n-------当前缓存的传感器数据--------\n");
    for(int i=0;i<sensor_count;i++){
        printf("ID:%d,Temp:%2f\n",sensor_array[i].id,sensor_array[i].temperature);
    }

    //6.核心：释放内存（防止内存泄漏）
    free(sensor_array);
    sensor_array=NULL;//防止悬空指针

    printf(">>>内存已安全释放，程序退出\n");
}