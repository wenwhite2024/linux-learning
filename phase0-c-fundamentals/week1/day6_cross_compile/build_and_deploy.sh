#!/bin/bash

BOARD_IP="192.168.1.100"
BOARD_USER="root"
DEPLOY_DIR="deploy"
TARGET_BIN="hello"

if [ "$1" == "clean" ]; then
    echo ">>> 正在清理工程..."
    make clean
    rm -rf ${DEPLOY_DIR}
    exit 0
fi

echo ">>> 正在交叉编译 ${TARGET_BIN}..."
make clean
make CROSS_COMPILE=arm-linux-gnueabihf-

if [ $? -ne 0 ]; then
    echo "!!! 编译失败，终止部署！"
    exit 1
fi

echo ">>> 正在将 ${TARGET_BIN} 传输到开发板 ${BOARD_IP}..."
mkdir -p ${DEPLOY_DIR}
cp ${TARGET_BIN} ${DEPLOY_DIR}/

# scp ${DEPLOY_DIR}/${TARGET_BIN} ${BOARD_USER}@${BOARD_IP}:/opt/

echo ">>> 部署完成！"
