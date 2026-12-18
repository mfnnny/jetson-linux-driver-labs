# Jetson Orin Nano · 嵌入式 Linux 驱动五讲

在 Jetson Orin Nano Super 上，从读写一个字符设备开始，逐步连接 LED、按键和 AP3216C 传感器。每一讲都围绕一个可观察的问题展开。

[完整实验指导书](docs/guide.md) · [设备树片段与适用条件](device-tree/README.md) · [板端验收表](docs/validation.md) · [用户态测试工具](tools/lab.py)

| 实验 | 需要回答的问题 | 配套源码 |
|---|---|---|
| 01 字符设备 | 为什么第一次 read 有数据，第二次返回 0？ | [chrdevbase.c](01_chrdevbase/chrdevbase.c) |
| 02 LED | 如何将一个字节的命令变成引脚电平？ | [newchrled.c](02_newchrled/newchrled.c) · [ESP32](esp32/src/main.cpp) |
| 03 设备树与并发 | 两个进程同时打开 LED，谁可以写？ | [gpioled.c](03_gpioled/gpioled.c) |
| 04 按键 | 哪个上下文可以等待 15 ms？ | [keyirq.c](04_keyirq/keyirq.c) |
| 05 I²C | 六个寄存器怎样组成三路读数？ | [ap3216c.c](05_ap3216c/ap3216c.c) |

### 历史实验记录

| ESP32 蓝灯亮 | ESP32 蓝灯灭 |
|---|---|
| ![实验二蓝灯亮](docs/led-on.jpg) | ![实验二蓝灯灭](docs/led-off.jpg) |

照片取自原实验二报告，展示当时的 Jetson 与 ESP32 接线和灯态。新版驱动仍需板端复测。

## 从哪里开始

原实验环境为 AArch64、Ubuntu 22.04 和 5.15.148-tegra。先在普通电脑上验证用户态工具，只需要 Python 3.8 或更高版本。测试使用模拟输入和文件描述符，不涉及真实设备。

~~~sh
python3 -B -m unittest discover -s tools -v
~~~

在 Jetson 上确认有匹配当前内核的构建目录、编译器与 make。从仓库根目录运行以下命令，目录路径不要含空格。只做第一讲可以用 `make -C 01_chrdevbase`。

~~~sh
uname -r
ls -ld /lib/modules/$(uname -r)/build
make
modinfo -F vermagic 01_chrdevbase/chrdevbase.ko
~~~

**板端验证状态**　五个模块已用 Ubuntu 5.15.0-25-generic 的 x86_64 头文件编译通过，五项 Python 测试已通过。公开整理版尚未在 Jetson 上重新编译、加载或测量。以下是验收步骤，预期值不能当作实测数据。每次只加载一个教学模块，结束前先退出占用设备的程序。板型、排针、复用或电压不确定时，请停在编译步骤。

## Lab1

补写版动态注册设备并自动创建设备节点。读操作按偏移返回固定消息，写入只记录长度。单次最多写入 100 字节，超长返回 EMSGSIZE。此版本不要求手工 mknod。

~~~sh
sudo insmod 01_chrdevbase/chrdevbase.ko
sudo python3 tools/lab.py chrdevbase
printf "hello" | sudo tee /dev/chrdevbase >/dev/null
sudo dmesg | tail
sudo rmmod chrdevbase
~~~

## Lab2

用 [ESP32 接收程序](esp32/) 观察实验二信号，按指导书 2.1 核对接线。此版要求提前配好 PAC.06 的输出复用，不直接写 SoC 寄存器。核对当前 gpiochip、线路偏移与全局基号后，将全局编号填入环境变量 GPIO。物理针脚 7、设备树编号 166 和 line offset 144 都不能直接代入。

~~~sh
sudo insmod 02_newchrled/newchrled.ko gpio="${GPIO:?请先核实并设置全局GPIO编号}"
sudo python3 tools/lab.py newchrled 1
sudo python3 tools/lab.py newchrled 0
sudo rmmod newchrled
~~~

写入的是二进制 0 或 1。空写返回 0，其他长度或值返回 EINVAL，用户复制失败返回 EFAULT，成功返回 1。实验三沿用这个接口。

## Lab3

先核对 [LED 节点](device-tree/led.dtsi) 是否出现在运行时设备树中。设置 exclusive=1 后，第一个 open 原子占用设备，第二个独立 open 应得到 EBUSY，最后一次 close 后可重新申请。默认模式允许共享。

~~~sh
sudo insmod 03_gpioled/gpioled.ko exclusive=1
sudo python3 tools/lab.py exclusive
sudo python3 tools/lab.py gpioled 1
sudo python3 tools/lab.py gpioled 0
sudo rmmod gpioled
~~~

## Lab4

检查 [按键引脚与总线复用](device-tree/README.md)。硬件按下为低电平。双边沿触发中断线程，等待 15 ms 后采样。读取一个 32 位整数，0 表示一次按下，2 表示没有待处理事件。松开只更新稳定电平。一次只能保存一个事件，快速连按可能合并。

~~~sh
sudo insmod 04_keyirq/keyirq.ko
sudo python3 tools/lab.py key --samples 200
grep Key0_IRQ /proc/interrupts
sudo rmmod keyirq
~~~

## Lab5

先核对 [I²C 节点](device-tree/ap3216c.dtsi) 和实际总线。设备匹配后在 probe 中初始化。每次采样先检查模式，再对 0x0a 至 0x0f 逐个执行两消息读取。每次成功的 i2c_transfer 返回 2，成功的字符设备 read 返回 6。六个字节按小端序组织为 IR、ALS、PS 三个无符号 16 位数。这里没有保证三个通道同时采样。

~~~sh
sudo insmod 05_ap3216c/ap3216c.ko
sh tools/collect.sh
sudo python3 tools/lab.py ap3216c --samples 20
sudo rmmod ap3216c
~~~

同一照明下改变接近距离，再保持距离不变改变光照。将前后读数、异常、内核版本及接线填入[验收表](docs/validation.md)。工具只读取本机状态，不上传日志。

## 版本与许可

指导书保留原学习过程。实验一、二为依据教程重新编写的参考实现。实验三至五从已有工程整理，实验三增加原子独占模式。其余并发变体、直接寄存器版和定时器版在教程中讨论，未收录完整原始工程。用户态示例统一改用 Python。设备树仅提供节点片段。

采用 [GPL-2.0-only](LICENSE)。实验四保留原代码中的 ALIENTEK 署名。AP3216C 驱动只保留所需的寄存器地址常量，未分发厂商头文件、数据手册或 BSP。
