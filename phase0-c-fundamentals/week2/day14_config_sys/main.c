#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>

//1.核心数据结构
#pragma pack(push, 1)
typedef struct{
    uint8_t device_id;          //设备ID（1byte）
    char fireware_ver[16];      //固件版本号（16byte）
    uint32_t boot_count;        //启动次数（4byte)
}DeviceConfig;
#pragma pack(pop)

//2.回调函数类型定义
typedef void (*ConfigCallback)(const char* msg);

//回调函数
void on_config_success(const char* msg)
{
    printf("[SUCCESS]%s\n",msg);   
}

void on_config_fail(const char *msg){
    fprintf(stderr,"[FALL]%s\n",msg);//错误信息输出到标准错误流
}

//3.核心API实现
//保存配置到文件（二进制格式）
int save_config(const DeviceConfig *config,const char *filepath,ConfigCallback success_cb,ConfigCallback fail_cb){
    int fd=open(filepath,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd==-1){
        if(fail_cb) fail_cb("无法打开配置文件进行写入");
        return -1;
    }

    ssize_t bytes = write(fd,config,sizeof(DeviceConfig));
    close(fd);

    if(bytes!=sizeof(DeviceConfig)){
        if(fail_cb) fail_cb("配置数据写入不完整");
        return -1;
    }

    if(success_cb) success_cb("配置已成功持久化到文件");
    return 0;
}

//从文件加载配置
int load_config(DeviceConfig *config,const char *filepath,ConfigCallback success_cb,ConfigCallback fail_cb){
    int fd = open(filepath,O_RDONLY);
    if(fd==-1){
        if(fail_cb) fail_cb("配置文件不存在或无法读取");
        return -1;
    }

    ssize_t bytes = read(fd,config,sizeof(DeviceConfig));
    close(fd);

    if(bytes!=sizeof(DeviceConfig)){
        if(fail_cb) fail_cb("配置文件损坏或大小不匹配");
        return -1;
    }

    if(success_cb) success_cb("配置已成功加载到内存");
    return 0;
}

//4.主程序测试
int main(){
    const char* config_path="device.cfg";

    //1.初始化配置
    DeviceConfig cfg_out = {
        .device_id = 0xAA,
        .boot_count = 1024
    };

    //使用安全的字符串处理函数赋值
    snprintf(cfg_out.fireware_ver,sizeof(cfg_out.fireware_ver),"V2.4.1-RC");

    //2.保存配置（绑定回调）
    save_config(&cfg_out,config_path,on_config_success,on_config_fail);

    //3.从文件加载配置（模拟重启后读取）
    DeviceConfig cfg_in;
    memset(&cfg_in,0,sizeof(DeviceConfig));//初始化防脏数据

    if(load_config(&cfg_in,config_path,on_config_success,on_config_fail)==0){
        printf("---------------------------\n");
        printf("读取到的配置信息：\n");
        printf("Device ID:0x%02X\n",cfg_in.device_id);
        printf("Fireware Version:%s\n",cfg_in.fireware_ver);
        printf("Boot Count:%u\n",cfg_in.boot_count);
        printf("---------------------------\n");
    }

    return 0;
}