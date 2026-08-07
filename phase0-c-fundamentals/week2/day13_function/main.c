#include <stdio.h>

// 1. 定义事件类型枚举
typedef enum {
    EVT_BUTTON_PRESS,
    EVT_SENSOR_READY,
    EVT_SYSTEM_ERROR,
    EVT_MAX_COUNT // 事件总数，用于数组大小
} EventType;

// 2. 定义回调函数的类型（别名）
// 规定：所有的事件处理函数，必须是无返回值(void)，且接收一个整型参数(int)
typedef void (*EventHandler)(int); 

// 4. 编写具体的事件处理函数（回调函数）
void on_button_press(int data) {
    printf(">>> [回调] 按键被按下！附带数据: %d\n", data);
}

void on_sensor_ready(int data) {
    printf(">>> [回调] 传感器数据就绪！温度: %d\n", data);
}

void on_system_error(int data) {
    printf(">>> [回调] 系统发生错误！错误码: %d\n", data);
}


// 3. 触发事件（极致 O(1)）
void trigger_event(EventHandler *dispatcher, EventType evt, int data) {
    if (evt >= EVT_MAX_COUNT || dispatcher[evt] == NULL) {
        printf("!!! 非法事件或未注册处理函数\n");
        return;
    }
    // 直接通过下标调用，没有任何循环，没有任何多余字段！
    dispatcher[evt](data); 
}

int main() {
    // 1. 定义事件处理函数数组（直接用下标映射事件类型）
    EventHandler dispatcher[EVT_MAX_COUNT]; 

    // 2. 注册事件（极其简洁）
    dispatcher[EVT_BUTTON_PRESS] = on_button_press;
    dispatcher[EVT_SENSOR_READY] = on_sensor_ready;
    dispatcher[EVT_SYSTEM_ERROR] = on_system_error;
    
    printf("===== 模拟事件触发 =====\n");
    // 模拟不同的事件发生
    trigger_event(dispatcher, EVT_BUTTON_PRESS, 1);
    trigger_event(dispatcher, EVT_SENSOR_READY, 25);
    trigger_event(dispatcher, EVT_SYSTEM_ERROR, 404);

    return 0;
}