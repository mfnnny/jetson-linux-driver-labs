# Jetson Orin Nano嵌入式Linux驱动实验指导书

> **阅读提示**　这是一份保留原实验过程的学习笔记。历史目录、C 应用和未收录的教学变体仅用于理解旧实现。配套代码的目录、操作和接口以[仓库首页](../README.md)为准。本文中的“本地源码”指写作时的实验工程。

## 使用说明

本指导书面向Jetson Orin Nano Super开发板，覆盖实验一至实验五：字符设备、LED控制、设备树与竞争并发、按键中断、I²C传感器采集。通过编写、编译、加载、调用和验证驱动，逐步学习Linux设备访问与硬件控制的完整过程。


实验平台如下：

| 项目 | 本指导书使用的配置 |
|---|---|
| 开发板 | Jetson Orin Nano Super，8GB共享内存 |
| 指令集与系统 | AArch64，Ubuntu 22.04 |
| 实验内核 | 5.15.148-tegra；实际操作先用uname -r核实 |
| 开发方式 | Jetson本机编译，可通过Windows上的SSH终端与VS Code操作 |
| 工作目录 | ~/linux-lab |
| 实验一工程 | ~/linux-lab/01_chrdevbase |
| 实验二工程 | ~/linux-lab/02_newchrled |
| 实验三工程 | ~/linux-lab/03_dtbTree，含六组子实验 |
| 实验四工程 | ~/linux-lab/04_irq |
| 实验五工程 | ~/linux-lab/05_iic |
| 设备树工程 | ~/linux-lab/device-tree/jetson-exp.dts |



### 内容导航

- [板级资源介绍](#板级资源介绍)
- [实验前准备](#开始实验前准备jetson开发环境)
- [实验一：字符设备驱动开发](#实验一字符设备驱动开发)
- [实验二：标准字符设备框架与LED控制](#实验二标准字符设备框架与led控制)
- [实验三：设备树LED控制与竞争并发](#实验三设备树led控制与竞争并发)
- [实验四：GPIO按键中断与定时器防抖](#实验四gpio按键中断与定时器防抖)
- [实验五：AP3216C I²C传感器驱动开发](#实验五ap3216c-i²c传感器驱动开发)
- [附录A：驱动工程训练](#附录a驱动工程训练)
- [附录B：资料与阅读顺序](#附录b资料与阅读顺序)
- [附录C：地址和编号的查找、推导与验证](#附录c地址和编号的查找推导与验证)



### 五个实验的学习重点

| 实验 | 核心问题 | 学习推进方式 |
|---|---|---|
| 一：字符设备 | APP的文件操作怎样进入驱动并传递数据 | 认识对象 → 追踪回调 → 核对缓冲区和返回值 |
| 二：设备号与设备模型 | dev_t、cdev、class、device怎样共同建立访问入口 | 分清职责 → 注册对象 → 对照sysfs和/dev → 逆序释放 |
| 三：竞争并发 | 多个执行者怎样正确管理同一份资源 | 分析竞争交错 → 原子更新与临界区 → 失败和等待策略 → 双终端验证 |
| 四：中断注册与回调 | 电平变化怎样变成IRQ、稳定事件和APP输出 | 验证输入 → 映射IRQ → 注册handler → 定时防抖 → read交付 |
| 五：I²C设备 | 设备怎样匹配，寄存器怎样经总线传到APP | 认识adapter/client/driver → probe → 事务时序 → 数据解码 → 分层定位 |

各章“学习过程”用于提出问题、建立推理并安排验证；操作步骤给出实际执行顺序。
### 学习路线

```text
认识模块与APP的区别
       ↓
实验一：设备号 → 操作表 → 用户与内核数据传递
       ↓
实验二：动态设备号 → cdev与设备模型 → LED硬件控制
       ↓
实验三：设备树 → 寄存器/GPIO → 竞争并发
       ↓
实验四：GPIO输入 → 中断 → 防抖 → 用户事件
       ↓
实验五：I²C设备匹配 → 寄存器访问 → 真实传感器采集
       ↓
工程能力：边界检查、错误传播、并发控制、资源与生命周期
```


## 板级资源介绍

在编写驱动前，先认识程序最终操作的硬件。本指导书使用Jetson Orin Nano Super 8GB平台，外接ESP32、按键和AP3216C。学习时要把三件事对应起来：**硬件接在哪个位置、SoC通过哪个控制器访问它、Linux通过什么对象管理它**。

### 板级资源总览

```mermaid
flowchart TB
    PC[Windows电脑：SSH终端、编辑与文件传输] <-->|网络| NET[Jetson网络接口]
    subgraph J[Jetson开发平台]
        CPU[ARM CPU：运行Linux、APP与驱动]
        RAM[8GB共享系统内存]
        GPU[GPU：可供后续计算与推理使用]
        STORE[实际安装的存储设备：系统、源码、模块]
        NET
        GPIO[GPIO控制器与引脚复用控制器]
        I2C[I²C控制器]
        CPU <--> RAM
        GPU <--> RAM
        CPU <--> STORE
        CPU <--> NET
        CPU --> GPIO
        CPU --> I2C

    end
    GPIO -->|第7脚 PAC.06| ESP[ESP32 GPIO23 → 板载LED]
    GPIO -->|第3脚 PDD.02| KEY[按键 → GND]
    I2C <-->|第27脚SDA、第28脚SCL| SENSOR[AP3216C传感器]

```

框图表示功能关系，不是接线图。供电、共地和各引脚方向以本节资源表及对应实验的接线说明为准。

| 资源 | 在开发板中的作用 | 在本指导书中的用途 |
|---|---|---|
| ARM CPU | 执行AArch64指令，运行内核、驱动和用户程序 | 编译程序、处理系统调用、执行中断处理与I²C访问 |
| 8GB共享系统内存 | 由CPU、GPU及系统中的其他使用者共同占用 | 保存内核、APP、驱动缓冲区；不能理解为CPU与GPU各有8GB |
| GPU | 执行适合并行处理的计算任务 | 实验一至五没有GPU计算代码；可用于后续综合实验 |
| 存储设备 | 保存启动文件、根文件系统、源码和程序 | 保存`/boot`、`~/linux-lab`、`.ko`和APP；介质、容量以实机为准 |
| 网络接口 | 建立与电脑或其他设备之间的数据连接 | SSH登录和文件传输；接口名称、IP地址以当前系统为准 |
| 40针扩展接口 | 引出电源、地及GPIO、I²C等信号 | 连接ESP32、按键和AP3216C |
| GPIO控制器 | 设置GPIO输入、输出，并读取或改变电平 | 实验二、三控制输出，实验四采集输入与中断 |
| 引脚复用控制器（pinmux/pinctrl） | 选择引脚功能，并设置上下拉、输入使能等属性 | 确保引脚承担当前实验要求的功能 |
| I²C控制器 | 根据地址、时钟和数据协议访问总线设备 | 实验五访问地址为`0x1e`的AP3216C |


GPIO、I²C和CSI是不同的硬件资源。连接到同一排针上的引脚，也可能来自不同控制器，不能仅根据插针位置推断设备树路径。


### 当前实验的外设与引脚分配


| 实验资源 | Jetson物理针脚 | SoC信号 | 连接对象 | 当前用途 |
|---|---|---|---|---|
| LED控制信号 | 第7脚 | PAC.06 | ESP32 GPIO23 | Jetson输出高低电平，ESP32读取后控制板载LED |
| 按键输入 | 第3脚 | PDD.02 | 按键的一端；另一端接GND | 使用该线路的板载上拉，松开为高、按下接地为低 |
| 传感器数据 | 第27脚 | PDD.00 | AP3216C SDA | I²C双向数据线 |
| 传感器时钟 | 第28脚 | PCC.07 | AP3216C SCL | I²C时钟线 |
| 信号参考地 | 排针中标记为GND的针脚 | GND | ESP32、按键、AP3216C的地 | 为外部信号建立共同参考电位 |
| 传感器供电 | 按模块资料选择3.3V供电连接 | 电源 | AP3216C模块VCC等电源端 | VLED如何供电须看实际模块电路；INT在轮询实验中不使用 |

ESP32在这里承担电平读取和LED执行功能。Jetson驱动控制的是第7脚信号，最终可见的亮灭由ESP32程序完成；ESP32程序使用的板载LED引脚要与实际板型一致。

接线时先断电，确认针脚后再供电。GPIO信号使用本实验要求的3.3V逻辑，不将5V接入GPIO，也不把3.3V电源直接短接到GND。Jetson与ESP32采用各自合适的供电方式并共地，无需把两个已供电板子的3.3V输出端相连。按键实验沿用板载上拉，不使用10Ω电阻作上下拉。

### 引脚编号、控制器与地址怎样对应

以第7脚为例，同一根信号在不同层次会有不同名称：

```text
40针接口第7脚：接线位置
        ↓
PAC.06：SoC信号名称
        ↓
主GPIO控制器中的设备树编号166（0xa6）：设备树GPIO描述
        ↓
本次gpioinfo中的line 144：当前GPIO芯片的线路偏移
        ↓
此前debugfs显示gpio-492：当次系统分配的全局GPIO编号
```

它们描述同一信号的不同方面，数值不必相等。设备树编号由控制器绑定规则解释；`gpioinfo`线路偏移由驱动向GPIO子系统呈现；历史全局编号还受GPIO芯片基号影响。不要将物理第7脚写成GPIO编号7，也不要将调试输出中的492作为固定硬件编号。

| 信号 | 设备树控制器路径 | 设备树GPIO编号 | 本次实验记录中的gpioinfo偏移 | 对应pinmux组 |
|---|---|---|---|---|
| PAC.06 | `/bus@0/gpio@2200000` | 166（`0xa6`） | 144 | `soc_gpio59_pac6` |
| PDD.02 | `/bus@0/gpio@c2f0000` | 26（`0x1a`） | 22 | `gen8_i2c_sda_pdd2` |

上表的偏移用于解释已有实验记录，换系统或驱动版本后应重新查询。`gpiochip0`这样的设备名也应在实机中核实。AP3216C使用硬件I²C控制器，不应把SDA、SCL改成普通GPIO后再期待原I²C控制器继续通信。

寄存器地址又是另一类编号。例如实验三中PAC.06的pinmux寄存器地址为`0x02448030`，GPIO寄存器块地址为`0x022102c0`。前者负责引脚复用及电气属性，后者负责GPIO控制器中的输入、输出等功能。它们既不是针脚编号，也不是用户程序可直接使用的普通内存指针。具体地址用途在实验三中展开；从原始资料查找并推导这些数字的完整过程见[附录C](#附录c地址和编号的查找推导与验证)。


### 在实机上认识自己的开发板

以下均为信息查询命令，在Jetson终端中分组运行并记录结果：

```bash
# 板卡描述与兼容标识
tr '\0' '\n' < /proc/device-tree/model
tr '\0' '\n' < /proc/device-tree/compatible

# CPU架构、内核与内存
uname -m
uname -r
lscpu
free -h

# 存储与根文件系统：确认当前系统实际装在哪个设备上
lsblk -o NAME,SIZE,TYPE,MOUNTPOINTS
findmnt /
df -h /

# 网络地址与默认路由：SSH使用Jetson实际可达的地址
ip -br addr
ip route

# I²C控制器与已枚举设备：这里只列出，不扫描总线
i2cdetect -l
ls /sys/bus/i2c/devices/

# GPIO线路名称、方向和占用者
sudo gpioinfo

# 本实验记录中i2c-1对应c240000控制器
readlink -f /sys/class/i2c-adapter/i2c-1/device/of_node
```
## 开始实验前：准备Jetson开发环境

以下命令在 Jetson 终端运行：

```bash
uname -r
uname -m
readlink -f /lib/modules/$(uname -r)/build
gcc --version
```

历史环境是 `5.15.148-tegra`、`aarch64`。

### 0.1 区分用户程序与内核模块

| 项目 | 用户程序 | 内核模块 |
|---|---|---|
| 典型产物 | `chrdevbaseApp`、`ap3216cApp` | `.ko` |
| 构建方式 | `gcc` 链接用户态运行库 | 通过内核 Kbuild |
| 运行空间 | 用户态，有进程隔离 | 内核态，错误可能影响全系统 |
| 接口 | libc、系统调用 | 内核导出符号与内核 API |
| 入口 | `main()` | `module_init()` 指定的函数 |


### 0.2 使用Kbuild编译外部模块

板端编译应引用与 Jetson 当前运行内核匹配的构建目录：

```makefile
KERNELDIR := /lib/modules/$(shell uname -r)/build
CURRENT_PATH := $(shell pwd)
obj-m := chrdevbase.o

all:
	$(MAKE) -C $(KERNELDIR) M=$(CURRENT_PATH) modules

clean:
	$(MAKE) -C $(KERNELDIR) M=$(CURRENT_PATH) clean
```

- `-C`：切换到内核构建目录，由内核构建规则接管。
- `M=`：指出外部模块源码所在目录。
- `obj-m`：把指定对象编译为可加载模块。
- `modpost`：检查符号等信息并生成模块元数据。


## 实验一：字符设备驱动开发

> **公开版** · [本章源码](../01_chrdevbase/) · [运行步骤](../README.md#lab1)
> 本仓库补写版动态申请主设备号，并自动创建节点。读取固定消息，写入仅记录长度，最大 100 字节。旧版手动创建设备节点的步骤不适用。

**实验任务**：在Jetson上实现一个字符设备，通过APP读取内核字符串，并向驱动写入字符串。完成“注册驱动 → 创建设备节点 → APP读写 → 卸载驱动”的完整过程。

**学习目标**：沿设备节点、设备号、文件对象和操作表解释一次open/read/write，理解用户与内核缓冲区、文件偏移、实际字节数与错误返回的关系。

### 1.1 硬件系统与数据来源

本实验的执行硬件是Jetson开发板。CPU运行Linux内核、字符设备驱动和用户APP，内存保存驱动返回的字符串及读写缓冲区。实验不需要LED、传感器或额外GPIO接线，观察结果来自终端与内核日志。

| 组成 | 在当前实验中的作用 |
|---|---|
| Jetson CPU | 执行APP、系统调用、VFS和驱动回调 |
| Jetson内存 | 分别保存用户缓冲区、内核字符串及内核写缓冲区 |
| 存储设备 | 保存源码、APP、模块以及根文件系统 |
| Linux内核 | 注册字符设备、按设备号分派操作、管理用户与内核的边界 |
| Windows电脑（远程操作时） | 通过SSH提供终端或传输文件；不参与字符设备数据生成 |

```text
Windows终端（可选） ──SSH── Jetson
                              ├─ 用户态：chrdevbaseApp与用户缓冲区
                              └─ 内核态：chrdevbase.ko与内核缓冲区

实验数据源：Jetson内存中的kerneldata字符串
实验数据终点：APP终端显示，或驱动的内核日志
```

APP和驱动可以在同一颗CPU上先后执行，但处于不同权限与地址空间语境。用户缓冲区和内核缓冲区分别属于不同的内存对象；相同变量名不意味着共享同一地址。

### 1.2 程序总体设计与流程图

依次阅读“建立接口 → 打开和读取 → 写入 → 关闭与卸载”。图中箭头标明函数调用、数据移动以及返回值，后续操作章节逐步验证这些联系。

#### 加载时建立什么关系

```mermaid
flowchart TD
    A["终端：insmod ./chrdevbase.ko"] --> B["内核模块加载器：装入模块、解析符号"]
    B --> C["module_init 指定的 chrdevbase_init"]
    C --> D["register_chrdev：注册主设备号200及操作表"]
    E["chrdevbase_fops<br/>open / read / write / release"] --> D
    D --> F["内核建立字符设备号与操作表的关联"]
    G["终端：mknod /dev/chrdevbase c 200 0"] --> H["设备节点保存：字符设备类型、设备号200:0"]
    F --> I["APP后续可以按设备号找到已注册驱动"]
    H --> I
```

`chrdevbase.c`编译为内核模块，`chrdevbaseApp.c`编译为用户程序。两者分别构建，在运行时通过设备接口联系。`mknod`创建节点与驱动注册是两个操作，执行顺序可以不同，但APP要正常使用时两者必须对应。

设备节点不保存回调函数地址。它保存设备号，内核通过设备号找到已注册的字符设备及其操作表。文件名可以不同，但设备号必须正确。

#### APP打开设备，再读取字符串

```mermaid
flowchart TD
    subgraph U["用户空间：chrdevbaseApp"]
        A["main：解析设备路径和参数1"]
        B["open：传入设备路径与O_RDWR"]
        C["保存返回的fd"]
        D["read：传入fd、readbuf、请求长度"]
        E["n大于0：补字符串结束符并printf"]
        F["再次read，直到n等于0；随后close"]
        A --> B
        C --> D
        E --> F
    end
    subgraph K["内核空间"]
        G["VFS解析路径：取得设备号200:0"]
        H["查找字符设备，关联file_operations<br/>调用chrdevbase_open"]
        I["按fd取得struct file<br/>调用chrdevbase_read"]
        J["simple_read_from_buffer<br/>根据count及文件偏移确定可读长度"]
        L["内部copy_to_user：复制消息到用户readbuf"]
        G --> H
        I --> J --> L
    end
    M["驱动内的kerneldata字符串"] --> J
    B --> G
    H -.->|"成功返回fd"| C
    D --> I
    L -.->|"用户缓冲区获得内容；read返回实际字节数n"| E
```

要分清两种传递：`fd`、指针和长度是调用参数；字符串内容是通过用户空间复制接口交付的数据。内核不会把`kerneldata`的地址直接交给APP当作可用指针。

当前实验一用文件偏移记录已读取位置：消息读完后，下一次read返回0表示EOF；重新open获得新的文件对象后，又能从头读取。

#### APP把字符串写给驱动

```mermaid
flowchart LR
    A["APP：usrdata中的字符串"] --> B["APP：准备writebuf"]
    B --> C["write：fd、用户缓冲区地址、长度"]
    C --> D["VFS：file的write回调"]
    D --> E["chrdevbase_write"]
    E --> F["copy_from_user<br/>用户writebuf → 内核writebuf"]
    F --> G["printk：写入内核日志"]
    G --> H["终端：dmesg查看"]
    E -.->|"当前写回调返回0；标准接口应返回已处理字节数或错误"| C
```

这里的`writebuf`在APP和驱动中只是同名变量，它们位于不同地址空间，不是共享数组。真正的内容传递发生在`copy_from_user()`。

`printk()`输出进入内核日志，不会通过这次write自动变成APP的标准输出。当前APP写50字节、驱动不限制长度等问题仍见1.7节；框图说明调用路径，不代表这些实现已经规范。


### 1.3 实验原理

#### 1.3.1 字符设备及设备节点

Linux把设备访问组织为文件操作。字符设备通过一组回调处理字节流或设备自定义请求，并不要求它对应磁盘上的普通文件内容。

`/dev/chrdevbase`是字符设备节点。节点中的设备号帮助内核找到驱动，APP通过路径打开它后得到fd。随后read和write使用fd访问已打开的文件对象。

#### 1.3.2 从文件描述符找到驱动回调

```text
模块加载阶段：
insmod → 模块加载器 → chrdevbase_init()
       → register_chrdev(200, ..., &chrdevbase_fops)
       → 建立设备号与字符设备操作的关联

打开阶段：
APP open("/dev/chrdevbase")
    → VFS解析路径，取得字符设备inode与i_rdev
    → 按设备号查找已注册字符设备
    → 文件对象关联驱动file_operations
    → chrdevbase_open()
    → APP获得整数fd

读取阶段：
APP read(fd, buf, count)
    → 系统调用进入内核
    → 根据进程fd表取得struct file
    → file->f_op->read
    → chrdevbase_read()
    → simple_read_from_buffer()
    → 内部copy_to_user()
    → 数据和实际字节数返回APP
```

关键点：`read()` 时主要使用已经打开的 `struct file`，不是每次重新按文件名查找驱动。

| 对象 | 作用 |
|---|---|
| `fd` | 当前进程文件描述符表中的整数索引 |
| `struct file` | 一次打开产生的内核文件对象，保存操作函数、偏移和私有数据 |
| `struct inode` | 文件元数据；字符设备inode包含设备号 |
| `dev_t` | 编码主、次设备号的类型 |
| 主设备号 | 标识注册的字符设备号范围；不是物理GPIO编号 |
| 次设备号 | 在设备范围内区分实例或功能，由驱动解释 |
| `file_operations` | 驱动提供的open/read/write等回调表 |

#### 1.3.3 用户空间与内核空间的数据传递

```text
读：内核缓冲区 ──copy_to_user──→ 用户缓冲区
写：用户缓冲区 ──copy_from_user→ 内核缓冲区
```

用户传来的指针可能无效、越界、尚未映射，访问还可能触发缺页。内核不能把它当作可信的普通内核指针解引用。`__user` 是供检查工具识别的地址空间标记，本身不是运行时防护。

`copy_to_user()`、`copy_from_user()` 的返回值是**未复制的字节数**：0表示复制全部完成，不是“读取到0字节”。驱动再将它转换为文件操作语义，例如全部复制失败时返回 `-EFAULT`。

三类返回值不要混淆：

| 接口 | 成功返回的意义 |
|---|---|
| `copy_to_user()` | 0，表示没有未复制字节 |
| 驱动 `.read()` | 正数，表示交付给APP的字节数；0通常是EOF |
| 用户态 `read()` | 正数字节数；错误时为-1，并设置`errno` |

当前读回调用 `simple_read_from_buffer()` 管理长度与 `*offt`。首次读取消息后推进偏移，读完返回0，所以 APP 的循环能结束。再次打开会创建新的文件对象，通常又从偏移0开始。

#### 1.3.4 模块加载与依赖管理

- `insmod ./chrdevbase.ko`：指定文件，加载它，不自动按模块依赖数据库补齐依赖。
- `modprobe chrdevbase`：按模块名从当前内核模块目录查找，并处理依赖和配置。
- `depmod`：生成依赖、别名等索引，不负责编译或加载。

若要使用modprobe：

```bash
sudo install -D -m 644 chrdevbase.ko \
  /lib/modules/$(uname -r)/extra/chrdevbase.ko
sudo depmod -a
sudo modprobe chrdevbase
```

`.owner = THIS_MODULE`使打开文件关联模块引用，通常可阻止使用中的模块被正常卸载。

### 1.4 实验程序设计

#### 1.4.1 建立工程文件

本实验使用三个文件：

```text
01_chrdevbase/
├── chrdevbase.c       # 内核驱动
├── chrdevbaseApp.c    # 用户测试程序
└── Makefile          # 调用Kbuild生成模块
```

打开chrdevbase.c，先找到以下内容，再阅读函数实现：

| 程序位置 | 阅读重点 |
|---|---|
| CHRDEVBASE_MAJOR与NAME | 主设备号200，以及注册名称chrdevbase |
| kerneldata、writebuf | 驱动数据源和写入接收缓冲区 |
| chrdevbase_fops | 每个文件操作绑定了哪个回调 |
| chrdevbase_init | 把操作表注册到字符设备框架 |
| chrdevbase_read/write | 用户与内核之间的数据复制 |
| chrdevbase_exit | 撤销注册 |

#### 1.4.2 填写文件操作表

```c
static const struct file_operations chrdevbase_fops = {
    .owner   = THIS_MODULE,
    .open    = chrdevbase_open,
    .read    = chrdevbase_read,
    .write   = chrdevbase_write,
    .release = chrdevbase_release,
};
```

左边是内核规定的操作名称，右边是本驱动实现的函数。APP调用read后，内核通过这张表进入chrdevbase_read。函数名称本身不负责匹配，真正建立联系的是结构体中的函数指针。

#### 1.4.3 注册与注销

```c
/* 初始化中的关键步骤；失败必须返回错误码。 */
ret = register_chrdev(200, "chrdevbase", &chrdevbase_fops);
if (ret < 0)
    return ret;
```

退出函数使用相同的主设备号与名称调用unregister_chrdev。模块用module_init与module_exit指定入口、出口，用MODULE_LICENSE声明许可证。

#### 1.4.4 读取字符串

本实验的read使用simple_read_from_buffer。它根据APP请求长度和文件偏移，决定本次可复制的字节数，内部完成用户空间复制，并返回实际字节数。

```c
return simple_read_from_buffer(buf, cnt, offt,
                               kerneldata, sizeof(kerneldata) - 1);
```

APP读取时检查返回值n：n大于0才使用这n个字节；n等于0表示消息读完；n小于0表示错误。若按字符串打印，应在缓冲区有效范围内补上结束符。



#### 1.4.5 写入数据与返回值检查

先在APP中找到发送字符串和write调用，再在驱动中找到`copy_from_user(writebuf, buf, cnt)`。这两处的长度应能对应起来。阅读当前本地源码时，应把“已有行为”和“接口应满足的要求”分开：

| 检查点 | 当前本地写回调的行为 | 应掌握的接口要求 |
|---|---|---|
| 数据接收 | 将用户数据复制到固定大小writebuf | 先检查cnt与缓冲区容量，避免越界 |
| 复制结果 | 根据copy_from_user返回值打印日志 | 复制未完成时向APP报告错误，不能只打印 |
| 字符串处理 | 用`%s`打印接收缓冲区 | 需要保证有效范围内有结束符 |
| write返回值 | 最后返回0 | 标准成功结果应表达实际消费的字节数 |

因此本实验应同时记录APP返回值和内核接收内容。只有日志出现字符串，不足以证明write接口的边界与错误语义都正确。本节讲解这些差异，驱动改进要求见1.7节。

#### 1.4.6 测试APP的设计

```text
检查参数个数
    ↓
open设备路径
    ↓
根据参数选择：1读、2写
    ↓
检查系统调用返回值，输出结果
    ↓
close设备
```

APP只处理设备路径、缓冲区和系统调用，不需要知道内核缓冲区的地址，也不能直接调用驱动内部的C函数。

#### 1.4.7 学习过程：从“读一个文件”理解字符设备

**第一步：提出问题——APP没有驱动源码，为什么仍能调用驱动？**

先分别打开`chrdevbaseApp.c`和`chrdevbase.c`。APP中只有`open/read/write/close`，没有链接`chrdevbase_read()`。因此两者的联系必须由Linux建立。沿着设备节点、设备号和操作表查找，才能解释这次调用。

```mermaid
flowchart LR
    A[APP中的fd] --> B[当前进程的文件描述符表]
    B --> C[内核struct file]
    C --> D[file_operations]
    D --> E[chrdevbase_read或write]
    F[open时解析设备节点与设备号] --> C
    E --> G[内核缓冲区]
    G -.用户空间复制.-> H[APP缓冲区]
```

设备节点的路径用于打开，主次设备号用于找到字符设备，文件描述符用于后续访问。APP得到的`fd`只是当前进程中的一个整数索引，不是主设备号，也不是寄存器地址。另一个进程恰好得到相同的fd数值，不代表它打开了同一个文件对象。

**第二步：观察对象——区分设备节点、inode和file。**

| 对象 | 本实验中怎样理解 | 应观察的证据 |
|---|---|---|
| `/dev/chrdevbase` | 一个包含字符设备身份的特殊文件节点 | `ls -l`显示`c`和主次设备号 |
| `struct inode` | 内核描述这个节点的对象，可携带设备号等信息 | 阅读open回调的`inode`参数 |
| `struct file` | 一次打开产生的内核文件对象，记录偏移、操作表和私有上下文 | 阅读`filp`、`f_pos`及`private_data`用途 |
| APP中的`fd` | 进程访问已打开文件对象的句柄 | `open()`返回值；可选用strace观察 |
| `file_operations` | 规定这类文件的打开、读取、写入和释放行为 | 对照`.read = chrdevbase_read`等赋值 |

同一节点被独立`open()`两次，通常对应两个文件对象；`dup()`产生的新fd则引用同一个已打开文件对象。这一区别会影响共享文件偏移和后续独占访问实验。

**第三步：拆解read的每个参数，不把复制成功等同于读接口正确。**

```c
ssize_t chrdevbase_read(struct file *filp, char __user *buf,
                       size_t cnt, loff_t *offt);
```

- `filp`：这次打开的上下文；驱动可通过它取得私有数据。
- `buf`：APP提供的用户缓冲区地址，`__user`提醒这是用户地址。
- `cnt`：本次最多请求的字节数，不保证一定读到这么多。
- `offt`：本次文件位置；本地字符串读取代码用它记录读到了哪里。
- 返回值：本次实际交付的字节数；0为文件结束，负数为内核错误码。

例如内核消息为`kernel data!`，APP第一次请求4字节，本地使用`simple_read_from_buffer()`的实现应返回4并推进偏移；后续从同一个fd继续读剩余字节，读完再读返回0。重新打开产生新的文件对象时，初始偏移重新开始。字符串是否包含结束符由接口约定决定，不能假设read自动补`\0`。

**第四步：沿write反向追踪，建立“接口合同”的概念。**

写操作中，APP提供数据源，驱动提供接收缓冲区。应该分别检查“用户想写多少”“内核最多能接收多少”“实际上接收多少”。`copy_from_user()`返回未复制的字节数，不能直接将它作为标准write成功字节数。当前本地旧式write仍有返回0等需要识别的问题，不能把示例日志当成已经满足标准接口语义；这些问题与本次建立字符设备调用链的学习目标分别记录。

若驱动准备把数据当C字符串打印，还要为结束符保留空间。用户写入的内容是字节序列，不保证自带`\0`。用户复制使用专门接口，是因为用户地址可能非法、不可访问或触发缺页处理，不能当作普通内核指针直接解引用。

**第五步：用最小观察验证自己的解释。**

按本章操作完成后，在记录中填写下表，不只写“运行成功”：

| 检查 | 先作预测 | 实际记录与解释 |
|---|---|---|
| 模块已加载，但还未创建节点 | 注册表可见设备，APP尚不能按目标路径打开 | 记录`lsmod`、`/proc/devices`与打开结果 |
| 节点存在且设备号正确 | 内核可将open分派到驱动 | 对照open日志与APP返回值 |
| APP读取 | read回调运行，数据由内核送到用户缓冲区 | 分别标出驱动日志和APP输出 |
| APP写入 | 数据由用户缓冲区送入驱动 | 记录发送内容、内核接收内容和write返回值 |
| 关闭APP后卸载 | 注册关系撤销；手工创建的节点可能仍保留 | 解释“路径还在”为什么不等于“驱动还在” |

若系统装有`strace`，可额外执行`strace -e trace=openat,read,write,close ./chrdevbaseApp /dev/chrdevbase 1`。输出还包含运行库和终端I/O，应先找到目标设备的打开结果，再沿返回fd看read，避免把终端打印的write误认为向设备写入。

**这一阶段应形成的认识：**字符设备把具体功能包装为文件操作。能够说明一笔数据从哪个缓冲区出发、经过哪次复制、由哪个回调接收，比记住四个系统调用名称更重要。

### 1.5 实验操作步骤

先确认三个工程文件已放在Jetson工作目录，Makefile使用准备章节的Kbuild配置。依次执行以下步骤。

#### 步骤一：编译模块与APP

假设工程放在下列目录；若实际不同，应使用真实路径：

```bash
cd ~/linux-lab/01_chrdevbase
make
gcc -Wall -Wextra -o chrdevbaseApp chrdevbaseApp.c
file chrdevbase.ko chrdevbaseApp
modinfo -F vermagic ./chrdevbase.ko
uname -r
```

如果 make 报内核目录不存在，先检查 KERNELDIR 指向的目录和内核头文件是否安装，再检查驱动代码。

#### 步骤二：加载并确认驱动注册

```bash
sudo insmod ./chrdevbase.ko
lsmod | grep '^chrdevbase'
grep -w chrdevbase /proc/devices
sudo dmesg | tail -n 5
```

本实验使用固定主设备号200，应看到 `/proc/devices` 中的 `200 chrdevbase`。

若提示 `File exists`，先检查模块是否已经加载。重新 `make` 不会替换正在运行的旧模块；测试新版前需要关闭 APP、卸载旧模块，再加载新文件。

#### 步骤三：创建设备节点

先检查：

```bash
ls -l /dev/chrdevbase
```

只有节点不存在且已经确认注册号为200时，执行：

```bash
# 历史示意，公开版自动创建设备节点，不要手动指定 200:0。
ls -l /dev/chrdevbase
```

应看到字符设备标记 `c`、主设备号200、次设备号0。若已有节点但号码不同，先查清来源，不直接覆盖。

`mknod` 只建立特殊文件及其设备号，既不会加载驱动，也不会让一个不存在的硬件出现。

#### 步骤四：读取内核字符串

```bash
sudo ./chrdevbaseApp /dev/chrdevbase 1
sudo dmesg | tail -n 5
```

以下为去除个人标识后的消息示例：

```text
Hello from my kernel!
```

APP 打印的 `read data:...` 来自用户态 `printf()`；`kernel senddata ok!` 来自驱动 `printk()`，通常需要通过 `dmesg` 查看。不要要求两者一定出现在同一个 APP 标准输出中。

#### 步骤五：向驱动写入数据

```bash
sudo ./chrdevbaseApp /dev/chrdevbase 2
sudo dmesg | tail -n 5
```

应在日志中看到包含 `kernel recevdata:usr data!` 的内容。

#### 步骤六：卸载驱动

确保 APP 已结束：

```bash
sudo rmmod chrdevbase
lsmod | grep '^chrdevbase'
grep -w chrdevbase /proc/devices
sudo dmesg | tail -n 20
ls -l /dev/chrdevbase
```
模块和注册信息应消失，日志应有退出记录。
### 1.6 实验结果检查与记录

| 检查项 | 合格标准 |
|---|---|
| 构建 | 模块和APP均为AArch64，模块对应运行内核 |
| 模块注册 | lsmod有chrdevbase；/proc/devices有200 chrdevbase |
| 设备节点 | 类型c，设备号200:0 |
| 读取 | APP得到内核字符串，驱动日志显示发送记录 |
| 写入 | 内核日志出现APP发送的有效内容 |
| 卸载 | 模块和注册信息消失，有退出日志 |


### 1.7 工程要求与故障排查

#### 1.7.1 检查数据边界与错误返回

阅读和完善当前工程时，逐项检查以下问题：

| 当前问题 | 后果 | 工程处理方向 |
|---|---|---|
| `copy_from_user(writebuf, buf, cnt)`未限制cnt | 超过100字节会越界 | 明确最大请求大小，拒绝或按协议截断 |
| `%s`依赖NUL结束 | 非字符串输入可能越界读 | 预留并设置结束符，或按长度打印 |
| APP仅初始化字符串却写50字节 | 把多余未初始化栈数据交给驱动 | 只发送实际有效长度 |
| 写回调始终返回0 | APP不能知道实际写入量 | 成功返回处理字节数，错误返回负errno |
| 全局共享写缓冲区无同步 | 多进程写入可能互相覆盖 | 使用每次调用的局部缓冲区，或保护共享状态 |
| 注册失败仍返回0 | 模块存在却没有可用字符设备 | 初始化失败必须向上传递 |
| `MODULE_INFO(intree,"Y")`用于外部实验模块 | 元数据不能如实反映来源 | 不靠该标记伪装内核树内模块或解决签名问题 |

这些检查决定驱动是否能够可靠处理不同长度的请求、错误输入和并发访问。

#### 1.7.2 常见故障处理

| 现象 | 检查方法 |
|---|---|
| make找不到内核目录 | 检查/lib/modules/当前内核/build及头文件安装情况 |
| insmod提示File exists | 用lsmod检查是否已加载；关闭APP后再卸载旧模块 |
| insmod成功但没有注册信息 | 查初始化中的注册返回值，避免失败后仍返回0 |
| open提示没有此文件 | 检查/dev节点是否创建及路径拼写 |
| 节点存在但open失败 | 检查设备号、驱动注册、权限和加载日志 |
| APP写入后终端没有驱动输出 | 用dmesg查看内核日志 |
| 修改源码后行为没变 | 确认重新编译，并重新加载生成的新模块 |
| rmmod提示正在使用 | 结束仍持有设备fd的进程，不强行卸载 |



## 实验二：标准字符设备框架与LED控制

> **公开版** · [本章源码](../02_newchrled/) · [运行步骤](../README.md#lab2)
> 补写版使用预先配置好的输出引脚。加载时必须显式传入经核实的 Linux 全局 GPIO 编号，不自动改写 pinmux。旧版 lookup 表与寄存器映射仅作原理对照。

**实验任务：**动态申请设备号，建立cdev与操作表的映射，创建class和device，并通过自动生成的字符节点控制Jetson到ESP32的LED信号。

**学习目标：**能够区分设备号、cdev、class、device和设备节点各自的作用；通过日志、sysfs与/dev交叉验证同一设备实例，并按依赖关系说明初始化、失败回收和卸载。


### 2.1 硬件系统与接线

```text
Jetson物理第7脚 PAC.06 ──信号── ESP32 GPIO23
Jetson GND            ──共地── ESP32 GND
                                      ↓ Arduino程序读取GPIO23
                               ESP32 GPIO2 → 板载LED
```

Jetson控制的是ESP32的输入电平，ESP32再控制本板LED。Jetson本身不直接给该LED供电，因此不能把LED是否亮当成GPIO软件配置是否正确的唯一证据。

| 硬件 | 作用 |
|---|---|
| Jetson CPU和Linux | 执行APP、字符设备驱动、GPIO控制器驱动 |
| PAC.06、第7脚 | 输出高、低电平命令 |
| ESP32 GPIO23 | 读取Jetson输出信号 |
| ESP32 GPIO2 | 按当前程序控制LED，具体极性取决于所用板卡 |
| 共地连接 | 建立电平比较的共同参考 |


```cpp
#include <Arduino.h>

const int jetsonInput = 23;
const int ledPin = 2;

void setup()
{
    pinMode(jetsonInput, INPUT);
    pinMode(ledPin, OUTPUT);
    digitalWrite(ledPin, LOW);
}

void loop()
{
    digitalWrite(ledPin, digitalRead(jetsonInput));
    delay(10);
}
```

先让GPIO23分别读取ESP32自身GND和3.3V，确认能稳定识别两种状态，再恢复Jetson信号线。不要将3.3V与GND相连，也不要将两个输出引脚相互对接。

### 2.2 程序总体设计与流程图

#### 模块初始化与接口建立

```mermaid
flowchart TD
    A["insmod newchrled.ko"] --> B["led_init"]
    B --> C["登记GPIO lookup表，创建资源查找用platform_device"]
    C --> D["gpiod_get：申请led，设置初始输出低"]
    D --> E["映射并配置PAC.06 pinmux，允许输出"]
    E --> F["alloc_chrdev_region：取得dev_t"]
    F --> G["cdev_init绑定newchrled_fops，再cdev_add"]
    G --> H["class_create → device_create"]
    H --> I["devtmpfs通常生成/dev/newchrled"]
```

#### APP命令传到硬件

```mermaid
flowchart LR
    A["ledApp：解析0或1"] --> B["open /dev/newchrled"]
    B --> C["write：发送一个数值字节"]
    C --> D["led_write：检查长度，copy_from_user"]
    D --> E["led_switch → gpiod_set_value_cansleep"]
    E --> F["Tegra GPIO控制器 → PAC.06电平"]
    F --> G["ESP32读取GPIO23 → 更新LED"]
    D -.->|"成功返回1；失败返回负错误码"| C
```

### 2.3 实验原理

#### 2.3.1 动态设备号与cdev

`alloc_chrdev_region(&devid, 0, 1, "newchrled")`向内核申请一个设备号。返回的devid包含主、次设备号，分别通过MAJOR和MINOR取得。主设备号可能随系统注册情况变化，实验报告填写实际值。

`cdev_init()`把cdev与file_operations关联，`cdev_add()`把这个对象加入内核字符设备查找体系。仅申请设备号，并没有把APP的read/write连接到驱动。

```text
dev_t确定设备号范围
       ↓
cdev关联file_operations
       ↓
APP打开同设备号的字符节点时，内核找到这些回调
```

#### 2.3.2 class、device与/dev节点

class用于组织设备类别，device用于发布具体设备对象。device_create携带dev_t，使设备模型知道节点需要使用哪个设备号。Jetson系统通常由devtmpfs创建节点，udev进一步设置权限、符号链接等。

`/sys/class/newchrled`用于观察设备模型关系，`/dev/newchrled`用于APP访问。创建设备类不能代替cdev注册。

#### 2.3.3 GPIO描述符与lookup表

本工程通过lookup表将消费者名称`led`连接到`tegra234-gpio`控制器中的GPIO线偏移144。`gpiod_get()`据此取得描述符并申请资源，避免把运行时全局GPIO号直接写进APP。

`platform_device_register_simple()`在这里提供可查找GPIO资源的设备对象；它不等于已经实现一个带probe的platform_driver。驱动整体仍从模块入口执行初始化。

PAC.06既涉及GPIO控制器的方向和值，也涉及pinmux的输出通路。软件记录为“output high”不代表排针必然驱动出高电平；若引脚仍处于tristate等状态，必须继续检查引脚配置。


### 2.4 实验程序设计

```text
02_newchrled/
├── newchrled.c
├── ledApp.c
└── Makefile
```

阅读顺序：GPIO lookup表 → 设备结构体 → pinmux配置 → led_init → 操作表 → led_write → led_exit。

关键注册代码：

```c
ret = alloc_chrdev_region(&newchrled.devid, 0, 1, "newchrled");
if (ret)
    return ret;

cdev_init(&newchrled.cdev, &newchrled_fops);
newchrled.cdev.owner = THIS_MODULE;
ret = cdev_add(&newchrled.cdev, newchrled.devid, 1);
/* 完整实现还需检查ret，并在后续失败时逆序撤销资源。 */
```

硬件控制使用：

```c
gpiod_set_value_cansleep(newchrled.led_gpio, ledstat == LEDON);
```

此接口允许GPIO后端睡眠，应在允许睡眠的上下文使用。不要在持有自旋锁时随意调用。

本工程映射pinmux地址`0x02448030`，清除bit4以允许输出，并保存、恢复自己修改的tristate位。这里的地址与位定义只针对当前确认的PAC.06，不作为其他GPIO的通用配置。



#### 2.4.1 学习过程：把“申请号码”和“建立访问关系”分开

实验二的重点是将一个字符设备按标准对象组织起来。先把硬件亮灭暂时放在一边，回答：系统怎样区分设备，怎样知道它能执行哪些操作，又怎样让APP找到入口？

```mermaid
flowchart TD
    A[alloc_chrdev_region：申请dev_t] --> B[cdev_init：关联操作表]
    B --> C[cdev_add：登记设备号到cdev的映射]
    A --> D[class_create：创建类别]
    D --> E[device_create：发布携带dev_t的设备]
    E --> F[devtmpfs与udev：节点及权限]
    F --> G[APP open /dev/newchrled]
    G --> C
    C --> H[file_operations中的write]
    H --> I[GPIO输出 → ESP32 → LED]
```

这里有两条需要汇合的关系：`cdev`提供“找到哪些操作”，`class/device`提供设备模型中的可见对象和通常的节点发布路径。二者使用相同的`dev_t`，APP才能通过正确节点到达正确操作表。

**第一步：认识dev_t是一组编码，不是设备结构体。**

```c
ret = alloc_chrdev_region(&dev->devid, 0, 1, "newchrled");
/* ret == 0后，dev->devid中才是申请结果 */
major = MAJOR(dev->devid);
minor = MINOR(dev->devid);
```

第2个参数0是起始次设备号，第3个参数1是申请的设备数。返回值`ret`用于判断成功或失败，实际设备号写入`devid`。不要把返回值0理解为申请到了主设备号0，也不要手工假设dev_t的位布局，用`MAJOR/MINOR/MKDEV`等宏处理。

主设备号用于划分和路由字符设备号空间，次设备号用于区分其中的实例，具体区分方式由驱动设计决定。动态申请后主设备号可能变化，因此报告应记录本次运行结果。

**第二步：理解cdev_init与cdev_add之间还有一道边界。**

`cdev_init(&dev->cdev, &fops)`初始化对象并关联操作表；`cdev_add(&dev->cdev, dev->devid, 1)`才把它加入按设备号查找的体系。只初始化局部对象，内核不会自动知道应在打开某个设备号时使用它。

`cdev_add()`成功后，持有匹配设备号的已有节点就可能被打开。因此client、GPIO句柄、锁及回调所依赖的数据，应在接口暴露之前准备好。不要认为“还没执行device_create”就绝对不可能收到调用。

**第三步：从sysfs认识class和device。**

在当前5.15内核中，实验使用`class_create(THIS_MODULE, "newchrled")`创建类，再调用`device_create()`发布具体设备。两者返回指针，失败以错误指针表示，应该用`IS_ERR()`判断、`PTR_ERR()`取得错误码，不能只判断NULL。

| 操作 | 建立什么 | 不足以单独完成什么 |
|---|---|---|
| `alloc_chrdev_region` | 保留设备号范围 | 没有绑定read/write |
| `cdev_init` | cdev与操作表的内存关系 | 尚未发布设备号映射 |
| `cdev_add` | 设备号到字符设备操作的映射 | 没有自动完成类和具体设备发布 |
| `class_create` | 设备类别对象 | 没有创建具体LED实例 |
| `device_create` | 携带dev_t的设备模型对象 | 不代替cdev，也不实现GPIO控制 |

在Jetson终端中验证同一个设备号是否贯穿三处。以下类名、设备名按本工程为`newchrled`：

```bash
cat /proc/devices | grep newchrled
ls -l /dev/newchrled
cat /sys/class/newchrled/newchrled/dev
readlink -f /sys/class/newchrled/newchrled
```

`dev`属性形如`主设备号:次设备号`。将它与节点的主次设备号和驱动日志对照，才能证明它们属于同一实例。sysfs用于观察设备模型，APP通常通过`/dev/newchrled`执行硬件操作。

#### 2.4.2 学习过程：从设备发布走到一字节LED命令

执行`./ledApp /dev/newchrled 1`时，终端参数`"1"`首先是字符串。APP解析后按当前协议发送一个数值为1的字节，驱动再根据该字节控制输出。它与发送ASCII字符`'1'`（数值0x31）是不同协议；未核对APP与驱动前，不要用`echo 1 > /dev/newchrled`替代测试。

沿程序标出以下位置：

```text
argv[2]字符串
    → APP解析得到0或1
    → write(fd, &命令字节, 1)
    → newchrled的write回调
    → copy_from_user取得命令
    → GPIO输出更新
    → Jetson第7脚电平变化
    → ESP32 GPIO23读取并控制LED
```

这条路径同时包含“设备模型建立访问入口”和“硬件接口改变输出”。若节点和write均正常，但LED不变化，应继续验证引脚配置、共地及ESP32输入，不反复改主设备号。

#### 2.4.3 学习过程：从初始化倒推资源释放

给初始化中的每项资源写出对应的释放操作：

| 成功取得的资源 | 对应释放操作 |
|---|---|
| 设备号范围 | `unregister_chrdev_region` |
| 已添加的cdev | `cdev_del` |
| class对象 | `class_destroy` |
| 已发布的device对象 | `device_destroy` |
| GPIO描述符等硬件资源 | 按取得方式使用对应释放接口 |

释放要遵循依赖顺序：先撤销对外入口，再撤销依赖的对象；初始化中途失败，只释放此前已经成功取得的资源。仅调用`cdev_init()`而未成功`cdev_add()`，不等于已经发布了cdev。

进行一次正常加载和卸载观察，记录`/proc/devices`、`/sys/class/newchrled`与`/dev/newchrled`在两个阶段的状态。模块退出还要求没有仍在使用设备的APP，不能用强制卸载作为常规验证方法。

**学习记录应回答：**为什么有/dev节点仍可能打不开？为什么有class仍不代表write能被调用？为什么设备节点的名称相同但设备号错了，访问结果也可能错误？用本次实际对象和输出解释，而不只写五个函数的调用顺序。

### 2.5 实验操作步骤

#### 步骤一：检查接线和资源占用

```bash
lsmod | grep -E 'newchrled|dtsled|gpioled|atomic|spinlock|semaphore|mutex'
sudo gpioinfo gpiochip0 | grep 'PAC.06'
```


#### 步骤二：编译

```bash
cd ~/linux-lab/02_newchrled
make
gcc -Wall -Wextra -o ledApp ledApp.c
file newchrled.ko ledApp
modinfo -F vermagic ./newchrled.ko
```

#### 步骤三：加载并核对设备模型

```bash
sudo insmod ./newchrled.ko
lsmod | grep '^newchrled'
sudo dmesg | tail -n 30
grep -w newchrled /proc/devices
ls -l /dev/newchrled
ls -l /sys/class/newchrled
```
检查日志、/proc/devices和/dev节点中的主设备号一致，次设备号为0。本实验通常自动生成节点，不执行固定设备号的mknod。

#### 步骤四：控制与观察
```bash
sudo ./ledApp /dev/newchrled 1
sudo grep 'PAC.06' /sys/kernel/debug/gpio
sudo ./ledApp /dev/newchrled 0
sudo grep 'PAC.06' /sys/kernel/debug/gpio
```

依次观察驱动请求的值、GPIO输出状态和ESP32 LED。照片中应能对应同一次开灯或关灯命令。

#### 步骤五：卸载

```bash
sudo rmmod newchrled
lsmod | grep '^newchrled'
ls -l /dev/newchrled
sudo dmesg | tail -n 20
```

设备销毁后自动节点应消失。驱动先输出低电平，再恢复自己修改的pinmux位并释放GPIO资源。close本身不必然关灯，具体行为由release实现决定。

### 2.6 实验结果与故障排查

[原实验二亮灯照片](led-on.jpg) · [原实验二灭灯照片](led-off.jpg)（旧版实验记录）

| 检查项/现象 | 验证或处理 |
|---|---|
| 注册成功 | 日志、/proc/devices、节点设备号相符 |
| 设备模型成功 | /sys/class/newchrled下存在对应设备 |
| LED不变但GPIO hi/lo变化 | 检查pinmux、共地、针脚、ESP32输入和程序 |
| GPIO申请失败或busy | 检查占用者，确保无其他LED模块同时运行 |
| write返回EINVAL | 确认APP发送一个数值字节0/1 |
| 卸载后节点仍在 | 检查是否手工遗留节点，以及device_destroy是否执行 |

## 实验三：设备树LED控制与竞争并发

> **公开版** · [本章源码](../03_gpioled/) · [运行步骤](../README.md#lab3)
> 配套源码包含设备树 GPIO 和可选原子独占模式。旧实验中的直接寄存器、自旋锁、信号量、互斥锁变体保留讲解，未附原工程。下文旧版单字节越界问题已在随附写接口中规避。

**实验任务：**使用同一套Jetson硬件，分别完成设备树描述的寄存器控制和GPIO子系统控制，再通过双进程访问实验学习原子变量、自旋锁、信号量与互斥锁。

**学习目标：**在理解设备树与GPIO资源的基础上，重点分析并发访问中的“检查后设置”竞态，比较原子变量、自旋锁、信号量与互斥锁的作用范围、等待方式和释放条件，并用双终端实验验证。

### 3.1 硬件系统与实验安排

| 子实验目录 | 模块 | APP | 字符节点 |
|---|---|---|---|
| 04_dtsled | dtsled.ko | ledApp | /dev/dtsled |
| 05_gpioled | gpioled.ko | ledApp | /dev/gpioled |
| 07_atomic | atomic.ko | atomicApp | /dev/gpioled |
| 08_spinlock | spinlock.ko | spinlockApp | /dev/gpioled |
| 09_semaphore | semaphore.ko | semaApp | /dev/gpioled |
| 10_mutex | mutex.ko | mutexApp | /dev/gpioled |

### 3.2 程序总体设计与流程图

#### 设备树描述如何被寄存器驱动使用

```mermaid
flowchart TD
    A["jetson-exp.dts：寄存器资源节点"] --> B["dtc生成DTB，启动加载"]
    B --> C["运行时设备树"]
    D["加载dtsled.ko"] --> E["of_find_node_by_path：找到LED节点"]
    C --> E
    E --> F["of_iomap 0：GPIO寄存器块<br/>of_iomap 1：pinmux寄存器"]
    F --> G["保存状态，设置输出方向和输出通路"]
    G --> H["注册字符接口/dev/dtsled"]
    I["ledApp写入0或1"] --> H
    H --> J["write回调 → readl/writel修改输出值"]
    J --> K["PAC.06电平 → ESP32 → LED"]
```

#### GPIO子系统如何控制同一硬件

```mermaid
flowchart LR
    A["设备树gpioled节点<br/>led-gpio、pinctrl-0"] --> B["驱动查节点并选择default pinctrl"]
    B --> C["解析GPIO → 申请 → 设置输出低"]
    C --> D["注册/dev/gpioled"]
    E["ledApp write一个字节"] --> D
    D --> F["gpio_set_value"]
    F --> G["GPIO核心 → Tegra控制器 → PAC.06"]
    G --> H["ESP32读取电平 → LED"]
```

#### 原子变量控制独占打开

```mermaid
flowchart TD
    A["初始化atomic_t：值为1，表示空闲"] --> B["进程调用open"]
    B --> C["atomic_dec_and_test：原子减1并判断结果"]
    C -->|"结果为0"| D["取得使用权，open成功"]
    C -->|"结果不为0"| E["atomic_inc撤销本次减1，返回EBUSY"]
    D --> F["APP写GPIO并保持fd约25秒"]
    F --> G["最后一个文件引用释放 → release"]
    G --> H["atomic_inc：归还本次打开取得的使用权"]
```

#### 自旋锁保护占用标志

```mermaid
flowchart TD
    A["open"] --> B["spin_lock_irqsave"]
    B --> C{"opened是否已为true"}
    C -->|"是"| D["解锁并返回EBUSY"]
    C -->|"否"| E["设opened为true，立即解锁"]
    E --> F["APP使用设备；此期间不持续持有spinlock"]
    F --> G["release：短暂加锁，清opened，再解锁"]
```

#### 信号量与互斥锁的等待流程

```mermaid
flowchart TD
    A["进程A获取使用权，open成功"] --> B["进程A持有fd约25秒"]
    C["进程B调用open"] --> D{"使用权是否可获得"}
    D -->|"否"| E["down_interruptible或mutex_lock_interruptible<br/>使任务进入等待"]
    B --> F["进程A release：up或mutex_unlock"]
    F --> G["唤醒竞争者，重新尝试获取"]
    E --> G
    D -->|"是"| H["open成功后再write"]
    G --> H
```

### 3.3 实验原理

#### 3.3.1 设备树的层次与属性

DTS是硬件描述源码，DTB是启动时传给内核的二进制。节点代表硬件或资源，属性说明兼容标识、地址、状态及连接关系。APP不直接解析设备树，驱动在内核中读取它。

`compatible`用于描述身份；采用总线驱动模型时可参与自动匹配。本实验dtsled/gpioled通过路径主动查节点，读取compatible并不自动等同于platform_driver匹配和probe。

`reg`的解释取决于父节点的地址规则。根节点下的寄存器资源与I²C子节点的从地址不是同一种地址。

#### 3.3.2 PAC.06的四种“编号”

| 写法 | 当前实验含义 |
|---|---|
| 物理第7脚 | 排针上的位置 |
| PAC.06 | Tegra端口与位名称 |
| 166，即0xa6 | 当前Tegra设备树GPIO编码，放入主GPIO控制器的GPIO说明符 |
| gpiochip0 line 144 | 当前GPIO字符接口显示的控制器内紧凑线偏移 |

运行时全局号码还可能显示为gpio-492，它依赖该次启动的gpiochip基址。166、144和492不能随意互换，驱动应从设备树或描述符解析所需资源。

#### 3.3.3 MMIO与寄存器块

先阅读[附录C的地址推导](#附录c地址和编号的查找推导与验证)，再使用下面的寄存器资源。附录给出了设备树资源、GPIO端口映射与pinmux条目的查找方法。

当前实验为PAC.06使用的寄存器资源是：

| 资源/偏移 | 作用 |
|---|---|
| `0x022102c0` | PAC.06专用GPIO寄存器块起始地址 |
| 块内`+0x00` | ENABLE_CONFIG：GPIO使能与方向 |
| 块内`+0x08` | INPUT：输入状态 |
| 块内`+0x0c` | OUTPUT_CONTROL：输出是否浮空 |
| 块内`+0x10` | OUTPUT_VALUE：输出值 |
| `0x02448030` | PAC.06对应pinmux寄存器 |

这里的`0x022102c0`是该引脚寄存器块地址，不是整个主GPIO控制器的通用基址。控制器设备树reg-names区分security和gpio资源；查地址时需结合Tegra控制器实现、端口映射和引脚寄存器布局，不能直接用GPIO编号乘一个步长猜测。

MMIO是CPU通过地址空间访问硬件寄存器。of_iomap解析设备树资源并映射为内核I/O地址，readl/writel访问寄存器。普通用户指针或普通内存赋值不能代替这些接口。

只改目标位时使用“读 → 掩码修改 → 写回”，例如`value &= ~BIT(4)`。必须先查寄存器是否允许读改写；具有写1清除等特殊语义的寄存器不能机械套用。

#### 3.3.4 pinctrl、GPIO方向和高阻态

pinmux决定引脚连接到哪个功能以及引脚电气配置，GPIO控制器负责GPIO模式下的方向和数据。要实际输出，相关层都必须允许。

PAC.06实验使用pinmux的tristate位和GPIO块的OUTPUT_CONTROL位管理输出通路。初始化期间可先禁止驱动、预置低电平，再配置方向并开启输出，减少意外跳变。

高阻态意味着输出通路不主动驱动高或低，不等于“输出低电平”。卸载时恢复的是加载前保存的状态，不能保证每次卸载后一定高阻，必须以保存值与实际寄存器为准。

#### 3.3.5 设备树存在不等于配置已执行

在运行时树中看到pinctrl-0，只证明属性存在。手动查节点的驱动需要取得对应device并选择default状态，例如pinctrl_get_select_default。还要检查控制器日志是否拒绝了某个function/group组合。

属性读取成功、句柄申请成功和实际硬件配置正确，是需要分别验证的步骤。

#### 3.3.6 为什么普通变量不能完成并发独占

设两个CPU同时执行：

```text
CPU0：看到opened为false
CPU1：也看到opened为false
CPU0：写opened为true，允许打开
CPU1：也写opened为true，允许打开
```

单次读写即便不会撕裂，也不代表“检查并设置”整个过程不可分割。volatile不能解决这个问题。

atomic_t使特定操作具有原子性；spinlock使一小段复合操作互斥；信号量与mutex允许竞争任务等待。同步原语保护什么，应由共享状态和临界区定义，不能只按名称选择。

### 3.4 实验程序设计

#### 3.4.1 准备共享设备树节点

以下片段用于合并进已有完整设备树。寄存器节点和gpioled节点放在根节点内，不要建立第二个未闭合的根节点。根节点地址与长度各使用2个cell时：

```dts
exp3_led@22102c0 {
    compatible = "songziyu,jetson-esp32-led";
    status = "okay";
    reg = <0x0 0x022102c0 0x0 0x20>,
          <0x0 0x02448030 0x0 0x04>;
};

gpioled {
    compatible = "songziyu,jetson-gpioled";
    status = "okay";
    pinctrl-names = "default";
    pinctrl-0 = <&exp3_led_pins>;
    led-gpio = <&{/bus@0/gpio@2200000} 166 0>;
};
```

完整根节点闭合之后，追加对已有pinmux控制器的引用：

```dts
&{/bus@0/pinmux@2430000} {
    exp3_led_pins: exp3-led-pins {
        led-output {
            nvidia,pins = "soc_gpio59_pac6";
            nvidia,function = "rsvd2";
            nvidia,pull = <0>;
            nvidia,tristate = <0>;
            nvidia,enable-input = <1>;
            nvidia,gpio-mode = <0>;
        };
    };
};
```

0和1等数值属于当前Tegra绑定定义，不应套用其他控制器的含义。已有同名节点或标签时编辑原处，不重复添加。两组LED节点可以保存在一份DTB中，运行时只加载一种控制模块。

#### 3.4.2 寄存器驱动的初始化

程序按下列顺序组织：

```text
查找/exp3_led@22102c0
    ↓
of_iomap映射两组资源
    ↓
保存GPIO配置、输出值、输出控制和pinmux状态
    ↓
暂时禁止输出 → 预置低电平 → 设置GPIO使能和输出方向
    ↓
清除pinmux tristate → 允许GPIO驱动输出
    ↓
注册/dev/dtsled
```

write通过readl/writel修改OUTPUT_VALUE的目标位。卸载前先撤销用户接口，再按控制顺序恢复自己管理的状态，最后iounmap和of_node_put。

直接映射控制器资源不自动取得GPIO子系统的独占管理权。因此本子实验要确认没有其他消费者或寄存器写入者；它适合学习寄存器访问，不把“gpioinfo显示unused”当作完整的资源隔离证明。

#### 3.4.3 GPIO子系统驱动的初始化

```text
找到/gpioled并验证属性
    ↓
of_find_device_by_node取得平台device引用
    ↓
pinctrl_get_select_default应用默认引脚状态
    ↓
of_get_named_gpio解析led-gpio
    ↓
gpio_request → gpio_direction_output初始低
    ↓
注册/dev/gpioled，write调用gpio_set_value
```

本实验使用整数GPIO接口说明解析过程。释放时调用gpio_free、pinctrl_put、put_device和of_node_put等配对接口。释放pinctrl句柄不必然把所有电气配置恢复成加载前状态。

#### 3.4.4 原子变量程序

本地atomic.c使用空闲值1：

```c
atomic_set(&dev->lock, 1);

/* open：下面的减1与判断是一个原子操作。 */
if (!atomic_dec_and_test(&dev->lock)) {
    atomic_inc(&dev->lock);  /* 失败者撤销自己的减1 */
    return -EBUSY;
}

/* 对成功打开的文件，最终release时归还。 */
atomic_inc(&dev->lock);
```

不能把它改成atomic_read后再atomic_set，然后认为两次操作合起来仍原子。atomic_t也不自动保护GPIO访问、其他字段或一整段代码。

可以进一步学习比较交换：`atomic_cmpxchg(&state, 1, 0)`只在旧值为1时改成0，并返回旧值。它能把“仅从空闲取得占用”表达成一次状态转换，也避免减1失败时出现暂时负值。比较交换、内存顺序和其他共享数据的发布关系仍需独立分析。

#### 3.4.5 自旋锁程序

```c
spin_lock_irqsave(&dev->lock, flags);
if (dev->opened) {
    spin_unlock_irqrestore(&dev->lock, flags);
    return -EBUSY;
}
dev->opened = true;
spin_unlock_irqrestore(&dev->lock, flags);
```

锁只保护检查和设置opened的短临界区，APP运行25秒时不持续持有spinlock。release使用同一把锁清除opened。

irqsave保存并关闭本CPU中断，配合spinlock保护跨CPU临界区；它没有关闭其他CPU的中断。锁内不允许睡眠，不放copy_to_user、msleep或可能睡眠的总线操作。

#### 3.4.6 信号量程序

`sema_init(&sem, 1)`创建计数为1的信号量。open使用down_interruptible，资源被占用时允许任务睡眠等待；release用up归还。中断信号到来时，等待可能失败返回，不能假设总会取得使用权。

本实验用它表达一个设备使用名额。通用信号量也能表示多个资源名额，但它与mutex的所有者约束不同。

#### 3.4.7 互斥锁程序

本地mutex.c在open取得mutex，在release解锁。只按配套单线程APP演示：同一任务open、write、close，不使用fork、dup或跨任务传递fd。mutex要求由持锁任务解锁，而最终文件释放不总在原任务执行，因此这种持锁跨fd生命期的写法不能直接推广到通用驱动。

通用设备驱动常把mutex用于一次read/write内部的共享状态或硬件事务，若要实现跨文件对象的独占访问，可用短期状态锁与等待机制管理拥有权。

#### 3.4.8 学习过程：先重现竞争，再选择同步机制

设备树与GPIO控制提供了实验基础，本阶段的核心问题是：两个APP同时使用同一个LED，驱动如何管理使用权？先确定本组子实验的策略——一个APP成功打开后持有设备，其他独立open要么返回忙，要么等待。随后再研究哪一种机制实现了这个策略。

未保护的代码可能是：

```c
/* 仅展示竞争问题，不作为正确实现 */
if (opened)
    return -EBUSY;
opened = true;
```

两个CPU可以按以下次序执行：

| 次序 | APP A进入驱动 | APP B进入驱动 |
|---|---|---|
| 1 | 读取opened，看到false | |
| 2 | | 读取opened，也看到false |
| 3 | 设置opened=true并成功 | |
| 4 | | 设置opened=true并成功 |

问题出在“检查与占用”整体可被穿插，而不只是变量会不会被读坏。`volatile`不能把这两步合成不可分割操作；在它们之间加延时还会扩大竞争窗口。只运行一次未观察到冲突，也不能证明正确。

#### 3.4.9 原子变量：从数值变化理解不可分割的状态转换

本地atomic实验把1定义为空闲，0定义为占用。`atomic_dec_and_test()`完成一次原子减1，并返回“这一次减法的结果是否为0”。判断针对该次操作自身的结果，不是在减完后随意再读一次共享变量。

```text
初始为1
A执行原子减1：1 → 0，结果为0，A获得使用权
B执行原子减1：0 → -1，结果非0，B失败
B撤销自己的减1：-1 → 0，设备仍由A占用
A最终release：0 → 1，归还使用权
```

上面只是便于理解的一种交错；真实并发中临时值和执行顺序可能不同。关键不变量是只有成功取得使用权的文件能够进入受保护的使用阶段，失败路径必须撤销自己的计数变化。当前减1方案还可能在交错中出现保守的忙返回，不能将它当作公平排队机制。

更直接的状态表示可以用：

```c
/* 示意另一种独占策略；不是要求同时加入两套操作。 */
if (atomic_cmpxchg(&state, 1, 0) != 1)
    return -EBUSY;
/* 只有成功open所对应的最终release才能归还state。 */
```

它表达“仅当旧值为1时，把它改为0”，并返回操作前的值。`atomic_read()`后再`atomic_set()`依然是两次独立操作，不能实现同样的条件更新。

**原子变量保护的边界：**对一个状态的原子操作不会自动让后续GPIO访问、多个字段更新或整个write变成临界区，也不自动提供事件队列。若多个字段必须一致，或需要发布其他共享数据，应另行设计锁和内存顺序。不要把`atomic_t`当作设备寄存器访问接口，也不要为了实现本实验自行添加未经分析的屏障。

学习时画出每次成功open、失败open和最终release的状态变化，检查失败者是否误释放成功者的使用权，成功者的后续错误路径是否遗留占用。

#### 3.4.10 自旋锁：分清等待锁与设备被占用

自旋锁版本用短临界区保护`opened`的检查和修改：

```text
拿到spinlock
    → 检查opened
    → 空闲则设为占用，忙则准备返回EBUSY
释放spinlock
    → 成功者继续执行APP的设备使用过程
```

这里存在两种不同的“等待”：CPU争用spinlock时可能短暂自旋；第二个APP看到`opened=true`后按本实验策略返回忙。**APP持有设备25秒，不表示CPU持有spinlock自旋25秒。**

release同样用这把锁更新`opened`，否则只有一半路径受保护。`spin_lock_irqsave()`还用于保存并关闭本CPU的本地中断，避免同CPU的相关中断上下文打断后再抢同一把锁；它不停止其他CPU，中间的自旋锁负责跨CPU互斥。

锁内保持短小，不调用用户复制、睡眠函数或可能睡眠的I²C传输。判断能否使用某种锁，先看执行上下文和临界区中的操作，再看数据类型。

#### 3.4.11 信号量和互斥锁：从立即失败走向可调度等待

`down_interruptible()`在无资源可用时使当前任务睡眠等待。内核可以调度其他任务，而不是一直占用CPU执行空循环。等待者被信号中断时可能返回错误，只有成功取得资源后才可在对应路径执行`up()`。

`mutex_lock_interruptible()`也可睡眠等待，但mutex有所有者约束，必须由持锁任务解锁。通用信号量则不以相同方式记录所有者，两者不能只因为“初值都是1、都能等待”就随意互换。

当前mutex实验为配套单线程APP演示，在open加锁、release解锁。理解它时同时记录适用边界：fd可被dup或传递，最终release不保证在原先加锁的任务中发生。工程中更常将mutex用于一次read/write或一次完整硬件事务内部；跨文件对象的设备独占应设计单独的状态与等待机制。

| 机制 | 本组程序保护或管理的对象 | 第二个独立open的典型表现 | 学习重点 |
|---|---|---|---|
| 原子操作 | 空闲/占用状态转换 | 返回忙 | 条件更新必须是一次原子操作 |
| 自旋锁 | opened的检查与修改 | 短临界区后返回忙 | 临界区边界与不可睡眠约束 |
| 初值1的信号量 | 一个设备使用名额 | 可被信号打断的睡眠等待 | 取得、等待、归还的配对 |
| 互斥锁 | 带所有者约束的互斥 | 可被信号打断的睡眠等待 | 所有者、上下文及锁的作用范围 |

这里比较的是本实验的实现策略。自旋锁并不规定所有驱动都必须返回EBUSY，原子变量也不自带设备独占策略；外部行为由围绕这些机制编写的代码决定。

#### 3.4.12 设计一组能说明问题的双终端实验

每次只加载当前子实验的模块，使用其配套APP和正确的设备节点。测试前阅读APP，确认它在open成功后会保持文件打开一段时间，避免第一个APP已结束才启动第二个。

1. 终端A启动APP并保持打开。记录它何时open成功、何时退出。
2. 在A尚未退出时，终端B启动同一实验的另一个APP。先预测是立即报忙还是等待，再记录真实表现。
3. A退出后，观察B是否获得设备；如果B先前返回忙，需要重新运行B验证资源已归还。
4. 对等待型实验，在B等待期间按Ctrl+C，观察它是否能退出，再正常重试，检查失败等待没有多释放资源。
5. 记录“机制、共享对象、临界区、等待方式、释放位置”，用表格解释两终端结果。

结果不能只用LED是否变化来判定。还应观察open的返回值、执行先后及释放后能否重新打开。若APP不打印errno，应结合现有日志或单独观察系统调用，不能把所有“打开失败”都归因于并发。

在报告中把这一过程写成“先分析普通变量竞争 → 确定独占策略 → 分别实现不可分割更新和短临界区 → 比较失败与等待 → 验证归还和错误路径”。填写自己的观察结果，不将上述预期直接写成已测量事实。

### 3.5 实验操作步骤

#### 步骤一：编译和部署共享设备树

```bash
cd ~/linux-lab/device-tree
dtc -I dts -O dtb -o jetson-exp.dtb jetson-exp.dts
fdtget -t x jetson-exp.dtb /exp3_led@22102c0 reg
fdtget -t s jetson-exp.dtb /gpioled compatible
fdtget -t x jetson-exp.dtb /gpioled led-gpio
cat /boot/extlinux/extlinux.conf
```

确认FDT指向本实验DTB、保留其他硬件所需覆盖文件，并保有可启动配置与原始DTB备份。只有dtc成功才部署：

```bash
# 仅保留构建和核对步骤。部署前阅读 device-tree/README.md，确认可回退。


```

重启后读取/proc/device-tree检查实际生效内容。这个步骤是启动加载设备树，不是挂载普通文件。

#### 步骤二：运行寄存器控制

```bash
cd ~/linux-lab/03_dtbTree/04_dtsled
make
gcc -Wall -Wextra -o ledApp ledApp.c
modinfo -F vermagic ./dtsled.ko
sudo insmod ./dtsled.ko
sudo dmesg | tail -n 30
ls -l /dev/dtsled
sudo ./ledApp /dev/dtsled 1
sudo busybox devmem 0x022102d0 32
sudo ./ledApp /dev/dtsled 0
sudo busybox devmem 0x022102d0 32
sudo rmmod dtsled
```

两次只读观察OUTPUT_VALUE的bit0，结合LED状态验证。devmem不加写入值，不与驱动竞争写寄存器。GPIO子系统没有管理本次直接访问时，debugfs/gpio未必给出可用于证明硬件状态的完整信息。

#### 步骤三：运行GPIO子系统控制

```bash
cd ~/linux-lab/03_dtbTree/05_gpioled
make
gcc -Wall -Wextra -o ledApp ledApp.c
sudo insmod ./gpioled.ko
sudo ./ledApp /dev/gpioled 1
sudo grep 'PAC.06' /sys/kernel/debug/gpio
sudo ./ledApp /dev/gpioled 0
sudo grep 'PAC.06' /sys/kernel/debug/gpio
sudo grep -A 14 'soc_gpio59_pac6' \
  /sys/kernel/debug/pinctrl/2430000.pinmux/pinconf-groups
sudo rmmod gpioled
```

观察GPIO被申请、方向为输出、电平随命令变化，pinmux的实际状态与设备树预期一致，再检查LED。

#### 步骤四：双终端验证原子变量

先加载模块：

```bash
cd ~/linux-lab/03_dtbTree/07_atomic
make
gcc -Wall -Wextra -o atomicApp atomicApp.c
sudo insmod ./atomic.ko
sudo ./atomicApp /dev/gpioled 1
```

该APP保持打开约25秒。趁它未结束，在第二个Jetson终端执行：

```bash
cd ~/linux-lab/03_dtbTree/07_atomic
sudo ./atomicApp /dev/gpioled 0
```

第二个open应被拒绝，设备保持第一进程的控制状态。第一进程结束后再执行第二条命令应能成功。记录两次结果；结束全部APP后卸载atomic。

#### 步骤五：验证自旋锁

```bash
cd ~/linux-lab/03_dtbTree/08_spinlock
make
gcc -Wall -Wextra -o spinlockApp spinlockApp.c
sudo insmod ./spinlock.ko
sudo ./spinlockApp /dev/gpioled 1
```

在第二终端运行同目录的`sudo ./spinlockApp /dev/gpioled 0`。第一APP持有设备时，第二个open应立即得到busy；第一APP结束后重试成功。结束APP，再`sudo rmmod spinlock`。

#### 步骤六：验证信号量

```bash
cd ~/linux-lab/03_dtbTree/09_semaphore
make
gcc -Wall -Wextra -o semaApp semaApp.c
sudo insmod ./semaphore.ko
sudo ./semaApp /dev/gpioled 1
```

在第二终端执行`sudo ./semaApp /dev/gpioled 0`，应停留在opening提示之后等待；第一进程释放资源后，第二进程才open成功并改变LED。两者都结束后卸载semaphore。

#### 步骤七：验证互斥锁

```bash
cd ~/linux-lab/03_dtbTree/10_mutex
make
gcc -Wall -Wextra -o mutexApp mutexApp.c
sudo insmod ./mutex.ko
sudo ./mutexApp /dev/gpioled 1
```

在第二终端运行`sudo ./mutexApp /dev/gpioled 0`。验证等待与接续执行，保证每个APP由同一任务打开和关闭设备。全部结束后卸载mutex。

### 3.6 实验结果检查与工程要求

| 子实验 | 必须观察的结果 |
|---|---|
| 设备树 | 磁盘DTB与运行时节点均包含目标资源 |
| 寄存器控制 | 输出寄存器目标位变化，LED响应；卸载按保存值恢复 |
| GPIO子系统 | GPIO消费者、方向和值正确，LED响应 |
| 原子变量 | 占用期间另一个open失败，释放后可再打开 |
| 自旋锁 | 短临界区保护opened；占用期间返回busy |
| 信号量 | 第二进程等待，资源归还后继续 |
| 互斥锁 | 按限定APP用法等待与释放；解释任务所有权 |

部分实验源码使用单字节数组却按用户cnt复制，且把copy_from_user的失败条件写成小于0。复制接口返回未复制字节数，不是负errno。学习控制链之后，应完善长度检查、非零复制结果处理和成功返回字节数，不能据此向驱动发送任意长输入。

### 3.7 常见故障排查

| 现象 | 检查方向 |
|---|---|
| 找不到设备树节点 | 是否保存DTS、编译成功、部署正确FDT并重启；节点路径是否一致 |
| pinctrl属性存在但引脚未变 | 驱动是否选择default；function/group是否被拒绝 |
| gpioinfo显示占用冲突 | 是否遗留上一子实验模块或APP |
| devmem位变化但LED不变 | pinmux、输出控制、接线、共地、ESP32程序 |
| 并发测试看不到冲突 | 是否同时保持两个open，APP是否过早退出 |
| 第二进程卡在open | 在信号量/mutex实验中可能正是预期等待 |
| 原子变量测试失败后一直busy | 检查失败回滚与成功open对应的release是否执行 |


## 实验四：GPIO按键中断与定时器防抖

> **公开版** · [本章源码](../04_keyirq/) · [运行步骤](../README.md#lab4)
> 这里讲的是早期定时器方案。公开源码为线程化中断版，按下返回 0，空闲返回 2，松开仅更新电平。两版不能同时加载。见下方版本对照。

| 对比 | 教程定时器版 | [公开线程版](../04_keyirq/keyirq.c) |
|---|---|---|
| 触发 | 硬中断中用 mod_timer 推后到期时间 | request_threaded_irq 配合 IRQF_ONESHOT |
| 采样 | 定时器回调不可睡眠 | 中断线程 msleep(15) 后读取 GPIO |
| 时间语义 | 每次新边沿都可重新计时 | 线程处理期间屏蔽该 IRQ，约 15 ms 后复采样 |
| 事件 | 按下、松开、保持 | 仅保留一个待取按下事件，连续按下可能合并 |

线程版的 15 ms 从线程开始等待时算起，不能保证最后一个抖动边沿之后又稳定了 15 ms。测试时要分别检查短按、快速连按和长按。

**实验任务：**使用Jetson物理第3脚连接按键，配置双边沿中断，用定时器延后采样消除机械抖动，再由字符设备把按下、松开事件交给APP。

**学习目标：**重点理解IRQ映射、request_irq注册、handler回调、定时器防抖和read回调如何衔接；按执行上下文组织共享状态保护，并通过电平、中断计数与APP输出分层验证。

### 4.1 硬件系统与接线

本实验使用已验证的物理第3脚PDD.02。该线路有板载上拉，按键将信号拉到地：

```text
板载上拉电源
    │
  上拉电阻（板载，不是直接短接电源）
    │
    ├──────── Jetson第3脚 PDD.02，配置GPIO输入
    │
   按键
    │
Jetson GND

松开：上拉使输入为高
按下：按键导通使输入为低
```

只把按键两端接到第3脚与GND，不另用导线把3.3V直接连接到这个节点。四脚轻触按键同侧可能内部相通，应先确认哪两端随按下才导通。

| 项目 | 当前配置 |
|---|---|
| 物理排针 | 第3脚，原I²C SDA线路 |
| Tegra信号 | PDD.02 |
| AON GPIO控制器 | /bus@0/gpio@c2f0000 |
| 设备树GPIO编号 | 26，十六进制0x1a |
| gpioinfo历史线偏移 | line22，不能代替设备树编号26 |
| pinmux控制器与组 | c300000.pinmux，gen8_i2c_sda_pdd2 |
| 原外设控制器 | /bus@0/i2c@c250000，作为按键时禁用 |

实验五使用另一组第27/28脚I²C，因此可与此按键安排共存。本章不使用第15脚。

### 4.2 程序总体设计与流程图

#### 初始化流程

```mermaid
flowchart TD
    A["insmod keyirq.ko"] --> B["初始化共享状态、自旋锁与timer"]
    B --> C["解析/key：GPIO、中断与pinctrl"]
    C --> D["选择default pinctrl，申请GPIO并设输入"]
    D --> E["取得当前输入作为初始状态"]
    E --> F["映射Linux IRQ，注册双边沿中断"]
    F --> G["注册字符接口/dev/key"]
```

图示为安全初始化顺序。中断处理程序可能在request_irq完成时立刻运行，因此它访问的定时器、锁和状态必须事先准备好。

#### 一次按键事件的数据传递

```mermaid
flowchart TD
    A["按下或松开：PDD.02电平产生边沿"] --> B["GPIO中断控制器 → Linux IRQ核心"]
    B --> C["key_interrupt：mod_timer，延后15ms"]
    C --> D["等待期间再有抖动边沿：重新延后到期时刻"]
    D --> E["key_timer_function读取GPIO原始电平"]
    E --> F["与last_val比较，形成按下或松开状态"]
    F --> G["短临界区更新共享事件status"]
    H["keyirqApp调用read"] --> I["key_read取出事件并清为KEY_KEEP"]
    G --> I
    I --> J["解锁后copy_to_user"]
    J -.->|"APP得到状态整数，打印Press或Release"| H
```

15ms是本实验防抖参数，不是所有按键的通用保证；仍需通过实际按键测试验证。读回调取事件与复制数据应分开，后文说明工程要求。

### 4.3 实验原理

#### 4.3.1 输入电平、有效极性与边沿

本实验松开为高，按下为低，属于低有效。下降沿对应一次按下方向，上升沿对应松开方向。机械抖动会让一次动作产生多个边沿。

key-gpio中的低有效标志描述逻辑极性；使用整数GPIO接口gpio_get_value时仍读取原始高低电平。不要把它与描述符接口的逻辑值反转混为一谈。

#### 4.3.2 GPIO编号和Linux中断号

设备树中的26用于描述控制器内的GPIO/中断线。irq_of_parse_and_map把中断说明符映射为Linux虚拟IRQ号；request_irq使用这个映射结果，不能直接传26或全局GPIO号。

`interrupts = <26 3>`中的3表示双边沿，来自中断绑定定义。它不是中断优先级，也不是“第三号中断”。

#### 4.3.3 为什么中断处理函数只启动定时器

硬中断需要短小且不可睡眠，不适合msleep等待机械抖动。中断处理只记录或安排工作，本实验用mod_timer让15ms后的回调重新判断电平。

定时器回调一般在软中断上下文运行，同样不能睡眠。当前片上GPIO使用非睡眠读取接口；如果换成需要I²C访问的GPIO扩展器，应换用合适的线程化处理，不能直接在此回调中读总线。

#### 4.3.4 事件状态与事件队列

本实验定义：KEY_PRESS为0，KEY_RELEASE为1，KEY_KEEP为2。status保存一个待交付事件，APP读完后清除。它不是完整事件队列，APP读取较慢时，连续事件可能被覆盖或合并。

GPIO电平读取正确只证明输入链正常，还需验证IRQ计数增长、防抖回调形成事件、read把事件交给APP这几个阶段。

### 4.4 实验程序设计

```text
04_irq/
├── keyirq.c
├── keyirqApp.c
└── Makefile             # obj-m := keyirq.o
```

#### 4.4.1 配置设备树

在根节点中保留一个key节点：

```dts
key {
    compatible = "songziyu,key";
    status = "okay";
    pinctrl-names = "default";
    pinctrl-0 = <&exp4_key_pins>;
    key-gpio = <&{/bus@0/gpio@c2f0000} 26 1>;
    interrupt-parent = <&{/bus@0/gpio@c2f0000}>;
    interrupts = <26 3>;
};
```

在完整根节点闭合后，引用已有控制器并增加以下配置：

```dts
// PDD.02 若仍由 c250000 使用，请先停止。
// 不要直接禁用控制器，参见 device-tree/README.md。


&{/bus@0/pinmux@c300000} {
    exp4_key_pins: exp4-key-pins {
        key-input {
            nvidia,pins = "gen8_i2c_sda_pdd2";
            nvidia,function = "rsvd1";
            nvidia,pull = <0>;
            nvidia,tristate = <1>;
            nvidia,enable-input = <1>;
            nvidia,gpio-mode = <0>;
        };
    };
};
```

这里依靠已验证线路的板载上拉，pull为0不代表引脚没有任何外部上拉。其余未列出的电气属性不在不了解绑定与电压域时随意改写。

#### 4.4.2 准备驱动所用接口

头文件包括module、fs、cdev、device、of、of_gpio、of_irq、interrupt、timer、spinlock、pinctrl/consumer、platform_device及uaccess等当前内核接口。删除未使用的架构专属头文件，Makefile指向当前Jetson内核。

节点路径、compatible、key-gpio属性名必须与设备树一致。通过of_find_device_by_node取得device，再用pinctrl_get_select_default应用引脚状态；释放时归还引用。

#### 4.4.3 注册中断之前初始化定时器

```c
spin_lock_init(&key.spinlock);
timer_setup(&key.timer, key_timer_function, 0);
/* 先解析配置、设置输入，并准备回调需要的全部状态。 */
ret = request_irq(key.irq_num, key_interrupt,
                  IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING,
                  "Key0_IRQ", NULL);
```

本地实验源码存在timer_setup放在request_irq之后的情况；按本节顺序整理后再进行按键测试，避免定时器尚未初始化就被中断使用。

#### 4.4.4 处理中断与定时器

```c
static irqreturn_t key_interrupt(int irq, void *dev_id)
{
    mod_timer(&key.timer, jiffies + msecs_to_jiffies(15));
    return IRQ_HANDLED;
}
```

timer回调读取输入，与上次采样值比较：1变0生成按下，0变1生成松开。共享状态使用短自旋锁保护；初始last_val应结合加载时实际电平确定，避免加载时按键已按下却使用错误初始假设。

#### 4.4.5 read交付事件

工程上应先检查cnt，在短锁内取出事件并更新共享状态，解锁后copy_to_user。用户复制可能睡眠，不能放在spin_lock_irqsave与unlock之间。

标准接口成功返回sizeof(int)，出错返回负errno。若当前实验驱动仍直接返回copy_to_user结果，必须识别它是非标准返回约定；APP也必须检查read返回值，不能无条件使用key_val。

把共享事件清除后如果复制失败，还需要明确恢复或丢弃策略。复杂场景应设计队列，不能靠一个全局status保证所有事件不丢失。

#### 4.4.6 学习过程：从电平变化走到中断回调

本实验要理解三种不同的调用：**硬件事件触发中断处理函数，定时器到期触发定时器回调，APP调用read触发字符设备回调。**终端是APP显示结果的地方，并不是硬件中断直接调用的对象。

```mermaid
sequenceDiagram
    participant K as 按键与GPIO
    participant Q as IRQ核心
    participant H as key_interrupt
    participant T as 定时器回调
    participant S as 共享事件状态
    participant A as keyirqApp
    K->>Q: 检测到配置的边沿
    Q->>H: 调用已注册的handler
    H->>T: mod_timer安排或重置到期时间
    H-->>Q: IRQ_HANDLED
    Note over T: 到期后由内核调度执行
    T->>K: 再次读取稳定电平
    T->>S: 更新按下或松开事件
    A->>S: read进入驱动，取得事件
    S-->>A: copy_to_user交付数据
    Note over A: printf显示到终端
```

**第一步：先确定输入有效，再研究中断。**松开和按下时分别读取debugfs的PDD.02电平，确认高低变化符合接线。若输入一直hi或lo，应查按键触点、共地、pinmux与上拉路径。注册再多回调也无法补偿没有到达GPIO的物理变化。

**第二步：将设备树中断说明符映射为Linux IRQ。**`irq_of_parse_and_map(key.nd, 0)`读取该节点的第0项中断描述，并经中断域获得Linux使用的IRQ号。它负责找出中断身份，不等于已经安装`key_interrupt`。`gpio_to_irq()`是另一种从已知GPIO取得IRQ的方法，选择与工程资源描述一致的路径，不把两者当成两个独立按键中断。

设备树的`<26 3>`由控制器绑定解释，映射结果才用于`request_irq()`；控制器内编号26、物理第3脚和运行时IRQ号属于三个层次。

#### 4.4.7 request_irq到底注册了什么

以现有实验形式说明：

```c
ret = request_irq(key.irq_num, key_interrupt,
                  irq_flags, "Key0_IRQ", NULL);
```

| 参数 | 学习时需要追问的内容 |
|---|---|
| `key.irq_num` | 是否为映射后的Linux IRQ，是否检查映射失败 |
| `key_interrupt` | 传入的是函数指针，签名是否为`irqreturn_t (...)(int, void *)` |
| `irq_flags` | 触发方式是否与设备树和接线一致，是否启用共享等属性 |
| `"Key0_IRQ"` | 用于调试显示和识别注册者，不是设备树匹配字符串 |
| `NULL` | 当前非共享、全局单实例实现没有传递私有实例指针 |

注册相当于把“此IRQ发生时调用哪个函数及带什么上下文”交给IRQ核心。这里写`key_interrupt`，不能写成`key_interrupt()`，后者是在当前流程中调用函数，而不是登记回调。

更一般的多实例驱动可将设备对象地址传作`dev_id`，handler再通过它取得对应实例，`free_irq()`使用相同的指针。共享中断需要非空且可区分的身份，并判断是否确为本设备产生的中断；当前实验没有据此实现共享中断。

`request_irq()`返回0表示注册成功，负数表示失败。通常申请成功时中断已可触发，不能假定它会等到模块入口返回后才到来。所以定时器、锁、状态和GPIO输入必须先准备好，再注册中断，最后发布依赖这些资源的用户接口。

#### 4.4.8 handler、定时器与read分别在什么时候执行

| 回调 | 由谁触发 | 执行环境与本实验职责 |
|---|---|---|
| `key_interrupt` | IRQ核心响应GPIO中断 | 按普通非线程化中断约束编写，快速安排防抖，不执行睡眠或用户复制 |
| `key_timer_function` | 内核定时器到期机制 | 按不可睡眠的定时器回调约束编写，再读GPIO并生成事件 |
| `key_read` | APP执行read系统调用 | 进程上下文，取出事件并将其复制给用户空间 |

Jetson当前内核带有抢占配置，也不应据此假定普通request_irq回调可以执行任意睡眠操作。需要睡眠的工作应按相应框架设计线程化中断或工作队列。

`return IRQ_HANDLED`向IRQ框架报告本handler已处理该次中断，不是向APP返回按键值。APP只能通过驱动设计的数据接口取得事件。

`mod_timer()`也不是立即执行定时器回调。假设防抖间隔15ms，在0、3、7ms连续检测到抖动边沿，每次都把到期时间向后推，那么最后一次安排的目标约为22ms；实际执行还受时钟粒度与调度延迟影响。回调再采样并与上次稳定状态比较，从而避免将每个机械抖动都当成一次按键。

GPIO取值接口同样有上下文约束。本实验是SoC本地GPIO；若以后换成经I²C访问的GPIO扩展芯片，读取可能需要睡眠，不能照搬到普通定时器回调中。

#### 4.4.9 从并发实验理解按键事件共享

本实验中定时器回调更新事件，APP所在任务通过read读取事件，两条执行路径可能并发。实验三的同步机制在这里有了具体用途：用短自旋锁保护事件快照及相关状态，不让读操作看到一半更新的数据。

```text
定时器路径：读取电平 → 短锁内更新稳定状态与事件 → 解锁
APP read：检查缓冲区长度 → 短锁内取得事件快照 → 解锁 → 用户复制
```

用户复制可能睡眠，应放在锁外。取出后如何处理复制失败，事件是否需要保留，要明确设计。一个事件变量只能保存有限状态，连续按下、松开可能在APP读取前发生覆盖；每次都要保留的事件应改用队列。

原有APP的循环read并不因为底层采用中断就自动变成阻塞读取。若驱动read立即返回，APP仍会不断轮询事件变量。进一步实现“没有事件时睡眠、事件到来后唤醒”，还需要等待队列及阻塞read；支持poll/select还要增加相应回调。这些属于扩展，不能在未实现时写成已有能力。

#### 4.4.10 分三层验证，并正确结束回调生命周期

1. **电平层：**松开与按下时PDD.02分别是什么电平？不变化时先停在硬件与引脚配置层排查。
2. **中断层：**查看`grep -iE 'Key0_IRQ|key' /proc/interrupts`，比较操作前后对应计数。计数增加证明中断进入分发路径，不证明已生成正确防抖事件。双边沿及机械抖动下，次数也不必等于按键次数。
3. **事件层：**运行APP，核对一次按下与一次松开的显示。若IRQ计数变化而APP不变化，沿定时器、状态更新、read复制、返回值和用户解析继续定位。

这些层次把“没收到中断”“收到中断但没产生事件”“产生事件但APP没取到”区分开。少量临时日志可帮助定位，但频繁打印会影响时序，记录完成后应撤去高频调试输出。

退出时必须先保证APP不再使用设备，并防止新的中断继续安排定时器，再等待正在执行的回调结束后释放相关资源。对本实验这种“IRQ可重新安排timer”的依赖关系，一般先`free_irq()`撤销并同步IRQ，再`del_timer_sync()`删除并等待timer回调完成，随后释放GPIO和状态资源。若反过来先删除timer、却仍允许IRQ重置它，就可能留下退出后运行的回调。

**学习记录应能复述：**按键边沿不是按键事件；注册中断不是调用回调；安排定时器不是等待15ms阻塞；IRQ_HANDLED不是用户数据；APP打印不是中断处理函数直接输出。

### 4.5 实验操作步骤

#### 步骤一：断电接线并更新设备树

按4.1节连接按键。保存DTS，编译后检查：

```bash
cd ~/linux-lab/device-tree
dtc -I dts -O dtb -o jetson-exp.dtb jetson-exp.dts
fdtget -t x jetson-exp.dtb /key key-gpio
fdtget -t x jetson-exp.dtb /key interrupts
fdtget -t s jetson-exp.dtb /bus@0/i2c@c250000 status
```

interrupts应包含`1a 3`；GPIO属性第一项phandle由当前DTB分配，不写死它的显示数值。确认编译成功、启动FDT和备份后部署：

```bash
# 仅保留构建和核对步骤。部署前阅读 device-tree/README.md，确认可回退。


```

重启后检查/proc/device-tree/key等运行时属性。

#### 步骤二：编译并加载

```bash
cd ~/linux-lab/04_irq
make
gcc -Wall -Wextra -o keyirqApp keyirqApp.c
file keyirq.ko keyirqApp
modinfo -F vermagic ./keyirq.ko
sudo insmod ./keyirq.ko
ls -l /dev/key
sudo dmesg | tail -n 30
```

#### 步骤三：先验证引脚配置与物理电平

```bash
sudo gpioinfo | grep 'PDD.02'
sudo grep -A 14 'gen8_i2c_sda_pdd2' \
  /sys/kernel/debug/pinctrl/c300000.pinmux/pinconf-groups
sudo grep 'PDD.02' /sys/kernel/debug/gpio
```

分别按下、松开后重复最后一条命令：松开应为hi，按下为lo。先确保这一层工作，再看APP。若引脚始终hi或lo，优先检查按键两端和共地，不先修改事件代码。

#### 步骤四：验证中断与事件

```bash
sudo grep -i 'Key0_IRQ' /proc/interrupts
sudo ./keyirqApp /dev/key
```

缓慢按下、松开多次，观察Key Press与Key Release。在另一个终端重复查询/proc/interrupts，确认边沿发生时对应计数增长。

APP主动循环read不等于硬件输入是轮询检测：本实验由中断和定时器形成事件，APP只是轮询领取状态。若APP空转占用CPU明显，可在理解接口后进一步采用等待队列与poll实现事件等待。

#### 步骤五：结束并卸载

Ctrl+C结束APP，再执行：

```bash
sudo rmmod keyirq
lsmod | grep '^keyirq'
ls -l /dev/key
sudo dmesg | tail -n 20
```

设计卸载顺序时，应先停止并同步中断源，再del_timer_sync等待定时器回调完成，最后释放GPIO、对象和其他资源。若先删timer却仍允许IRQ执行mod_timer，定时器可能被重新启动。

### 4.6 实验结果与故障排查

| 层次 | 通过标准或排查方向 |
|---|---|
| 运行时设备树 | 第3脚AON GPIO、中断和pinmux描述正确 |
| GPIO方向 | 显示input，KEY0申请成功 |
| 实际电平 | 松开hi、按下lo |
| 中断 | /proc/interrupts对应计数随边沿增长 |
| 定时器与事件 | 延后采样后产生正确按下/松开状态 |
| APP | 读取结果有效，不把错误或旧值当新事件 |
| 无法选择pinmux | 查function/group与控制器路径，以及驱动是否主动选择default |
| 高低电平不变 | 查接线、按键内部连接、共地和引脚复用 |
| 电平正常但计数不变 | 查interrupt-parent、映射结果与触发类型 |
| 计数增长但无输出 | 查timer初始化、回调、状态共享、read与APP协议 |

保存运行时树、pinconf、GPIO高低电平、中断计数及APP输出证据。IRQ计数会受抖动影响，不要求一次机械动作严格只增加一次。


## 实验五：AP3216C I²C传感器驱动开发

> **公开版** · [本章源码](../05_ap3216c/) · [运行步骤](../README.md#lab5)
> 随附驱动在 probe 时初始化，按地址逐一读取六个数据寄存器，成功返回 6。下文旧版 open 复位、成功返回 0 的例子仅用于分析历史接口。

**实验任务：**在Jetson设备树中描述AP3216C，编写并加载I²C功能驱动，通过字符设备读取IR、ALS和PS数据，验证测量值随外界条件变化。

**学习目标：**掌握I²C设备描述与匹配、probe/remove、寄存器读写、原始数据解码和错误传播；能够区分软件枚举成功与硬件通信成功。

### 5.1 硬件系统与接线

本实验由Jetson和AP3216C传感器模块组成。AP3216C内部的光学器件和转换电路产生IR、ALS、PS数据；Jetson通过I²C读取芯片寄存器，再把测量值交给APP。传感器负责测量，Jetson负责总线访问、数据解释与显示。

| 组成 | 在当前实验中的作用 |
|---|---|
| AP3216C及其模块电路 | 测量红外、环境光和接近响应，提供寄存器接口 |
| Jetson I²C控制器 | 根据驱动请求产生SCL时钟及SDA收发时序 |
| 40针排针第27、28脚 | 分别连接模块SDA、SCL；这里使用物理针脚编号 |
| 供电、共地与上拉电路 | 提供工作电源、共同电平参考和I²C高电平 |
| Jetson CPU与内存 | 运行驱动和APP，保存传输缓冲区及解码结果 |
| Windows电脑（远程操作时） | 查看终端与开发文件；本实验采集可在Jetson独立完成 |

```text
外界光照、遮挡、物体接近
          ↓
AP3216C光学检测与转换电路
          ↓
IR / ALS / PS寄存器
          ⇅ SDA：地址、寄存器号和数据
          ← SCL：Jetson提供的时钟
Jetson I²C控制器（c240000）
          ⇅
Tegra控制器驱动 → I²C核心 → AP3216C功能驱动
          ↓ copy_to_user
ap3216cApp → 数值显示
```

#### 接线与电气条件

断电后按下表接线，再上电验证。排针应可靠焊接，不能只插在焊孔中。

| 模块端 | Jetson端/处理方式 |
|---|---|
| SDA | 40针排针物理第27脚，PDD.00 |
| SCL | 物理第28脚，PCC.07 |
| GND | Jetson GND，共地 |
| VCC | 按模块额定供电和电路图接线；此前实验使用3.3V |
| VLED | 按模块电路确认独立LED电源是否需要另接；若已与VCC相连，不重复假设为独立电源 |
| INT | 当前轮询读取方式不使用，可不接 |

这组接口对应设备树控制器`/bus@0/i2c@c240000`，历史运行时逻辑编号为`i2c-1`。AP3216C的7位地址为`0x1e`。逻辑总线号仍应通过系统输出核实。

I²C依靠上拉电阻形成高电平。应根据载板和传感器模块电路确认现有上拉及其电压域，再决定是否增加电阻。不要把10Ω作为上下拉使用，也不要把3.3V直接短接地。VLED供电与INT中断线的作用不同，不能混接。

### 5.2 程序总体设计与流程图

依次阅读“设备与驱动匹配 → 注册APP接口 → 采样 → 总线事务 → 错误传递 → 卸载”。这里按本实验源码说明：open执行芯片初始化，read读取测量值。

#### 设备树和模块如何汇合到probe

```mermaid
flowchart TD
    subgraph DEV["设备描述侧"]
        A["启动加载jetson-exp.dtb"]
        B["c240000节点及其AP3216C子节点<br/>compatible与reg等属性"]
        C["Tegra I²C控制器驱动注册adapter<br/>I²C核心枚举子设备"]
        D["i2c_client<br/>所属总线、地址0x1e、设备树信息"]
        A --> B --> C --> D
    end
    subgraph DRV["驱动侧：ap3216c.ko"]
        E["insmod → ap3216c_init"]
        F["i2c_add_driver：注册i2c_driver"]
        G["提供OF匹配表、ID表及probe/remove回调"]
        E --> F --> G
    end
    D --> H{"I²C总线框架匹配设备与驱动"}
    G --> H
    H -->|"匹配成功"| I["调用ap3216c_probe：传入对应client"]
    H -->|"未匹配"| J["该设备不执行此驱动的probe<br/>模块仍可能已经加载"]
    I --> L["建立设备私有对象与字符设备接口"]
```

传到probe里的`client`把“驱动代码”与“实际总线上的设备实例”连接起来。之后读写寄存器时，驱动从client取得从设备地址和adapter，不需要APP知道SoC控制器地址。

设备树与驱动的出现顺序不固定：设备先枚举或驱动先注册都可以，框架在两侧齐备后尝试绑定。匹配不会代替实际总线访问。

#### probe怎样建立APP接口

下面展示实验驱动中设备号、操作表和设备模型之间的注册关系。

```mermaid
flowchart TD
    A["ap3216c_probe：取得i2c_client"] --> B["分配ap3216c_dev私有结构"]
    B --> C["alloc_chrdev_region：申请dev_t"]
    C --> D["cdev_init：cdev绑定ap3216c_ops"]
    D --> E["cdev_add：把cdev加入设备号查找体系"]
    E --> F["class_create：创建类"]
    F --> G["device_create：注册device并关联dev_t"]
    G --> H["devtmpfs通常创建设备节点<br/>udev可设置权限、名称等"]
    H --> I["/dev/ap3216c可供APP打开"]
    J["ap3216c_ops<br/>open → ap3216c_open<br/>read → ap3216c_read<br/>release → ap3216c_release"] --> D
    B --> K["保存client及设备状态<br/>i2c_set_clientdata用于probe/remove间取回对象"]
```

这些对象各有用途：`cdev`负责字符设备操作的分派，`class/device`负责设备模型中的组织与对用户空间的发布，`client`负责联系I²C实例。设备树节点、sysfs设备和`/dev`字符节点不是同一个对象。

图中私有状态是一条单独分支，表示其关联作用。工程实现必须在对外发布接口之前准备好所有回调要使用的状态；本实验源码client赋值偏晚，存在发布顺序问题。

#### open初始化与read采样的完整路径

以下按当前实验源码“open复位并开启传感器、read获取测量值”的流程绘制。

```mermaid
flowchart TD
    subgraph U["用户空间：ap3216cApp"]
        A["open /dev/ap3216c"]
        B["循环read：请求一个样本"]
        C["解析IR、ALS、PS并打印"]
        D["等待200ms，再次read"]
        C --> D --> B
    end
    subgraph K["内核空间：AP3216C功能驱动"]
        E["ap3216c_open<br/>由inode中的cdev找到设备私有结构"]
        F["写配置寄存器0x00：复位0x04<br/>等待后写0x03：开启测量"]
        G["ap3216c_read → ap3216c_readdata"]
        H["读取0x0a至0x0f<br/>检查状态位、移位拼接各通道"]
        I["组成样本：IR、ALS、PS"]
        J["copy_to_user：复制六字节到APP缓冲区"]
        E --> F
        G --> H --> I --> J
    end
    A --> E
    F -.->|"open返回；当前源码未可靠传递初始化失败"| B
    B --> G
    J -.->|"数据写入用户缓冲区；当前源码read返回0"| C
    H --> L["寄存器访问函数<br/>read_reg → read_regs → i2c_transfer"]
    L --> M["I²C核心 → Tegra控制器驱动 → SDA/SCL"]
    M --> N["AP3216C：按寄存器指针返回数据"]
    N -.->|"原始字节经控制器返回寄存器读取缓冲区"| H
```

APP的`databuf`与寄存器读取函数里的`raw/buf`也不是同一块内存。硬件先把原始数据经I²C送入内核缓冲区，驱动再解码、打包、复制给APP。

本实验驱动复制数据后返回0，APP用`ret == 0`判断；这套非标准返回约定需要与实际字节流区分。若要调整为标准接口，驱动和APP须一起修改。每次read读取寄存器，也不代表每次都等到了新的转换结果。

#### I²C函数之间传什么

```mermaid
flowchart LR
    A["read_reg<br/>输入：dev、reg<br/>输出：寄存器值"] --> B["read_regs<br/>准备两条i2c_msg"]
    B --> C["msg 0：地址0x1e、写方向<br/>buf指向寄存器号reg、len为1"]
    B --> D["msg 1：地址0x1e、读方向<br/>buf指向接收缓冲区、len为请求字节数"]
    C --> E["i2c_transfer<br/>adapter、消息数组、消息数2"]
    D --> E
    E --> F["控制器产生总线事务<br/>接收数据填入msg 1的buf"]
    F -.->|"成功返回2条消息；失败为负errno或不足2"| B
    B -.->|"上层函数检查状态后使用接收数据"| A
```

`i2c_msg.buf`是内核缓冲区指针，不是用户空间指针。总线核心按这组描述执行传输；`copy_to_user()`发生在更上层的字符设备read中，而不是由i2c_transfer直接完成。

#### 错误如何传回APP

```mermaid
flowchart TD
    A["硬件或总线异常：例如设备未应答"] --> B["i2c_transfer返回负错误码"]
    B --> C{"寄存器函数是否保留错误？"}
    C -->|"忽略错误"| D["返回初始值0 → 拼出全零样本"]
    D --> E["read返回0 → 旧APP误按成功打印"]
    C -->|"规范处理"| F["采样函数返回错误，不交付伪造样本"]
    F --> G["驱动read返回负errno"]
    G --> H["用户态read返回-1，设置errno"]
    H --> I["APP记录故障、提示用户或按策略重试"]
```

驱动日志是给开发者定位问题的证据，系统调用返回值是APP判断结果的接口。只打印日志而不返回错误，会让自动监测程序无法可靠识别异常。

#### 卸载时撤销哪些联系

```mermaid
flowchart TD
    A["APP结束：close设备"] --> B["release：结束本次访问"]
    C["rmmod ap3216c"] --> D["模块退出函数：i2c_del_driver"]
    D --> E["I²C核心：对已绑定设备执行remove"]
    E --> F["阻止后续硬件访问<br/>撤销cdev、device和设备号等资源"]
    F --> G["自动生成的/dev/ap3216c通常移除"]
    F --> H["按引用关系释放私有对象"]
    G --> I["驱动不再绑定该设备"]
    H --> I
    I --> J["设备树创建的i2c_client通常仍在<br/>以后可重新绑定驱动"]
```

资源回收需要按实际申请方式配对。设备移除与APP访问并发时，还需要锁与引用保护，不能看到remove就直接释放所有内存。

### 5.3 实验原理

#### 5.3.1 控制器地址、设备地址与寄存器编号

实验五在实验一的用户态接口之下，增加真实设备、总线事务和硬件时序。

```text
APP → /dev/ap3216c → 字符设备read
    → AP3216C功能驱动 → I²C核心 → Tegra I²C控制器驱动
    → SDA/SCL → AP3216C寄存器 → 原始测量数据
```

以下地址属于不同层级：

| 示例 | 含义 |
|---|---|
| `i2c@c240000` | Jetson I²C控制器的设备树节点，涉及SoC控制器地址 |
| `reg = <0x1e>` | 该总线下AP3216C的7位从设备地址 |
| `0x00`、`0x0c` | AP3216C芯片内部寄存器编号 |
| `1-001e` | Linux逻辑I²C总线1上的地址0x1e设备 |
| `/dev/ap3216c`主设备号 | Linux字符设备框架分配的号码 |

**AP3216C内部寄存器由传感器本身定义，Jetson控制器寄存器由Tegra硬件定义。**必须确认购买的芯片型号、模块电路和资料对应，不能凭相似名称推断。

#### 5.3.2 模块初始化与设备匹配

```text
设备侧：设备树 → I²C控制器注册adapter → 枚举子节点 → i2c_client
                                                               │
驱动侧：insmod → module_init → i2c_add_driver → i2c_driver       │
                                            └──── 总线匹配 ────┘
                                                     ↓
                                                   probe
                                                     ↓
                                  初始化硬件、注册用户可见接口
```

`probe()`没有取代模块加载。模块初始化注册的是“驱动类型”，probe处理的是“匹配上的某个设备实例”。驱动先到或设备先到，总线框架都可以在两者齐备时尝试绑定。

没有匹配设备时，`i2c_add_driver()`仍可能成功。某个设备probe失败，也不必然使整个模块加载失败。排错时应同时看模块、设备、绑定和日志。

OF匹配表与传统ID表是可用的不同匹配路径，不是两次I²C扫描。`MODULE_DEVICE_TABLE()`主要生成模块别名，帮助用户空间自动加载机制；它本身不负责完成硬件通信。手动加载能匹配，也不等于自动加载配置已完整。

#### 5.3.3 I²C寄存器读取时序

以读取 0x0c 的一个字节为例。设备地址 0x1e 决定哪颗芯片应答，0x0c 则选中芯片内部寄存器。线上第一个地址字节是 0x3c（0x1e 左移一位，写位为 0），重复起始后为 0x3d（读位为 1）。Linux 的 msg.addr 始终填 0x1e。最后一个数据字节由主机给出 NACK 结束读取。

驱动通过两条`i2c_msg`读取寄存器：

```text
msg[0]：向地址0x1e写1字节，内容为寄存器编号reg
msg[1]：从地址0x1e读取len字节
```

两条消息在一次`i2c_transfer()`中提交，典型线上过程为：

```text
START → 地址+写 → ACK → 寄存器号 → ACK
      → repeated START → 地址+读 → ACK
      → 数据（主机ACK，最后一字节NACK）→ STOP
```

`msg.addr`填7位地址`0x1e`，不是左移后带读写位的值。读写方向由flags和控制器处理。

```c
ret = i2c_transfer(client->adapter, msgs, 2);
if (ret == 2)
    return 0;
return ret < 0 ? ret : -EIO;
```

这里成功返回的是**完成的消息条数2**，不是读到了2字节。正数但不足2也不是完整成功。保留负错误码有助于区分超时、远端应答失败等故障。

不要随意拆成两次独立传输：可能改变重复起始条件，也增加其他事务插入的机会。设备允许什么事务，应以手册为准。

#### 5.3.4 I²C驱动的分层

`i2c_client`表示从设备，包含地址和所属adapter；`i2c_adapter`代表总线控制器的抽象。AP3216C驱动调用I²C核心，再由Tegra控制器驱动完成时钟、FIFO、传输、中断等操作。是否使用DMA由控制器驱动及事务条件决定。

AP3216C功能驱动负责芯片协议，Tegra控制器驱动负责产生总线事务。这使设备功能与控制器实现保持清晰的职责边界。

同样，AP3216C的`0x0c`不是可用`ioremap()`直接访问的CPU物理地址。必须经I²C发送寄存器编号，才能读到这个芯片的内部数据。

#### 5.3.5 测量值解码与用户数据接口

寄存器布局：

| 寄存器 | 内容 |
|---|---|
| `0x00` | 系统配置 |
| `0x01`、`0x02` | 中断状态、清除方式 |
| `0x0a`、`0x0b` | IR低、高数据 |
| `0x0c`、`0x0d` | ALS低、高数据 |
| `0x0e`、`0x0f` | PS低、高数据 |

当前采样函数中的数值拼接为：

```c
ir  = ((u16)raw[1] << 2) | (raw[0] & 0x03);
als = ((u16)raw[3] << 8) | raw[2];
ps  = ((u16)(raw[5] & 0x3f) << 4) | (raw[4] & 0x0f);
```

移位是把高位放到正确位置；掩码排除状态位和无关位。解码之前还必须按芯片手册处理无效/溢出标志，并确认低高字节读取顺序、锁存和更新规则。六次独立寄存器读取不能不加分析就称为“同一时刻的三通道同步样本”。

ALS原始计数不是天然的lux；转换需结合量程及手册公式。PS也不是直接的厘米值，它受目标反射率、距离、环境光和发射配置影响。

本实验源码在复制六字节后返回0，APP按`ret == 0`打印；这套约定能够解释现有程序的表现，但把EOF与数据成功混淆了。理解调用链时要识别这个事实；按标准文件接口设计时，成功交付六字节应返回6，APP检查实际长度。以下示例说明标准接口的写法，并不表示已经修改板端代码。

推荐定义固定小端字节协议：

```text
偏移：  0      1      2       3       4      5
内容： IR低   IR高   ALS低   ALS高   PS低   PS高
```

用户态读取示意（不是完整APP）：

```c
uint8_t bytes[6];
ssize_t n = read(fd, bytes, sizeof(bytes));
if (n < 0) {
    perror("read");
} else if (n != sizeof(bytes)) {
    fprintf(stderr, "unexpected sample length: %zd\n", n);
} else {
    uint16_t ir  = (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
    uint16_t als = (uint16_t)bytes[2] | ((uint16_t)bytes[3] << 8);
    uint16_t ps  = (uint16_t)bytes[4] | ((uint16_t)bytes[5] << 8);
    printf("ir=%u als=%u ps=%u\n", ir, als, ps);
}
```

驱动在复制前必须检查用户请求长度。可以约定：count为0返回0，小于6返回`-EINVAL`，足够大时只返回一个六字节样本。不能为了“凑满6字节”盲目重复读取，因为下一次read可能代表另一次采样，而非上一份数据的后半段。

#### 5.3.6 数据有效性与错误传播

```text
i2c_transfer失败
    ↓
read_regs打印错误
    ↓
read_reg忽略错误，返回初始化为0的data
    ↓
readdata拼接出0
    ↓
read忽略copy_to_user结果并返回0
    ↓
APP按“ret == 0就是成功”打印全零
```

规范的错误传播应为：

```text
总线负错误码 → 寄存器函数 → 采样函数 → 文件read回调
            → 用户read返回-1、errno被设置 → APP报告本次采样失败
```

把函数状态与输出数据分开，例如`int read_reg(..., u8 *value)`，能同时表达“读到了0”和“读取失败”。

### 5.4 实验程序设计

#### 5.4.1 建立工程文件

```text
linux-lab/
├── 05_iic/
│   ├── ap3216c.c          # I²C驱动与字符设备接口
│   ├── ap3216creg.h       # 传感器寄存器定义
│   ├── ap3216cApp.c       # 数据读取与显示
│   └── Makefile           # obj-m为ap3216c.o
└── device-tree/
    ├── jetson-exp.dts     # 实验设备树源码
    └── jetson-exp.dtb     # 编译生成、供启动加载的描述文件
```

先通读头文件中的系统配置与数据寄存器，再按“匹配表 → probe → open → read → 总线访问 → remove”的顺序阅读驱动。

#### 5.4.2 组织设备私有数据

设备结构体保存client、设备号、cdev、class/device及测量状态。它把本次I²C设备实例与用户可见接口联系起来。

| 成员/对象 | 用途 |
|---|---|
| i2c_client | 访问设备地址与所属adapter |
| dev_t | 记录申请到的字符设备号 |
| cdev | 关联设备号与文件操作表 |
| class/device | 注册设备模型对象，支持生成字符节点 |
| IR、ALS、PS数据 | 保存或组织本次采样结果 |

在open中，可由inode中的i_cdev和container_of取得包含它的设备结构体。需要跨回调保存上下文时，可放入filp->private_data。container_of并不复制对象，而是根据成员地址和结构体内偏移找到对象首地址。

#### 5.4.3 设置设备匹配表

```c
static const struct of_device_id ap3216c_of_match[] = {
    { .compatible = "songziyu,ap3216c" },
    { }
};
MODULE_DEVICE_TABLE(of, ap3216c_of_match);
```

将该表放入i2c_driver.driver.of_match_table。设备树中的compatible必须与这里一致。空项表示表结束；MODULE_DEVICE_TABLE生成模块别名信息，便于自动加载机制使用。

#### 5.4.4 完成probe与remove

probe接收匹配上的client，准备设备私有状态，申请设备号并注册字符接口。remove撤销这些资源。某一步失败时，应回收此前已经申请的资源，然后返回负错误码。

接口一旦对APP可见，其他进程就可能立即调用。先把client、锁和其他状态准备好，再发布接口，是初始化的基本要求。

#### 5.4.5 完成传感器初始化

本实验按open时初始化的调用路径理解程序：向系统配置寄存器0x00写0x04复位，等待复位完成，再写0x03开启测量。等待时间和数据有效条件应查AP3216C手册。

初始化函数不仅要发送命令，还要检查每次传输的返回值。打开成功但初始化命令失败时，不能继续把后续读数当作有效测量。

#### 5.4.6 完成寄存器读取与数据解码

每次read调用采样函数。采样函数通过两条i2c_msg读取指定寄存器，检查有效位，再拼接IR、ALS与PS。详细协议和掩码见5.3节。

#### 5.4.7 完成APP

```text
检查设备路径参数
    ↓
open /dev/ap3216c
    ↓
循环read样本 → 检查返回结果 → 解析IR/ALS/PS → 打印
    ↓
等待200ms，继续采样
```

当前工程中需要重点核对驱动与APP的返回约定。用户态read只在返回值符合协议时使用缓冲区；读取失败时记录errno，不把上一次内容或未初始化内存显示成新测量值。

#### 5.4.8 学习过程：先认识设备对象，再理解probe

实验五的学习重点是I²C设备如何进入Linux设备模型、怎样与驱动匹配、如何完成一笔真实总线事务，以及怎样把芯片数据交付APP。先画出对象关系，不急于从read函数逐行往下看。

```mermaid
flowchart TD
    device_tree["设备树 ap3216c@1e"] --> client["i2c_client：设备地址与adapter"]
    controller["Tegra I²C控制器驱动"] --> adapter["i2c_adapter：总线抽象"]
    client --> adapter

    module_init["模块入口注册 i2c_driver"] --> matching["总线匹配"]
    client --> matching
    matching --> probing["probe取得这个client"]

    probing --> private_state["私有状态：client、锁、cdev与设备号"]
    private_state --> dev_node["发布 /dev/ap3216c"]

    application["APP调用read"] --> dev_node
    dev_node --> driver_read["功能驱动read与芯片访问函数"]
    driver_read --> transfer["i2c_transfer"]
    transfer --> adapter

    adapter --> bus_transaction["SDA与SCL上的事务"]
    bus_transaction --> sensor["AP3216C内部寄存器"]
```

**第一步：区分四个对象。**

| 对象 | 当前实验中的含义 | 不应混淆为 |
|---|---|---|
| `i2c_adapter` | Jetson的一条逻辑I²C总线，连接控制器算法 | 某一颗AP3216C |
| `i2c_client` | 该总线上地址0x1e的设备实例 | APP的文件描述符 |
| `i2c_driver` | 声明可匹配设备及probe/remove的功能驱动 | SDA/SCL控制器寄存器操作代码 |
| `cdev`及文件操作表 | 为APP提供字符访问接口 | I²C总线匹配机制本身 |

`probe()`接收到client后，驱动才知道这次绑定的是哪个实例、属于哪个adapter。随后将它与私有数据联系起来。APP打开字符节点时，再通过文件私有数据取得相应设备上下文，从而让一次read最终使用正确的client。

**第二步：观察“模块存在”和“设备绑定”是两个状态。**

先看`lsmod`，再看`/sys/bus/i2c/devices/1-001e/`及其`driver`链接，最后检查`/dev/ap3216c`。若总线号变化，以sysfs实际路径为准。

- 模块已加载：说明驱动代码进入内核，并可能已经完成驱动注册。
- I²C设备实例存在：说明内核根据描述建立了client；I²C设备不因此就具备物理应答能力。
- `driver`链接存在：说明设备已绑定到某个驱动；还要核对是预期驱动。
- 字符节点存在：说明用户接口已发布，仍需检查初始化与真实传输是否成功。

当前代码若把芯片初始化放到open中，probe可能只完成字符设备注册。因此即使probe成功，也不能推出AP3216C已经应答。这正是本实验要继续验证总线通信的原因。

#### 5.4.9 学习过程：一笔寄存器读取如何分层完成

以读取ALS低字节寄存器`0x0c`为例，先写出APP看到的意图：“取一组测量值”；再写出芯片需要的协议：“先指定内部寄存器，再读取数据”。两者之间由功能驱动转换。

```c
/* 用于理解协议的片段；假定client、reg和data均已正确准备。 */
struct i2c_msg msgs[2] = {
    { .addr = client->addr, .flags = 0,
      .len = 1, .buf = &reg },
    { .addr = client->addr, .flags = I2C_M_RD,
      .len = 1, .buf = &data },
};
ret = i2c_transfer(client->adapter, msgs, 2);
```

逐个说明字段，才能判断代码是否符合协议：

- `client->adapter`选择从哪条Jetson总线发出事务。
- 两条消息的`addr`都为7位从地址0x1e，读写方向由flags表达。
- 第一条消息不是设置传感器测量值，而是告诉芯片要访问哪个内部寄存器。
- 第二条消息读取该寄存器的数据，成功时`data`才可使用。
- `ret == 2`表示两条消息均完成；`ret == 1`不能按完整读取成功处理。

线上地址阶段会包含读写方向位，但不能把带方向位的地址字节直接填进`msg.addr`。AP3216C的寄存器0x0c也不是CPU物理地址，不能通过`ioremap(0x0c, ...)`读取。

从这里继续往下阅读，会进入I²C核心与Tegra adapter算法。功能驱动不自行翻转SCL，也不自行处理中断寄存器；具体控制器驱动负责启动硬件传输、处理完成与异常，I²C核心负责统一接口和必要的总线访问协调。总线传输被串行化，也不自动保证“复位、配置、等待、读取”整个多次事务序列不会被另一个APP打断；该序列仍可能需要设备级mutex保护。

#### 5.4.10 学习过程：从原始字节到有意义的测量值

读到字节只是开始。先对照AP3216C手册，为每个通道填写“低字节、高字节、有效位、拼接方式、单位”。ALS例如由0x0c和0x0d组成原始计数，其他通道按相应有效位与掩码解码，详细公式见5.3.5节。

```text
I²C读取成功
    → 检查通道数据有效条件
    → 按手册掩码与移位，组成IR/ALS/PS原始值
    → 将约定格式的样本放入内核临时缓冲区
    → copy_to_user交付APP
    → APP按相同字段顺序与长度解析
    → 打印原始计数，或按配置进一步换算
```

同样是数值0，可能表示真实低测量值、数据尚未有效、传输失败后被错误填零，或APP使用了旧缓冲区。判断哪一种，必须保留传输返回码和数据有效性信息。

IR和PS原始计数不是直接的距离单位；ALS原始计数也不能不考虑量程就标成lux。记录时先写“原始计数”，需要物理量时再查量程、比例和校准条件。

APP与驱动必须约定字段顺序、宽度、长度及返回语义。当前实验以三个16位值交付为例，总长度为6字节。标准字符read成功应返回实际交付长度，APP仅在长度符合约定时解析；原有直接返回copy_to_user结果的实现则可能以0表示复制成功，应明确其历史约定，并作为接口改进项记录，不能在两种语义之间混用。

#### 5.4.11 学习过程：将失败定位到最小层次

按照以下顺序建立证据链；每一步通过后再进入下一步：

| 层次 | 检查问题 | 本实验可保留的证据 |
|---|---|---|
| 引脚与控制器 | 是否为第27/28脚对应的c240000总线，复用是否正确 | pinctrl状态、adapter的of_node路径 |
| 设备描述 | 子节点是否为0x1e、compatible是否与表一致 | 运行时设备树及sysfs设备路径 |
| 匹配与probe | 是否绑定、是否成功发布接口 | driver链接、probe日志、设备节点 |
| 芯片初始化 | 复位和开启测量命令是否成功，等待时间是否足够 | 每次写操作返回值，按手册允许方式回读配置 |
| 采样事务 | 两条消息是否完整成功、数据是否有效 | 传输返回码及原始寄存器值 |
| 用户接口 | 字节数、类型与字段顺序是否一致 | read返回值、errno、APP输出 |


### 5.5 实验操作步骤

先完成硬件接线，再确认总线、配置设备树、编译和运行。以下步骤中的i2c-1必须与本机实际控制器映射相符。



#### 步骤一：确认I²C总线与引脚复用

```bash
i2cdetect -l
cat /sys/class/i2c-adapter/i2c-1/name
readlink -f /sys/class/i2c-adapter/i2c-1/device/of_node
sudo grep -A 14 -E 'gen2_i2c_(sda_pdd0|scl_pcc7)' \
  /sys/kernel/debug/pinctrl/c300000.pinmux/pinconf-groups
```


#### 步骤二：添加设备树节点

在已经有效的`jetson-exp.dts`基础上编辑，保留实验三、四和摄像头所需内容。下面是可追加到完整DTS根节点闭合之后的节点引用形式：

```dts
&{/bus@0/i2c@c240000} {
    status = "okay";

    ap3216c@1e {
        compatible = "songziyu,ap3216c";
        reg = <0x1e>;
        status = "okay";
    };
};
```

若该传感器节点已经存在，修改原节点，不重复声明。

- `compatible`：提供设备身份，使总线框架匹配驱动。
- `reg`：这里由父I²C总线解释为从设备地址，不是GPIO基址。
- `status`：是否允许枚举该节点。
- `ap3216c@1e`：节点名与单元地址，方便描述和查找。

父节点应有合适的`#address-cells`和`#size-cells`；完整平台树一般已经设置，不要为追加子节点随意修改父节点结构。

**设备树描述不是自动执行引脚配置的脚本。**需要相应控制器驱动和设备模型消费配置；`pinctrl-0`存在也不等于任意手工查节点的字符驱动都已选择该状态。之前按键实验就出现过模块加载后pinmux未改变的情况。

#### 步骤三：编译并部署设备树

在工作目录先保存当前可用源码和DTB，再执行：

```bash
cd ~/linux-lab/device-tree
dtc -I dts -O dtb -o jetson-exp.dtb jetson-exp.dts
```

**只有编译成功才继续。**反编译得到的完整平台树常含大量原有警告；不能把所有警告都视为无害，应重点检查新增节点、地址与引用，并对照修改前输出。

```bash
fdtget -t s jetson-exp.dtb /bus@0/i2c@c240000/ap3216c@1e compatible
fdtget -t x jetson-exp.dtb /bus@0/i2c@c240000/ap3216c@1e reg
cat /boot/extlinux/extlinux.conf
```

确认实际默认启动项的`FDT`指向`/boot/dtb/jetson-exp.dtb`，且需要的摄像头`OVERLAYS`仍保留。确认有可恢复的启动配置和原始DTB后：

```bash
# 仅保留构建和核对步骤。部署前阅读 device-tree/README.md，确认可回退。


```

重启后检查运行时设备树：

```bash
tr '\0' '\n' < \
  /proc/device-tree/bus@0/i2c@c240000/ap3216c@1e/compatible
ls -d /sys/bus/i2c/devices/*-001e
readlink -f /sys/bus/i2c/devices/1-001e/of_node
```

`fdtget`检查磁盘文件；`/proc/device-tree`检查运行中的设备树。只修改DTS或只编译DTB，都不会让正在运行的内核自动切换到新配置。这里的过程是启动加载设备树，不是挂载普通文件系统。

#### 步骤四：编译驱动与APP

先核对板端工程：

```bash
cd ~/linux-lab/05_iic
grep -nE 'KERNELDIR|KDIR|obj-m' Makefile
grep -nE 'compatible|asm/mach/map|uaccess|MODULE_DEVICE_TABLE' ap3216c.c
```

当前工程需要核对：

1. Makefile使用当前Jetson内核构建目录。
2. 头文件适用于ARM64；用户空间复制接口使用`<linux/uaccess.h>`等合适头文件，不保留未使用的架构专属头文件。
3. 驱动OF表的compatible与设备树一致，例如`songziyu,ap3216c`。
4. 保留AP3216C寄存器定义，按芯片资料核对，不换成Tegra寄存器地址。
5. 使用Linux 5.15对应的I²C回调与class接口；不要直接套用新内核改变后的函数签名。

```bash
make
gcc -Wall -Wextra -o ap3216cApp ap3216cApp.c
file ap3216c.ko ap3216cApp
modinfo -F vermagic ./ap3216c.ko
```

驱动返回值与APP判断条件必须采用同一接口协议，见5.3.5节。

#### 步骤五：加载驱动并检查绑定

```bash
sudo insmod ./ap3216c.ko
lsmod | grep '^ap3216c'
readlink -f /sys/bus/i2c/devices/1-001e/driver
ls -l /dev/ap3216c
grep -w ap3216c /proc/devices
sudo dmesg | tail -n 40
```

按驱动中class_create指定的类名检查`/sys/class/`目录；本实验源码使用`ap3216c`。本实验由设备模型生成字符节点，通常不需要手工mknod。

分别判断四个阶段：

| 观察 | 能证明的内容 |
|---|---|
| `lsmod`有模块 | 模块已加载，初始化注册流程未报告失败 |
| `1-001e`存在 | I²C设备已被枚举 |
| `driver`符号链接有效 | 设备已成功绑定某个驱动 |
| 实际寄存器访问成功 | 该次事务完成，硬件有响应 |

本实验源码在`open()`初始化硬件，`probe()`主要注册字符设备。因此即使模块、绑定、设备节点全正常，也可能还没成功访问传感器；必须继续验证实际通信。

#### 步骤七：读取、观察变化并卸载

```bash
sudo ./ap3216cApp /dev/ap3216c
```

分别改变光照、靠近/远离物体，观察ALS、PS等是否有合理变化；通过另一终端查看错误日志。不要只看到数字就判定通过，也不要把全零直接判定为通信失败——必须结合总线错误和受控刺激判断。

APP的`usleep(200000)`实际是200ms。读取寄存器的频率不等于传感器产生新样本的频率；过快读取可能反复得到同一转换结果。

运行结束按Ctrl+C，再卸载：

```bash
sudo rmmod ap3216c
lsmod | grep '^ap3216c'
ls -l /dev/ap3216c
sudo dmesg | tail -n 30
```

驱动正确销毁设备后，自动创建的字符节点应移除。设备树枚举的`1-001e`通常仍在，因为卸载驱动并不等于删除硬件描述。

### 5.6 实验结果检查与记录

保持光照或目标位置不变，先记录稳定状态；然后一次只改变一个条件，检查读数变化。

建议先填写基础信息，再记录测量数据：

```text
运行内核与模块vermagic：
实际I²C总线编号及控制器名称：
运行时compatible与reg：
设备绑定的驱动：
字符设备路径、主次设备号：
read的样本长度与返回约定：
当前采样间隔：
光照/遮挡/接近条件及相应IR、ALS、PS：
错误日志与处理结果：
```

| 测试 | 操作 | 记录内容 |
|---|---|---|
| 基本通信 | 打开APP并连续读取 | 有效样本、I²C错误和读取间隔 |
| 环境光变化 | 遮挡或增加照明 | ALS原始计数是否有合理变化 |
| 接近变化 | 物体靠近、远离 | PS响应是否变化；不直接当作厘米距离 |
| 连续运行 | 保持采集一段时间 | 失败次数、是否重复卡死、日志是否异常增长 |
| 停止与卸载 | Ctrl+C，再卸载模块 | 模块消失，字符节点按设备销毁移除 |

应保留接线照片、运行时设备树、驱动绑定、字符节点、受控变化前后读数及日志。没有出现错误日志不等于代码已可靠处理错误，还要检查传输返回值是否被逐层检查。

### 5.7 故障排查

#### 5.7.1 分层排查顺序

| 层次 | 检查 | 下一步判断 |
|---|---|---|
| 构建 | make、file、vermagic | 确认正在测试正确架构和内核版本的模块 |
| 模块 | lsmod、加载日志 | 是否执行了模块初始化 |
| 枚举 | 运行时设备树、`*-001e` | 是否创建了预期总线上的设备 |
| 匹配 | compatible、driver链接、probe日志 | 是否绑定，probe是否失败 |
| 字符接口 | `/dev`、设备号、open返回值 | 是否打开正确驱动提供的接口 |
| 总线 | I²C错误、寄存器事务 | 是否真正得到设备响应 |
| 电气 | 供电、共地、焊点、复用、上拉 | 波形是否满足协议与电平条件 |
| 数据 | 模式寄存器、转换等待、有效位、长度 | 数据是否有效且被正确解释 |

#### 5.7.2 独立寄存器测试

需要绕过实验APP定位时，先结束所有使用该设备的程序，卸载传感器驱动，并确认设备不再被驱动绑定。随后在已核实的总线执行只读测试：

```bash
sudo rmmod ap3216c
sudo i2ctransfer -y 1 w1@0x1e 0x00 r1
```

这条命令写入寄存器指针0x00，再读取1字节。不要使用`-f`强行绕过驱动占用，也不要在不了解总线上其他器件时全地址扫描或随意写寄存器。

成功只能证明这次配置寄存器访问完成；不能据此断言光学数据正常。若仍报`Remote I/O error`，故障已不在APP的打印逻辑，应重点检查总线、电气、地址及供电。`-121`是`-EREMOTEIO`，常见于远端未应答，但不能仅凭它断定是哪根线出错。



## 附录A：驱动工程训练

完成实验一至实验五后，再学习以下工程要求。它们用于判断驱动能否应对失败、并发和设备移除，不要求初次实验就同时实现所有功能。

### A.1 初始化不是函数堆叠，而是资源状态机

实验五合理的设计顺序是：

```text
分配对象 → 设置client和锁 → 检查总线能力 → 初始化硬件
        → 注册cdev/设备模型 → 允许APP访问
```

对外注册是“发布接口”。接口一旦可见，另一个进程可能立即open/read，所以所有供回调使用的状态必须先初始化。本实验源码在创建设备之后才设置client，存在发布顺序问题，需要在工程检查中识别。

资源成对管理：

| 申请/注册 | 撤销/释放 |
|---|---|
| `alloc_chrdev_region` | `unregister_chrdev_region` |
| `cdev_add` | `cdev_del` |
| `class_create` | `class_destroy` |
| `device_create` | `device_destroy` |
| `i2c_add_driver` | `i2c_del_driver` |
| `get_device` | `put_device` |

任何一步失败，都只能回收已经获得的资源；通常按依赖的逆序撤销。`goto`错误标签在内核代码里常用于集中管理这条回滚链。当前实验源码probe的类创建/设备创建失败回滚不完整，阅读时应画出每条失败路径。

### A.2 模块生命期与设备对象生命期不同

`.owner = THIS_MODULE`有助于阻止仍被文件使用的模块正常卸载，但设备仍可能因解绑而执行remove。此时已有fd不能引用已释放内存。

`devm_kzalloc()`会在设备资源释放阶段回收内存，不会自动保证所有打开fd的自定义指针都安全。工程设计可以使用设备引用、有效状态和锁延迟对象释放，使旧fd在移除后报告设备不存在，而不是访问失效client。

要能回答三个问题：谁拥有内存？谁还可能引用它？什么时候才允许最后释放？这比简单记住“申请后要free”更重要。

### A.3 为什么I²C操作不能放在自旋锁里

普通I²C传输可能等待锁、中断和调度，属于可能睡眠的操作。因此：

- 使用mutex保护多个步骤组成的设备事务。
- 不在持有spinlock、关闭中断或硬中断上下文里执行普通I²C传输。
- `copy_to_user()`也可能引发缺页，不应随意放入原子上下文。
- 需要由中断触发采样时，可采用线程化中断或工作队列执行可睡眠操作。

I²C核心对总线传输的串行化，不等于“复位→等待→配置→读六个寄存器”整个高层过程都被保护。驱动仍需防止两个进程交错操作设备。

### A.4 open是否应该每次复位传感器

当前分析的实验程序在open中复位，需要理解其副作用：第二个进程打开时，会打断第一个进程的采样。工程上可以在probe完成初始配置，open只建立访问上下文；进一步再设计电源管理、配置接口和首次使用策略。

进程上下文等待几十毫秒通常使用`msleep()`，而非`mdelay()`忙等占用CPU。具体延时必须来自芯片时序要求，而不是随便取一个“看起来够大”的数字。

### A.5 数据接口就是驱动与APP之间的合同

至少说明：

1. 样本长度、字段顺序、位宽、符号、字节序。
2. 数据单位和无效标志的表达方式。
3. read读取当前值还是等待新数据。
4. 是否允许多个进程同时使用。
5. 错误、短读、EOF分别如何处理。
6. 设备移除或断线后如何表现。

未来跨网络传输时，不直接发送含编译器填充和主机字节序的C结构体。增加版本、序号、时间戳和有效性字段，并明确编码。

### A.6 从自定义字符设备走向标准子系统

字符设备适合学习完整调用链。但真实产品应先判断是否已有合适子系统。光照、接近等传感器可以评估IIO：统一通道、原始数据、量程、缓冲和事件接口，减少每家驱动自行发明APP协议。

类似地，按键常使用input子系统，LED常使用LED class，摄像头使用V4L2。工程能力包括知道什么时候应该复用标准框架。

## 附录B：资料与阅读顺序

### B.1 公开源码索引

| 实验 | 配套源码 | 与历史档案的关系 |
|---|---|---|
| 一 | [字符设备](../01_chrdevbase/chrdevbase.c) | 补写 |
| 二 | [LED](../02_newchrled/newchrled.c) | 补写，附 [ESP32](../esp32/src/main.cpp) |
| 三 | [设备树 GPIO](../03_gpioled/gpioled.c) | 整理原有实现，加入可选独占模式 |
| 四 | [线程化中断](../04_keyirq/keyirq.c) | 教程的定时器版本保留作对照 |
| 五 | [AP3216C](../05_ap3216c/ap3216c.c) | 按实验驱动整理，地址常量已内联 |

### B.2 深入阅读

1. 从实验一的操作表和模块入口读到 read/write。
2. 从实验五的 probe、open/read 读到 I²C 传输与 remove。
3. AP3216C数据手册：`AP3216C_Preliminary_Datasheet_Rev0.86.pdf`。重点查供电、地址、复位、工作模式、转换周期与数据格式。
4. 模块资料：`CJMCU-3216.pdf`。重点核对排针、VCC/VLED与上拉电路。
5. 当前内核源码和头文件：通过`/lib/modules/$(uname -r)/build`定位。查函数声明时以当前内核为准。

遇到问题时，先记录“命令、实际返回值、日志、预期结果”，再根据分层逐步定位。不要把单个现象直接当作故障结论。

## 附录C：地址和编号的查找、推导与验证

本附录回答“代码里的数字从哪里来”。学习时先在资料或源码中找到定义，再计算，最后用运行中的系统验证。不能用一次成功的寄存器写入代替地址来源，也不能把网上另一款Tegra的编号表直接搬来使用。

### C.1 先分清要查的是哪一类数字

```mermaid
flowchart TD
    A[载板排针图：物理位置] --> B[SoC信号名：PAC.06或PDD.02]
    B --> C[匹配当前BSP的GPIO绑定头文件]
    C --> D[设备树GPIO编号]
    D --> E[GPIO驱动of_xlate：转换为线路偏移]
    E --> F[gpioinfo与debugfs：验证实际线路]
    B --> G[GPIO驱动端口表：bank、port、pin]
    G --> H[控制器reg资源加偏移：GPIO物理地址]
    B --> I[pinctrl驱动PINGROUP：偏移、功能和位定义]
    I --> J[pinmux控制器reg资源加偏移：pinmux物理地址]
```

| 要解决的问题 | 首先查什么 | 最终如何验证 |
|---|---|---|
| 排针第7脚对应哪个SoC信号 | 对应载板的排针定义、原理图或官方引脚资料 | 核对实物方向、信号名及受控电平变化 |
| `key-gpio`中应填哪个数 | 当前BSP的`tegra234-gpio.h`及控制器绑定 | 用`fdtget`检查编译结果，再用驱动申请结果验证 |
| 为什么显示line 144 | `gpio-tegra186.c`的端口表与`of_xlate` | `gpioinfo`中的线路名称和偏移 |
| `0x022102c0`从哪里来 | GPIO控制器`reg`、端口映射及地址计算函数 | 读回对应寄存器，并与驱动操作关联检查 |
| `0x02448030`及bit4从哪里来 | pinmux节点`reg`、`PINGROUP`及字段定义 | pinctrl调试信息和只读寄存器检查 |
| I²C总线号、从地址和寄存器号 | 分别查sysfs、传感器手册、传感器寄存器表 | 核对设备树路径及成功的I²C传输 |
| 字符设备主次设备号 | 驱动申请结果及字符设备注册代码 | `/proc/devices`、`ls -l /dev/...` |

物理针脚映射属于载板连线，SoC源码不能单独证明某个连接器的第几脚接了哪个信号。本指导书采用前文已确认的接线映射；更换载板时必须重新查载板资料。

### C.2 查找资料：本实验保留了哪些原始依据

本地从NVIDIA公开源码包中保留的关键文件如下。它们用于解释当前实验，实际部署仍应优先采用与板端Jetson Linux版本匹配的BSP源码。

| 文件或资料 | 查找内容 |
|---|---|
| `hardware/nvidia/t23x/nv-public/tegra234.dtsi` | GPIO、pinmux等控制器的物理资源 |
| `kernel/kernel-jammy-src/drivers/gpio/gpio-tegra186.c` | Tegra234端口表、编号转换、GPIO寄存器布局 |
| `kernel/kernel-jammy-src/drivers/pinctrl/tegra/pinctrl-tegra234.c` | 引脚组、复用候选、pinmux偏移与位定义 |
| BSP内的`include/dt-bindings/gpio/tegra234-gpio.h` | 主域/AON域端口索引与GPIO编号宏 |
| `Linux_for_Tegra/source/kernel_src.tbz2` | 本地保留的内层内核源码压缩包，可提取上述绑定头文件 |
| `AP3216C_Preliminary_Datasheet_Rev0.86.pdf` | AP3216C的从地址、寄存器及数据格式 |
| `CJMCU-3216.pdf` | 模块连线、电源端与外围电路核对 |

板端安装的headers主要服务于模块构建，不保证包含完整的`.c`实现。因此在`/usr/src`中没有找到`gpio-tegra186.c`，并不说明系统没有使用这个驱动。应另外取得匹配的源码包，并以`uname -r`、`/etc/nv_tegra_release`等信息辅助核对版本。

以下源码检索命令在**已解压、版本匹配的内核源码根目录**执行。`rg`不可用时可用`grep -n`配合文件路径阅读，不需要为查几行代码更改运行中的驱动。

```bash
rg -n 'MAIN_GPIO_PORT_AC|AON_GPIO_PORT_DD|define TEGRA234_.*GPIO\(' \
    include/dt-bindings/gpio/tegra234-gpio.h
rg -n 'tegra234_main_ports|tegra234_aon_ports|tegra186_gpio_of_xlate' \
    drivers/gpio/gpio-tegra186.c
rg -n 'soc_gpio59_pac6|gen8_i2c_sda_pdd2|tri_bit|pupd_bit' \
    drivers/pinctrl/tegra/pinctrl-tegra234.c
```

### C.3 从PAC.06得到设备树编号166

`PAC.06`表示AC端口的第6位。这里的6从0开始计数，不是排针第6脚。

在本实验对应的NVIDIA绑定中，主GPIO域AC端口的索引为20，GPIO编号宏按“端口索引乘8再加端口内位号”编码：

```c
TEGRA234_MAIN_GPIO(AC, 6)
/* 当前绑定：20 * 8 + 6 = 166 = 0xa6 */
```

因此LED节点可写成：

```dts
led-gpio = <&{/bus@0/gpio@2200000} 166 0>;
```

三个部分分别是控制器引用、该控制器绑定规则中的GPIO编号、GPIO标志。最后的0表示本实验采用高电平有效的逻辑约定，并不负责设置引脚复用或方向。

按键使用AON域PDD.02，须查AON域的端口索引。当前绑定中DD索引为3：

```c
TEGRA234_AON_GPIO(DD, 2)
/* 3 * 8 + 2 = 26 = 0x1a */
```

```dts
key-gpio = <&{/bus@0/gpio@c2f0000} 26 1>;
```

这里最后的1是低电平有效标志。是否由驱动转换成逻辑值，还取决于使用的是描述符逻辑值接口还是旧式原始电平读取接口；不能据此推断原有APP一定读到哪一个数。

在可使用预处理器和绑定头文件的源码工程中，宏表达式更易读。直接对反编译出的DTS执行`dtc`时，不能假定C宏会自动展开；可以使用已经按当前绑定确认的数值。

### C.4 为什么166对应line 144，而不是line 166

打开`gpio-tegra186.c`的`tegra186_gpio_of_xlate()`，可以看到其核心转换：

```c
port = spec->args[0] / 8;
pin  = spec->args[0] % 8;
for (i = 0; i < port; i++)
    offset += gpio->soc->ports[i].pins;
return offset + pin;
```

设备树按每个端口8个编码位置编号，而GPIO子系统按各端口**实际存在的引脚数**紧凑排列。某些端口只有1、4或6根线，转换时必须把这些实际数量加起来。

当前Tegra234主域表中，AC之前各端口的`.pins`合计为138，因此：

```text
设备树编码：20 × 8 + 6 = 166
Linux线路偏移：AC之前实际引脚数138 + 6 = 144
```

AON域DD之前，AA、BB、CC分别有8、4、8根线：

```text
设备树编码：3 × 8 + 2 = 26
Linux线路偏移：8 + 4 + 8 + 2 = 22
```

在Jetson上检查：

```bash
sudo gpioinfo | grep -E 'PAC\.06|PDD\.02'
sudo grep -E 'PAC\.06|PDD\.02' /sys/kernel/debug/gpio
```

此前PAC.06显示`gpio-492`，其关系是当时GPIO芯片基号348加线路偏移144。PDD.02显示`gpio-338`，其关系是当时AON芯片基号316加偏移22。芯片基号和`gpiochipN`名称可能变化，应根据名称与控制器核实，不将历史全局编号写死在新驱动中。

### C.5 GPIO寄存器地址0x022102c0怎样算出

**第一步：找GPIO资源基址。**对当前使用的DTB执行：

```bash
fdtget -t s ~/linux-lab/device-tree/jetson-exp.dtb \
    /bus@0/gpio@2200000 reg-names
fdtget -t x ~/linux-lab/device-tree/jetson-exp.dtb \
    /bus@0/gpio@2200000 reg
```

本实验记录为：

```text
security gpio
0 2200000 0 10000 0 2210000 0 10000
```

在该父节点的地址和长度均采用两个32位cell的规则下，每四个cell表示一项资源：

```text
security：地址0x02200000，长度0x10000
 gpio：地址0x02210000，长度0x10000
```

要计算GPIO数据寄存器，应使用名为`gpio`的第二项资源。不能因为控制器节点名是`gpio@2200000`，就把`0x02200000`当作GPIO数据寄存器基址。

**第二步：查AC的硬件bank与port。**在`tegra234_main_ports[]`中找到：

```c
TEGRA234_MAIN_GPIO_PORT(AC, 0, 1, 8)
/* AC对应bank=0，硬件port=1，共8根线 */
```

这里的硬件port=1与绑定中的端口索引20属于不同映射，不能互换。

**第三步：按驱动公式计算。**驱动的寄存器定位逻辑为：

```c
offset = port->bank * 0x1000 + port->port * 0x200;
return gpio->base + offset + pin * 0x20;
```

对PAC.06代入：

```text
GPIO资源基址            0x02210000
bank偏移        0 × 0x1000 = 0x0000
port偏移        1 × 0x0200 = 0x0200
pin偏移         6 × 0x0020 = 0x00c0
---------------------------------
PAC.06寄存器块地址       0x022102c0
```

**第四步：查块内寄存器偏移。**同一文件中的宏给出：

| 寄存器 | 块内偏移 | PAC.06物理地址 | 本实验关注的字段 |
|---|---|---|---|
| ENABLE_CONFIG | `0x00` | `0x022102c0` | bit0 GPIO使能，bit1输出方向 |
| INPUT | `0x08` | `0x022102c8` | bit0输入电平 |
| OUTPUT_CONTROL | `0x0c` | `0x022102cc` | bit0为FLOATED，置位表示输出浮空 |
| OUTPUT_VALUE | `0x10` | `0x022102d0` | bit0输出值 |

至此，地址来自“设备树资源＋驱动端口映射＋驱动布局”，每一项都有出处。读取这些地址之前仍需确认当前硬件和版本相符；不要对未知地址进行试写。

### C.6 pinmux地址0x02448030、bit4与rsvd2怎样查

pinmux是一套独立资源，查GPIO寄存器表不能得到完整的pinmux配置。

**第一步：查pinmux控制器资源。**

```bash
fdtget -t x ~/linux-lab/device-tree/jetson-exp.dtb \
    /bus@0/pinmux@2430000 reg
```

本地对应`tegra234.dtsi`给出的资源起始地址是`0x02430000`。

**第二步：查引脚组条目。**在`pinctrl-tegra234.c`搜索`soc_gpio59_pac6`，找到的条目包含：

```c
PINGROUP(soc_gpio59_pac6, AUD, I2S8, RSVD2, RSVD3,
         0x18030, 0, /* 后续参数见完整源码 */)
```

这是一段用于阅读的摘录，不是可直接替换源码的完整宏调用。寄存器偏移为`0x18030`，寄存器bank为0；本地宏将该偏移直接放入`.mux_reg`等字段，因此：

```text
0x02430000 + 0x00018030 = 0x02448030
```

不要把已经包含在偏移中的部分再额外相加。其他引脚必须重新查条目及宏定义，不能仅按名称或排针编号类推。

**第三步：查字段位定义。**该源码的`PIN_PINGROUP_ENTRY_Y`宏中有：

```c
.mux_bit = 0,
.pupd_bit = 2,
.tri_bit = 4,
```

其中`.tri_bit = 4`是本实验通过bit4管理tristate的依据。上下拉、输入使能及GPIO/SFIO选择还需要结合其他字段和参数解释，不能只看某个十六进制值猜测。

**第四步：核对合法功能。**上面列出的PAC.06候选为AUD、I2S8、RSVD2、RSVD3；本实验采用`rsvd2`。按键PDD.02则应单独查`gen8_i2c_sda_pdd2`，其候选包含I2C8、RSVD1等，本实验采用`rsvd1`。`rsvd0`不是所有引脚都支持的统一GPIO功能，必须查对应条目。功能名称之外，还要确认GPIO/SFIO选择、输入使能和方向。

最后验证驱动实际选择后的状态：

```bash
sudo grep -A 14 'soc_gpio59_pac6' \
    /sys/kernel/debug/pinctrl/2430000.pinmux/pinconf-groups
sudo grep -A 14 'gen8_i2c_sda_pdd2' \
    /sys/kernel/debug/pinctrl/c300000.pinmux/pinconf-groups
sudo dmesg | grep -iE 'pinctrl|invalid group|key:|dtsled'
```

若运行时DTS有属性、日志却出现`invalid group ... for function ...`，应先检查function与group是否匹配。一次资源获取函数返回成功，不足以代替对实际引脚状态的检查。

### C.7 phandle、中断号、设备号和I²C地址的来源

**phandle是编译后的设备树引用。**例如`fdtget`显示`105 1a 1`时，默认十六进制的`105`是控制器phandle，`1a`是GPIO编号26，最后的1是标志。不要把`105`当作GPIO编号或固定控制器地址。源码使用`&{/bus@0/gpio@c2f0000}`等引用，让编译器生成对应phandle。

```bash
# 对照引用值与目标节点的phandle；数值可能随设备树重新构建而变化
fdtget -t x ~/linux-lab/device-tree/jetson-exp.dtb /key key-gpio
fdtget -t x ~/linux-lab/device-tree/jetson-exp.dtb \
    /bus@0/gpio@c2f0000 phandle
```

**中断说明符不等于Linux IRQ号。**`interrupts = <26 3>`中的26由该GPIO中断控制器解释，3对应`IRQ_TYPE_EDGE_BOTH`（上升沿1与下降沿2的组合），可查`include/dt-bindings/interrupt-controller/irq.h`。运行时IRQ号由内核IRQ域映射获得，不能把日志中的IRQ276直接替换进设备树。

**字符设备号来自注册代码。**实验一固定申请主设备号200；实验二及后续相关工程使用`alloc_chrdev_region()`时，由内核分配可用设备号。用驱动日志、`/proc/devices`和设备节点进行交叉检查，不能预设每次都分配到同一个主设备号。

```bash
cat /proc/devices | grep -E 'chrdevbase|newchrled|ap3216c'
ls -l /dev/chrdevbase /dev/newchrled /dev/ap3216c
# 只查询当前已加载实验对应的节点；其他节点不存在时属正常情况
```

**I²C总线号、从地址、寄存器号是三层不同的数。**AP3216C的`0x1e`来自传感器手册，是7位从地址；`0x0c`等是芯片内部寄存器号，也来自传感器手册；`i2c-1`是Linux适配器编号，要查sysfs才能确认连接了哪个Jetson控制器。

```bash
i2cdetect -l
readlink -f /sys/class/i2c-adapter/i2c-1/device/of_node
readlink -f /sys/bus/i2c/devices/1-001e/of_node
```

当前实验应分别对应`/bus@0/i2c@c240000`及其`ap3216c@1e`子节点。换用其他I²C控制器会改变主机侧控制器路径和可能的总线号；传感器自身的寄存器表由芯片型号决定。

### C.8 为自己的工程保留一张来源记录表

每增加一个外设，填写以下记录，并保存对应资料版本、源码片段及板端结果。这样在更换内核、载板或引脚时，可以重新推导，而不必依赖记忆中的常量。

| 资源 | 原始依据 | 推导结果 | 板端核对 |
|---|---|---|---|
| LED设备树GPIO编号 | 当前绑定AC索引20、位号6 | `20×8+6=166` | DTB属性与PAC.06申请结果 |
| LED线路偏移 | 当前驱动AC之前实际引脚总数138 | `138+6=144` | `gpioinfo` |
| LED GPIO块地址 | `gpio`资源、AC的bank/port、寄存器步长 | `0x02210000+0x200+0xc0` | 对应寄存器只读值与操作关联 |
| LED pinmux地址 | pinmux资源、引脚组偏移 | `0x02430000+0x18030` | pinctrl状态与寄存器只读值 |
| 按键GPIO编号 | 当前AON绑定DD索引3、位号2 | `3×8+2=26` | PDD.02与实际按下/松开电平 |
| 传感器连接 | 载板排针定义、控制器设备树、传感器手册 | 第27/28脚、c240000、从地址0x1e | sysfs路径及成功的数据读取 |
