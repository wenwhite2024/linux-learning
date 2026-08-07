# 嵌入式 Linux 学习笔记：Day 1 & Day 2

## 核心认知：一切皆文件与设备模型
在嵌入式 Linux 中，应用程序与底层硬件交互的核心桥梁是 `/dev` 和 `/sys` 目录。
- `/dev`：提供数据通道（如 `/dev/ttyUSB0`、`/dev/input/event3`），应用程序通过标准的 `open/read/write` 直接与硬件通信。
- `/sys`：提供属性与控制面板（如 `/sys/class/leds/`、`/sys/class/net/`），用于查看和修改内核中设备的配置。

## 关键概念梳理
1. **字符设备 vs 块设备**：
   - 字符设备（如串口、鼠标）：按字节流传输，无系统级缓存，强调实时性。
   - 块设备（如 NVMe、SATA 硬盘）：按固定大小的数据块传输，拥有 Page Cache（页缓存）以提升吞吐量。
2. **设备号**：`ls -l /dev` 中的数字（如 `8, 0`）分为主设备号（标识驱动类型）和次设备号（标识具体设备实例）。
3. **udev 机制**：运行在用户空间的设备管理守护进程。它监听内核的 uevent 广播，根据 `/etc/udev/rules.d/` 下的规则，动态创建设备节点并分配权限（如让普通用户免 sudo 访问串口）。

## 实战经验与避坑指南
1. **读取底层输入设备**：现代鼠标/触控板通常映射到 `/dev/input/eventX`，而非老旧的 `mouse0`。使用 `evtest` 工具可以更直观地测试。
2. **重定向权限问题**：`sudo echo 1 > /sys/class/leds/xxx` 会报权限错误，因为重定向符由普通用户的 Shell 执行。正确做法是使用管道：`echo 1 | sudo tee /path/to/file`。
3. **硬件状态排查**：使用 `lspci -vv` 查看 PCIe 设备的 `LnkSta` 和 `LnkCap`，确认设备是否满血运行；使用 `ip link show` 结合 `/sys/class/net/` 排查网卡物理连接状态。