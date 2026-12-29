// SPDX-License-Identifier: GPL-2.0-only
/*
 * CM3217 ambient light sensor
 *
 * The chip has no registers. It answers at two I2C addresses, which take one
 * command byte each. Reading one byte from each gives the last measurement:
 *
 *	address		write		read
 *	0x10		command 1	upper 8 bits
 *	0x11		command 2	lower 8 bits
 *
 * The commands and the resolution are from NVIDIA's cm3217.c and nvs_cm3217.c,
 * Copyright (c) 2013-2016, NVIDIA CORPORATION.
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/cleanup.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/i2c.h>
#include <linux/ktime.h>
#include <linux/lockdep.h>
#include <linux/math64.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm.h>
#include <linux/property.h>
#include <linux/regulator/consumer.h>
#include <linux/units.h>

#include <linux/iio/iio.h>

#define CM3217_CMD1_SHUTDOWN	BIT(0)
#define CM3217_CMD1_WORD_MODE	BIT(1)
#define CM3217_CMD1_IT_T	GENMASK(3, 2)	/* 1/2, 1, 2 or 4 times FD_IT */
#define CM3217_CMD1_RESERVED	BIT(5)		/* has to be 1 */
#define CM3217_CMD1_DEFAULT	(CM3217_CMD1_RESERVED | CM3217_CMD1_WORD_MODE)

#define CM3217_CMD2_FD_IT	GENMASK(7, 5)

/* One step is 60 lux divided by the integration time in ms */
#define CM3217_LUX_US_PER_STEP	(60 * USEC_PER_MSEC)

#define CM3217_POWER_ON_MS	10

/* Integration times in seconds and us, as in the _available attribute */
static const int cm3217_int_times[][2] = {
	{ 0, 33000 }, { 0, 66000 }, { 0, 80000 }, { 0, 100000 }, { 0, 130000 },
	{ 0, 200000 }, { 0, 266000 }, { 0, 400000 }, { 0, 800000 },
};

static const struct {
	u8 it_t;
	u8 fd_it;
} cm3217_int_time_bits[] = {
	{ 0, 7 }, { 1, 7 }, { 1, 6 }, { 1, 5 }, { 1, 4 }, { 1, 3 }, { 1, 2 },
	{ 1, 1 }, { 1, 0 },
};
static_assert(ARRAY_SIZE(cm3217_int_time_bits) == ARRAY_SIZE(cm3217_int_times));

#define CM3217_INT_TIME_DEFAULT	7	/* 400 ms */
#define CM3217_INT_TIME_MAX_US	800000

struct cm3217 {
	struct i2c_client *client;
	/* Protects the fields below and keeps commands and reads apart */
	struct mutex lock;
	unsigned int int_time;	/* index into the tables above */
	u32 cover_gain;
	ktime_t valid;		/* first measurement with the current settings */
};

static int cm3217_transfer(struct cm3217 *cm, u16 flags, u8 *first, u8 *second)
{
	struct i2c_client *client = cm->client;
	struct i2c_msg msgs[] = {
		{ .addr = client->addr, .flags = flags, .len = 1, .buf = first },
		{ .addr = client->addr + 1, .flags = flags, .len = 1, .buf = second },
	};
	int ret;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		return ret;

	return ret == ARRAY_SIZE(msgs) ? 0 : -EIO;
}

static int cm3217_start(struct cm3217 *cm, unsigned int int_time)
{
	u8 cmd1 = CM3217_CMD1_DEFAULT |
		  FIELD_PREP(CM3217_CMD1_IT_T, cm3217_int_time_bits[int_time].it_t);
	u8 cmd2 = FIELD_PREP(CM3217_CMD2_FD_IT, cm3217_int_time_bits[int_time].fd_it);
	int ret;

	lockdep_assert_held(&cm->lock);

	ret = cm3217_transfer(cm, 0, &cmd1, &cmd2);
	if (ret)
		return ret;

	cm->int_time = int_time;
	/* The running measurement ends first, with up to the longest time */
	cm->valid = ktime_add_us(ktime_get(), CM3217_INT_TIME_MAX_US +
				 cm3217_int_times[int_time][1]);

	return 0;
}

static int cm3217_stop(struct cm3217 *cm)
{
	u8 cmd1 = CM3217_CMD1_DEFAULT | CM3217_CMD1_SHUTDOWN;
	u8 cmd2 = 0;

	return cm3217_transfer(cm, 0, &cmd1, &cmd2);
}

static int cm3217_read(struct cm3217 *cm, int *val)
{
	u8 msb, lsb;
	s64 wait;
	int ret;

	guard(mutex)(&cm->lock);

	wait = ktime_us_delta(cm->valid, ktime_get());
	if (wait > 0 && msleep_interruptible(DIV_ROUND_UP((u32)wait, USEC_PER_MSEC)))
		return -ERESTARTSYS;

	ret = cm3217_transfer(cm, I2C_M_RD, &msb, &lsb);
	if (ret)
		return ret;

	*val = msb << 8 | lsb;

	return 0;
}

static int cm3217_read_raw(struct iio_dev *indio_dev,
			   struct iio_chan_spec const *chan,
			   int *val, int *val2, long mask)
{
	struct cm3217 *cm = iio_priv(indio_dev);
	u32 rem;
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ret = cm3217_read(cm, val);
		return ret ?: IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		scoped_guard(mutex, &cm->lock)
			ret = cm3217_int_times[cm->int_time][1];
		*val = div_u64_rem(div_u64((u64)CM3217_LUX_US_PER_STEP * NANO *
					   cm->cover_gain, ret), NANO, &rem);
		*val2 = rem;
		return IIO_VAL_INT_PLUS_NANO;
	case IIO_CHAN_INFO_INT_TIME:
		scoped_guard(mutex, &cm->lock)
			*val2 = cm3217_int_times[cm->int_time][1];
		*val = 0;
		return IIO_VAL_INT_PLUS_MICRO;
	default:
		return -EINVAL;
	}
}

static int cm3217_read_avail(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     const int **vals, int *type, int *length, long mask)
{
	if (mask != IIO_CHAN_INFO_INT_TIME)
		return -EINVAL;

	*vals = (const int *)cm3217_int_times;
	*type = IIO_VAL_INT_PLUS_MICRO;
	*length = 2 * ARRAY_SIZE(cm3217_int_times);

	return IIO_AVAIL_LIST;
}

static int cm3217_write_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int val, int val2, long mask)
{
	struct cm3217 *cm = iio_priv(indio_dev);
	unsigned int i;

	if (mask != IIO_CHAN_INFO_INT_TIME || val)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(cm3217_int_times); i++) {
		if (cm3217_int_times[i][1] != val2)
			continue;

		guard(mutex)(&cm->lock);
		return cm3217_start(cm, i);
	}

	return -EINVAL;
}

static const struct iio_info cm3217_info = {
	.read_raw = cm3217_read_raw,
	.read_avail = cm3217_read_avail,
	.write_raw = cm3217_write_raw,
};

static const struct iio_chan_spec cm3217_channels[] = {
	{
		.type = IIO_LIGHT,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) |
				      BIT(IIO_CHAN_INFO_SCALE) |
				      BIT(IIO_CHAN_INFO_INT_TIME),
		.info_mask_separate_available = BIT(IIO_CHAN_INFO_INT_TIME),
	},
};

static void cm3217_stop_action(void *data)
{
	cm3217_stop(data);
}

static int cm3217_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct i2c_client *second;
	struct iio_dev *indio_dev;
	struct cm3217 *cm;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*cm));
	if (!indio_dev)
		return -ENOMEM;

	cm = iio_priv(indio_dev);
	cm->client = client;
	i2c_set_clientdata(client, indio_dev);

	cm->cover_gain = 1;
	device_property_read_u32(dev, "capella,cover-comp-gain", &cm->cover_gain);
	if (!cm->cover_gain || cm->cover_gain > 1000)
		return dev_err_probe(dev, -EINVAL, "invalid cover gain %u\n",
				     cm->cover_gain);

	ret = devm_mutex_init(dev, &cm->lock);
	if (ret)
		return ret;

	/* Only keeps the address from being used by others */
	second = devm_i2c_new_dummy_device(dev, client->adapter, client->addr + 1);
	if (IS_ERR(second))
		return dev_err_probe(dev, PTR_ERR(second),
				     "cannot use address 0x%02x\n", client->addr + 1);

	ret = devm_regulator_get_enable(dev, "vdd");
	if (ret)
		return dev_err_probe(dev, ret, "cannot enable vdd\n");

	msleep(CM3217_POWER_ON_MS);

	scoped_guard(mutex, &cm->lock)
		ret = cm3217_start(cm, CM3217_INT_TIME_DEFAULT);
	if (ret)
		return dev_err_probe(dev, ret, "cannot start\n");

	ret = devm_add_action_or_reset(dev, cm3217_stop_action, cm);
	if (ret)
		return ret;

	indio_dev->name = "cm3217";
	indio_dev->info = &cm3217_info;
	indio_dev->channels = cm3217_channels;
	indio_dev->num_channels = ARRAY_SIZE(cm3217_channels);
	indio_dev->modes = INDIO_DIRECT_MODE;

	return devm_iio_device_register(dev, indio_dev);
}

static int cm3217_suspend(struct device *dev)
{
	struct cm3217 *cm = iio_priv(dev_get_drvdata(dev));

	guard(mutex)(&cm->lock);
	return cm3217_stop(cm);
}

static int cm3217_resume(struct device *dev)
{
	struct cm3217 *cm = iio_priv(dev_get_drvdata(dev));

	guard(mutex)(&cm->lock);
	return cm3217_start(cm, cm->int_time);
}

static DEFINE_SIMPLE_DEV_PM_OPS(cm3217_pm_ops, cm3217_suspend, cm3217_resume);

static const struct i2c_device_id cm3217_id[] = {
	{ .name = "cm3217" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cm3217_id);

static const struct of_device_id cm3217_of_match[] = {
	{ .compatible = "capella,cm3217" },
	{ }
};
MODULE_DEVICE_TABLE(of, cm3217_of_match);

static struct i2c_driver cm3217_driver = {
	.driver = {
		.name = "cm3217",
		.of_match_table = cm3217_of_match,
		.pm = pm_sleep_ptr(&cm3217_pm_ops),
	},
	.probe = cm3217_probe,
	.id_table = cm3217_id,
};
module_i2c_driver(cm3217_driver);

MODULE_DESCRIPTION("CM3217 ambient light sensor driver");
MODULE_LICENSE("GPL");
