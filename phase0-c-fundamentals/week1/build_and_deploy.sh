#!/bin/bash

# 1. 定义变量
BOARD_IP="192.168.1.100"       # 开发板的 IP 地址（目前用本地模拟）
BOARD_USER="root"              # 开发板的登录用户名
DEPLOY_DIR="deploy"            # 本地打包目录
TARGET_BIN="hello"             # 要部署的可执行文件名

# 2. 检查命令行参数
if [ "$1" == "clean" ]; then
    echo ">>> 正在清理工程..."
    make clean
    rm -rf ${DEPLOY_DIR}
    exit 0
fi

# 3. 执行交叉编译
echo ">>> 正在交叉编译 ${TARGET_BIN}..."
make clean
make CROSS_COMPILE=arm-linux-gnueabihf-

# 检查编译是否成功（检查上一个命令的返回值，0 表示成功）
if [ $? -ne 0 ]; then
    echo "!!! 编译失败，终止部署！"
    exit 1
fi

# 4. 模拟 SCP 传输到开发板
echo ">>> 正在将 ${TARGET_BIN} 传输到开发板 ${BOARD_IP}..."
mkdir -p ${DEPLOY_DIR}
cp ${TARGET_BIN} ${DEPLOY_DIR}/

# 真实的 SCP 命令（目前注释掉，因为没有真实开发板）
# scp ${DEPLOY_DIR}/${TARGET_BIN} ${BOARD_USER}@${BOARD_IP}:/opt/

echo ">>> 部署完成！"
