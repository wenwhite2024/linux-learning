#include <stdio.h>
#include <string.h>

// 定义一个安全的缓冲区大小（模拟嵌入式设备中有限的内存）
#define BUFFER_SIZE 32 

void parse_command(const char *raw_data) {
    char cmd_type[BUFFER_SIZE];
    char cmd_value[BUFFER_SIZE];
    
    // 初始化缓冲区，防止残留垃圾数据
    memset(cmd_type, 0, BUFFER_SIZE);
    memset(cmd_value, 0, BUFFER_SIZE);

    printf(">>> 收到原始报文: \"%s\"\n", raw_data);

    // 1. 查找指令和参数的分隔符 ':'
    const char *colon_ptr = strchr(raw_data, ':');
    if (colon_ptr == NULL) {
        printf("!!! 解析失败：未找到 ':' 分隔符\n\n");
        return;
    }

    // 2. 安全提取指令类型 (使用 strncpy)
    // 计算指令部分的长度
    int cmd_len = colon_ptr - raw_data;
    
    // 防御性编程：如果指令太长，截断它！
    if (cmd_len >= BUFFER_SIZE) {
        printf("!!! 警告：指令类型过长，已截断！\n");
        cmd_len = BUFFER_SIZE - 1; 
    }
    
    // 核心安全操作：限制拷贝长度，并手动补 '\0'
    strncpy(cmd_type, raw_data, cmd_len);
    cmd_type[cmd_len] = '\0'; 

    // 3. 安全提取参数值 (跳过 ':')
    // 核心安全操作：使用 snprintf 代替 sprintf，防止越界
    // snprintf 最多只会写入 BUFFER_SIZE 个字节（包含 '\0'）
    snprintf(cmd_value, BUFFER_SIZE, "%s", colon_ptr + 1);

    printf("    [解析结果] 指令: \"%s\" | 参数: \"%s\"\n\n", cmd_type, cmd_value);
}

int main() {
    // 测试用例 1：正常报文
    parse_command("CMD:SET_TEMP,VAL:25.5\r\n");

    // 测试用例 2：超长报文（模拟恶意攻击或异常数据）
    // 这个字符串长度远超 BUFFER_SIZE，看看我们的防御机制是否生效
    parse_command("SUPER_LONG_CMD:12345678901534654734325436546345342654742345678901234567890\r\n");

    // 测试用例 3：格式错误的报文
    parse_command("NO_COLON_HERE");

    return 0;
}