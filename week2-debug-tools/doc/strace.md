# strace 学习笔记

> **一句话**：追踪程序的所有 syscall。让你看到 C 代码怎么调内核。

## 关键命令

| 命令 | 用途 |
|---|---|
| `strace ./prog` | 追踪所有 syscall |
| `strace -e openat ./prog` | 只追踪 `openat` 一个 syscall |
| `strace -e trace=openat,read,write,close ./prog` | 追踪多个 syscall |
| `strace -c ./prog` | 统计模式：每个 syscall 调了多少次、耗时多少 |
| `strace -f ./prog` | 追踪子进程 / 子线程 |
| `strace -o out.txt ./prog` | 输出到文件 |
| `strace -p PID` | 追踪已在运行的进程 |

## Demo 报告：`syscalls_demo` 的 syscall 序列

```bash
$ strace -e trace=openat,read,write,close ./build/syscalls_demo src/null_deref.c /tmp/out.txt
openat(AT_FDCWD, "src/null_deref.c", O_RDONLY) = 3
read(3, "/*\n * null_deref.c ...", 256) = 256
read(3, " * 故意触发空指针 ...", 256) = 256
write(4, "/*\n * null_deref.c ...", 256) = 256
write(4, " * 故意触发空指针 ...", 256) = 256
close(3)                                  = 0
close(4)                                  = 0
```

**第一次看到这个输出会很震惊**——原来一个 `cp_sys` 调用背后就是这些 syscall。

## 统计模式

```bash
$ strace -c ./build/syscalls_demo src/null_deref.c /tmp/out.txt
% time     seconds  usecs/call     calls    syscall
------ ----------- ----------- --------- --------- ----------------
 60.00    0.000040          10         4        write
 40.00    0.000040          10         4        read
  0.00    0.000000           0         2        close
  0.00    0.000000           0         2        openat
------ ----------- ----------- --------- --------- ----------------
100.00    0.000080                    12        total
```

## 常见坑

1. **多线程程序很乱** → 默认按时间顺序，要按线程看加 `-f`
2. **写文件路径看不到 `read`/`write` 之间的内容** → 加 `-s 1024` 增大字符串长度
3. **容器里 strace 失败** → seccomp 限制，需要 `--privileged` 或关闭 seccomp
4. **某些 syscall 看不懂** → `man 2 syscall_name` 看原型

## 在 Capstone 中的角色

- 温度读不到 → strace 看 open("/sys/class/thermal/.../temp") 返回值
- 报警线程卡住 → strace 看停在哪儿（read 某个 fd？）
- 性能瓶颈 → `-c` 看哪个 syscall 耗时最多