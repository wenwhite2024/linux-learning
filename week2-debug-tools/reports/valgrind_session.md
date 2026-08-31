# Day 3: valgrind 学习记录
日期：2026-08-13
工具：valgrind-3.22.0
对象：./build/mem_leak + ../week1-file-io/build/config_parser

## 完成的练习

| # | 练习 | 关键观察 |
|---|------|----------|
| 1 | `valgrind --leak-check=full --show-leak-kinds=all ./build/mem_leak` | definitely lost: 320 bytes in 5 blocks，定位到 mem_leak.c:15 的 malloc。 |
| 2 | `valgrind --leak-check=full ../week1-file-io/build/config_parser ../config/app.conf` | 0 泄漏（all heap blocks were freed）。验证 week1 strdup 修复是对的。 |
| 3 | Debug vs Release build 对比 | Release (-O3) 看不到行号（优化掉了），Debug (-g -O0) 行号完整。 |

## 试过的选项

| 选项 | 用途 | 备注 |
|------|------|------|
| --leak-check=full | 显示每个泄漏的具体行号 | 必加 |
| --show-leak-kinds=all | 显示 4 类泄漏（默认只显示 definitely+possibly） | 跑过 |
| 默认（不加 --leak-check=full） | 只给 summary，不给行号 | 跑过作为对照 |

## 4 类泄漏的工程理解

| 类型 | 含义 | 处理 |
|------|------|------|
| definitely lost | malloc 后无指针引用 | 必修 |
| indirectly lost | 通过 definitely lost 指针间接引用 | 必修（修根因） |
| possibly lost | 指针被移到内存中间 | 看上下文判定 |
| still reachable | 程序退出时仍可达（多见于全局指针） | 一般可忽略 |

## 三大工具场景对比

| 场景 | 用谁 |
|------|------|
| 程序崩溃看栈 | gdb |
| 看程序跟内核交互 | strace |
| 内存错误 / 泄漏排查 | valgrind |
| CI 自动化 | ASAN（明天学） |

## 关键认知

- valgrind 不需要重新编译加 flag（-g 就够），但行号依赖 -g
- "all heap blocks were freed" 是最想看到的一句话
- valgrind 比 gdb 慢10-50x，不能在 release 用，但 debug 排查阶段值得
- Release build 跑 valgrind 看不到行号是常见误区——必须先 -DCMAKE_BUILD_TYPE=Debug

## 还没掌握（按需学）

- --tool=callgrind（性能分析 / 调用次数）
- --track-origins=yes（追 uninit 源头）
- 抑制文件 --suppressions=（屏蔽第三方库假阳性）
