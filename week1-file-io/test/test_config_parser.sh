#!/bin/bash
# 切到脚本所在目录，保证相对路径无论从哪里调用都对
cd "$(dirname "$0")"

set -u

BIN=../build/config_parser
FIX=./fixtures
PASS=0
FAIL=0

# check()  $1=用例名  $2=期望退出码  $3=期望输出关键字  $4=输入文件
check() {
    local name="$1"
    local expected_code="$2"
    local expected_out="$3"
    local input_file="$4"
    local out code

    # 捕获 stdout + stderr
    out=$("$BIN" "$input_file" 2>&1)
    code=$?

    if [ "$code" = "$expected_code" ] && echo "$out" | grep -qF -- "$expected_out"; then
        echo "[PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "[FAIL] $name"
        echo "  expected code: $expected_code, got: $code"
        echo "  expected contain: $expected_out"
        echo "---- actual output ----"
        echo "$out"
        echo "-----------------------"
        FAIL=$((FAIL + 1))
    fi
}


# ---------- 功能正确性 ----------

# 1. 正常配置解析
check "normal config"           0 "log_level=debug"     ../config/app.conf

# 2. 重复 key 覆盖
check "duplicate key overwrite" 0 "name=bob"            "$FIX/test_dupkey.conf"

# 3. 空文件（程序应正常退出，列表为空）
check "empty file"              0 "config list"         "$FIX/test_empty.conf"

# 4. # 注释行被跳过（当前实现是 stderr 警告，stdout 仍正确输出）
check "comment # begin line"    0 "user=admin"          "$FIX/test_comment_hash.conf"

# 5. ; 注释行被跳过
check "comment ; begin line"    0 "pass=123456"         "$FIX/test_comment_semicolon.conf"

# 6. 混入空行
check "mixed blank lines"       0 "timeout=30"          "$FIX/test_blankline.conf"

# 7. 缺值 (key= 后面是空)
check "key equal empty value"   0 "empty_key="          "$FIX/test_key_no_value.conf"

# 8. 缺等号（仅 key）—— 当前实现是宽容：stderr 警告 + 继续解析 + exit 0
check "no equal sign"           0 "invalid line:justakey" "$FIX/test_no_eq.conf"

# 9. CRLF (Windows) 换行
check "crlf dos file"           0 "win2=bbb"            "$FIX/test_crlf.conf"

# 10. 文件不存在
check "file not exist"          2 "open config file"    "$FIX/does_not_exist.conf"


# ---------- 特殊：权限位（check 函数不方便处理 chmod） ----------
echo
echo "---- 不可读文件测试 ----"
chmod 000 "$FIX/test_noperm.conf"
out=$("$BIN" "$FIX/test_noperm.conf" 2>&1)
code=$?
chmod 644 "$FIX/test_noperm.conf"   # 恢复
if [ "$code" = "2" ] && echo "$out" | grep -qF "open config file"; then
    echo "[PASS] no read permission"
    PASS=$((PASS + 1))
else
    echo "[FAIL] no read permission"
    echo "  expected code: 2, got: $code"
    echo "---- actual output ----"
    echo "$out"
    echo "-----------------------"
    FAIL=$((FAIL + 1))
fi


echo
echo "==== $PASS passed, $FAIL failed ===="
exit $FAIL