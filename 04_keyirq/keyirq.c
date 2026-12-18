// SPDX-License-Identifier: GPL-2.0-only
/* Adapted from the ALIENTEK lab driver. See MODULE_AUTHOR below. */
#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/gpio.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_irq.h>
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/delay.h>

#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/err.h>

#define KEY_CNT			1		/* 设备号个数 	*/
#define KEY_NAME		"key"	/* 名字 		*/

/* 定义按键状态 */
enum key_status {
    KEY_PRESS = 0,      /* 按键按下 */
    KEY_RELEASE,        /* 按键松开 */
    KEY_KEEP,           /* 按键状态保持 */
};

/* key设备结构体 */
struct key_dev{
	dev_t devid;				/* 设备号 	 */
	struct cdev cdev;			/* cdev 	*/
	struct class *class;		/* 类 		*/
	struct device *device;		/* 设备 	 */
	struct device_node	*nd; 	/* 设备节点 */
	int key_gpio;				/* key所使用的GPIO编号		*/
	int last_level; /* 上次确认的物理电平 */
	int irq_num;				/* 中断号 		*/
	spinlock_t spinlock;		/* 自旋锁		*/
	struct platform_device *pdev;  /* /key对应的平台设备 */
	struct pinctrl *pinctrl;       /* 持有引脚配置资源 */
};

static struct key_dev key;          /* 按键设备 */
static int status = KEY_KEEP;   	/* 按键状态 */

/* 线程化中断：等待时不持有自旋锁，CPU 可以执行其他任务。 */
static irqreturn_t key_interrupt(int irq, void *dev_id)
{
    unsigned long flags;
    int level;

    msleep(15);
    level = gpio_get_value_cansleep(key.key_gpio);
    if (level < 0)
        return IRQ_HANDLED;
    level = !!level;

    spin_lock_irqsave(&key.spinlock, flags);
    if (key.last_level == 1 && level == 0)
        status = KEY_PRESS;
    /* 松开只更新电平，不覆盖尚未被 APP 取走的按下事件。 */
    key.last_level = level;
    spin_unlock_irqrestore(&key.spinlock, flags);
    return IRQ_HANDLED;
}

/*
 * @description	: 模块初始化时检查按键节点
 * 				  初始化按键所使用的GPIO引脚。
 * @param 		: 无
 * @return 		: 无
 */
static int key_parse_dt(void)
{
	int ret;
	const char *str;

	/* 获取按键所使用的 GPIO */
	/* 1、获取设备节点：key */
	key.nd = of_find_node_by_path("/key");
	if(key.nd == NULL) {
		printk("key node not find!\r\n");
		return -EINVAL;
	}

	/* 2.读取status属性 */
	ret = of_property_read_string(key.nd, "status", &str);
	if(ret < 0)
	    return -EINVAL;

	if (strcmp(str, "okay"))
        return -EINVAL;

	/* 3、获取compatible属性值并进行匹配 */
	ret = of_property_read_string(key.nd, "compatible", &str);
	if(ret < 0) {
		printk("key: Failed to get compatible property\n");
		return -EINVAL;
	}

    if (strcmp(str, "songziyu,key")) {
        printk("key: Compatible match failed\n");
        return -EINVAL;
    }

	/* 4、 获取设备树中的gpio属性，得到KEY0所使用的GPIO 编号 */
	key.key_gpio = of_get_named_gpio(key.nd, "key-gpio", 0);
	if(key.key_gpio < 0) {
		printk("can't get key-gpio");
		return key.key_gpio;
	}

    /* 5 、获取GPIO对应的中断号 */
    key.irq_num = irq_of_parse_and_map(key.nd, 0);
    if(!key.irq_num){
        return -EINVAL;
    }

	printk("key-gpio num = %d\r\n", key.key_gpio);
	return 0;
}
static int key_pinctrl_init(void)
{
    int ret;
    /* 根据设备树节点找到对应的平台设备，同时取得设备引用 */
    key.pdev = of_find_device_by_node(key.nd);
    if (!key.pdev) {
        pr_err("key: platform device for /key not found\n");
        return -ENODEV;
    }
    key.pinctrl = pinctrl_get_select_default(&key.pdev->dev);
    if (IS_ERR(key.pinctrl)) {
        ret = PTR_ERR(key.pinctrl);
        key.pinctrl = NULL;

        put_device(&key.pdev->dev);
        key.pdev = NULL;

        pr_err("key: select default pinctrl failed: %d\n", ret);
        return ret;
    }

    pr_info("key: default pinctrl selected\n");
    return 0;
}

/* 释放本模块取得的pinctrl资源和设备引用 */
static void key_pinctrl_exit(void)
{
    if (key.pinctrl) {
        pinctrl_put(key.pinctrl);
        key.pinctrl = NULL;
    }

    if (key.pdev) {
        put_device(&key.pdev->dev);
        key.pdev = NULL;
    }
}

static int key_gpio_init(void)
{
	int ret;
    unsigned long irq_flags;

	ret = gpio_request(key.key_gpio, "KEY0");
    if (ret) {
        printk(KERN_ERR "key: Failed to request key-gpio\n");
        return ret;
	}

	/* 将GPIO设置为输入模式 */
    ret = gpio_direction_input(key.key_gpio);
    if (ret)
        goto free_gpio;
    ret = gpio_get_value_cansleep(key.key_gpio);
    if (ret < 0)
        goto free_gpio;
    key.last_level = !!ret;

   /* 获取设备树中指定的中断触发类型 */
	irq_flags = irq_get_trigger_type(key.irq_num);
	if (IRQF_TRIGGER_NONE == irq_flags)
		irq_flags = IRQF_TRIGGER_FALLING | IRQF_TRIGGER_RISING;

	/* 申请中断 */
	ret = request_threaded_irq(key.irq_num, NULL, key_interrupt,
        irq_flags | IRQF_ONESHOT, "Key0_IRQ", &key);
    if (ret)
        goto free_gpio;
    return 0;
free_gpio:
    gpio_free(key.key_gpio);
    return ret;
}

/*
 * @description		: 打开设备
 * @param - inode 	: 传递给驱动的inode
 * @param - filp 	: 设备文件，file结构体有个叫做private_data的成员变量
 * 					  一般在open的时候将private_data指向设备结构体。
 * @return 			: 0 成功;其他 失败
 */
static int key_open(struct inode *inode, struct file *filp)
{
	return 0;
}

/*
 * @description     : 从设备读取数据
 * @param – filp        : 要打开的设备文件(文件描述符)
 * @param – buf     : 返回给用户空间的数据缓冲区
 * @param – cnt     : 要读取的数据长度
 * @param – offt        : 相对于文件首地址的偏移
 * @return          : 读取的字节数，如果为负值，表示读取失败
 */
static ssize_t key_read(struct file *filp, char __user *buf,
                        size_t cnt, loff_t *offt)
{
    unsigned long flags;
    int event;

    if (!cnt)
        return 0;
    if (cnt < sizeof(event))
        return -EINVAL;

    /* 锁内取走事件，锁外复制；不能持有自旋锁访问用户内存。 */
    spin_lock_irqsave(&key.spinlock, flags);
    event = status;
    status = KEY_KEEP;
    spin_unlock_irqrestore(&key.spinlock, flags);

    if (copy_to_user(buf, &event, sizeof(event))) {
        /* 复制失败时放回按下事件；单个标志允许多个事件合并。 */
        if (event == KEY_PRESS) {
            spin_lock_irqsave(&key.spinlock, flags);
            status = KEY_PRESS;
            spin_unlock_irqrestore(&key.spinlock, flags);
        }
        return -EFAULT;
    }
    return sizeof(event);
}

static int key_release(struct inode *inode, struct file *filp)
{
	return 0;
}

/* 设备操作函数 */
static struct file_operations key_fops = {
	.owner = THIS_MODULE,
	.open = key_open,
	.read = key_read,

	.release = 	key_release,
};

/*
 * @description	: 驱动入口函数
 * @param 		: 无
 * @return 		: 无
 */
/* 保留实验四的模块入口和手动字符设备注册结构。 */
static int __init mykey_init(void)
{
    int ret;

    spin_lock_init(&key.spinlock);
    status = KEY_KEEP;
    ret = key_parse_dt();
    if (ret)
        goto put_node;
    ret = key_pinctrl_init();
    if (ret)
        goto put_node;
    ret = key_gpio_init();
    if (ret)
        goto put_pinctrl;
    ret = alloc_chrdev_region(&key.devid, 0, KEY_CNT, KEY_NAME);
    if (ret)
        goto free_irq;
    cdev_init(&key.cdev, &key_fops);
    key.cdev.owner = THIS_MODULE;
    ret = cdev_add(&key.cdev, key.devid, KEY_CNT);
    if (ret)
        goto unregister;
    key.class = class_create(THIS_MODULE, KEY_NAME);
    if (IS_ERR(key.class)) {
        ret = PTR_ERR(key.class);
        goto del_cdev;
    }
    key.device = device_create(key.class, NULL, key.devid, NULL, KEY_NAME);
    if (IS_ERR(key.device)) {
        ret = PTR_ERR(key.device);
        goto destroy_class;
    }
    pr_info("key: threaded IRQ ready\n");
    return 0;

destroy_class:
    class_destroy(key.class);
del_cdev:
    cdev_del(&key.cdev);
unregister:
    unregister_chrdev_region(key.devid, KEY_CNT);
free_irq:
    /* free_irq 会等待中断线程退出，然后才能释放 GPIO。 */
    free_irq(key.irq_num, &key);
    gpio_free(key.key_gpio);
put_pinctrl:
    key_pinctrl_exit();
put_node:
    of_node_put(key.nd);
    key.nd = NULL;
    return ret;
}

static void __exit mykey_exit(void)
{
    device_destroy(key.class, key.devid);
    class_destroy(key.class);
    cdev_del(&key.cdev);
    unregister_chrdev_region(key.devid, KEY_CNT);
    free_irq(key.irq_num, &key);
    gpio_free(key.key_gpio);
    key_pinctrl_exit();
    of_node_put(key.nd);
}

module_init(mykey_init);
module_exit(mykey_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("ALIENTEK");
