#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>


//1.定义链表节点
typedef struct ConfigNode{
    char *key;
    char *value;
    struct ConfigNode *next;
} ConfigNode;

static ConfigNode *head = NULL;//全局链表头

//清理换行符
void trim_newline(char *buf){
    size_t len = strlen(buf);
    while(len>0 && (buf[len-1] =='\n' ||buf[len-1] =='\r')) 
    {
        buf[len-1] ='\0';
        len--;
    }
}

//链表尾插入新节点
int append_node(const char *key,const char *value){
    ConfigNode *node =(ConfigNode *)malloc(sizeof(ConfigNode));
    if(!node){
        perror("malloc node");
        return -1;
    }
    node->key = strdup(key);
    node->value = strdup(value);
    if(node->key == NULL || node->value == NULL){
        perror("strdup");
        free(node->key);
        free(node->value);
        free(node);
        return -1;
    }

    node->next = NULL;

    if(head==NULL){
        head = node;
        return 0;
    }
    ConfigNode *p = head;
    while(p->next!=NULL){
        p = p->next;
    }
    p->next = node;
    return 0;
}

//查找节点
ConfigNode *find_node(const char *key){
    ConfigNode *p = head;
    while(p!=NULL){
        if(strcmp(p->key,key)==0){
            return p;
        }
        p= p->next;
    }
    return NULL;
}

//解析文件中的每一行
void parse_line(char *line){
    trim_newline(line);
    //空行跳过
    if(strlen(line)==0)
        return;
    //查找=
    if(line[0] == '#' || line[0] == ';'){
        return;
    }
    char * eq_pos = strchr(line,'=');
    if(eq_pos==NULL){
        fprintf(stderr,"invalid line:%s\n",line);
        return;
    }
    //分割key和value
    *eq_pos = '\0'; //将‘=’替换为‘\0'
    char *key = line;
    char *value =eq_pos+1;
    //查重
    ConfigNode *exist = find_node(key);
    if(exist!=NULL){
        
        char* new_value =strdup(value);
        if(new_value == NULL){
           return;
        }
        free(exist->value);//防止内存泄漏
        exist->value = new_value;
        return;
    }
    append_node(key,value);
}

//解析配置文件
int parse_file(const char *filepath)
{
    int fd = open(filepath,O_RDONLY);
    if(fd == -1){
        perror("open config file");
        return 1;
    }

    //缓冲区，存一行
    char buf[1024];
    ssize_t n;
    char line_buf[1024]={0};
    int line_idx = 0;
    
    while((n=read(fd,buf,sizeof(buf))) >0){
        for(int i=0;i<n;i++){
            char ch = buf[i];
            
            if(ch =='\n'){
                line_buf[line_idx] = '\0';
                parse_line(line_buf);
                line_idx = 0;
                memset(line_buf,0,sizeof(line_buf));
            } else {
                if(line_idx<(int)sizeof(line_buf)-1){
                    line_buf[line_idx++] = ch;
                }
                else{
                    line_buf[line_idx] = '\0';
                    fprintf(stderr, "Line too long: %s\n", line_buf);
                    close(fd);
                    return -1;
                }
            }
        } 
    }
    if(n == -1){
            perror("read config file");
            close(fd);
            return -2;
        }
    if(line_idx>0)
    {
        line_buf[line_idx]='\0';
        parse_line(line_buf);
    }
    close(fd);
    return 0;
}

//遍历打印链表
void print_list(void){
    ConfigNode *p = head;
    printf("===========config list============\n");
    while(p!=NULL){
        printf("%s=%s\n",p->key,p->value);
        p = p->next;
    }
}

//释放链表
void free_list(void){
    ConfigNode *p = head;
    while(p!=NULL)
    {
        ConfigNode *tmp = p;
        p=p->next;
        free(tmp->key);
        free(tmp->value);
        free(tmp);
    }
    head =NULL;
}

int main(int argc,char *argv[]){
    if(argc != 2){
        fprintf(stderr,"用法：%s configfile\n",argv[0]);
        return 1;
    }
    int ret = parse_file(argv[1]);
    if(ret !=0){
        fprintf(stderr,"parse file failed ret=%d\n",ret);
        return 2;
    }

    print_list();
    free_list();
    return 0;
}

