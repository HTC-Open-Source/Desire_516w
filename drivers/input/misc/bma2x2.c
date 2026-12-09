/*  Date: 2011/4/8 11:00:00
 *  Revision: 2.5
 */

/*
 * This software program is licensed subject to the GNU General Public License
 * (GPL).Version 2,June 1991, available at http://www.fsf.org/copyleft/gpl.html

 * (C) Copyright 2011 Bosch Sensortec GmbH
 * All Rights Reserved
 */


/* file BMA250.c
   brief This file contains all function implementations for the BMA250 in linux

*/

#include <linux/module.h>
#include <linux/init.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/earlysuspend.h>
#include <asm/uaccess.h>
#include <linux/poll.h>
#include <mach/gpio.h>
#include <linux/irq.h>
#include <asm/atomic.h>
#include <mach/socinfo.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/input-polldev.h>
#include <linux/regulator/consumer.h>
#include	<linux/err.h>
#include	<linux/errno.h>
#include	<linux/fs.h>
#include <linux/input/bma2x2.h>
#ifdef CONFIG_OF
#include <linux/of_gpio.h>
#endif /* CONFIG_OF */

#define ACCEL_INPUT_DEV_NAME	"accelerometer"
#define DEVICE_NAME		"bma222e"

//#define BMA2X2_DEBUG
struct bma2x2acc{
	s16	x,
		y,
		z;
} ;

struct bma2x2_data {
	struct i2c_client *client;
	struct bma2x2_platform_data pdata;
	struct input_dev *input_dev;
	struct input_polled_dev *poll_dev;
	struct bma2x2acc value;
	struct mutex lock;
	//struct delayed_work work;
	//struct work_struct irq_work;
#ifdef CONFIG_HAS_EARLYSUSPEND
	struct early_suspend early_suspend;
#endif
	//int IRQ;
	atomic_t enabled;
	bool	power_enabled;
	struct regulator *vdd;
	struct regulator *vio;
};

static int bma2x2_smbus_read_byte(struct i2c_client *client,
		unsigned char reg_addr, unsigned char *data)
{
	s32 dummy;
	dummy = i2c_smbus_read_byte_data(client, reg_addr);
	if (dummy < 0)
		return -1;
	*data = dummy & 0x000000ff;

	return 0;
}

static int bma2x2_smbus_write_byte(struct i2c_client *client,
		unsigned char reg_addr, unsigned char *data)
{
	s32 dummy;

	dummy = i2c_smbus_write_byte_data(client, reg_addr, *data);
	if (dummy < 0)
		return -1;
	return 0;
}

static int bma2x2_smbus_read_byte_block(struct i2c_client *client,
		unsigned char reg_addr, unsigned char *data, unsigned char len)
{
	s32 dummy;
	dummy = i2c_smbus_read_i2c_block_data(client, reg_addr, len, data);
	if (dummy < 0)
		return -1;
	return 0;
}
static int bma2x2_get_mode(struct i2c_client *client, unsigned char *Mode)
{
	int comres = 0;
	unsigned char data1=0, data2=0;

	comres = bma2x2_smbus_read_byte(client, BMA2X2_MODE_CTRL_REG, &data1);
	comres = bma2x2_smbus_read_byte(client, BMA2X2_LOW_NOISE_CTRL_REG, &data2);

	data1  = (data1 & 0xE0) >> 5;
	data2  = (data2 & 0x40) >> 6;

	if ((data1 == 0x00) && (data2 == 0x00)) {
		*Mode  = BMA2X2_MODE_NORMAL;
	}else{
		if ((data1 == 0x02) && (data2 == 0x00)) {
			*Mode  = BMA2X2_MODE_LOWPOWER1;
		}else{
			if ((data1 == 0x04 || data1 == 0x06) && (data2 == 0x00)) {
					*Mode  = BMA2X2_MODE_SUSPEND;
			}else{
				if (((data1 & 0x01) == 0x01)) {
					*Mode  = BMA2X2_MODE_DEEP_SUSPEND;
				}else{
					if ((data1 == 0x02) && (data2 == 0x01)) {
						*Mode  = BMA2X2_MODE_LOWPOWER2;
					}else{
						if ((data1 == 0x04) && (data2 == 0x01)){
							*Mode  = BMA2X2_MODE_STANDBY;
						}else{
							*Mode = BMA2X2_MODE_DEEP_SUSPEND;
						}
					}
				}
			}
		}
	}

	return comres;

}


static int bma2x2_set_mode(struct i2c_client *client, unsigned char Mode)
{
	int comres = 0 ;
	unsigned char data1=0, data2=0;

	if (Mode < 6) {
		comres = bma2x2_smbus_read_byte(client, BMA2X2_MODE_CTRL_REG,
				&data1);
		comres = bma2x2_smbus_read_byte(client,
				BMA2X2_LOW_NOISE_CTRL_REG,
				&data2);
		switch (Mode) {
		case BMA2X2_MODE_NORMAL:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 0);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 0);
			break;
		case BMA2X2_MODE_LOWPOWER1:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 2);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 0);
			break;
		case BMA2X2_MODE_SUSPEND:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 4);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 0);
			break;
		case BMA2X2_MODE_DEEP_SUSPEND:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 1);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 1);
			break;
		case BMA2X2_MODE_LOWPOWER2:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 2);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 1);
			break;
		case BMA2X2_MODE_STANDBY:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_MODE_CTRL, 4);
			data2  = BMA2X2_SET_BITSLICE(data2,
					BMA2X2_LOW_POWER_MODE, 1);
			break;
		default:
			break;
		}
		mdelay(2);
		comres += bma2x2_smbus_write_byte(client, BMA2X2_MODE_CTRL_REG,
				&data1);
		comres += bma2x2_smbus_write_byte(client,
				BMA2X2_LOW_NOISE_CTRL_REG,
				&data2);
	} else {
		comres = -1 ;
	}

	return comres;
}


static int bma2x2_set_range(struct i2c_client *client, unsigned char Range)
{
	int comres = 0 ;
	unsigned char data1=0;

	if ((Range == 3) || (Range == 5) || (Range == 8) || (Range == 12)) {
		comres = bma2x2_smbus_read_byte(client, BMA2X2_RANGE_SEL_REG,
				&data1);
		switch (Range) {
		case BMA2X2_RANGE_2G:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_RANGE_SEL, 3);
			break;
		case BMA2X2_RANGE_4G:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_RANGE_SEL, 5);
			break;
		case BMA2X2_RANGE_8G:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_RANGE_SEL, 8);
			break;
		case BMA2X2_RANGE_16G:
			data1  = BMA2X2_SET_BITSLICE(data1,
					BMA2X2_RANGE_SEL, 12);
			break;
		default:
			break;
		}
		comres += bma2x2_smbus_write_byte(client, BMA2X2_RANGE_SEL_REG,
				&data1);
	} else {
		comres = -1 ;
	}

	return comres;
}

static int bma2x2_set_bandwidth(struct i2c_client *client, unsigned char BW)
{
	int comres = 0;
	unsigned char data=0;
	int Bandwidth = 0;

	if (BW > 7 && BW < 16) {
		switch (BW) {
		case BMA2X2_BW_7_81HZ:
			Bandwidth = BMA2X2_BW_7_81HZ;

			/*  7.81 Hz      64000 uS   */
			break;
		case BMA2X2_BW_15_63HZ:
			Bandwidth = BMA2X2_BW_15_63HZ;

			/*  15.63 Hz     32000 uS   */
			break;
		case BMA2X2_BW_31_25HZ:
			Bandwidth = BMA2X2_BW_31_25HZ;

			/*  31.25 Hz     16000 uS   */
			break;
		case BMA2X2_BW_62_50HZ:
			Bandwidth = BMA2X2_BW_62_50HZ;

			/*  62.50 Hz     8000 uS   */
			break;
		case BMA2X2_BW_125HZ:
			Bandwidth = BMA2X2_BW_125HZ;

			/*  125 Hz       4000 uS   */
			break;
		case BMA2X2_BW_250HZ:
			Bandwidth = BMA2X2_BW_250HZ;

			/*  250 Hz       2000 uS   */
			break;
		case BMA2X2_BW_500HZ:
			Bandwidth = BMA2X2_BW_500HZ;

			/*  500 Hz       1000 uS   */
			break;
		case BMA2X2_BW_1000HZ:
			Bandwidth = BMA2X2_BW_1000HZ;

			/*  1000 Hz      500 uS   */
			break;
		default:
			break;
		}
		comres = bma2x2_smbus_read_byte(client, BMA2X2_BANDWIDTH__REG,
				&data);
		data = BMA2X2_SET_BITSLICE(data, BMA2X2_BANDWIDTH, Bandwidth);
		comres += bma2x2_smbus_write_byte(client, BMA2X2_BANDWIDTH__REG,
				&data);
	} else {
		comres = -1 ;
	}

	return comres;
}


static int bma2x2_read_accel_xyz(struct i2c_client *client, struct bma2x2acc *acc)
{
	int comres=-1;
	unsigned char data[6];

	comres = bma2x2_smbus_read_byte_block(client,
			BMA2X2_ACC_X8_LSB__REG, data, 6);
	acc->x = BMA2X2_GET_BITSLICE(data[0], BMA2X2_ACC_X8_LSB)|
		(BMA2X2_GET_BITSLICE(data[1],
			BMA2X2_ACC_X_MSB)<<(BMA2X2_ACC_X8_LSB__LEN));
	acc->x = acc->x << (sizeof(short)*8-(BMA2X2_ACC_X8_LSB__LEN +
				BMA2X2_ACC_X_MSB__LEN));
	acc->x = acc->x >> (sizeof(short)*8-(BMA2X2_ACC_X8_LSB__LEN +
				BMA2X2_ACC_X_MSB__LEN));

	acc->y = BMA2X2_GET_BITSLICE(data[2], BMA2X2_ACC_Y8_LSB)|
		(BMA2X2_GET_BITSLICE(data[3],
			BMA2X2_ACC_Y_MSB)<<(BMA2X2_ACC_Y8_LSB__LEN
								));
	acc->y = acc->y << (sizeof(short)*8-(BMA2X2_ACC_Y8_LSB__LEN +
				BMA2X2_ACC_Y_MSB__LEN));
	acc->y = acc->y >> (sizeof(short)*8-(BMA2X2_ACC_Y8_LSB__LEN +
				BMA2X2_ACC_Y_MSB__LEN));
	acc->y = -acc->y;

	acc->z = BMA2X2_GET_BITSLICE(data[4], BMA2X2_ACC_Z8_LSB)|
		(BMA2X2_GET_BITSLICE(data[5],
			BMA2X2_ACC_Z_MSB)<<(BMA2X2_ACC_Z8_LSB__LEN));
	acc->z = acc->z << (sizeof(short)*8-(BMA2X2_ACC_Z8_LSB__LEN +
				BMA2X2_ACC_Z_MSB__LEN));
	acc->z = acc->z >> (sizeof(short)*8-(BMA2X2_ACC_Z8_LSB__LEN +
				BMA2X2_ACC_Z_MSB__LEN));

	#ifdef BMA2X2_DEBUG
	pr_info("%s:acc->x=%d,acc->y=%d,acc->z=%d,comres=%d\n", __func__,acc->x,acc->y,acc->z,comres);	
	#endif

	return comres;
}

static void bma2x2_report_values(struct bma2x2_data *acc, struct bma2x2acc *xyz)
{
	input_report_abs(acc->input_dev, ABS_X, xyz->x);
	input_report_abs(acc->input_dev, ABS_Y, xyz->y);
	input_report_abs(acc->input_dev, ABS_Z, xyz->z);
	input_sync(acc->input_dev);
}

static int bma2x2_power_on(struct bma2x2_data *data, bool on)
{
	int rc = 0;

	if (!on && data->power_enabled) {//pwroff		
		/*
		rc = regulator_disable(data->vdd);
		if (rc) {
			dev_err(&data->client->dev,
				"Regulator vdd disable failed rc=%d\n", rc);
			return rc;
		}

		rc = regulator_disable(data->vio);
		if (rc) {
			dev_err(&data->client->dev,
				"Regulator vio disable failed rc=%d\n", rc);
			regulator_enable(data->vdd);
		}
		*/
		data->power_enabled = false;
	} else if (on && !data->power_enabled) {///pwron
		rc = regulator_enable(data->vdd);
		if (rc) {
			dev_err(&data->client->dev,
				"Regulator vdd enable failed rc=%d\n", rc);
			return rc;
		}

		rc = regulator_enable(data->vio);
		if (rc) {
			dev_err(&data->client->dev,
				"Regulator vio enable failed rc=%d\n", rc);
			regulator_disable(data->vdd);
		}
		data->power_enabled = true;
	} else {
		dev_warn(&data->client->dev,
				"Power on=%d. enabled=%d\n",
				on, data->power_enabled);
	}

	return rc;
}

static int bma2x2_power_init(struct bma2x2_data *data, bool on)
{
	int rc;

	if (!on) {
		if (regulator_count_voltages(data->vdd) > 0)
			regulator_set_voltage(data->vdd, 0, KXTJ9_VDD_MAX_UV);

		regulator_put(data->vdd);

		if (regulator_count_voltages(data->vio) > 0)
			regulator_set_voltage(data->vio, 0, KXTJ9_VIO_MAX_UV);

		regulator_put(data->vio);
	} else {
		data->vdd = regulator_get(&data->client->dev, "vdd");
		if (IS_ERR(data->vdd)) {
			rc = PTR_ERR(data->vdd);
			dev_err(&data->client->dev,
				"Regulator get failed vdd rc=%d\n", rc);
			return rc;
		}

		if (regulator_count_voltages(data->vdd) > 0) {
			rc = regulator_set_voltage(data->vdd, KXTJ9_VDD_MIN_UV,
						   KXTJ9_VDD_MAX_UV);
			if (rc) {
				dev_err(&data->client->dev,
					"Regulator set failed vdd rc=%d\n",
					rc);
				goto reg_vdd_put;
			}
		}

		data->vio = regulator_get(&data->client->dev, "vio");
		if (IS_ERR(data->vio)) {
			rc = PTR_ERR(data->vio);
			dev_err(&data->client->dev,
				"Regulator get failed vio rc=%d\n", rc);
			goto reg_vdd_set;
		}

		if (regulator_count_voltages(data->vio) > 0) {
			rc = regulator_set_voltage(data->vio, KXTJ9_VIO_MIN_UV,
						   KXTJ9_VIO_MAX_UV);
			if (rc) {
				dev_err(&data->client->dev,
				"Regulator set failed vio rc=%d\n", rc);
				goto reg_vio_put;
			}
		}
	}

	return 0;

reg_vio_put:
	regulator_put(data->vio);
reg_vdd_set:
	if (regulator_count_voltages(data->vdd) > 0)
		regulator_set_voltage(data->vdd, 0, KXTJ9_VDD_MAX_UV);
reg_vdd_put:
	regulator_put(data->vdd);
	return rc;
}

static void bma2x2_device_power_off(struct bma2x2_data *acc)
{
	if (acc->pdata.power_off)
		acc->pdata.power_off();
	else
		bma2x2_power_on(acc, false);

	dev_dbg(&acc->client->dev, "soft power off complete.\n");
}

static int bma2x2_device_power_on(struct bma2x2_data *acc)
{
	int err = 0;
	
	if (acc->pdata.power_on) {
		err = acc->pdata.power_on();
	} else {
		err = bma2x2_power_on(acc, true);
		if (err) {
			dev_err(&acc->client->dev, "power on failed");
			goto err_exit;
		}
		msleep(20);
	}

err_exit:
	dev_dbg(&acc->client->dev, "soft power on complete err=%d.\n", err);
	return err;
}

static int bma2x2_enable(struct bma2x2_data *acc)
{
	int err;
	unsigned char mode;

	pr_info("%s,start\n",__func__);
	if (!atomic_cmpxchg(&acc->enabled, 0, 1)) {
		err = bma2x2_set_mode(acc->client, BMA2X2_MODE_NORMAL);	
		//double check
		if (bma2x2_get_mode(acc->client, &mode) >= 0){			
			if(BMA2X2_MODE_SUSPEND == mode){//first set failed
				err = bma2x2_set_mode(acc->client,BMA2X2_MODE_NORMAL);
			}		 
		}
		if (err < 0) {
			atomic_set(&acc->enabled, 0);
			return err;
		}
	}

	return 0;
}

static int bma2x2_disable(struct bma2x2_data *acc)
{
	pr_info("%s,start\n",__func__);
	if (atomic_cmpxchg(&acc->enabled, 1, 0)) {
		bma2x2_set_mode(acc->client, BMA2X2_MODE_SUSPEND);
	}

	return 0;
}

static ssize_t bma2x2_enable_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *acc = i2c_get_clientdata(client);
	int interval;

	interval = atomic_read(&acc->enabled);

	return snprintf(buf, 4, "%d\n", interval);
}

static ssize_t bma2x2_enable_store(struct device *dev,
					struct device_attribute *attr,
					const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *acc = i2c_get_clientdata(client);
	struct input_dev *input_dev = acc->input_dev;
	unsigned long data;
	int error;

	error = kstrtoul(buf, 10, &data);
	if (error)
		return error;
	mutex_lock(&input_dev->mutex);
	disable_irq(client->irq);

	if (data == 0)
		bma2x2_disable(acc);
	else if (data == 1)
		bma2x2_enable(acc);
	else {
		dev_err(&acc->client->dev,
			"Invalid value of input, input=%ld\n", data);
	}

	enable_irq(client->irq);
	mutex_unlock(&input_dev->mutex);

	return count;
}

static DEVICE_ATTR(enable, S_IRUGO|S_IWUSR|S_IWGRP|S_IWOTH,
			bma2x2_enable_show, bma2x2_enable_store);

/*
 * When IRQ mode is selected, we need to provide an interface to allow the user
 * to change the output data rate of the part.  For consistency, we are using
 * the set_poll method, which accepts a poll interval in milliseconds, and then
 * calls update_odr() while passing this value as an argument.  In IRQ mode, the
 * data outputs will not be read AT the requested poll interval, rather, the
 * lowest ODR that can support the requested interval.  The client application
 * will be responsible for retrieving data from the input node at the desired
 * interval.
 */

/* Returns currently selected poll interval (in ms) */
static ssize_t bma2x2_get_poll_delay(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *acc = i2c_get_clientdata(client);

	return sprintf(buf, "%d\n", acc->pdata.poll_interval);
}

/* Allow users to select a new poll interval (in ms) */
static ssize_t bma2x2_set_poll_delay(struct device *dev,
					struct device_attribute *attr,
					const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *acc = i2c_get_clientdata(client);
	struct input_dev *input_dev = acc->input_dev;
	unsigned int interval;
	int error;

	error = kstrtouint(buf, 10, &interval);
	if (error < 0)
		return error;

	/* Lock the device to prevent races with open/close (and itself) */
	mutex_lock(&input_dev->mutex);

	disable_irq(client->irq);

	/*
	 * Set current interval to the greater of the minimum interval or
	 * the requested interval
	 */
	acc->pdata.poll_interval = max((int)interval,acc->pdata.min_interval);

	enable_irq(client->irq);
	mutex_unlock(&input_dev->mutex);

	return count;
}

static DEVICE_ATTR(poll_delay, S_IRUGO|S_IWUSR|S_IWGRP|S_IWOTH,
			bma2x2_get_poll_delay, bma2x2_set_poll_delay);

static struct attribute *bma2x2_attributes[] = {
	&dev_attr_enable.attr,
	&dev_attr_poll_delay.attr,
	NULL
};

static struct attribute_group bma2x2_attribute_group = {
	.attrs = bma2x2_attributes
};

static void __devinit bma2x2_init_input_device(struct bma2x2_data *acc,
					      struct input_dev *input_dev)
{
	__set_bit(EV_ABS, input_dev->evbit);
	input_set_abs_params(input_dev, ABS_X, -G_MAX, G_MAX, 0, 0);
	input_set_abs_params(input_dev, ABS_Y, -G_MAX, G_MAX, 0, 0);
	input_set_abs_params(input_dev, ABS_Z, -G_MAX, G_MAX, 0, 0);


	input_dev->name = ACCEL_INPUT_DEV_NAME;
	input_dev->id.bustype = BUS_I2C;
	input_dev->dev.parent = &acc->client->dev;
}

static void bma2x2_poll(struct input_polled_dev *dev)
{
	int err;
	struct bma2x2_data *acc = dev->private;
	struct bma2x2acc xyz;

	mutex_lock(&acc->lock);
	err = bma2x2_read_accel_xyz(acc->client,&xyz);
	mutex_unlock(&acc->lock);

	if (err < 0){
		pr_info("%s get_acceleration_data failed\n",__func__);
	}else{
		mutex_lock(&acc->lock);
		bma2x2_report_values(acc, &xyz);
		mutex_unlock(&acc->lock);
		#ifdef BMA2X2_DEBUG
		pr_info("%s poll x=%d, y=%d, z=%d\n",__func__,xyz.x,xyz.y,xyz.z);
		#endif
	}
}

static void bma2x2_polled_input_open(struct input_polled_dev *dev)
{
	struct bma2x2_data *acc = dev->private;

	bma2x2_enable(acc);
}

static void bma2x2_polled_input_close(struct input_polled_dev *dev)
{
	struct bma2x2_data *acc = dev->private;

	bma2x2_disable(acc);
}

static int __devinit bma2x2_setup_polled_device(struct bma2x2_data *acc)
{
	int err;
	struct input_polled_dev *poll_dev;

	poll_dev = input_allocate_polled_device();
	if (!poll_dev) {
		dev_err(&acc->client->dev,
			"Failed to allocate polled device\n");
		return -ENOMEM;
	}

	acc->poll_dev = poll_dev;
	acc->input_dev = poll_dev->input;

	poll_dev->private = acc;
	poll_dev->poll_interval_max = 500;
	poll_dev->poll_interval = 50; //100;
	poll_dev->poll = bma2x2_poll;
	poll_dev->open = bma2x2_polled_input_open;
	poll_dev->close = bma2x2_polled_input_close;

	bma2x2_init_input_device(acc, poll_dev->input);

	err = input_register_polled_device(poll_dev);
	if (err) {
		dev_err(&acc->client->dev,
			"Unable to register polled device, err=%d\n", err);
		input_free_polled_device(poll_dev);
		return err;
	}

	return 0;
}

static void __devexit bma2x2_teardown_polled_device(struct bma2x2_data *acc)
{
	input_unregister_polled_device(acc->poll_dev);
	input_free_polled_device(acc->poll_dev);
}

#ifdef CONFIG_OF
static int bma2x2_parse_dt(struct device *dev,struct bma2x2_platform_data *bma2x2_pdata)
{
	struct device_node *np = dev->of_node;
	u32 temp_val;
	int rc;

	rc = of_property_read_u32(np, "bosch,min-interval", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read min-interval\n");
		return rc;
	} else {
		bma2x2_pdata->min_interval = temp_val;
	}

	rc = of_property_read_u32(np, "bosch,init-interval", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read init-interval\n");
		return rc;
	} else {
		bma2x2_pdata->poll_interval = temp_val;
	}

	return 0;
}
#else
static int bma2x2_parse_dt(struct device *dev,struct bma2x2_platform_data *bma2x2_pdata)
{
	return -ENODEV;
}
#endif /* !CONFIG_OF */

static int __devinit bma2x2_probe(struct i2c_client *client,
		const struct i2c_device_id *id)
{
	int err = 0;
	int chipid = 0;
	struct bma2x2_data *data=NULL;
	pr_info("%s:\n", __func__);

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		printk(KERN_INFO "i2c_check_functionality error\n");
		err = -ENXIO;
		goto exit;
	}
	
	data = kzalloc(sizeof(struct bma2x2_data), GFP_KERNEL);
	if (!data) {
		err = -ENOMEM;
		goto kfree_exit;
	}

	if (client->dev.of_node) {
		memset(&data->pdata, 0 , sizeof(data->pdata));
		err = bma2x2_parse_dt(&client->dev, &data->pdata);
		if (err) {
			dev_err(&client->dev,
				"Unable to parse platfrom data err=%d\n", err);
			goto kfree_exit;
		}
	} else {
		if (client->dev.platform_data)
			memcpy(&data->pdata, client->dev.platform_data, sizeof(data->pdata));
		else {
			dev_err(&client->dev,
				"platform data is NULL; exiting\n");
			goto kfree_exit;
		}
	}

	i2c_set_clientdata(client, data);
	data->power_enabled = false;
	data->client = client;
	mutex_init(&data->lock);
	bma2x2_set_bandwidth(client, BMA2X2_BW_SET);
	bma2x2_set_range(client, BMA2X2_RANGE_SET);

	atomic_set(&data->enabled, 0);

	err = bma2x2_power_init(data, true);
	if (err < 0) {
		dev_err(&client->dev, "power init failed! err=%d", err);
		goto kfree_exit;
	}
	err = bma2x2_device_power_on(data);
	if (err < 0) {
		dev_err(&client->dev, "power on failed! err=%d\n", err);
		goto err_power_deinit;
	}

	chipid = i2c_smbus_read_word_data(client, BMA2X2_CHIP_ID_REG);
	pr_info("%s: chipid=%x\n", __func__,chipid);
	if((chipid&0x00FF) != BMA2x2E_CHIP_ID) {
		err = -ENXIO;
		goto err_power_off;
	}

	err = sysfs_create_group(&client->dev.kobj, &bma2x2_attribute_group);
	if (err) {
		dev_err(&client->dev, "sysfs create failed: %d\n", err);
		goto err_destroy_input;
	}
	err = bma2x2_setup_polled_device(data);
	if (err)
		goto err_destroy_input;

	bma2x2_disable(data);

	return 0;

err_destroy_input:
	input_unregister_device(data->input_dev);
err_power_off:
	bma2x2_device_power_off(data);
err_power_deinit:
	bma2x2_power_init(data, false);
kfree_exit:
	kfree(data);

exit:
	return err;
	
}

static int  bma2x2_remove(struct i2c_client *client)
{
	struct bma2x2_data *data = i2c_get_clientdata(client);

	bma2x2_disable(data);	
	bma2x2_device_power_off(data);
	bma2x2_power_init(data, false);
	sysfs_remove_group(&client->dev.kobj, &bma2x2_attribute_group);
	input_unregister_device(data->input_dev);

	kfree(data);
	return 0;
}

#ifdef CONFIG_PM
static int bma2x2_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *data = i2c_get_clientdata(client);
	struct input_dev *input_dev = data->input_dev;

	mutex_lock(&data->lock);
	if (input_dev->users)
		bma2x2_disable(data);
	mutex_unlock(&data->lock);

	return 0;
}

static int bma2x2_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct bma2x2_data *data = i2c_get_clientdata(client);
	struct input_dev *input_dev = data->input_dev;

	mutex_lock(&data->lock);
	if (input_dev->users)
		bma2x2_enable(data);
	mutex_unlock(&data->lock);

	return 0;
}

#else

#define bma2x2_suspend		NULL
#define bma2x2_resume		NULL

#endif /* CONFIG_PM */

static SIMPLE_DEV_PM_OPS(bma2x2_pm_ops, bma2x2_suspend, bma2x2_resume);

static const struct i2c_device_id bma2x2_id[] = {
	{ DEVICE_NAME, 0 },
	{ },
};

static struct of_device_id bma2x2_match_table[] = {
	{ .compatible = "bosch,bma2x2", },
	{ },
};


MODULE_DEVICE_TABLE(i2c, bma2x2_id);

static struct i2c_driver bma2x2_driver = {
	.driver = {
		.name	= DEVICE_NAME,
		.owner	= THIS_MODULE,
		.of_match_table = bma2x2_match_table,
		.pm	= &bma2x2_pm_ops,
	},
	.probe		= bma2x2_probe,
	.remove		= __devexit_p(bma2x2_remove),
	.id_table	= bma2x2_id,
};

module_i2c_driver(bma2x2_driver);

MODULE_AUTHOR("Albert Zhang <xu.zhang@bosch-sensortec.com>");
MODULE_DESCRIPTION("bma2x2 driver");
MODULE_LICENSE("GPL");

