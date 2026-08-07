#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

//1.错误枚举
enum {
    ERR_USAGE=1,
    ERR_SRC,
    ERR_DST,
    ERR_IO,
};

//2.核心API实现
int copy_file(const char *filein,const char *fileout){
    
    //1.打开源文件（只读
    int fd_in=open(filein,O_RDONLY);
    if(fd_in==-1){
        int saved_errno = errno;
        fprintf(stderr,"[%s]open failed:%s\n",filein,strerror(saved_errno));
        return ERR_SRC;
    }
    //2.打开目标文件
    int fd_out=open(fileout,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd_out==-1){
        int saved_errno = errno;
        fprintf(stderr,"[%s]open failed:%s\n",fileout,strerror(saved_errno));
        close(fd_in);
        return ERR_DST;
    }

    //3.准备缓冲区搬运数据
    char buf[1024];
    ssize_t bytes_read,bytes_write;

    //4.循环搬运数据
    while((bytes_read = read(fd_in, buf, sizeof(buf))) > 0) {
        bytes_write = write(fd_out, buf, bytes_read);
        if(bytes_write != bytes_read) {
            int saved_errno = errno;
            fprintf(stderr,"[%s]write failed:%s\n",fileout,strerror(saved_errno));
            close(fd_in);
            close(fd_out);
            return ERR_IO;
        }
    }
    if(bytes_read==-1){
        int saved_errno = errno;
        fprintf(stderr,"[%s]read failed:%s\n",filein,strerror(saved_errno));
        close(fd_in);
        close(fd_out);
        return ERR_IO;
    }

    //5.关闭文件
    close(fd_in);
    close(fd_out);

    return 0;
}



//4.主程序测试
int main(int argc,char* argv[]){

    if(argc!=3) return ERR_USAGE;
    int code=copy_file(argv[1],argv[2]);
    return code;
}