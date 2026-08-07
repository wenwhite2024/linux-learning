# Day 3：嵌入式硬件排查实战总结

## 核心排查思路：听诊内核
在嵌入式开发中，当硬件插拔无反应或驱动加载失败时，不要盲目重启，按以下三步排查：

### 1. 清空旧日志，捕捉新事件
```bash
sudo dmesg -C              # 清空内核环形缓冲区
# (此时插拔硬件)
sudo dmesg | tail -n 20    # 查看最新的内核消息
```
### 2. 过滤关键信息
```bash
#查看是否有 USB 识别记录：
sudo dmesg | grep "USB"
#查看是否有串口驱动绑定记录：
sudo dmesg | grep "tty"
#重点排查错误：
sudo dmesg | grep -iE "error|fail|warn" （-iE 忽略大小写并使用扩展正则）
```
### 3. 追踪系统级硬件监控日志
```bash
#除了内核日志，用户态的硬件监控（如温度过高降频）也会记录在系统日志中：
#过滤温度相关日志：
grep -i "thermal" /var/log/syslog
#查看 CPU 拓扑与状态：
grep "CPU" /var/log/kern.log

```