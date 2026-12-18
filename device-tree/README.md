# 设备树片段

仅供对照 Jetson Orin Nano Super 实验载板和 5.15.148-tegra 的基础 DTS 使用。三个文件都依赖基础树中的绝对路径，不是可独立编译的 DTB 或通用 overlay。

| 片段 | 所需硬件及条件 | 运行时检查 |
|---|---|---|
| led.dtsi | PAC.06 已确认可用，接 ESP32 输入，逻辑高有效 | /proc/device-tree/gpioled 和 pinctrl 状态 |
| key.dtsi | PDD.02 有上拉，按下接地，双边沿 | /proc/device-tree/key 与 /proc/interrupts 中 Key0_IRQ |
| ap3216c.dtsi | 确认 c240000 总线引出，地址 0x1e 未被重复声明 | /sys/bus/i2c/devices/*-001e/driver |

**按键与 I²C 复用冲突**。PDD.02 原用途涉及 c250000。确认该引脚已从原功能释放后才能改作按键。原实验曾禁用该控制器，公开片段没有禁用它。若已有设备依赖这个控制器，停止实验并更换接线与节点配置。

在匹配版本的完整 BSP 工程中，逐项核对路径、引脚电气配置与已有节点。按需通过 /include/ 引入一个片段，使用 BSP 的构建方式编译。先反编译核对结果、保留独立可启动回退项，再按载板说明部署。不能把这些片段直接写入 /boot。
