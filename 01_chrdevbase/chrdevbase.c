// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/device.h>
#include <linux/uaccess.h>

#define NAME "chrdevbase"
static int major;
static struct class *cls;
static const char greeting[] = "Hello from my kernel!\n";

static ssize_t lab_read(struct file *fp, char __user *dst, size_t n, loff_t *off)
{
    return simple_read_from_buffer(dst, n, off, greeting, sizeof(greeting) - 1);
}

/* Accept up to 100 bytes per write. Never log user-controlled payloads. */
static ssize_t lab_write(struct file *fp, const char __user *src, size_t n, loff_t *off)
{
    char msg[100];

    if (n > sizeof(msg))
        return -EMSGSIZE;
    if (copy_from_user(msg, src, n))
        return -EFAULT;
    pr_info(NAME ": received %zu bytes\n", n);
    return n;
}

static const struct file_operations ops = {
    .owner = THIS_MODULE, .read = lab_read, .write = lab_write,
};

static int __init lab_start(void)
{
    struct device *dev;
    int ret;

    major = register_chrdev(0, NAME, &ops);
    if (major < 0)
        return major;
    cls = class_create(THIS_MODULE, NAME);
    if (IS_ERR(cls)) {
        ret = PTR_ERR(cls);
        goto undo_major;
    }
    dev = device_create(cls, NULL, MKDEV(major, 0), NULL, NAME);
    if (!IS_ERR(dev))
        return 0;
    ret = PTR_ERR(dev);
    class_destroy(cls);
undo_major:
    unregister_chrdev(major, NAME);
    return ret;
}

static void __exit lab_stop(void)
{
    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, NAME);
}
module_init(lab_start);
module_exit(lab_stop);
MODULE_LICENSE("GPL");
