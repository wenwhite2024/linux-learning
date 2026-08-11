# valgrind 学习笔记

> **一句话**：运行时内存分析器。检测泄漏、越界、未初始化。

## 关键命令

| 命令 | 用途 |
|---|---|
| `valgrind ./prog` | 默认检查（泄漏 + 部分错误） |
| `valgrind --leak-check=full ./prog` | 显示每个泄漏的具体位置 |
| `valgrind --show-leak-kinds=all ./prog` | 显示所有类型泄漏（definitely/indirectly/possibly） |
| `valgrind --track-origins=yes ./prog` | 追踪未初始化值的来源 |
| `valgrind --tool=memcheck ./prog` | 显式指定 memcheck（默认） |

## 4 类内存错误

| 错误 | 含义 |
|---|---|
| **Invalid read** | 读未分配或已释放的内存 |
| **Invalid write** | 写未分配或已释放的内存 |
| **Use of uninitialised value** | 用了未初始化的变量 |
| **Memory leak** | malloc 后没 free（细分见下） |

## 4 类内存泄漏

| 类型 | 含义 | 严重度 |
|---|---|---|
| **definitely lost** | malloc 了，没有任何指针指着了 | 🔴 必修 |
| **indirectly lost** | 通过 definitely lost 指针间接引用的 | 🔴 必修 |
| **possibly lost** | 指针被移到内存中间（不一定是 malloc 返回值） | 🟡 看情况 |
| **still reachable** | 程序退出时仍可达（通常全局变量或长生命周期指针） | 🟢 多数情况可忽略 |

## Demo 报告：`mem_leak` 的泄漏检测

```bash
$ valgrind --leak-check=full --show-leak-kinds=all ./build/mem_leak
==12345== Memcheck, a memory error detector
==12345== Copyright (C) 2002-2024, and GNU GPL'd, by Julian Seward et al.
==12345== Using Valgrind-3.22.0 and LibVEX; rerun with -h for copyright info
==12345== Command: ./build/mem_leak
==12345== 
done. now check valgrind output.
==12345== 
==12345== HEAP SUMMARY:
==12345==     in use at exit: 320 bytes in 5 blocks
==12345==   total heap usage: 5 allocs, 0 frees, 320 bytes allocated
==12345== 
==12345== 320 bytes in 5 blocks are definitely lost in loss record 1 of 1
==12345==    at 0x4848899: malloc (in /usr/libexec/valgrind/vgpreload_memcheck-amd64-linux.so)
==12345==    by 0x10916E: trigger_leak (src/mem_leak.c:15)
==12345==    by 0x1091D2: main (src/mem_leak.c:32)
==12345== 
==12345== LEAK SUMMARY:
==12345==   definitely lost: 320 bytes in 5 blocks
==12345==   indirectly lost: 0 bytes in 0 blocks
==12345==     possibly lost: 0 bytes in 0 blocks
==12345==   still reachable: 0 bytes in 0 blocks
==12345== ERROR SUMMARY: 1 errors from 1 contexts (suped: 0)
```

**结论**：`trigger_leak` 第 15 行的 `malloc` 5 次都没 free，**definitely lost 320 字节**。

## 跑一遍 week1 的 config_parser

```bash
$ valgrind --leak-check=full ./week1-file-io/build/config_parser ../week1-file-io/config/app.conf
==...== HEAP SUMMARY:
==...==     in use at exit: 0 bytes in 0 blocks
==...==   total heap usage: 6 allocs, 6 frees, X bytes allocated
==...== All heap blocks were freed -- no leaks are possible
```

**结论**：0 泄漏。说明你修对了 strdup + free_list 的配对。

## 常见坑

1. **没加 `-g`** → 看不到具体行号
2. **运行慢 ~10-50x** → 不要在 release 上跑
3. **glibc 自己的代码泄漏** → 用 `--suppressions=`
4. **只看 `definitely lost`** → 其他类型要看，但优先级低

## valgrind vs ASAN

| | valgrind | ASAN |
|---|---|---|
| 速度 | ~10-50x 慢 | ~2-3x 慢 |
| 编译要求 | 只需 `-g` | 需要 `-fsanitize=address` |
| 误报 | 少 | 稍多 |
| 子工具 | memcheck / callgrind / cachegrind | 仅内存 |
| 嵌入式 | 不支持 ARM 交叉编译版本 | 跨平台 |

**结论**：CI 用 ASAN（快），深度排查用 valgrind（细）。