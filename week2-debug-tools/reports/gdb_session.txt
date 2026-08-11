# Day 1: gdb 学习记录
日期：2026-08-11
工具：gdb (Ubuntu 15.0.50.20240403)
对象：./build/null_deref（NULL 指针解引用 demo）

## 1. 第一次尝试：直接 watch 失败

$ gdb -tui ./build/null_deref
(gdb) watch arr[5]
No symbol "arr" in current context.

原因：程序还没启动，gdb 没有进程上下文，符号不可见。

## 2. 编译期踩坑

$ gdb ./build/null_deref
warning: Source file is more recent than executable.

原因：改完 null_deref.c 后忘了重新编译，binary 是旧版（没有 arr/i 这些变量）。
解决：cmake --build build，再进 gdb。

## 3. 正确流程（breakpoint -> run -> watch）

$ gdb -tui ./build/null_deref
(gdb) b 22
Breakpoint 1 at 0x115d: file src/null_deref.c, line 22.
(gdb) run
Starting program: ...
Breakpoint 1, main () at src/null_deref.c:22
(gdb) watch arr[5]
Hardware watchpoint 2: arr[5]
(gdb) c
Continuing.
Hardware watchpoint 2: arr[5]
Old value = 0
New value = 5
main () at src/null_deref.c:24
(gdb) print i
$1 = 5
(gdb) p arr[5]
$2 = 5

## 4. 学到的命令

| 命令 | 用途 | 已掌握 |
|------|------|--------|
| r (run) | 启动程序 | yes |
| b (break) | 设断点 | yes |
| c (continue) | 跑到下一个断点/watchpoint | yes |
| n (next) | 单步（不进入函数） | yes |
| s (step) | 单步（进入函数） | lazy |
| p (print) | 打印变量 | yes |
| watch | 变量变化时停 | yes |
| bt (backtrace) | 调用栈 | yes |
| info locals | 当前栈帧局部变量 | yes |
| q (quit) | 退出 | yes |

## 5. 关键认知

- "Source file is more recent than executable" 是常见警告 -> 改源码必 rebuild
- watch 在程序没跑前设不了（no symbol in current context）-> 先 break+run 再 watch
- 触发崩溃的 watch 是"找谁改了我"的标准打法
- step 和 next 在没有函数调用时行为相同 -> 别死记区别，遇到函数再区分

## 6. 还没掌握（按需学）

- step（下次有函数调用时）
- condition（下次循环崩时）
- thread（下次多线程时）
- set var（下次想避免重新编译时）
- generate-core-file（下次生产环境没现场时）
