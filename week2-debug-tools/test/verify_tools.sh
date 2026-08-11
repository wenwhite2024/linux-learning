#!/bin/bash
# 验证 4 个调试工具都能跑通 demo 程序
set -u

cd "$(dirname "$0")/.."
BUILD=./build

PASS=0
FAIL=0

# 1. gdb: null_deref 应该崩在第 18 行
echo "=== gdb: null_deref 段错误定位 ==="
out=$(gdb -batch -ex "run" -ex "bt" "$BUILD/null_deref" 2>&1)
if echo "$out" | grep -q "SIGSEGV" && echo "$out" | grep -q "trigger"; then
    echo "[PASS] gdb 定位到 trigger 函数里的段错误"
    PASS=$((PASS+1))
else
    echo "[FAIL] gdb 未能定位"
    FAIL=$((FAIL+1))
    echo "$out" | tail -10
fi
echo

# 2. strace: syscalls_demo 应该看到 open/read/write/close
echo "=== strace: syscalls_demo syscall 序列 ==="
out=$(strace -e trace=openat,read,write,close "$BUILD/syscalls_demo" "$BUILD/null_deref" /tmp/strace_test_out 2>&1)
if echo "$out" | grep -q "openat" && echo "$out" | grep -q "read" && echo "$out" | grep -q "write"; then
    echo "[PASS] strace 看到 openat/read/write"
    PASS=$((PASS+1))
else
    echo "[FAIL] strace 输出异常"
    FAIL=$((FAIL+1))
    echo "$out" | tail -10
fi
rm -f /tmp/strace_test_out
echo

# 3. valgrind: mem_leak 应该报 320 bytes definitely lost
echo "=== valgrind: mem_leak 泄漏检测 ==="
out=$(valgrind --leak-check=full --error-exitcode=42 "$BUILD/mem_leak" 2>&1)
if echo "$out" | grep -q "definitely lost: 320 bytes"; then
    echo "[PASS] valgrind 检出 320 字节泄漏"
    PASS=$((PASS+1))
else
    echo "[FAIL] valgrind 输出异常"
    FAIL=$((FAIL+1))
    echo "$out" | tail -15
fi
echo

# 4. ASAN: oob_write 应该报 heap-buffer-overflow
echo "=== ASAN: oob_write 越界写检测 ==="
ASAN_BIN=/tmp/oob_asan_$$
gcc -fsanitize=address -g -O0 src/oob_write.c -o "$ASAN_BIN" 2>/dev/null
out=$("$ASAN_BIN" 2>&1)
code=$?
if echo "$out" | grep -q "heap-buffer-overflow"; then
    echo "[PASS] ASAN 检出 heap-buffer-overflow"
    PASS=$((PASS+1))
else
    echo "[FAIL] ASAN 未能检出（exit=$code）"
    FAIL=$((FAIL+1))
    echo "$out" | tail -10
fi
rm -f "$ASAN_BIN"
echo

echo "==== $PASS passed, $FAIL failed ===="
exit $FAIL