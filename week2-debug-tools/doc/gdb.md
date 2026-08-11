# gdb 学习笔记

> **一句话**：GNU Debugger。程序崩溃时让你停在出错的那一行。

## 关键命令（7 个够用）

| 命令 | 用途 | 例子 |
|---|---|---|
| `break <loc>` | 设断点（行号 / 函数名） | `break main`、`break src/null_deref.c:18` |
| `run [args]` | 启动程序 | `run /tmp/foo` |
| `next` | 单步（**不进入函数**） | `next` |
| `step` | 单步（**进入函数**） | `step` |
| `print <expr>` | 打印变量 | `print ptr`、`print *ptr`、`print arr[3]` |
| `watch <expr>` | 监视变量变化（变化时停） | `watch counter` |
| `backtrace` | 调用栈 | `backtrace` 或 `bt` |

辅助：
- `info breakpoints` — 看所有断点
- `delete N` — 删第 N 个断点
- `continue` — 继续跑到下一个断点
- `quit` — 退出 gdb

## Demo 报告：`null_deref` 段错误定位

### 1. 触发崩溃
```bash
$ ./build/null_deref
段错误 (核心已转储)
```
退出码 139 = 128 + SIGSEGV(11)。

### 2. gdb 复现并定位
```bash
$ gdb -tui ./build/null_deref
(gdb) run
Program received signal SIGSEGV, Segmentation fault.
0x000055555555515b in trigger (depth=42) at src/null_deref.c:18
18          *ptr = depth;
(gdb) print ptr
$1 = (int *) 0x0
(gdb) backtrace
#0  trigger (depth=42) at src/null_deref.c:18
#1  main (argc=1, argv=0x7fffffffdc78) at src/null_deref.c:24
```

**结论**：第 18 行 `*ptr = depth;` 触发 SIGSEGV，`ptr` 是 NULL。指针 `ptr` 在第 17 行被显式赋为 NULL。

### 关键观察

- gdb 默认会停在**出错那一行**，而不是崩溃点附近
- `backtrace` 告诉你**怎么走到这里的**（调用栈）
- 没有 `-g` 编译会看到一堆 `??` 行号，必须编译时加 `-g`

## 常见坑

1. **编译没加 `-g`** → gdb 看不到行号，只能看汇编
2. **优化等级太高**（`-O3`）→ 变量被优化掉，看不到 `print var`
3. **`print` 不带括号看指针内容** → `print ptr` 看到地址，`print *ptr` 看值
4. **多线程程序**断点停不下来 → 用 `thread N` 切到对应线程

## 与其他工具对比

- **gdb** vs **strace**：gdb 看 C 级别现场，strace 看 syscall 级别
- **gdb** vs **valgrind/ASAN**：gdb 是事后定位崩溃点，valgrind/ASAN 是事前检测

## 在 Capstone 中的角色

- 报警线程崩溃 → gdb 拉 coredump 看栈
- 温度读数突变 → gdb watch 变量
- 阈值改了不生效 → gdb 单步看条件分支