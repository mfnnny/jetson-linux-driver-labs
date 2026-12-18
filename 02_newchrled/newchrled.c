// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/device.h>
#include <linux/cdev.h>
#include <linux/gpio.h>
#include <linux/uaccess.h>

#define NAME "newchrled"
static int gpio = -1;
module_param(gpio, int, 0444);
MODULE_PARM_DESC(gpio, "Verified global GPIO number, active high, mux preconfigured");
static struct class *cls;
static struct cdev led;
static dev_t id;

static ssize_t send_led(struct file *fp, const char __user *src, size_t count, loff_t *off)
{
    u8 cmd;

    if (!count)
        return 0;
    if (count != 1)
        return -EINVAL;
    if (copy_from_user(&cmd, src, 1))
        return -EFAULT;
    if (cmd > 1)
        return -EINVAL;
    gpio_set_value_cansleep(gpio, cmd);
    return 1;
}

static const struct file_operations ops = {
    .owner = THIS_MODULE, .write = send_led,
};

static int __init led_start(void)
{
    struct device *dev;
    int ret;

    if (!gpio_is_valid(gpio))
        return -EINVAL;
    ret = gpio_request_one(gpio, GPIOF_OUT_INIT_LOW, NAME);
    if (ret)
        return ret;
    ret = alloc_chrdev_region(&id, 0, 1, NAME);
    if (ret)
        goto undo_gpio;
    cdev_init(&led, &ops);
    led.owner = THIS_MODULE;
    ret = cdev_add(&led, id, 1);
    if (ret)
        goto undo_id;
    cls = class_create(THIS_MODULE, NAME);
    if (IS_ERR(cls)) {
        ret = PTR_ERR(cls);
        goto undo_cdev;
    }
    dev = device_create(cls, NULL, id, NULL, NAME);
    if (!IS_ERR(dev))
        return 0;
    ret = PTR_ERR(dev);
    class_destroy(cls);
undo_cdev:
    cdev_del(&led);
undo_id:
    unregister_chrdev_region(id, 1);
undo_gpio:
    gpio_free(gpio);
    return ret;
}

static void __exit led_stop(void)
{
    device_destroy(cls, id);
    class_destroy(cls);
    cdev_del(&led);
    unregister_chrdev_region(id, 1);
    gpio_set_value_cansleep(gpio, 0);
    gpio_free(gpio);
}
module_init(led_start);
module_exit(led_stop);
MODULE_LICENSE("GPL");
