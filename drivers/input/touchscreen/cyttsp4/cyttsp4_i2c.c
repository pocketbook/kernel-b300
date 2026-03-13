/*
 * cyttsp4_i2c.c
 * Cypress TrueTouch(TM) Standard Product V4 I2C Driver module.
 * For use with Cypress Txx4xx parts.
 * Supported parts include:
 * TMA4XX
 * TMA1036
 *
 * Copyright (C) 2012-2014 Cypress Semiconductor
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * version 2, and only version 2, as published by the
 * Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * Contact Cypress Semiconductor at www.cypress.com <ttdrivers@cypress.com>
 *
 */

#include "cyttsp4_regs.h"
#include <linux/i2c.h>
#include <linux/version.h>
#include "../../init-input.h"

#define CY_I2C_DATA_SIZE  (2 * 256)

struct ctp_config_info cyttsp4_config_info = {
	.input_type = CTP_TYPE,
	.name = NULL,
	.int_number = 0,
};

static u32 screen_max_x;
static u32 screen_max_y;
static u32 revert_x_flag;
static u32 revert_y_flag;
static u32 exchange_x_y_flag;

static __u32 twi_id;

extern void cy_tp_device_exit(void);
extern int cy_tp_device_init(void);
//add by ccz
//#define CYTTSP4_I2C_NAME "cyttsp4_i2c_adapter"

static int cyttsp4_i2c_read_block_data(struct device *dev, u16 addr,
	int length, void *values, int max_xfer)
{
	struct i2c_client *client = to_i2c_client(dev);
	int trans_len;
	u8 client_addr;
	u8 addr_lo;
	struct i2c_msg msgs[2];
	int rc = -EINVAL;

	while (length > 0) {
		client_addr = client->addr | ((addr >> 8) & 0x1);
		addr_lo = addr & 0xFF;
		trans_len = min(length, max_xfer);

		memset(msgs, 0, sizeof(msgs));
		msgs[0].addr = client_addr;
		msgs[0].flags = 0;
		msgs[0].len = 1;
		msgs[0].buf = &addr_lo;

		msgs[1].addr = client_addr;
		msgs[1].flags = I2C_M_RD;
		msgs[1].len = trans_len;
		msgs[1].buf = values;

		rc = i2c_transfer(client->adapter, msgs, 2);
		if (rc != 2)
			goto exit;

		length -= trans_len;
		values += trans_len;
		addr += trans_len;
	}

exit:
	return (rc < 0) ? rc : rc != ARRAY_SIZE(msgs) ? -EIO : 0;
}

static int cyttsp4_i2c_write_block_data(struct device *dev, u16 addr,
	u8 *wr_buf, int length, const void *values, int max_xfer)
{
	struct i2c_client *client = to_i2c_client(dev);
	u8 client_addr;
	u8 addr_lo;
	int trans_len;
	struct i2c_msg msg;
	int rc = -EINVAL;

	while (length > 0) {
		client_addr = client->addr | ((addr >> 8) & 0x1);
		addr_lo = addr & 0xFF;
		trans_len = min(length, max_xfer);

		memset(&msg, 0, sizeof(msg));
		msg.addr = client_addr;
		msg.flags = 0;
		msg.len = trans_len + 1;
		msg.buf = wr_buf;

		wr_buf[0] = addr_lo;
		memcpy(&wr_buf[1], values, trans_len);

		/* write data */
		rc = i2c_transfer(client->adapter, &msg, 1);
		if (rc != 1)
			goto exit;

		length -= trans_len;
		values += trans_len;
		addr += trans_len;
	}

exit:
	return (rc < 0) ? rc : rc != 1 ? -EIO : 0;
}

static int cyttsp4_i2c_write(struct device *dev, u16 addr, u8 *wr_buf,
	const void *buf, int size, int max_xfer)
{
	int rc;

	pm_runtime_get_noresume(dev);
	rc = cyttsp4_i2c_write_block_data(dev, addr, wr_buf, size, buf,
		max_xfer);
	pm_runtime_put_noidle(dev);

	return rc;
}

static int cyttsp4_i2c_read(struct device *dev, u16 addr, void *buf, int size,
	int max_xfer)
{
	int rc;

	pm_runtime_get_noresume(dev);
	rc = cyttsp4_i2c_read_block_data(dev, addr, size, buf, max_xfer);
	pm_runtime_put_noidle(dev);

	return rc;
}

static struct cyttsp4_bus_ops cyttsp4_i2c_bus_ops = {
	.write = cyttsp4_i2c_write,
	.read = cyttsp4_i2c_read,
};

#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
static struct of_device_id cyttsp4_i2c_of_match[] = {
	{ .compatible = "cy,cyttsp4_i2c_adapter", }, { }
};
MODULE_DEVICE_TABLE(of, cyttsp4_i2c_of_match);
#endif

static int cyttsp4_i2c_probe(struct i2c_client *client,
	const struct i2c_device_id *i2c_id)
{
	struct device *dev = &client->dev;
#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
	const struct of_device_id *match;
#endif
	int rc;
	printk("=====%s =====\n", __func__);
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		dev_err(dev, "I2C functionality not Supported\n");
			printk("I2C functionality not Supported\n");
		return -EIO;
	}
	printk("%s 0\n", __func__);

#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
	match = of_match_device(of_match_ptr(cyttsp4_i2c_of_match), dev);
	if (match) {
		rc = cyttsp4_devtree_create_and_get_pdata(dev);
		if (rc < 0)
			return rc;
	printk("%s 1\n", __func__);
	}
#endif

	rc = cyttsp4_probe(&cyttsp4_i2c_bus_ops, &client->dev, client->irq,
			CY_I2C_DATA_SIZE,&cyttsp4_config_info);

#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
	if (rc && match)
		cyttsp4_devtree_clean_pdata(dev);
#endif
	printk("%s 3\n", __func__);

	return rc;
}

static int cyttsp4_i2c_remove(struct i2c_client *client)
{
#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
	struct device *dev = &client->dev;
	const struct of_device_id *match;
#endif
	struct cyttsp4_core_data *cd = i2c_get_clientdata(client);

	cyttsp4_release(cd);

#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
	match = of_match_device(of_match_ptr(cyttsp4_i2c_of_match), dev);
	if (match)
		cyttsp4_devtree_clean_pdata(dev);
#endif

	return 0;
}

/**
 * ctp_print_info - sysconfig print function
 * return value:
 *
 */
static void ctp_print_info(struct ctp_config_info info, int debug_level)
{
#define pr_debug printk
#define DEBUG_INIT 1
	if (debug_level == DEBUG_INIT) {
		pr_debug("ccz info.ctp_used:%d\n", info.ctp_used);
		pr_debug("info.twi_id:%d\n", info.twi_id);
		pr_debug("info.screen_max_x:%d\n", info.screen_max_x);
		pr_debug("info.screen_max_y:%d\n", info.screen_max_y);
		pr_debug("info.revert_x_flag:%d\n", info.revert_x_flag);
		pr_debug("info.revert_y_flag:%d\n", info.revert_y_flag);
		pr_debug("info.exchange_x_y_flag:%d\n", info.exchange_x_y_flag);
		pr_debug("info.irq_gpio_number:%d\n", info.irq_gpio.gpio);
		pr_debug("info.wakeup_gpio_number:%d\n", info.wakeup_gpio.gpio);
	}
}

/**
 * ctp_wakeup - function
 *
 */
static int ctp_wakeup(int status, int ms)
{
	pr_debug("***CTP*** %s:status:%d, ms = %d\n", __func__, status, ms);
	if (status == 0) {
		if (ms == 0)
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 0);
		else {
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 0);
			msleep(ms);
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 1);
		}
	}
	if (status == 1) {
		if (ms == 0)
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 1);
		else {
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 1);
			msleep(ms);
			__gpio_set_value(cyttsp4_config_info.wakeup_gpio.gpio, 0);
		}
	}
	usleep_range(5000, 6000);

	return 0;
}

/**
 * ctp_detect - Device detection callback for automatic device creation
 * return value:
 *                    = 0; success;
 *                    < 0; err
 */
static int ctp_detect(struct i2c_client *client, struct i2c_board_info *info)
{
	struct i2c_adapter *adapter = client->adapter;
	int  i = 0;

	printk("%s\n", __func__);
	if (!i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		pr_info("======return=====\n");
		return -ENODEV;
	}
	printk("%s 1\n", __func__);
	if (twi_id == adapter->nr) {
		/*
		i2c_read_bytes(client, read_chip_value, 3);
		pr_debug("addr:0x%x,chip_id_value:0x%x\n",
					client->addr, read_chip_value[2]);
		*/
		printk("%s 2\n", __func__);
		strlcpy(info->type, CYTTSP4_I2C_NAME, I2C_NAME_SIZE);
		printk("%s: %s\n", __func__, info->type);
		return 0;
	} else
		return -ENODEV;
}


static const struct i2c_device_id cyttsp4_i2c_id[] = {
	{ CYTTSP4_I2C_NAME, 0, },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cyttsp4_i2c_id);

static const unsigned short normal_i2c[2] = {0x24, I2C_CLIENT_END};
static struct i2c_driver cyttsp4_i2c_driver = {
	.class = I2C_CLASS_HWMON,
	.driver = {
		.name = CYTTSP4_I2C_NAME,
		.owner = THIS_MODULE,
		.pm = &cyttsp4_pm_ops,
#ifdef CONFIG_TOUCHSCREEN_CYPRESS_CYTTSP4_DEVICETREE_SUPPORT
		.of_match_table = cyttsp4_i2c_of_match,
#endif
	},
	.detect         = ctp_detect,
	.probe = cyttsp4_i2c_probe,
	.remove = cyttsp4_i2c_remove,
	.id_table = cyttsp4_i2c_id,
	.address_list	= normal_i2c,
};

#if 0//(LINUX_VERSION_CODE >= KERNEL_VERSION(3, 3, 0))
module_i2c_driver(cyttsp4_i2c_driver);
#else
static int ctp_get_system_config(void)
{
	ctp_print_info(cyttsp4_config_info, DEBUG_INIT);
	twi_id = cyttsp4_config_info.twi_id;
	screen_max_x = cyttsp4_config_info.screen_max_x;
	screen_max_y = cyttsp4_config_info.screen_max_y;
	revert_x_flag = cyttsp4_config_info.revert_x_flag;
	revert_y_flag = cyttsp4_config_info.revert_y_flag;
	exchange_x_y_flag = cyttsp4_config_info.exchange_x_y_flag;
	if ((screen_max_x == 0) || (screen_max_y == 0)) {
		pr_err("%s:read config error!\n", __func__);
		return 0;
	}

	return 1;
}
static int __init cyttsp4_i2c_init(void)
{
	int ret = -1;

	printk("%s\n", __func__);
	pr_debug("********************2019*************************\n");
	if (!input_sensor_startup(&(cyttsp4_config_info.input_type))) {
		ret = input_sensor_init(&(cyttsp4_config_info.input_type));
		if (ret != 0) {
			pr_err("%s:ctp_ops.input_sensor_init err.\n", __func__);
			goto init_err;
		}
		input_set_power_enable(&(cyttsp4_config_info.input_type), 1);
	} else {
		pr_err("%s: input_ctp_startup err.\n", __func__);
		return 0;
	}
	if (cyttsp4_config_info.ctp_used == 0) {
		pr_info("*** ctp_used set to 0 !\n");
		pr_info("*** if use ctp, please put the sys_config.fex ctp_used set to 1.\n");
		ret = 0;
		goto init_err;
	}
	if (!ctp_get_system_config()) {
		pr_err("%s:read config fail!\n", __func__);
		goto init_err;
	}
	//ctp_wakeup(0, 2);
	ctp_wakeup(1, 0);//modify by ccz 2019.4.9
	int rc = i2c_add_driver(&cyttsp4_i2c_driver);
	if (rc)
		goto init_err;

	pr_info("%s: Cypress TTSP v4 I2C Driver (Built %s) rc=%d\n",
		 __func__, CY_DRIVER_DATE, rc);
	cy_tp_device_init();
	pr_debug("*********************************************\n");
	return rc;
init_err:
	input_set_power_enable(&(cyttsp4_config_info.input_type), 0);

	return ret;
}
module_init(cyttsp4_i2c_init);

static void __exit cyttsp4_i2c_exit(void)
{
	i2c_del_driver(&cyttsp4_i2c_driver);
	input_sensor_free(&(cyttsp4_config_info.input_type));
	input_set_power_enable(&(cyttsp4_config_info.input_type), 0);
	cy_tp_device_exit();
}
module_exit(cyttsp4_i2c_exit);
#endif

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cypress TrueTouch(R) Standard Product I2C driver");
MODULE_AUTHOR("Cypress Semiconductor <ttdrivers@cypress.com>");
