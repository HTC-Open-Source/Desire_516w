/******************************************************************************
 * Device driver for acc sensor SI-EN RPI1040 device.
 *
 * Copyright (c) 2012, SI-EN Corporation.
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or any later versions ion.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; Without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more details.
*******************************************************************************/

#include <linux/module.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/i2c.h>
#include <linux/fs.h>
#include <linux/errno.h>
#include <linux/device.h>
#include <linux/delay.h>
#include <linux/miscdevice.h>
#include <linux/platform_device.h>
#include <linux/gpio.h>
#include <linux/wakelock.h>
#include <linux/slab.h>
#include <linux/input.h>
#include <linux/input-polldev.h>
#include <linux/workqueue.h>
#include <linux/uaccess.h>
#include <linux/earlysuspend.h>
#include <linux/regulator/consumer.h>
#include <linux/of_gpio.h>

#undef DEBUG_RPI1040
//#define DEBUG_RPI1040
#ifdef DEBUG_RPI1040
#define rpi1040_dbgmsg(str, args...) printk("%s: " str, __func__, ##args)
#else
#define rpi1040_dbgmsg(str, args...)
#endif

#define RPI1040_SENSOR_NAME	"rpi1040"
#define RPI1040_ACC_SENSOR_NAME "accelerometer"

#define	G_MAX		16000	/** Maximum polled-device-reported g value */

struct rpi1040_data;

struct rpi1040_platform_data {
	int power_gpio;
	int d1_gpio;
	int d2_gpio;
};

/* driver data */
struct rpi1040_data {
	bool on;
	struct rpi1040_platform_data pdata;
	struct i2c_client *i2c_client;
	struct mutex lock;
	struct input_dev *acc_input_dev;
	struct input_polled_dev *poll_dev;
	ktime_t acc_poll_delay;
};

static unsigned int sensor_status = 0;

static int rpi1040_acc_enable(struct rpi1040_data *rpi1040)
{
	gpio_set_value(rpi1040->pdata.power_gpio, 1);
	msleep(1);
	sensor_status = 1;
	pr_info("%s done!\n",__func__);
	return 0;
}

static int rpi1040_acc_disable(struct rpi1040_data *rpi1040)
{
	gpio_set_value(rpi1040->pdata.power_gpio, 0);
	msleep(1);
	sensor_status = 0;
	pr_info("%s done!\n",__func__);
	return 0;
}

static ssize_t acc_poll_delay_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct rpi1040_data *rpi1040 = dev_get_drvdata(dev);
	return sprintf(buf, "%lld\n",
		       ktime_to_ns(rpi1040->acc_poll_delay));
}

static ssize_t acc_poll_delay_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t size)
{
	struct rpi1040_data *rpi1040 = dev_get_drvdata(dev);
	int64_t new_delay;
	int err;

	err = strict_strtoll(buf, 10, &new_delay);
	if (err < 0)
		return err;

	rpi1040_dbgmsg("new delay = %lldns, old delay = %lldns\n",
		      new_delay, ktime_to_ns(rpi1040->acc_poll_delay));
	mutex_lock(&rpi1040->lock);
	if (new_delay != ktime_to_ns(rpi1040->acc_poll_delay))
	{
		rpi1040->acc_poll_delay = ns_to_ktime(new_delay);
	}
	mutex_unlock(&rpi1040->lock);

	return size;
}

static ssize_t acc_enable_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", sensor_status);
}

static ssize_t acc_enable_store(struct device *dev,
				struct device_attribute *attr, const char *buf, size_t size)
{
	struct rpi1040_data *rpi1040 = dev_get_drvdata(dev);
	bool new_value = false;
	int ret = -EINVAL;

	if (sysfs_streq(buf, "1"))
		new_value = true;
	else if (sysfs_streq(buf, "0"))
		new_value = false;
	else {
		pr_err("%s: invalid value %d\n", __func__, *buf);
		return ret;
	}

	mutex_lock(&rpi1040->lock);
	if (new_value == true) {
		rpi1040_acc_enable(rpi1040);
	}else{
		rpi1040_acc_disable(rpi1040);
	}

	mutex_unlock(&rpi1040->lock);

	return ret;
}

static DEVICE_ATTR(enable, S_IRUGO | S_IWUSR | S_IWGRP,
			acc_enable_show, acc_enable_store);

static DEVICE_ATTR(poll_delay, S_IRUGO | S_IWUSR | S_IWGRP,
			acc_poll_delay_show, acc_poll_delay_store);

static struct attribute *acc_sysfs_attrs[] = {
	&dev_attr_enable.attr,
	&dev_attr_poll_delay.attr,
	NULL
};

static struct attribute_group acc_attribute_group = {
	.attrs = acc_sysfs_attrs,
};

static int rpi1040_hardware_init(struct rpi1040_data *rpi1040)
{
	rpi1040_dbgmsg("rpi1040 start\n");
	gpio_set_value(rpi1040->pdata.power_gpio, 0);
	msleep(1);

	return 0;
}

static int rpi1040_parse_dt(struct device *dev,
				struct rpi1040_platform_data *rpi1040_pdata)
{
	struct device_node *np = dev->of_node;
	int rc;

	rpi1040_pdata->power_gpio = of_get_named_gpio(np,"rpi,power-gpio", 0);
	rpi1040_dbgmsg("%s power_gpio=%d\n",__func__,rpi1040_pdata->power_gpio);

	if (gpio_is_valid(rpi1040_pdata->power_gpio)) {
		rc = gpio_request(rpi1040_pdata->power_gpio, "rpi1040_power_gpio");
		if (rc) {
			pr_err("%s:%d power gpio request failed!",__func__,__LINE__);
			return rc;
		}

		rc = gpio_direction_output(rpi1040_pdata->power_gpio, 0);
		if (rc) {
			pr_err("%s:%d power gpio direction setting failed!",__func__,__LINE__);
			return rc;
		}
	} else {
		pr_err("%s:%d power gpio is not valid!",__func__,__LINE__);
		rc = -EINVAL;
		return rc;
	}

	rpi1040_pdata->d1_gpio = of_get_named_gpio(np,"rpi,dir1-gpio", 0);
	rpi1040_dbgmsg("%s d1_gpio=%d\n",__func__,rpi1040_pdata->d1_gpio);

	if (gpio_is_valid(rpi1040_pdata->d1_gpio)) {
		rc = gpio_request(rpi1040_pdata->d1_gpio, "rpi1040_d1_gpio");
		if (rc) {
			pr_err("%s:%d d1 gpio request failed!",__func__,__LINE__);
			return rc;
		}

		rc = gpio_direction_input(rpi1040_pdata->d1_gpio);
		if (rc) {
			pr_err("%s:%d d1 gpio direction setting failed!",__func__,__LINE__);
			return rc;
		}
	} else {
		pr_err("%s:%d d1 gpio is not valid!",__func__,__LINE__);
		rc = -EINVAL;
		return rc;
	}

	rpi1040_pdata->d2_gpio = of_get_named_gpio(np,"rpi,dir2-gpio", 0);
	rpi1040_dbgmsg("%s d2_gpio=%d\n",__func__,rpi1040_pdata->d2_gpio);

	if (gpio_is_valid(rpi1040_pdata->d2_gpio)) {
		rc = gpio_request(rpi1040_pdata->d2_gpio, "rpi1040_d2_gpio");
		if (rc) {
			pr_err("%s:%d d2 gpio request failed!",__func__,__LINE__);
			return rc;
		}

		rc = gpio_direction_input(rpi1040_pdata->d2_gpio);
		if (rc) {
			pr_err("%s:%d d2 gpio direction setting failed!",__func__,__LINE__);
			return rc;
		}
	} else {
		pr_err("%s:%d d2 gpio is not valid!",__func__,__LINE__);
		rc = -EINVAL;
		return rc;
	}

	return 0;
}

static int rpi1040_acc_get_data(struct rpi1040_data *acc, int *xyz)
{
	int d1_value=0;
	int d2_value=0;
	int dir_value=0;
	static int x_value = 0;
	static int y_value = 0;
	static int z_value = 0;

	if(!sensor_status) return -1;
	d1_value = gpio_get_value(acc->pdata.d1_gpio);
	d2_value = gpio_get_value(acc->pdata.d2_gpio);
	dir_value = (d2_value << 1) | d1_value;
	rpi1040_dbgmsg("%s d1=%d d2=%d,dir=%d\n",__func__,d1_value,d2_value,dir_value);

	switch(dir_value){
		case 0://right
			x_value = ((x_value == -1002) ? -995 : -1002);
			y_value = 0;
			break;
		case 1://vertical
			x_value = 0;
			y_value = ((y_value == -972) ? -951 : -972);
			break;
		case 2://normal
			x_value = 0;
			y_value = ((y_value == 970) ? 950 : 970);
			break;
		case 3://left
			x_value = ((x_value == 1003) ? 996 : 1003);
			y_value = 0;
			break;
		default:
			x_value = 0;
			y_value = 0;
			break;
	}
	z_value = 512;

	xyz[0] = x_value;
	xyz[1] = y_value;
	xyz[2] = z_value;

	return 0;
}

static void rpi1040_poll(struct input_polled_dev *dev)
{
	int rc;
	int xyz[3] = { 0 };
	struct rpi1040_data *acc = dev->private;

	if(!sensor_status) return;
	rc = rpi1040_acc_get_data(acc, xyz);
	if (rc < 0)
		dev_err(&acc->i2c_client->dev, "get_acceleration_data failed\n");
	else{
		rpi1040_dbgmsg("%s x=%d y=%d z=%d\n", __func__,xyz[0],xyz[1],xyz[2]);
		input_report_abs(acc->acc_input_dev, ABS_X, xyz[0]);
		input_report_abs(acc->acc_input_dev, ABS_Y, xyz[1]);
		input_report_abs(acc->acc_input_dev, ABS_Z, xyz[2]);
		input_sync(acc->acc_input_dev);
	}
}

static void rpi1040_polled_input_open(struct input_polled_dev *dev)
{
	struct rpi1040_data *acc = dev->private;

	rpi1040_acc_enable(acc);
}

static void rpi1040_polled_input_close(struct input_polled_dev *dev)
{
	struct rpi1040_data *acc = dev->private;

	rpi1040_acc_disable(acc);
}

static void __devinit rpi1040_init_input_device(struct rpi1040_data *acc,
					      struct input_dev *input_dev)
{
	__set_bit(EV_ABS, input_dev->evbit);
	input_set_abs_params(input_dev, ABS_X, -G_MAX, G_MAX, 0, 0);
	input_set_abs_params(input_dev, ABS_Y, -G_MAX, G_MAX, 0, 0);
	input_set_abs_params(input_dev, ABS_Z, -G_MAX, G_MAX, 0, 0);


	input_dev->name = RPI1040_ACC_SENSOR_NAME;
	input_dev->id.bustype = BUS_I2C;
	input_dev->dev.parent = &acc->i2c_client->dev;
}

static int __devinit rpi1040_setup_polled_device(struct rpi1040_data *acc)
{
	int err;
	struct input_polled_dev *poll_dev;

	poll_dev = input_allocate_polled_device();
	if (!poll_dev) {
		dev_err(&acc->i2c_client->dev,
			"Failed to allocate polled device\n");
		return -ENOMEM;
	}

	acc->poll_dev = poll_dev;
	acc->acc_input_dev = poll_dev->input;

	poll_dev->private = acc;
	poll_dev->poll_interval_max = 500;
	poll_dev->poll_interval = 100;
	poll_dev->poll = rpi1040_poll;
	poll_dev->open = rpi1040_polled_input_open;
	poll_dev->close = rpi1040_polled_input_close;

	rpi1040_init_input_device(acc, poll_dev->input);

	err = input_register_polled_device(poll_dev);
	if (err) {
		dev_err(&acc->i2c_client->dev,
			"Unable to register polled device, err=%d\n", err);
		input_free_polled_device(poll_dev);
		return err;
	}

	return 0;
}

static int __devinit rpi1040_i2c_probe(struct i2c_client *client,
			    const struct i2c_device_id *id)
{
	int ret = -ENODEV;
	struct rpi1040_data *rpi1040;

	pr_err("%s:%d start\n",__func__,__LINE__);

	rpi1040 = kzalloc(sizeof(struct rpi1040_data), GFP_KERNEL);
	if (!rpi1040) {
		pr_err("%s: failed to alloc memory for module data\n",
		       __func__);
		return -ENOMEM;
	}

	rpi1040->i2c_client = client;
	i2c_set_clientdata(client, rpi1040);

	if(rpi1040_parse_dt(&client->dev, &rpi1040->pdata)){
		pr_err("RPI1040 parse dt failed!");
		goto err_hardware_init;
	}

	if (rpi1040_hardware_init(rpi1040)) {
		pr_err("RPI1040 hardware init failed!");
		goto err_hardware_init;
	}

	mutex_init(&rpi1040->lock);

	ret = rpi1040_setup_polled_device(rpi1040);
	if (ret){
		pr_err("RPI1040 setup poll input device failed!");
		goto err_input_register_device_acc;
	}

	ret = sysfs_create_group(&client->dev.kobj,
				 &acc_attribute_group);
	if (ret) {
		pr_err("%s: could not create sysfs group\n", __func__);
		goto err_sysfs_create_group_acc;
	}

	goto done;

	/* error, unwind it all */
err_sysfs_create_group_acc:
	sysfs_remove_group(&rpi1040->acc_input_dev->dev.kobj,
			   &acc_attribute_group);
err_input_register_device_acc:
	input_unregister_device(rpi1040->acc_input_dev);
	mutex_destroy(&rpi1040->lock);
err_hardware_init:
	rpi1040_acc_disable(rpi1040);
	kfree(rpi1040);
done:
	pr_info("%s:%d end\n",__func__,__LINE__);
	return ret;
}

static int __devexit rpi1040_i2c_remove(struct i2c_client *client)
{
	struct rpi1040_data *rpi1040 = i2c_get_clientdata(client);

	sysfs_remove_group(&rpi1040->acc_input_dev->dev.kobj,
			   &acc_attribute_group);
	input_unregister_device(rpi1040->acc_input_dev);
	rpi1040_acc_disable(rpi1040);
	mutex_destroy(&rpi1040->lock);
	kfree(rpi1040);
	return 0;
}

MODULE_DEVICE_TABLE(i2c, rpi1040_device_id);

static const struct i2c_device_id rpi1040_device_id[] = {
	{RPI1040_SENSOR_NAME, 0},
	{}
};

static struct of_device_id sn_match_table[] = {
	{ .compatible = "rpi,rpi1040", },
	{ },
}; 

static struct i2c_driver rpi1040_i2c_driver = {
	.driver = {
		.name = RPI1040_SENSOR_NAME,
		.owner = THIS_MODULE,
		.of_match_table = sn_match_table,
		},
	.probe = rpi1040_i2c_probe,
	.remove = __devexit_p(rpi1040_i2c_remove),
	.id_table = rpi1040_device_id,
};

static int __init rpi1040_init(void)
{
	return i2c_add_driver(&rpi1040_i2c_driver);
}

static void __exit rpi1040_exit(void)
{
	i2c_del_driver(&rpi1040_i2c_driver);
}

MODULE_AUTHOR("mecca_zhu@issi.com");
MODULE_DESCRIPTION("Proximity Sensor driver for rpi1040");
MODULE_LICENSE("GPL");

module_init(rpi1040_init);
module_exit(rpi1040_exit);

