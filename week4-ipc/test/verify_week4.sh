#!/usr/bin/env bash
# verify_week4.sh — Week 4 骨架阶段验收
# 检查 4 个程序能编译 + 启动即退出（TODO 阶段）。
# Day 1-4 实现完成后，每个程序应替换为"实际功能"的测试。

set -e

cd "$(dirname "$0")/.."

echo "=== Week 4 骨架验收 ==="

# 配置 + 编译
if [ ! -d build ]; then
    mkdir build
fi
cmake -S . -B build > /dev/null
cmake --build build

PASS=0
FAIL=0

check_todo() {
    local prog=$1
    local expect_rc=$2    # TODO 阶段期望的退出码（1 = TODO 还没实现）
    shift 2
    local args=("$@")

    if [ ! -x "build/$prog" ]; then
        echo "[FAIL] $prog: 二进制不存在"
        FAIL=$((FAIL + 1))
        return
    fi

    set +e
    output=$(./build/"$prog" "${args[@]}" 2>&1)
    actual_rc=$?
    set -e

    if [ "$actual_rc" -eq "$expect_rc" ] && echo "$output" | grep -Eqi "TODO|Usage"; then
        echo "[PASS] $prog: 骨架阶段 OK"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $prog: rc=$actual_rc (期望 $expect_rc)，输出 = $output"
        FAIL=$((FAIL + 1))
    fi
}

# pipe_demo: 无参数启动应 return 1 + TODO 提示
check_todo pipe_demo 1

# fifo_chat: 无参数应报 Usage
check_todo fifo_chat 1

# signal_demo: 无参数启动应 return 1 + TODO 提示
check_todo signal_demo 1

# mmap_share: 无参数应报 Usage
check_todo mmap_share 1

echo
echo "=== 结果：$PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]