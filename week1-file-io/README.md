# week1-file-io

Linux 系统编程 · 第一周：文件 I/O 子主题。

## 这是什么

为**车载温度传感器检测程序（Capstone）**积累的 4 个文件 I/O 积木。每个程序都是一个最小可运行示例，对应 POSIX syscall 的一个核心用法。

| 程序 | 知识点 | 在 Capstone 里的角色 |
|---|---|---|
| `cp_sys` (`src/syscall_copy.c`) | `open` / `read` / `write` + errno | 通用文件读写模板（读 `/sys/.../temp`） |
| `dup2_redirect` (`src/dup2_redirect.c`) | `dup2` 重定向 stdout | 日志输出重定向 |
| `inotify_minimal` (`src/inotify_minimal.c`) | `inotify_init` / `add_watch` / `read` 事件循环 | 温度突变监听 |
| `config_parser` (`src/config_parser.c`) | 链表 + strdup + 错误处理 + shell 测试套件 | 解析阈值 / 采样间隔配置 |

## 构建

```bash
cd week1-file-io
cmake -B build
cmake --build build
```

CMake 默认 `-std=gnu11 -O3 -Wall -Wextra`。产物在 `build/` 下。

## 运行示例

```bash
./build/cp_sys src/syscall_copy.c /tmp/out.txt
./build/dup2_redirect -o /tmp/out.txt hello world
./build/inotify_minimal      # 另开终端: echo x >> /tmp/inotify_test.txt
./build/config_parser config/app.conf
```

## 测试

仅 `config_parser` 有 shell 测试套件（其他三个程序逻辑简单，暂未单测）：

```bash
./test/test_config_parser.sh
```

预期：`==== 11 passed, 0 failed ====`

## 项目结构

```
week1-file-io/
├── CMakeLists.txt
├── README.md
├── config/
│   └── app.conf                  # 示例配置
├── src/
│   ├── syscall_copy.c
│   ├── dup2_redirect.c
│   ├── inotify_minimal.c
│   └── config_parser.c
├── test/
│   ├── test_config_parser.sh
│   └── fixtures/                 # 测试数据
└── doc/                          # 学习笔记（待填）
```

## 设计决策（开放问题）

| 决策点 | 当前选择 | 替代方案 |
|---|---|---|
| `config_parser` 对缺等号行 | 宽容（warning + 跳过） | 严格（fatal error） |
| `inotify_minimal` 退出条件 | 无（外部 Ctrl+C） | 收到 SIGTERM 时优雅退出 |

## 学习路线

属于主线 `Linux系统编程 → Linux应用开发 → 操作系统 → 计算机网络 → ARM → RTOS → 车载Linux项目 → 实习` 的第一阶段。

下一周：[`week2-debug-tools/`](../week2-debug-tools/)：调试工具四件套（gdb/strace/valgrind/ASAN）。

## 来源 / 计划依据

学习路线由 Boss 直聘 / 猎聘上的嵌入式 Linux 开发岗 JD 反推而来（详见 memory 中的 `boss-zhipin-skill-checklist.md`）。