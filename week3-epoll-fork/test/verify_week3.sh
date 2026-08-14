#!/bin/bash
# Week 3 验收脚本：两个程序能否跑
cd "$(dirname "$0")/.."
BUILD=./build

PASS=0
FAIL=0

# 1. epoll_watch 能不能编译并启动
echo "=== epoll_watch 基本启动 ==="
out=$(echo "hello" | timeout 2 "$BUILD/epoll_watch" 2>&1)
code=$?
# TODO 阶段程序直接退出 1 是预期；Day 1 完成后应回显 "hello"
if [ "$code" -eq 0 ] || [ "$code" -eq 1 ]; then
    echo "[PASS] epoll_watch 能启动 (exit=$code)"
    PASS=$((PASS+1))
else
    echo "[FAIL] epoll_watch 启动异常 (exit=$code)"
    FAIL=$((FAIL+1))
    echo "$out"
fi
echo

# 2. mini_xargs 能不能编译并启动
echo "=== mini_xargs 基本启动 ==="
out=$(echo "a" | timeout 2 "$BUILD/mini_xargs" echo 2>&1)
code=$?
if [ "$code" -eq 0 ] || [ "$code" -eq 1 ]; then
    echo "[PASS] mini_xargs 能启动 (exit=$code)"
    PASS=$((PASS+1))
else
    echo "[FAIL] mini_xargs 启动异常 (exit=$code)"
    FAIL=$((FAIL+1))
    echo "$out"
fi
echo

echo "==== $PASS passed, $FAIL failed ===="
echo "(PASS 不代表实现完成，只代表程序能跑、不崩)"
exit $FAIL