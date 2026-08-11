#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

static int redirect_stdout(const char *filepath)
{
    int fd = open(filepath, O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (fd == -1) {
        return -1;
    }

    // 关键分支：fd恰好等于stdout(1)，不能dup2、不能close
    if (fd == STDOUT_FILENO) {
        return 0;
    }

    if (dup2(fd, STDOUT_FILENO) == -1) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int main(int argc, char* argv[])
{
    int printed = 0;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i],"-o") == 0){
            if(i+1 >= argc){
                fprintf(stderr,"用法：%s [-o outfile]\n",argv[0]);
                return 1;
            }
            const char *outpath = argv[i+1];
            int ret = redirect_stdout(outpath);
            if(ret == -1){
                fprintf(stderr,"redirect stdout failed: %s\n", strerror(errno));
                return 2;
            }
            i++;
            continue;
        }
        printf("%s\n", argv[i]);
        printed = 1;
    }
    if(printed == 0){
        printf("default message:no text argument given\n");
    }
    return 0;
}