# week2-debug-tools

Linux 系统编程 · 第二周：调试工具四件套。

> **从"会写程序"到"会找程序问题"。**

## 为什么这周特别重要

Boss 直聘上嵌入式 Linux 工程师 JD **100% 出现 "gdb / 调试工具" 相关要求**，
而我之前只写代码、不调试。这周的核心目标就是把这个短板补上。

调试能力 ≠ 工具熟练度，而是 **"看到崩溃能立刻定位 + 看到性能问题能拆解"**。
光会 `gdb` 命令不够，要能在生产现场快速判断走哪条路。

## 4 个工具 + 4 个故意写错的 demo

每个工具配一个最小可复现的 demo 程序：
**故意写错 → 用工具定位 → 修复 → 记录报告**。

| 工具 | 解决什么问题 | Demo 程序 (`src/`) | 关键命令 |
|---|---|---|---|
| **gdb** | 段错误 / core dump / 断点跟踪 | `null_deref.c` | `break` `run` `print` `backtrace` |
| **strace** | 看程序与内核的所有 syscall | `syscalls_demo.c` | `strace -e trace=open,read,write` |
| **valgrind** | 内存泄漏 / 未初始化读 | `mem_leak.c` | `valgrind --leak-check=full` |
| **ASAN** | 越界 / use-after-free / 双重 free | `oob_write.c` | `-fsanitize=address` |

## 学习路径（每工具 1 天，共 4 天）

### Day 1：gdb
- 装 `sudo apt install gdb`
- 跑 `gdb -tui build/null_deref`（TUI 模式）
- 掌握：`break`、`run`、`next`、`step`、`print`、`watch`、`backtrace`
- 作业：`doc/gdb.md` 里写一段记录：从 SIGSEGV 触发到定位到第几行

### Day 2：strace
- 装 `sudo apt install strace`
- 跑 `strace -e trace=open,read,write,close ./build/syscalls_demo`
- 重点：**第一次看到你的代码怎么调内核**
- 作业：`doc/strace.md` 里记录 `config_parser` 跑 `app.conf` 的 syscall 序列

### Day 3：valgrind
- 装 `sudo apt install valgrind`
- 跑 `valgrind --leak-check=full ./build/mem_leak`
- 区分：definitely lost / indirectly lost / possibly lost
- 作业：`doc/valgrind.md` 里对 `week1-file-io/build/config_parser` 跑一遍

### Day 4：ASAN
- 不需要装，但要会用：编译时加 `-fsanitize=address`
- 跑 `gcc -fsanitize=address -g src/oob_write.c -o /tmp/oob_asan`
- 比 valgrind **快 5-10x**，可放 CI 里
- 作业：`doc/asan.md` 里写 ASAN vs valgrind 的取舍

## 验收标准

每完成一个工具，要求满足：

1. ✅ 工具装好了（`which gdb` / `strace -V` / `valgrind --version` / `gcc -fsanitize=address` 通过）
2. ✅ Demo 程序能复现 bug
3. ✅ 工具能定位 bug（截图/输出留档到 `reports/`）
4. ✅ 在 `doc/<tool>.md` 写了笔记：一句话用途、5-10 个关键命令、demo 报告

## 文件结构

```
week2-debug-tools/
├── README.md                # 本文件
├── CMakeLists.txt           # 构建系统
├── src/
│   ├── null_deref.c         # gdb demo
│   ├── mem_leak.c           # valgrind demo
│   ├── oob_write.c          # ASAN demo
│   └── syscalls_demo.c      # strace demo
├── doc/
│   ├── gdb.md               # Day 1 笔记
│   ├── strace.md            # Day 2 笔记
│   ├── valgrind.md          # Day 3 笔记
│   └── asan.md              # Day 4 笔记
├── reports/                 # 工具输出留档
└── test/
    └── verify_tools.sh      # 验证 4 个工具都能跑通
```

## 与 Capstone 的关系

这些工具在 Capstone（车载温度传感器）阶段会每天用：

| 场景 | 工具 |
|---|---|
| 温度读不到，sysfs 路径不对 | **strace** 看 open 返回值 |
| 报警线程崩溃 | **gdb** + core dump |
| 跑 24 小时内存缓慢上涨 | **valgrind** 或 **ASAN**（更推荐 ASAN，跑 CI） |
| 阈值改了不生效 | **gdb** watch 变量 |

不熟练工具 = Capstone 写完也不敢上线。

## 边界（这周**不做**什么）

- 不学 gdb 全部命令（重点掌握 7 个：`break/run/next/step/print/watch/backtrace`）
- 不学 valgrind 全部工具（只学 memailgrind 一个子工具）
- 不学 perf / bpftrace / systemtap（太深，下周或更后再说）
- 不写 Capstone（Capstone 整合在路线末端）

## 风险

- valgrind 不支持 ARM 交叉编译版本 → 在 x86 上跑通就行，移植到 ARM 时再查替代品
- ASAN 会让程序变慢 ~2x、内存占用 +3x → 仅 debug build 用，release 关闭
- strace 在容器里可能被 seccomp 限制 → 本地裸机跑没事

## 进度跟踪

用 TaskList 工具，每个工具一条任务，4 天完成。