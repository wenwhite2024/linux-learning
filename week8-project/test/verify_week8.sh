#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"
PORT=18080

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
log_file=$BUILD_DIR/verify.log
EOF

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

run_cmd "GET_STATUS" "^STATUS OK$" "GET_STATUS"
run_cmd "GET_TEMP"   "^TEMP [0-9]+\\.[0-9]+$" "GET_TEMP"
run_cmd "DIAG"       "^DIAG CPU:OK MEM:OK TEMP:(OK|WARN) NET:OK$" "DIAG"
run_cmd "SET_INTERVAL 500" "^OK INTERVAL 500$" "SET_INTERVAL"
run_cmd "UNKNOWN_CMD" "^ERR UNKNOWN_CMD$" "unknown command"
run_cmd "QUIT"        "^BYE$" "QUIT"

echo "[verify] all tests passed"
