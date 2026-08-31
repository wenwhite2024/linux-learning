# Day 2: strace 学习记录
日期：2026-08-12
工具：strace 6.8
对象：./build/{null_deref,syscalls_demo} + ../week1-file-io/build/config_parser

## 完成的练习

| # | 练习 | 关键观察 |
|---|------|----------|
| 1 | `strace -e write ./build/null_deref` | 空输出。程序在 *p=555 就崩，printf 之前没有 write。 |
| 2 | `strace -e trace=openat,read,write,close ./build/syscalls_demo ./src/null_deref.c /tmp/out.txt` | openat 拿到 fd=3 (源) / fd=4 (目标)，多次 read(3,buf,256)/write(4,buf,n) 循环。 |
| 3 | `strace -e trace=... ../week1-file-io/build/config_parser ../config/app.conf` | config_parser 全程只 read + close，因为只用 O_RDONLY；最后 printf 触发 write(1,...) 输出到 stdout。 |
| 4 | `strace -c ./build/syscalls_demo ...` | 统计表看出 read/write 各 4 次，0.00 ms 级别。 |

## 试过的选项

| 选项 | 用途 | 备注 |
|------|------|------|
| -o FILE | 输出到文件 | 跑过，避免和程序 stdout 混 |
| -T | 打印 syscall 耗时 | 跑过，能看到哪个 syscall 慢 |
| -tt | 微秒时间戳 | 跑过，看时序用 |

## 仅理论了解的（按需补）

| 选项 | 用途 | 触发场景 |
|------|------|----------|
| -s SIZE | 字符串长度加到 N 字节 | 默认 32 太短，看 read/write 内容要 -s 1024 |
| -f | 追踪 fork 出来的子进程 | 多进程程序调试时 |

## 关键认知

- **strace 让你看到 C 代码 → syscall 的对应关系**：do_copy() 高级函数就是 openat/read/write/close 的循环
- 崩溃前的 syscall 才有意义，崩后根本没机会触发
- 统计模式（-c）是"性能瓶颈在哪"的快速诊断工具
- strace 是排查"为什么这个文件打不开""为什么没输出"的**第一道工序**

## 还没掌握（按需学）

- -e signal=SIG（看 signal 派发）
- -e trace=network（socket 调试）
- -p PID（附加到运行进程——生产现场救命级）
- -k（看 syscall 调用栈，需要 unstripped binary）
