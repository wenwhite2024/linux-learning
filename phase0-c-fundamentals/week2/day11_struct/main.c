#include <stdio.h>
#include <string.h>
#include <stdint.h>//嵌入式必用：固定大小的数据类型

//1.强制1byte对齐 （消除所有Padding）
#pragma pack(push,1)
typedef struct{
    uint8_t device_id;  //设备ID（1byte）
    uint32_t version;   //版本号（4byte）
    uint8_t status_flags; //状态标志位（1byte）
}DeviceConfig;
#pragma pack(pop)   //恢复默认对齐方式

//2.测试默认对齐
typedef struct{
    uint8_t device_id;
    uint32_t version;
    uint8_t status_flags;
}DeviceConfig_Default;

//序列化：将结构体转化为字节流（模拟写入Flash或发送网络包）
void serialize(const DeviceConfig *config,uint8_t *buffer,size_t buf_size){
    if(buf_size<sizeof(DeviceConfig)){
        printf("!!!缓冲区太小，无法序列化！\n");
        return;
    }
    memcpy(buffer,config,sizeof(DeviceConfig));
    printf(">>>序列化成功！打包大小：%zu字节\n",sizeof(DeviceConfig));
}

void deserialize(const uint8_t *buffer,DeviceConfig *config){
    memcpy(config,buffer,sizeof(DeviceConfig));
    printf(">>>反序列化成功！\n");
}

int main(){
    //对比默认对齐与1byte对齐的大小
    printf(">>>默认对齐的结构体大小：%zu字节\n",sizeof(DeviceConfig_Default));
    printf(">>>1byte对齐的结构体大小：%zu字节\n",sizeof(DeviceConfig));

    //1.初始化设备设置
    DeviceConfig config = {
        .device_id = 0xAA,
        .version = 0x12345678,
        .status_flags = 0x0F
    };

    //2.序列化
    uint8_t packet_buffer[64]={0};
    serialize(&config,packet_buffer,sizeof(packet_buffer));

    //打印字节流内容，验证内存布局
    printf("字节流内容（HEX):");
    for (size_t i=0;i<sizeof(DeviceConfig);i++){
        printf(" %02X",packet_buffer[i]);
    }
    printf("\n");

    //3.反序列化
    DeviceConfig parsed_config;
    deserialize(packet_buffer,&parsed_config);

    printf("解析结果->ID:0x%02X,Version:0x%08X,Status:0x%02X\n",
        parsed_config.device_id,
        parsed_config.version,
        parsed_config.status_flags
    );
    return 0;
}
