#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"
PORT=18080
RESULTS_DIR=""

cd "$PROJECT_DIR"

# 1. 构建
echo "[verify] building project..."
cmake -B "$BUILD_DIR" . >/dev/null
cmake --build "$BUILD_DIR" >/dev/null

# 2. 单元测试
echo "[verify] running unit tests..."
"$BUILD_DIR/test_protocol"

# 3. 集成测试：启动 server，用 netcat 发送命令
echo "[verify] running integration tests..."

# 使用临时配置避免占用默认端口
CONF="$BUILD_DIR/verify.conf"
cat > "$CONF" <<EOF
port=$PORT
temp_min=20.0
temp_max=30.0
temp_interval_ms=1000
client_idle_timeout_ms=800
client_partial_timeout_ms=300
log_rate_limit_per_second=5
log_file=$BUILD_DIR/verify.log
EOF

# 只统计本轮测试产生的日志。
: > "$BUILD_DIR/verify.log"

# 启动 server
"$BUILD_DIR/server" "$CONF" &
SERVER_PID=$!

# 等待 server 就绪
for i in {1..20}; do
    if nc -z 127.0.0.1 "$PORT" 2>/dev/null; then
        break
    fi
    sleep 0.1
done

cleanup() {
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
    if [ -n "$RESULTS_DIR" ]; then
        rm -r -- "$RESULTS_DIR"
    fi
}
trap cleanup EXIT

run_cmd() {
    local cmd="$1"
    local expected="$2"
    local msg="$3"
    local resp
    resp=$(printf '%s\n' "$cmd" | nc -q 1 127.0.0.1 "$PORT" | tr -d '\r')
    if echo "$resp" | grep -qE "$expected"; then
        echo "[PASS] $msg"
    else
        echo "[FAIL] $msg: got '$resp', expected match '$expected'"
        exit 1
    fi
}

run_cmd "GET_STATUS" "^STATUS (OK|WARN:TEMP_(HIGH|LOW))$" "GET_STATUS"
run_cmd "GET_TEMP"   "^TEMP [0-9]+\\.[0-9]+$" "GET_TEMP"
run_cmd "DIAG"       "^DIAG CPU:OK MEM:OK TEMP:(OK|WARN) NET:OK$" "DIAG"
run_cmd "SET_INTERVAL 500" "^OK INTERVAL 500$" "SET_INTERVAL"
run_cmd "SET_TEMP 37.2" "^OK TEMP 37\\.2$" "SET_TEMP"
run_cmd "SET_TEMP" "^ERR INVALID_SYNTAX$" "SET_TEMP missing argument"
run_cmd "SET_TEMP 200" "^ERR INVALID_PARAM$" "SET_TEMP invalid range"
run_cmd "UNKNOWN_CMD" "^ERR UNKNOWN_CMD$" "unknown command"
run_cmd "QUIT"        "^BYE$" "QUIT"

# TCP 半包：命令分成两次发送。
resp=$(
    {
        printf 'GET_TE'
        sleep 0.1
        printf 'MP\n'
    } | nc -q 1 127.0.0.1 "$PORT" | tr -d '\r'
)
if echo "$resp" | grep -qE "^TEMP [0-9]+\\.[0-9]+$"; then
    echo "[PASS] fragmented command"
else
    echo "[FAIL] fragmented command: got '$resp'"
    exit 1
fi

# TCP 粘包：一次发送两条完整命令，并且都能得到响应。
resp=$(printf 'GET_TEMP\nGET_STATUS\n' |
    nc -q 1 127.0.0.1 "$PORT" | tr -d '\r')
if echo "$resp" | grep -qE "^TEMP [0-9]+\\.[0-9]+$" &&
   echo "$resp" | grep -qE "^STATUS (OK|WARN:TEMP_(HIGH|LOW))$"; then
    echo "[PASS] coalesced commands"
else
    echo "[FAIL] coalesced commands: got '$resp'"
    exit 1
fi

# 超过连接缓冲区的行应只报一次错，并在换行后恢复处理下一条命令。
resp=$(
    {
        head -c 2000 /dev/zero | tr '\0' A
        printf '\nGET_STATUS\n'
    } | nc -q 1 127.0.0.1 "$PORT" | tr -d '\r'
)
long_line_errors=$(echo "$resp" | grep -c "^ERR LINE_TOO_LONG$" || true)
if [ "$long_line_errors" -eq 1 ] &&
   echo "$resp" | grep -qE "^STATUS (OK|WARN:TEMP_(HIGH|LOW))$"; then
    echo "[PASS] oversized command recovery"
else
    echo "[FAIL] oversized command recovery: got '$resp'"
    exit 1
fi

# 回归：完整命令后的尾部半包不能因整个缓冲区已满而被误判超长，
# 更不能让 input_length - offset 下溢后执行越界 memmove。
resp=$(
    {
        printf 'GET_TEMP\n'
        head -c 247 /dev/zero | tr '\0' A
        printf '\nGET_STATUS\n'
    } | nc -q 1 127.0.0.1 "$PORT" | tr -d '\r'
)
if echo "$resp" | grep -qE "^TEMP [0-9]+\\.[0-9]+$" &&
   echo "$resp" | grep -qx "ERR UNKNOWN_CMD" &&
   echo "$resp" | grep -qE "^STATUS (OK|WARN:TEMP_(HIGH|LOW))$" &&
   ! echo "$resp" | grep -qx "ERR LINE_TOO_LONG"; then
    echo "[PASS] complete frame followed by buffered partial"
else
    echo "[FAIL] complete frame followed by buffered partial: got '$resp'"
    exit 1
fi

# 错误日志必须限流，并在下一个窗口输出 suppressed 汇总。
{
    for _ in {1..100}; do
        printf 'UNKNOWN_CMD\n'
    done
} | nc -q 1 127.0.0.1 "$PORT" >/dev/null
sleep 1.1
printf 'UNKNOWN_CMD\n' | nc -q 1 127.0.0.1 "$PORT" >/dev/null
if grep -q "logger rate limit suppressed [0-9]\\+ messages" \
    "$BUILD_DIR/verify.log"; then
    echo "[PASS] log rate limiting"
else
    echo "[FAIL] log rate limiting summary not found"
    exit 1
fi

# 多个客户端同时连接时，各连接应拥有独立状态，并能全部得到响应。
RESULTS_DIR=$(mktemp -d "$BUILD_DIR/connections.XXXXXX")
client_pids=()
for i in {1..20}; do
    (
        printf 'GET_STATUS\n' |
            nc -q 1 127.0.0.1 "$PORT" > "$RESULTS_DIR/$i"
    ) &
    client_pids+=("$!")
done

for pid in "${client_pids[@]}"; do
    wait "$pid"
done

status_responses=$(
    cat "$RESULTS_DIR"/* |
        tr -d '\r' |
        grep -cE "^STATUS (OK|WARN:TEMP_(HIGH|LOW))$" || true
)
if [ "$status_responses" -eq 20 ]; then
    echo "[PASS] concurrent clients"
else
    echo "[FAIL] concurrent clients: $status_responses/20 responses"
    exit 1
fi

# 完全空闲和长期半包连接都必须在配置的时限内被服务器关闭。
python3 - "$PORT" <<'PY'
import socket
import sys
import time

port = int(sys.argv[1])

def wait_for_close(sock, timeout):
    sock.settimeout(timeout)
    try:
        data = sock.recv(64)
        return data == b""
    except (ConnectionResetError, BrokenPipeError):
        return True
    except socket.timeout:
        return False

with socket.create_connection(("127.0.0.1", port), timeout=2) as idle_sock:
    if not wait_for_close(idle_sock, 2.5):
        raise SystemExit("idle connection was not closed")

with socket.create_connection(("127.0.0.1", port), timeout=2) as partial_sock:
    partial_sock.sendall(b"GET_TE")
    if not wait_for_close(partial_sock, 2.5):
        raise SystemExit("partial command connection was not closed")
PY
echo "[PASS] idle and partial-input timeouts"

echo "[verify] all tests passed"
