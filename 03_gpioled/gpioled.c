// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/err.h>
#define LED_NAME "gpioled"
#define LED_COUNT 1

struct led_dev {
    dev_t devid;
    struct cdev cdev;
    struct class *class;
    struct device *device;
    struct platform_device *pdev;
    struct pinctrl *pinctrl;
    struct device_node *nd;
    int gpio;
    int major;
    int minor;
};

static struct led_dev led;
/* An open file description owns the slot until the last close. */
static atomic_t occupied = ATOMIC_INIT(0);
static bool exclusive;
module_param(exclusive, bool, 0444);

/* 打开设备 */
static int led_open(struct inode *inode, struct file *filp)
{
    /* 保存设备对象，后面的 write 可以通过 filp 找到它 */
    if (exclusive && atomic_cmpxchg(&occupied, 0, 1))
        return -EBUSY;
    filp->private_data = &led;
    return 0;
}

/* APP 写入一个字节，要求驱动改变 LED 状态 */
static ssize_t led_write(struct file *filp,
                         const char __user *buf,
                         size_t count,
                         loff_t *offset)
{
    struct led_dev *dev = filp->private_data;
    unsigned char command;
    int ret;
    if (!count)
        return 0;
    if (count != 1) {
        return -EINVAL;
    }
    ret = copy_from_user(&command, buf, 1);
    if (ret != 0) {
        return -EFAULT;
    }
    if(command != 0 && command != 1) {
        return -EINVAL;
    }
    if(command == 1) {
        gpio_set_value_cansleep(dev->gpio, 1); /* 打开 LED */
    }else {
        gpio_set_value_cansleep(dev->gpio, 0); /* 关闭 LED */
    }
    return 1;
}

static int led_release(struct inode *inode, struct file *filp)
{
    if (exclusive)
        atomic_set(&occupied, 0);
    return 0;
}

static const struct file_operations led_fops = {
    .owner = THIS_MODULE,
    .open = led_open,
    .write = led_write,
    .release = led_release,
};

/* 查找设备树节点并取得 GPIO 编号 */
static int led_parse_dt(void)
{
    led.nd = of_find_node_by_path("/gpioled");
    if (!led.nd) {
        printk("led node not found\n");
        return -ENODEV;
    }
    if(!of_device_is_available(led.nd)) {
        printk("led node is not available\n");
        return -ENODEV;
    }
    led.gpio = of_get_named_gpio(led.nd, "led-gpio", 0);
    if (led.gpio < 0) {
        printk("failed to get led-gpio\n");
        return led.gpio;
    }

    return 0;
}

static int __init led_init(void)
{
    int ret;
    ret = led_parse_dt();
    if (ret) {
        goto put_node;
    }
    led.pdev = of_find_device_by_node(led.nd);
    if (!led.pdev) {
        printk("failed to find platform device\n");
        ret = -ENODEV;
        goto put_node;
    }
    led.pinctrl = pinctrl_get_select_default(&led.pdev->dev);
    if(IS_ERR(led.pinctrl)) {
        printk("failed to get default pinctrl\n");
        ret = PTR_ERR(led.pinctrl);
        goto put_device;
    }
    ret = gpio_request(led.gpio, "LED-GPIO");
    if (ret) {
        printk("failed to request gpio\n");
        goto put_pinctrl;
    }
    ret = gpio_direction_output(led.gpio, 0);
    if (ret) {
        printk("failed to set gpio direction\n");
        goto free_gpio;
    }
    if(led.major) {
        led.devid = MKDEV(led.major, 0);
        ret = register_chrdev_region(led.devid, LED_COUNT, LED_NAME);
        if(ret < 0) {
            printk("cannot register char driver\n");
            goto free_gpio;
        }
    } else {
        ret = alloc_chrdev_region(&led.devid, 0, LED_COUNT, LED_NAME);
        if(ret < 0) {
            printk("Couldn't alloc chrdev region\n");
            goto free_gpio;
        }
        led.major = MAJOR(led.devid);
        led.minor = MINOR(led.devid);
    }
    cdev_init(&led.cdev, &led_fops);
    led.cdev.owner = THIS_MODULE;

    ret = cdev_add(&led.cdev, led.devid, LED_COUNT);
    if(ret < 0) {
        printk("failed to add cdev\n");
        goto unregister;
    }
    led.class = class_create(THIS_MODULE, LED_NAME);
    if(IS_ERR(led.class)) {
        ret = PTR_ERR(led.class);
        goto del_cdev;
    }
    led.device = device_create(led.class, NULL, led.devid, NULL, LED_NAME);
    if(IS_ERR(led.device)) {
        ret = PTR_ERR(led.device);
        goto destroy_class;
    }
    printk("gpioled: initialized successfully\n");
    return 0;
destroy_class:
    class_destroy(led.class);
del_cdev:
    cdev_del(&led.cdev);
unregister:
    unregister_chrdev_region(led.devid, LED_COUNT);
free_gpio:
    gpio_free(led.gpio);
put_pinctrl:
    pinctrl_put(led.pinctrl);
put_device:
    put_device(&led.pdev->dev);
put_node:
    of_node_put(led.nd);
    led.nd = NULL;
    return ret;
}

static void __exit led_exit(void)
{
    device_destroy(led.class, led.devid);
    class_destroy(led.class);
    cdev_del(&led.cdev);
    unregister_chrdev_region(led.devid, LED_COUNT);
    gpio_set_value_cansleep(led.gpio, 0); /* 关闭 LED */
    gpio_free(led.gpio);
    pinctrl_put(led.pinctrl);
    put_device(&led.pdev->dev);
    led.pdev = NULL;
    of_node_put(led.nd);
    led.nd = NULL;
}

module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Device-tree GPIO LED driver");
