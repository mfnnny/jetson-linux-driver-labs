// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/of.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/string.h>
/* AP3216C datasheet, System Configuration and IR data LSB. */
#define MODE_REG 0x00
#define IR_LSB_REG 0x0a

#define AP3216C_NAME             "ap3216c"
#define AP3216C_RESET            0x04
#define AP3216C_ACTIVE           0x03
#define AP3216C_SAMPLE_SIZE      6

static struct class *ap3216c_class;

struct ap3216c_dev {
	struct i2c_client *client;
	struct mutex lock;
	bool present;
	struct cdev cdev;
	struct device device;
};

/* 每次 read 使用独立的样本，避免多个读取操作共用可变的数据字段。 */
struct ap3216c_sample {
	u16 ir;
	u16 als;
	u16 ps;
};

static int ap3216c_read_regs(struct ap3216c_dev *dev, u8 reg,
			     u8 *value, u16 len)
{
	struct i2c_client *client = dev->client;
	struct i2c_msg msgs[2] = {
		{
			.addr = client->addr,
			.flags = 0,
			.len = 1,
			.buf = &reg,
		},
		{
			.addr = client->addr,
			.flags = I2C_M_RD,
			.len = len,
			.buf = value,
		},
	};
	int ret;

	if (!value || !len)
		return -EINVAL;
	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret == ARRAY_SIZE(msgs))
		return 0;
	return ret < 0 ? ret : -EIO;
}

static int ap3216c_write_regs(struct ap3216c_dev *dev, u8 reg,
			      const u8 *values, u16 len)
{
	struct i2c_client *client = dev->client;
	u8 data[256];
	struct i2c_msg msg = {
		.addr = client->addr,
		.flags = 0,
		.len = len + 1,
		.buf = data,
	};
	int ret;

	if (!values || !len || len > sizeof(data) - 1)
		return -EINVAL;
	data[0] = reg;
	memcpy(data + 1, values, len);
	ret = i2c_transfer(client->adapter, &msg, 1);
	if (ret == 1)
		return 0;
	return ret < 0 ? ret : -EIO;
}

/* 返回值表示成功或错误，读出的数据通过 value 输出，避免混淆错误与数据。 */
static int ap3216c_read_reg(struct ap3216c_dev *dev, u8 reg, u8 *value)
{
	return ap3216c_read_regs(dev, reg, value, 1);
}

static int ap3216c_write_reg(struct ap3216c_dev *dev, u8 reg, u8 value)
{
	return ap3216c_write_regs(dev, reg, &value, 1);
}

/* 调用时必须持有互斥锁，或者设备尚未注册为可供用户访问的接口。 */
static int ap3216c_hw_init(struct ap3216c_dev *dev)
{
	u8 mode;
	int ret;

	ret = ap3216c_write_reg(dev, MODE_REG, AP3216C_RESET);
	if (ret)
		return ret;
	/* 数据手册要求复位后至少 10 ms 内不能发送命令。 */
	msleep(50);
	ret = ap3216c_write_reg(dev, MODE_REG, AP3216C_ACTIVE);
	if (ret)
		return ret;
	/* 默认 ALS + PS/IR 转换周期的典型值为 112.5 ms。 */
	msleep(200);
	ret = ap3216c_read_reg(dev, MODE_REG, &mode);
	if (ret)
		return ret;
	return (mode & 0x07) == AP3216C_ACTIVE ? 0 : -EIO;
}

static int ap3216c_readdata(struct ap3216c_dev *dev,
			     struct ap3216c_sample *sample)
{
	u8 raw[6];
	u8 mode;
	int i, ret;

	ret = ap3216c_read_reg(dev, MODE_REG, &mode);
	if (ret)
		return ret;
	if ((mode & 0x07) != AP3216C_ACTIVE)
		return -EIO;
	for (i = 0; i < ARRAY_SIZE(raw); i++) {
		ret = ap3216c_read_reg(dev, IR_LSB_REG + i, &raw[i]);
		if (ret)
			return ret;
	}
	if ((raw[0] & 0x80) || (raw[4] & 0x40) || (raw[5] & 0x40))
		return -EOVERFLOW;

	sample->ir = ((u16)raw[1] << 2) | (raw[0] & 0x03);
	sample->als = ((u16)raw[3] << 8) | raw[2];
	sample->ps = ((u16)(raw[5] & 0x3f) << 4) | (raw[4] & 0x0f);
	return 0;
}

static void ap3216c_device_release(struct device *device)
{
	struct ap3216c_dev *dev;

	dev = container_of(device, struct ap3216c_dev, device);
	kfree(dev);
}

static int ap3216c_open(struct inode *inode, struct file *filp)
{
	struct ap3216c_dev *dev;
	int ret;

	dev = container_of(inode->i_cdev, struct ap3216c_dev, cdev);
	get_device(&dev->device);
	mutex_lock(&dev->lock);
	if (!dev->present) {
		ret = -ENODEV;
	} else {
		ret = nonseekable_open(inode, filp);
		if (!ret)
			filp->private_data = dev;
	}
	mutex_unlock(&dev->lock);
	if (ret)
		put_device(&dev->device);
	return ret;
}

static ssize_t ap3216c_read(struct file *filp, char __user *buf,
			    size_t count, loff_t *offset)
{
	struct ap3216c_dev *dev = filp->private_data;
	struct ap3216c_sample sample;
	u8 output[AP3216C_SAMPLE_SIZE];
	int ret;

	if (!count)
		return 0;
	if (count < sizeof(output))
		return -EINVAL;
	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;
	if (!dev->present) {
		ret = -ENODEV;
		goto unlock;
	}

	ret = ap3216c_readdata(dev, &sample);
	if (ret)
		goto unlock;

	output[0] = sample.ir & 0xff;
	output[1] = sample.ir >> 8;
	output[2] = sample.als & 0xff;
	output[3] = sample.als >> 8;
	output[4] = sample.ps & 0xff;
	output[5] = sample.ps >> 8;
	ret = 0;
unlock:
	mutex_unlock(&dev->lock);
	if (ret)
		return ret;
	if (copy_to_user(buf, output, sizeof(output)))
		return -EFAULT;
	return sizeof(output);
}

static int ap3216c_release(struct inode *inode, struct file *filp)
{
	struct ap3216c_dev *dev = filp->private_data;

	put_device(&dev->device);
	return 0;
}

static const struct file_operations ap3216c_fops = {
	.owner = THIS_MODULE,
	.open = ap3216c_open,
	.read = ap3216c_read,
	.release = ap3216c_release,
	.llseek = no_llseek,
};

static void ap3216c_disconnect(struct ap3216c_dev *dev)
{
	int ret;

	mutex_lock(&dev->lock);
	dev->present = false;
	ret = ap3216c_write_reg(dev, MODE_REG, 0x00);
	if (ret)
		dev_warn(&dev->client->dev, "power down failed: %d\n", ret);
	dev->client = NULL;
	mutex_unlock(&dev->lock);
}

static int ap3216c_probe(struct i2c_client *client,
			 const struct i2c_device_id *id)
{
	struct ap3216c_dev *dev;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	if (client->flags & I2C_CLIENT_TEN)
		return -EOPNOTSUPP;

	dev = kzalloc(sizeof(*dev), GFP_KERNEL);
	if (!dev)
		return -ENOMEM;
	mutex_init(&dev->lock);
	dev->client = client;
	device_initialize(&dev->device);
	dev->device.release = ap3216c_device_release;
	dev->device.class = ap3216c_class;
	dev->device.parent = &client->dev;

	ret = dev_set_name(&dev->device, AP3216C_NAME);
	if (ret)
		goto put_device;
	ret = alloc_chrdev_region(&dev->device.devt, 0, 1, AP3216C_NAME);
	if (ret)
		goto put_device;
	ret = ap3216c_hw_init(dev);
	if (ret) {
		dev_err(&client->dev, "sensor initialization failed: %d\n", ret);
		goto stop_sensor;
	}

	cdev_init(&dev->cdev, &ap3216c_fops);
	dev->cdev.owner = THIS_MODULE;
	dev->present = true;
	i2c_set_clientdata(client, dev);
	ret = cdev_device_add(&dev->cdev, &dev->device);
	if (ret) {
		i2c_set_clientdata(client, NULL);

		goto stop_sensor;
	}
	dev_info(&client->dev, "/dev/%s ready, major=%u minor=%u\n",
		 AP3216C_NAME, MAJOR(dev->device.devt), MINOR(dev->device.devt));
	return 0;

stop_sensor:
	ap3216c_disconnect(dev);
	unregister_chrdev_region(dev->device.devt, 1);
put_device:
	put_device(&dev->device);
	return ret;
}

static int ap3216c_remove(struct i2c_client *client)
{
	struct ap3216c_dev *dev = i2c_get_clientdata(client);

	ap3216c_disconnect(dev);
	cdev_device_del(&dev->cdev, &dev->device);
	unregister_chrdev_region(dev->device.devt, 1);
	i2c_set_clientdata(client, NULL);
	put_device(&dev->device);
	dev_info(&client->dev, "device removed\n");
	return 0;
}

static const struct of_device_id ap3216c_of_match[] = {
	{ .compatible = "songziyu,ap3216c" },
	{ }
};
MODULE_DEVICE_TABLE(of, ap3216c_of_match);

static const struct i2c_device_id ap3216c_ids[] = {
	{ "ap3216c", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ap3216c_ids);

static struct i2c_driver ap3216c_driver = {
	.driver = {
		.name = "comprehensive_ap3216c",
		.of_match_table = ap3216c_of_match,
	},
	.probe = ap3216c_probe,
	.remove = ap3216c_remove,
	.id_table = ap3216c_ids,
};

static int __init ap3216c_init(void)
{
	int ret;

	ap3216c_class = class_create(THIS_MODULE, "ap3216c_class");
	if (IS_ERR(ap3216c_class))
		return PTR_ERR(ap3216c_class);
	ret = i2c_add_driver(&ap3216c_driver);
	if (ret)
		class_destroy(ap3216c_class);
	return ret;
}

static void __exit ap3216c_exit(void)
{
	i2c_del_driver(&ap3216c_driver);
	class_destroy(ap3216c_class);
}

module_init(ap3216c_init);
module_exit(ap3216c_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("AP3216C for Jetson Linux 5.15");
