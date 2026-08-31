# Day 4: ASAN 学习记录
日期：2026-08-13
工具：gcc -fsanitize=address / -fsanitize=undefined
对象：src/oob_write、src/null_deref、../week1-file-io/src/config_parser

## 完成的练习

| # | 练习 | 关键观察 |
|---|------|----------|
| 1 | `gcc -fsanitize=address -g -O0 src/oob_write.c -o /tmp/oob_asan && /tmp/oob_asan` | heap-buffer-overflow，定位 oob_write.c:22 arr[10]=999。 |
| 2 | `valgrind --leak-check=full ./build/oob_write` | 同一 bug 也被 valgrind 抓到，但 ASAN 输出更详细（"0 bytes to the right of 20-byte region"），且快很多。 |
| 3 | `gcc -fsanitize=address ../week1-file-io/src/config_parser.c` 跑 test_dupkey.conf 和 app.conf | 0 errors。验证 week1 strdup 修复在 ASAN 下也成立。重复 key 业务逻辑不是 ASAN 管的范围。 |
| 4 | `gcc -fsanitize=undefined -g -O0 src/null_deref.c -o /tmp/null_ubsan` | runtime error: member access within null pointer of type 'int'，定位 null_deref.c:22。 |

## 编译 flag 模板

| 场景 | 命令 |
|------|------|
| 仅 ASAN | `gcc -fsanitize=address -g -O0 src.c -o out` |
| ASAN + UBSan | `gcc -fsanitize=address,undefined -g -O0 src.c -o out` |
| CI 标准 | 同上，跑一次覆盖大部分内存和 UB 错误 |

## ASAN 能检的错误

| 错误 | ASAN |
|------|------|
| heap buffer overflow | yes |
| stack buffer overflow | yes |
| use-after-free | yes |
| double free | yes |
| 内存泄漏 | yes（LeakSanitizer 自带） |
| 未初始化读 | no（用 MSan） |

## ASAN vs valgrind 决策表

| 场景 | 用谁 |
|------|------|
| CI / 自动化测试 | ASAN（快 5x） |
| 复杂 legacy 代码首次排查 | valgrind（细） |
| 不能重新编译（线上 release 包） | valgrind |
| ARM 嵌入式 | ASAN（valgrind 难移植） |
| 单元测试 | ASAN |
| 性能分析（cache miss / callgrind） | valgrind callgrind |

## 关键认知

- ASAN 必须**重新编译**才生效，不能拿 release 包直接跑
- 同一 bug（oob_write 越界），ASAN 输出比 valgrind 更详细精确
- ASAN + UBSan 一起开 = 覆盖大部分运行时错误，CI 标准做法
- ASAN 不管"业务逻辑对错"（如重复 key 覆盖），只管"内存对错"

## 还没掌握（按需学）

- `-fsanitize=memory`（MSan，未初始化读）
- `-fsanitize-address-use-after-scope`（检测栈变量出作用域后被用）
- Suppression 文件（屏蔽第三方库假阳性）
