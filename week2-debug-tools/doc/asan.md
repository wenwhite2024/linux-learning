# ASAN 学习笔记

> **一句话**：AddressSanitizer。编译期插入运行时检查，比 valgrind 快 ~5x。

## 用法

```bash
# 编译时加 flag
gcc -fsanitize=address -g -O0 src/oob_write.c -o /tmp/oob_asan

# 运行时直接跑
/tmp/oob_asan
```

不需要额外工具，编译器把检查代码直接编进二进制里。

## 关键编译选项

| 选项 | 用途 |
|---|---|
| `-fsanitize=address` | 启用 ASAN（核心） |
| `-g` | 必需：保行号信息 |
| `-O0` 或 `-O1` | 不要用 `-O2+`，会丢失一些栈变量 |
| `-fsanitize=undefined` | 顺便开 UBSan（UB 检测） |

## Demo 报告：`oob_write` 的越界写

### 1. 普通编译 + 跑（悄悄写坏内存）
```bash
$ gcc -g src/oob_write.c -o /tmp/oob_normal
$ /tmp/oob_normal
arr[0..4] = 0 10 20 30 40
# 看上去正常，但 arr[10] 已经悄悄写到了 malloc 元数据附近
```

### 2. ASAN 编译 + 跑（精准报错）
```bash
$ gcc -fsanitize=address -g -O0 src/oob_write.c -o /tmp/oob_asan
$ /tmp/oob_asan
=================================================================
==12345==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x...
WRITE of size 4 at 0x... thread T0
    #0 0x... in main src/oob_write.c:22
    #1 0x... in __libc_start_call_main
    ...
0x... is located 0 bytes to the right of 5-byte region [0x..., 0x...)
allocated by thread T0 here:
    #0 0x... in malloc
    #1 0x... in main src/oob_write.c:14
...
SUMMARY: AddressSanitizer: heap-buffer-overflow src/oob_write.c:22
```

**结论**：第 22 行 `arr[10] = 999;` 越界写了 5×4=20 字节区域的右边。

## ASAN 能检的内存错误

| 类型 | ASAN |
|---|---|
| heap buffer overflow | ✅ |
| stack buffer overflow | ✅ |
| use after free | ✅ |
| double free | ✅ |
| use after return | ✅（需要 `-fsanitize=address -fsanitize-address-use-after-return`） |
| memory leak | ❌（用 LeakSanitizer 或 `-fsanitize=leak`） |

## 性能开销

| 模式 | CPU 慢 | 内存多 |
|---|---|---|
| Release 默认 | 1x | 1x |
| ASAN debug | 2x | 3x |
| ASAN + UBSan | 3x | 3x |

调试 build 开，release 关。

## ASAN 跑 mem_leak（需要 LeakSanitizer）

```bash
$ gcc -fsanitize=address -g src/mem_leak.c -o /tmp/mem_asan
$ /tmp/mem_asan
==...== LeakSanitizer: detected memory leaks
==...== 320 byte(s) leaked in 5 allocation(s).
```

ASAN 默认带 LeakSanitizer，**不用额外开**。

## 常见坑

1. **没加 `-g`** → 看不到行号
2. **开了 `-O2+`** → 栈变量被优化掉，use-after-return 检不到
3. **链接了不带 ASAN 的库** → 库里泄漏 ASAN 检不到
4. **Docker 里跑** → 内存多 3x 可能被 OOM-killer 干掉

## 与 valgrind 的取舍

| 场景 | 推荐 |
|---|---|
| CI / 自动化测试 | **ASAN**（快） |
| 复杂 legacy 代码首次排查 | **valgrind**（细） |
| 不能重新编译（如 release 包） | **valgrind** |
| ARM 嵌入式 | **ASAN**（valgrind 难移植） |

**我的选择**：Capstone 项目里 CI 用 ASAN，本地深度排查偶尔用 valgrind。