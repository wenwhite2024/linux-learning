#!/bin/bash
# Week 7 Day 5: epoll_tcp_server 边界测试脚本

set -e

# 切换到项目根目录
cd "$(dirname "$0")/.."

echo "=== Week 7 Edge Case Tests ==="
echo

# 清理函数：确保退出时杀掉 server
cleanup() {
    if [ -n "$SERVER_PID" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
        echo "[Cleanup] Killing server (PID=$SERVER_PID)..."
        kill -TERM "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT

# 启动 server (后台)
echo "[Setup] Starting epoll_tcp_server..."
./build/epoll_tcp_server &
SERVER_PID=$!
sleep 1

# 检查 server 是否成功启动
if ! kill -0 "$SERVER_PID" 2>/dev/null; then
    echo "[FAIL] Server failed to start"
    exit 1
fi
echo "[OK] Server started (PID=$SERVER_PID)"
echo

# 辅助函数：获取当前 fd 数量
get_fd_count() {
    lsof -p "$1" 2>/dev/null | wc -l
}

# === 场景 1: client 突然断开 ===
echo "[Test 1] Client sudden disconnect"
INITIAL_FD=$(get_fd_count "$SERVER_PID")
echo "test" | timeout 2 ./build/tcp_echo_client || true
sleep 0.5
AFTER_FD=$(get_fd_count "$SERVER_PID")
if [ "$AFTER_FD" -le "$INITIAL_FD" ]; then
    echo "[PASS] FD count stable: $INITIAL_FD -> $AFTER_FD"
else
    echo "[WARN] FD count increased: $INITIAL_FD -> $AFTER_FD (possible leak)"
fi
echo

# === 场景 2: 多 client 并发 ===
echo "[Test 2] Multiple concurrent clients"
CLIENT_PIDS=()
for i in 1 2 3; do
    (echo "hello from client $i" | timeout 5 ./build/tcp_echo_client > /dev/null 2>&1) &
    CLIENT_PIDS+=($!)
done
# 只等待 client 进程，不等待 server
for pid in "${CLIENT_PIDS[@]}"; do
    wait "$pid" 2>/dev/null || true
done
echo "[PASS] All 3 clients completed"
echo

# === 场景 3: 大数据发送 (partial recv) ===
echo "[Test 3] Large data transfer (10KB)"
# 生成 10KB 随机数据，通过 base64 转为可打印字符
dd if=/dev/urandom bs=1024 count=10 2>/dev/null | base64 | head -c 10240 | timeout 5 ./build/tcp_echo_client > /dev/null 2>&1
echo "[PASS] Large data transfer completed"
echo

# === 场景 4: Echo 正确性验证 === 
echo "[Test 4] Echo correctness"
TEST_MSG="unique_test_string_12345"
RESPONSE=$(echo "$TEST_MSG" | timeout 5 ./build/tcp_echo_client 2>/dev/null | grep -o "Server:.*" | sed 's/Server: //')
if [ "$RESPONSE" = "$TEST_MSG" ]; then
    echo "[PASS] Echo matches: '$RESPONSE'"
else
    echo "[FAIL] Echo mismatch: expected '$TEST_MSG', got '$RESPONSE'"
fi
echo

# === 场景 5: Server 优雅关闭 ===
echo "[Test 5] Graceful shutdown"
kill -INT "$SERVER_PID"
sleep 1
if kill -0 "$SERVER_PID" 2>/dev/null; then
    echo "[WARN] Server still running after SIGINT, sending SIGTERM..."
    kill -TERM "$SERVER_PID" 2>/dev/null || true
    sleep 1
fi
if kill -0 "$SERVER_PID" 2>/dev/null; then
    echo "[FAIL] Server did not exit"
    exit 1
else
    echo "[PASS] Server exited cleanly"
fi
SERVER_PID=""  # 清理 trap 不再尝试杀
echo

# === 场景 6: fd 泄漏最终检查 ===
echo "[Test 6] Final fd leak check"
# 重新启动 server 检查初始状态
./build/epoll_tcp_server &
SERVER_PID=$!
sleep 1
INITIAL_FD=$(get_fd_count "$SERVER_PID")
echo "Initial FD count: $INITIAL_FD"

# 模拟 5 个 client 连接断开
for i in $(seq 1 5); do
    echo "test$i" | timeout 2 ./build/tcp_echo_client > /dev/null 2>&1 || true
done
sleep 1

FINAL_FD=$(get_fd_count "$SERVER_PID")
echo "Final FD count: $FINAL_FD"
if [ "$FINAL_FD" -le "$((INITIAL_FD + 1))" ]; then
    echo "[PASS] No significant fd leak"
else
    echo "[FAIL] Possible fd leak: $INITIAL_FD -> $FINAL_FD"
fi

kill -TERM "$SERVER_PID" 2>/dev/null || true
wait "$SERVER_PID" 2>/dev/null || true
SERVER_PID=""
echo

echo "=== All tests completed ==="