#include <stdio.h>  //printf()
#include <string.h> //strlen()
#include <unistd.h> //write()/close()
#include <fcntl.h>  //open() O_RDWR O_CREAT O_TRUNC
#include <time.h>   //time()

#define LOG_FILE "system.log"

//安全的日志记录函数
void log_message(int fd,const char *message){


    // 2. 获取当前时间戳
    time_t now = time(NULL);
    char time_buf[64];
    
    // 第一步：先把 ctime 的结果复制过来，不加任何前后缀
    snprintf(time_buf, sizeof(time_buf), "%s", ctime(&now));
    
    // 第二步：抹掉 ctime 自带的换行符
    char *nl = strchr(time_buf, '\n');
    if (nl) *nl = '\0'; 
    
    // 第三步：现在安全地拼接前缀和后缀
    // 注意：这里用 snprintf 把格式化后的字符串写回 time_buf 本身是安全的，
    // 但为了绝对安全，我们可以用一个新数组，或者直接原地追加（因为抹掉\n后空间足够）
    char final_time_buf[64];
    snprintf(final_time_buf, sizeof(final_time_buf), "[Timestamp: %s] ", time_buf);

    // 3. 写入时间戳
    ssize_t byte_written = write(fd, final_time_buf, strlen(final_time_buf));
    if(byte_written==-1){
        perror("!!!日志写入时间戳失败");
    }

    //4.写入日志内容
    byte_written=write(fd,message,strlen(message));
    if(byte_written==-1){
        perror("!!!日志写入内容失败");
    }

    //5.写入换行符
    write(fd,"\n",1);
}

int main(){
    printf(">>>开始写入系统日志...\n");
    //1.打开文件
    //O_WRONLY:只写模式，O_CREAT:文件不存在则创建，O_APPEND:追加写入，O_TRUNC:清空文件内容
    //0644:文件权限，rw-r--r--
    int fd=open(LOG_FILE,O_WRONLY|O_CREAT|O_APPEND,0644);
    if(fd==-1){
        perror("!!!日志文件打开失败");//perror()会打印出错误原因
        return 0;
    }
    log_message(fd,"System booting up...");
    log_message(fd,"Sensor initialized successfully.");
    log_message(fd,"Warning:CPU temperature is high!");

    //6.关闭文件（释放资源）
    close(fd);

    printf(">>>日志写入完成，请检查%s文件内容\n",LOG_FILE);
    return 0;
}