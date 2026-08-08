#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

int main(int argc, char* argv[]){
    int fd_out = -1;
    int printed = 0;//标记是否打印过text参数
    //解析命令行参数，寻找 -o，打印text
    for(int i=1;i<argc;i++){
        if(strcmp(argv[i],"-o")==0){
            //判断是否缺少文件名
            if(i+1 >=argc){
                fprintf(stderr,"用法：%s [-o outfile]\n",argv[0]);
                return 1;
            }
            //打开输出文件
            fd_out = open(argv[i+1],O_WRONLY|O_CREAT|O_TRUNC,0644);
            if(fd_out==-1)
            {
                int saved_errno = errno;
                fprintf(stderr,"open file failed:%s\n",strerror(saved_errno));
                return 2;
            }
            if(dup2(fd_out,STDOUT_FILENO)==-1){
                int saved_errno = errno;
                fprintf(stderr,"dup2 failed:%s\n",strerror(saved_errno));
                close(fd_out);
                return 3;
            }
            close(fd_out);
            //跳过文件名
            i++;
            continue;
        }
        //处理普通参数
        printf("%s\n",argv[i]);
        printed = 1;


        
    }
    if(printed==0){
        printf("default message:no text argument given\n");
    }
    return 0;

}