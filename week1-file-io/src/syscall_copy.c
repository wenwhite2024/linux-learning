#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stddef.h>

//1.错误枚举
enum {
    ERR_USAGE=1,
    ERR_SRC,
    ERR_DST,
    ERR_IO,
};

static ssize_t full_write(int fd,const void *buf,size_t count){
    const char *p =buf;
    size_t left = count;
    while(left>0){
        //管道、socket、套接字、FIFO：非常容易出现**部分写入（short‑write）**
        ssize_t w = write(fd,p,left);
        if(w ==-1){
            if(errno==EINTR)
            {
                continue;
            }
            return -1;
        }
        left-=(size_t)w;
        p+=w;
    }
    return (ssize_t)count;
}


//2.核心API实现
int copy_file(const char *filein,const char *fileout){
    
    //1.打开源文件（只读
    int fd_in=open(filein,O_RDONLY);
    if(fd_in==-1){
        fprintf(stderr,"[%s]open failed:%s\n",filein,strerror(errno));
        return ERR_SRC;
    }
    //2.打开目标文件
    int fd_out=open(fileout,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if(fd_out==-1){

        fprintf(stderr,"[%s]open failed:%s\n",fileout,strerror(errno));
        close(fd_in);
        return ERR_DST;
    }

    //3.准备缓冲区搬运数据
    char buf[1024];
    ssize_t bytes_read,bytes_write;

    //4.循环搬运数据
    while((bytes_read = read(fd_in, buf, sizeof(buf))) > 0) {
        if(full_write(fd_out,buf,bytes_read)==-1){
            fprintf(stderr,"[%s]write failed:%s\n",fileout,strerror(errno));
            close(fd_in);
            close(fd_out);
            return ERR_IO;
        }
    }
    if(bytes_read==-1){
        fprintf(stderr,"[%s]read failed:%s\n",filein,strerror(errno));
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