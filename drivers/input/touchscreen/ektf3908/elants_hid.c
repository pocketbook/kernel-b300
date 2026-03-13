/*
 * Elan Microelectronics touch panels with I2C interface
 *
 * Copyright (C) 2014 Elan Microelectronics Corporation.
 * Scott Liu <scott.liu@emc.com.tw>
 *
 * This code is partly based on hid-multitouch.c:
 *
 *  Copyright (c) 2010-2012 Stephane Chatty <chatty@enac.fr>
 *  Copyright (c) 2010-2012 Benjamin Tissoires <benjamin.tissoires@gmail.com>
 *  Copyright (c) 2010-2012 Ecole Nationale de l'Aviation Civile, France
 *
 *
 * This code is partly based on i2c-hid.c:
 *
 * Copyright (c) 2012 Benjamin Tissoires <benjamin.tissoires@gmail.com>
 * Copyright (c) 2012 Ecole Nationale de l'Aviation Civile, France
 * Copyright (c) 2012 Red Hat, Inc
 */

/*
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 */

#include <linux/module.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/platform_device.h>
#include <linux/async.h>
#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/uaccess.h>
#include <linux/buffer_head.h>
#include <linux/slab.h>
#include <linux/firmware.h>
#include <linux/input/mt.h>
#include <linux/acpi.h>
#include <linux/of.h>
#include <asm/unaligned.h>
#include <linux/miscdevice.h>  //for misc_register
#include <linux/gpio.h>
#include <linux/of_gpio.h>	//for of_get_named_gpio_flags()
#include <linux/suspend.h>
#include <linux/gpio/consumer.h>
#include <linux/regulator/consumer.h>
#include <asm/unaligned.h>
#include <linux/suspend.h>

#define ELAN_DEBUG

#undef INFO
#undef ERR
#undef DBG

#define INFO(s...) printk("[elan]  " s)
#define ERR(s...) printk("[elan]! " s)
#ifdef ELAN_DEBUG
#define DBG(s...) printk("[elan]. " s)
#else
#define DBG(s...)
#endif

/* Device, Driver information */
#define DEVICE_NAME	"elan_ktf"
#define DRV_VERSION	"0.0.7"

#define DEVICE_I2C_ID   0
#define DEVICE_I2C_ADDR 0x10

#define ELAN_HID_I2C	/* for ELAN HID over I2C Protocol */

//#define AUTO_UPDATE

/* Convert from rows or columns into resolution */
#define ELAN_TS_RESOLUTION(n, m)   (((n) - 1) * (m))

#define REVERT_X   1
#define REVERT_Y   0

/* FW header data */
#ifdef ELAN_HID_I2C
#define HEADER_SIZE		67
#else
#define HEADER_SIZE		4
#endif
#define FW_HDR_TYPE		0
#define FW_HDR_COUNT		1
#define FW_HDR_LENGTH		2

/* Buffer mode Queue Header information */
#define QUEUE_HEADER_SINGLE	0x62
#define QUEUE_HEADER_NORMAL	0X63
#define QUEUE_HEADER_WAIT	0x64

/* Command header definition */
#define CMD_HEADER_WRITE	0x54
#define CMD_HEADER_READ		0x53
#define CMD_HEADER_6B_READ	0x5B
#define CMD_HEADER_RESP		0x52
#define CMD_HEADER_6B_RESP	0x9B
#define CMD_HEADER_HELLO	0x55
#define CMD_HEADER_REK		0x66
#define CMD_HEADER_ROM_READ	0x96
#ifdef ELAN_HID_I2C
#define CMD_HEADER_HID_I2C	0x43
#endif

#define	ELAN_REMARK_ID_OF_NON_REMARK_IC     0xFFFF

/* FW position data */
#ifdef ELAN_HID_I2C
#define PACKET_SIZE		67
#else 
#define PACKET_SIZE		55
#endif

#define MAX_CONTACT_NUM		10
#define FW_POS_HEADER		0
#define FW_POS_STATE		1
#define FW_POS_TOTAL		2
#define FW_POS_XY		3
#define FW_POS_CHECKSUM		34
#define FW_POS_WIDTH		35
#define FW_POS_PRESSURE		45

#define HID_I2C_FINGER_HEADER	0x3F
#define HID_I2C_PEN_HEADER		0x13	//0x0D  //0x22
#define HEADER_REPORT_10_FINGER	0x62
#define RSP_LEN               2

/* Header (4 bytes) plus 3 fill 10-finger packets */
#define MAX_PACKET_SIZE		169

#define BOOT_TIME_DELAY_MS	50

/* FW read command, 0x53 0x?? 0x0, 0x01 */
#define E_ELAN_INFO_FW_VER	0x00
#define E_ELAN_INFO_BC_VER	0x10
#define E_ELAN_INFO_TEST_VER	0xE0
#define E_ELAN_INFO_FW_ID	0xF0
#define E_INFO_OSR		0xD6
#define E_INFO_PHY_SCAN		0xD7
#define E_INFO_PHY_DRIVER	0xD8

#define MAX_RETRIES		3
#define MAX_FW_UPDATE_RETRIES	30

#define ELAN_FW_PAGESIZE	132
#define ACK_Fail 0x00
#define ACK_OK   0xAA
#define ACK_REWRITE 0x55
/* calibration timeout definition */
#define ELAN_CALI_TIMEOUT_MSEC	12000

#define ELAN_POWERON_DELAY_USEC	500
#ifdef ELAN_HID_I2C
#define ELAN_RESET_DELAY_MSEC	300
#else
#define ELAN_RESET_DELAY_MSEC	20
#endif

#define ELAN_EVENT_PROCESSING_TIMEOUT 250

#ifdef ELAN_HID_I2C
        const u8 set_sleep_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x54, 0x50, 0x00, 0x01 };
        const u8 set_active_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x54, 0x58, 0x00, 0x01 };
	const u8 soft_rst_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x77, 0x77, 0x77, 0x77 };
#else
        const u8 set_sleep_cmd[] = { 0x54, 0x50, 0x00, 0x01 };
        const u8 set_active_cmd[] = { 0x54, 0x58, 0x00, 0x01 };
	const u8 soft_rst_cmd[] = { 0x77, 0x77, 0x77, 0x77 };
#endif

enum elants_state {
	ELAN_STATE_NORMAL,
	ELAN_WAIT_QUEUE_HEADER,
	ELAN_WAIT_RECALIBRATION,
};

enum elants_iap_mode {
	ELAN_IAP_OPERATIONAL,
	ELAN_IAP_RECOVERY,
};

enum {
	ELAN_ACTIVE,
	ELAN_SUSPENDED,
	ELAN_SUSPENDED_IRQ
};

/* struct elants_data - represents state of Elan touchscreen device */
struct elants_data {
	struct i2c_client *client;
	struct input_dev *input;

	struct regulator *vcc33;
	int reset_gpio;
	int intr_gpio;

	u16 fw_version;
	u8 test_version;
	u8 solution_version;
	u8 bc_version;
	u8 iap_version;
	u16 hw_version;
	unsigned int x_res;	/* resolution in units/mm */
	unsigned int y_res;
	unsigned int x_max;
	unsigned int y_max;
	unsigned int cols;
	unsigned int rows;

	unsigned int screen_x_max;
	unsigned int screen_y_max;

	enum elants_state state;
	enum elants_iap_mode iap_mode;
	int suspend_state;

	/* Guards against concurrent access to the device via sysfs */
	struct mutex sysfs_mutex;
	struct mutex irq_mutex;

	u8 cmd_resp[HEADER_SIZE];
	struct completion cmd_done;

#ifdef ELAN_HID_I2C
	u8 buf[PACKET_SIZE*2];
#else
	u8 buf[MAX_PACKET_SIZE];
#endif

	bool powered_on;
	bool tp_enabled;
	bool irq_enabled;
	/*for irq bottom half*/
	struct workqueue_struct *elan_wq;
	struct delayed_work ts_work;
	struct work_struct reinit_work;
	struct delayed_work ts_up_work;
};

static struct elants_data *private_ts;

extern int  enable_gpio_wakeup_src(int para);
extern int  disable_gpio_wakeup_src(int para);

extern void set_suspend_lock(int ms);

extern int register_touchpower_callback(int (*touch_enable_cb)(void *data, bool onOff), int (*touch_state_cb)(void *data), void *touch_context);

static void elan_reinit_work_func(struct work_struct *work);

/* ------------------ pb common --------------- */

static int xmax=0, ymax=0, xrevert=0, yrevert=0, xyswap=0;

static void convert_xy(struct elants_data *ts, uint16_t *x, uint16_t *y)
{
	if (xyswap) { uint16_t tmp=*x; *x=*y; *y=tmp; }
	if (xmax) *x = ((*x) * xmax) / ts->x_max;
	if (ymax) *y = ((*y) * ymax) / ts->y_max;
	if (xrevert) *x = (xmax ? xmax : ts->x_max) - *x;
	if (yrevert) *y = (ymax ? ymax : ts->y_max) - *y;
}

#define RESET_ACTIVE_LEVEL 1

static void elan_power_on(void)
{
	if (private_ts->powered_on) return;

	INFO("power on\n");
	gpio_direction_output(private_ts->reset_gpio, RESET_ACTIVE_LEVEL); // LOW

	if (regulator_enable(private_ts->vcc33) != 0) {
		ERR("failed to enable vcc33 regulator\n");
	}

	/*
	 * We need to wait a bit after powering on controller before
	 * we are allowed to release reset GPIO.
	 */
	msleep(2);
	gpio_direction_output(private_ts->reset_gpio, !RESET_ACTIVE_LEVEL); // HIGH
	msleep(ELAN_RESET_DELAY_MSEC);
        enable_gpio_wakeup_src(private_ts->intr_gpio);

	private_ts->powered_on = true;
}

static void elan_power_off(void)
{
	if (! private_ts->powered_on) return;

	INFO("power off\n");
	cancel_delayed_work_sync(&private_ts->ts_work);
        disable_gpio_wakeup_src(private_ts->intr_gpio);
	gpio_set_value_cansleep(private_ts->reset_gpio, RESET_ACTIVE_LEVEL);
	regulator_disable(private_ts->vcc33);
	private_ts->powered_on = false;
}

static void elan_enable_irq(void)
{
	if (private_ts->irq_enabled) return;
	enable_irq(private_ts->client->irq);
	private_ts->irq_enabled = true;
}

static void elan_disable_irq(void)
{
	if (!private_ts->irq_enabled) return;
	disable_irq_nosync(private_ts->client->irq);
	private_ts->irq_enabled = false;
}

#define MAX_FIRMWARE_SIZE 140000

static unsigned char *firmware_file = NULL;
static int firmware_size = 0;

/* -------------------------------------------- */

static char *hexdump(const unsigned char *data, int len)
{
	static char buf[120];
	int i;
	for (i=0; i<len && i<sizeof(buf)/2-2; i++) {
		sprintf(buf+i*2, "%02X", data[i]);
	}
	return buf;
}

static int elants_i2c_send(struct i2c_client *client,
                           const void *data, size_t size)
{
	int ret;

	ret = i2c_master_send(client, data, size);
	DBG("S [%s] = %d\n", hexdump(data, size), ret);
	if (ret == size) return 0;
	if (ret >= 0) ret = -EIO;

	ERR("%s failed: %d\n", __func__, ret);
	return ret;
}

static int elants_i2c_read(struct i2c_client *client, void *data, size_t size)
{
	int ret;

	ret = i2c_master_recv(client, data, size);
	DBG("R [%s] = %d\n", ret>0 ? hexdump(data, ret) : "", ret);
	if (ret == size) return 0;
	if (ret >= 0) ret = -EIO;

	ERR("%s failed: %d\n", __func__, ret);

	return ret;
}

static int elants_i2c_execute_command(struct i2c_client *client,
                                      const u8 *cmd, size_t cmd_size,
                                      u8 *resp, size_t resp_size)
{
	struct i2c_msg msgs[2];
	int ret;
	u8 expected_response;

	switch (cmd[0]) {
	case CMD_HEADER_READ:  //53
		expected_response = CMD_HEADER_RESP;
		break;

	case CMD_HEADER_6B_READ:  //5B
		expected_response = CMD_HEADER_6B_RESP;
		break;
	case 0x04:  //HID_I2C command header
		expected_response = 0x43;
		break;
	case CMD_HEADER_ROM_READ:  //I2C 96 header
        expected_response = 0x95;
        break;
	default:
		ERR("%s: invalid command %*ph\n", __func__, (int)cmd_size, cmd);
		return -EINVAL;
	}

	msgs[0].addr = client->addr;
	msgs[0].flags = client->flags & I2C_M_TEN;
	msgs[0].len = cmd_size;
	msgs[0].buf = (u8 *)cmd;

	msgs[1].addr = client->addr;
	msgs[1].flags = client->flags & I2C_M_TEN;
	msgs[1].flags |= I2C_M_RD;
	msgs[1].len = resp_size;
	msgs[1].buf = resp;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));

	DBG("CMD [%s]\n", hexdump(cmd, cmd_size));
	if (ret >= 0) {
		DBG(" <- [%s]\n", hexdump(resp, resp_size));
	} else {
		DBG(" <- error %d\n", ret);
	}
	if (ret < 0) return ret;

	if (ret != ARRAY_SIZE(msgs) || resp[FW_HDR_TYPE] != expected_response) return -EIO;

	return 0;
}
static int elan_ts_poll(void)
{
	int status = 0, retry = 500;

	do {
		status = gpio_get_value(private_ts->intr_gpio);
		//DBG("  %s: status = %d\n", __func__, status);
		if (status == 0) break;
		retry--;
		msleep(1);
	} while (status == 1 && retry > 0);

	if (status != 0) ERR("intr_gpio poll timeout\n");

	return status == 0 ? 0 : -ETIMEDOUT;
}

static void elan_set_sleep_mode(void)
{
	int error=0;
	INFO("elan_set_sleep_mode\n");
	error = elants_i2c_send(private_ts->client, set_sleep_cmd, sizeof(set_sleep_cmd));
	if (error) ERR("elan_set_sleep_mode: error %d\n", error);
}
static void elan_set_active_mode(void)
{
	int i, error=0;
	INFO("elan_set_active_mode\n");
	for (i=0; i<3; i++) {
		error = elants_i2c_send(private_ts->client, set_active_cmd, sizeof(set_active_cmd));
		if (error == 0) return;
	}
	if (error) ERR("elan_set_active_mode: error %d\n", error);
}

static int tp_enable(void *data, bool onOff)
{
        if (onOff) {
		//elan_set_active_mode();
		elan_enable_irq();
		private_ts->tp_enabled = true;
		queue_work(private_ts->elan_wq, &private_ts->reinit_work);
        } else {
		elan_disable_irq();
		elan_set_sleep_mode();
		private_ts->tp_enabled = false;
        }
        return 0;
}

static int is_tp_enabled(void *data)
{
        return private_ts->tp_enabled;
}

static int elants_i2c_calibrate(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int ret, error;
#ifdef ELAN_HID_I2C
	static const u8 w_flashkey[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x54, 0xC0, 0xE1, 0x5A };
	static const u8 rek[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x54, 0x29, 0x00, 0x01 };
	static const u8 rek_resp[] = { 0x43, 0x00, 0x02, 0x04, 0x66, 0x66, 0x66, 0x66 };
#else
	static const u8 w_flashkey[] = { 0x54, 0xC0, 0xE1, 0x5A };
	static const u8 rek[] = { 0x54, 0x29, 0x00, 0x01 };
	static const u8 rek_resp[] = { CMD_HEADER_REK, 0x66, 0x66, 0x66 };
#endif

	elan_disable_irq();

	ts->state = ELAN_WAIT_RECALIBRATION;
	init_completion(&ts->cmd_done);

	error = elants_i2c_send(client, w_flashkey, sizeof(w_flashkey));
	if(error)
		ERR("send flah key failed\n");
	else
		DBG("[elan] flash key cmd = [%2x, %2x, %2x, %2x]\n", w_flashkey[7], w_flashkey[8], w_flashkey[9], w_flashkey[10]);
				
	msleep(5);  // for debug
	error = elants_i2c_send(client, rek, sizeof(rek));
	if(error)
		ERR("send calibrate failed\n");
	else
		DBG("[elan] calibration cmd = [%2x, %2x, %2x, %2x]\n", rek[7], rek[8], rek[9], rek[10]);

	elan_enable_irq();
	
	ret = wait_for_completion_interruptible_timeout(&ts->cmd_done,
                                                    msecs_to_jiffies(ELAN_CALI_TIMEOUT_MSEC));

	ts->state = ELAN_STATE_NORMAL;

	if (ret <= 0) {
		error = ret < 0 ? ret : -ETIMEDOUT;
                ERR("error while waiting for calibration to complete: %d\n", error);
		return error;
	}

	if (memcmp(rek_resp, ts->cmd_resp, sizeof(rek_resp))) {
                ERR("unexpected calibration response: %*ph\n", (int)sizeof(ts->cmd_resp), ts->cmd_resp);
		return -EINVAL;
	}

	return 0;
}
static int elants_i2c_hw_reset(void)
{	
	INFO("enter elants_i2c_hw_reset....\n");
	gpio_direction_output(private_ts->reset_gpio, !RESET_ACTIVE_LEVEL);
	msleep(1);
	gpio_direction_output(private_ts->reset_gpio, RESET_ACTIVE_LEVEL);
	msleep(2);
	gpio_direction_output(private_ts->reset_gpio, !RESET_ACTIVE_LEVEL);
	msleep(1);
	return 0;
}

#ifndef ELAN_HID_I2C
static int elants_i2c_sw_reset(void)
{
	struct i2c_client *client = private_ts->client;
	int error;

	error = elants_i2c_send(client, soft_rst_cmd, sizeof(soft_rst_cmd));
	if (error) {
		ERR("software reset failed: %d\n", error);
		return error;
	}

	/*
	 * We should wait at least 10 msec (but no more than 40) before
	 * sending fastboot or IAP command to the device.
	 */
	msleep(30);

	return 0;
}

#endif

#ifdef ELAN_HID_I2C
int CheckISPstatus(struct i2c_client *client)
{
	int len;
	int i;
	int err = 0;
	const u8 checkstatus[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x18};
	u8 buf[67] = {0};

	len = elants_i2c_send(client, checkstatus, sizeof(checkstatus));
	if (len) {
		ERR("%s ERROR: Flash key fail!len=%d\n",__func__, len);
		err =  -EINVAL;
		goto err_send_flash_key_cmd_fail;
	} else
		DBG("check status cmd = [%x:%x:%x:%x:%x:%x]\n",
				checkstatus[0], checkstatus[1], checkstatus[2],
				checkstatus[3], checkstatus[4], checkstatus[5]);

	//msleep(20);
	
	len = elants_i2c_read(client, buf, sizeof(buf));
	if (len) {
		ERR("ERROR: Check Address Read Data error.len=%d\n", len);
		err = -EINVAL;
		goto err_recv_check_addr_fail;
	} else {
		DBG("[elan][Check status]:\n");
		for (i = 0; i < (37+3)/8; i++) {
			DBG("  %02x %02x %02x %02x %02x %02x %02x %02x\n",
					buf[i*8+0], buf[i*8+1], buf[i*8+2],
					buf[i*8+3], buf[i*8+4], buf[i*8+5],
					buf[i*8+6], buf[i*8+7]);
		}
		if (buf[4] == 0x56) {
			private_ts->iap_version = buf[7];	//for checking remark ID
			return 0x56; /* return recovery mode*/
		}
		else if(buf[4] == 0x20)
			return 0x20;
		else 
			return -1;
	}

 err_recv_check_addr_fail:
 err_send_flash_key_cmd_fail:
	return err;
}

//HID_I2C
static int elants_i2c_query_hw_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	const u8 cmd[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x53, 0xf0, 0x00, 0x01}; /*Get firmware ID 53 f0 00 01*/
	u8 resp[67] = {0};
	int major, minor;

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));

		INFO("(Firmware ID) %2x:%2x:%2x:%2x:%2x:%2x:%2x:%2x\n",
				resp[0], resp[1], resp[2], resp[3],
			       	resp[4], resp[5], resp[6], resp[7]
		);
		
		if (!error) {
			
			//ts->hw_version = elants_i2c_parse_version(resp);
			major = ((resp[5] & 0x0f) << 4) | ((resp[6] & 0xf0) >> 4);
			minor = ((resp[6] & 0x0f) << 4) | ((resp[7] & 0xf0) >> 4);
			ts->hw_version = major << 8 | minor;
			
			if (ts->hw_version != 0xffff)
				return 0;
		}

		ERR("read fw id error=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
	}

	if (error) {
                ERR("Failed to read fw id: %d\n", error);
		return error;
	}

	ERR("Invalid fw id: %#04x\n", ts->hw_version);

	return -EINVAL;
}

//HID_I2C
static int elants_i2c_query_fw_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	//const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_FW_VER, 0x00, 0x01 };
	const u8 cmd[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x53, 0x00, 0x00, 0x01}; /*Get firmware version 53 00 00 01*/
	u8 resp[67] = {0};
	int major, minor;

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));
						   
		INFO("Firmware version: %2x:%2x:%2x:%2x:%2x:%2x:%2x:%2x\n",
				resp[0], resp[1], resp[2], resp[3],
				resp[4], resp[5], resp[6], resp[7]
		);
		
		if (!error) {
			//ts->fw_version = elants_i2c_parse_version(resp);
			major = ((resp[5] & 0x0f) << 4) | ((resp[6] & 0xf0) >> 4);
			minor = ((resp[6] & 0x0f) << 4) | ((resp[7] & 0xf0) >> 4);
			ts->fw_version = major << 8 | minor;
	
			if (ts->fw_version != 0x0000 &&
			    ts->fw_version != 0xffff)
				return 0;
		}

		ERR("read fw version error=%d, buf=%*phC\n",
                error, (int)sizeof(resp), resp);
	}

        ERR("Failed to read fw version or fw version is invalid\n");

	return -EINVAL;
}

//HID_I2C
static int elants_i2c_query_test_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	u16 version;
	//const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_TEST_VER, 0x00, 0x01 };
	const u8 cmd[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x53, 0xe0, 0x00, 0x01}; /*Get test version 53 e0 00 01*/
	u8 resp[67] = {0};
	int major, minor;

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));
		INFO("test version: %2x:%2x:%2x:%2x:%2x:%2x:%2x:%2x\n",
				resp[0], resp[1], resp[2], resp[3],
				resp[4], resp[5], resp[6], resp[7]
		);
		
		if (!error) {
			//version = elants_i2c_parse_version(resp);
			major = ((resp[5] & 0x0f) << 4) | ((resp[6] & 0xf0) >> 4);
			minor = ((resp[6] & 0x0f) << 4) | ((resp[7] & 0xf0) >> 4);
			version = major << 8 | minor;
			
			ts->test_version = version >> 8;
			ts->solution_version = version & 0xff;

			return 0;
		}

                ERR("read test version error rc=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
	}

	ERR("Failed to read test version\n");

	return -EINVAL;
}

//HID_I2C
static int elants_i2c_query_bc_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	//const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_BC_VER, 0x00, 0x01 };
	const u8 cmd[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x53, 0x10, 0x00, 0x01}; /*Get test version 53 10 00 01*/
	u8 resp[67] = {0};
	int major, minor;
	u16 version;
	int error;

	error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                       resp, sizeof(resp));
	INFO("BC version: %2x:%2x:%2x:%2x:%2x:%2x:%2x:%2x\n", 
			resp[0], resp[1], resp[2], resp[3],
			resp[4], resp[5], resp[6], resp[7]
	);
	
	if (error) {
                ERR("read BC version error=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
		return error;
	}

	//version = elants_i2c_parse_version(resp);
	major = ((resp[5] & 0x0f) << 4) | ((resp[6] & 0xf0) >> 4);
	minor = ((resp[6] & 0x0f) << 4) | ((resp[7] & 0xf0) >> 4);
	version = major << 8 | minor;
	
	ts->bc_version = version >> 8;
	ts->iap_version = version & 0xff;

	return 0;
}

//HID_I2C
static int elants_i2c_query_ts_info(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error;
	//u8 resp[17];
	u8 resp[67];
	u16 phy_x, phy_y, rows, cols, osr;
	/*
      const u8 get_resolution_cmd[] = {
      CMD_HEADER_6B_READ, 0x00, 0x00, 0x00, 0x00, 0x00
      };
      const u8 get_osr_cmd[] = {
      CMD_HEADER_READ, E_INFO_OSR, 0x00, 0x01
      };
      const u8 get_physical_scan_cmd[] = {
      CMD_HEADER_READ, E_INFO_PHY_SCAN, 0x00, 0x01
      };
      const u8 get_physical_drive_cmd[] = {
      CMD_HEADER_READ, E_INFO_PHY_DRIVER, 0x00, 0x01
      };
	*/
	const u8 get_resolution_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x06, 
                                        CMD_HEADER_6B_READ, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	const u8 get_osr_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 
                                 CMD_HEADER_READ, E_INFO_OSR, 0x00, 0x01
	};
	const u8 get_physical_scan_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 
                                           CMD_HEADER_READ, E_INFO_PHY_SCAN, 0x00, 0x01
	};
	const u8 get_physical_drive_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 
                                            CMD_HEADER_READ, E_INFO_PHY_DRIVER, 0x00, 0x01
	};
	

	/* Get trace number */
	error = elants_i2c_execute_command(client,
                                       get_resolution_cmd,
                                       sizeof(get_resolution_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get resolution command failed: %d\n",
                error);
		return error;
	}
	INFO("Resolution: %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x\n",
			resp[0], resp[1], resp[2], resp[3],
			resp[4], resp[5], resp[6], resp[7],
			resp[8], resp[9], resp[10], resp[11],
			resp[12], resp[13], resp[14], resp[15]
	);
	/*  
        rows = resp[2] + resp[6] + resp[10];
        cols = resp[3] + resp[7] + resp[11];
	*/
	rows = resp[6] + resp[10] + resp[14];
	cols = resp[7] + resp[11] + resp[15];
	
	ts->cols = cols;
	ts->rows = rows;

	/* Process mm_to_pixel information */
	error = elants_i2c_execute_command(client,
                                       get_osr_cmd, sizeof(get_osr_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get osr command failed: %d\n", error);
		return error;
	}
	INFO("osr: %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x\n",
			resp[0], resp[1], resp[2], resp[3],
			resp[4], resp[5], resp[6], resp[7]
	);
	//osr = resp[3];
	osr = resp[7];

	error = elants_i2c_execute_command(client,
                                       get_physical_scan_cmd,
                                       sizeof(get_physical_scan_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get physical scan command failed: %d\n", error);
		return error;
	}
	INFO("physical scan: %2x:%2x:%2x:%2x:%2x:%2x:%2x:%2x\n",
			resp[0], resp[1], resp[2], resp[3],
			resp[4], resp[5], resp[6], resp[7]
	);
	
	//phy_x = get_unaligned_be16(&resp[2]);
	phy_x = get_unaligned_be16(&resp[6]);

	error = elants_i2c_execute_command(client,
                                       get_physical_drive_cmd,
                                       sizeof(get_physical_drive_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get physical drive command failed: %d\n", error);
		return error;
	}
	
	//phy_y = get_unaligned_be16(&resp[2]);
	phy_y = get_unaligned_be16(&resp[6]);

	INFO("rows=%d cols=%d osr=%d phy_x=%d, phy_y=%d\n", rows, cols, osr, phy_x, phy_y);

	if (rows == 0 || cols == 0 || osr == 0) {
                ERR("invalid trace number data: %d, %d, %d\n", rows, cols, osr);
	} else {
		/* translate trace number to TS resolution */
		ts->x_max = ELAN_TS_RESOLUTION(rows, osr);
		//ts->x_res = DIV_ROUND_CLOSEST(ts->x_max, phy_x);
		ts->y_max = ELAN_TS_RESOLUTION(cols, osr);
		//ts->y_res = DIV_ROUND_CLOSEST(ts->y_max, phy_y);
	}
	return 0;
}

#else   
//for normal I2C
static u16 elants_i2c_parse_version(u8 *buf)
{
	return get_unaligned_be32(buf) >> 4;
}

static int elants_i2c_query_hw_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_FW_ID, 0x00, 0x01 };
	u8 resp[HEADER_SIZE];

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));
		if (!error) {
			ts->hw_version = elants_i2c_parse_version(resp);
			if (ts->hw_version != 0xffff)
				return 0;
		}

		ERR("read fw id error=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
	}

	if (error) {
                ERR("Failed to read fw id: %d\n", error);
		return error;
	}

	ERR("Invalid fw id: %#04x\n", ts->hw_version);

	return -EINVAL;
}

static int elants_i2c_query_fw_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_FW_VER, 0x00, 0x01 };
	u8 resp[HEADER_SIZE];

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));
		if (!error) {
			ts->fw_version = elants_i2c_parse_version(resp);
			if (ts->fw_version != 0x0000 &&
			    ts->fw_version != 0xffff)
				return 0;
		}

		ERR("read fw version error=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
	}

	ERR("Failed to read fw version or fw version is invalid\n");

	return -EINVAL;
}

static int elants_i2c_query_test_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error, retry_cnt;
	u16 version;
	const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_TEST_VER, 0x00, 0x01 };
	u8 resp[HEADER_SIZE];

	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                           resp, sizeof(resp));
		if (!error) {
			version = elants_i2c_parse_version(resp);
			ts->test_version = version >> 8;
			ts->solution_version = version & 0xff;

			return 0;
		}

                ERR("read test version error rc=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
	}

	ERR("Failed to read test version\n");

	return -EINVAL;
}

static int elants_i2c_query_bc_version(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	const u8 cmd[] = { CMD_HEADER_READ, E_ELAN_INFO_BC_VER, 0x00, 0x01 };
	u8 resp[HEADER_SIZE];
	u16 version;
	int error;

	error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
                                       resp, sizeof(resp));
	if (error) {
                ERR("read BC version error=%d, buf=%*phC\n", error, (int)sizeof(resp), resp);
		return error;
	}

	version = elants_i2c_parse_version(resp);
	ts->bc_version = version >> 8;
	ts->iap_version = version & 0xff;

	return 0;
}

static int elants_i2c_query_ts_info(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
	int error;
	u8 resp[17];
	u16 phy_x, phy_y, rows, cols, osr;
	const u8 get_resolution_cmd[] = {
		CMD_HEADER_6B_READ, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	const u8 get_osr_cmd[] = {
		CMD_HEADER_READ, E_INFO_OSR, 0x00, 0x01
	};
	const u8 get_physical_scan_cmd[] = {
		CMD_HEADER_READ, E_INFO_PHY_SCAN, 0x00, 0x01
	};
	const u8 get_physical_drive_cmd[] = {
		CMD_HEADER_READ, E_INFO_PHY_DRIVER, 0x00, 0x01
	};

	/* Get trace number */
	error = elants_i2c_execute_command(client,
                                       get_resolution_cmd,
                                       sizeof(get_resolution_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get resolution command failed: %d\n", error);
		return error;
	}

	rows = resp[2] + resp[6] + resp[10];
	cols = resp[3] + resp[7] + resp[11];

	/* Process mm_to_pixel information */
	error = elants_i2c_execute_command(client,
                                       get_osr_cmd, sizeof(get_osr_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get osr command failed: %d\n",
                error);
		return error;
	}

	osr = resp[3];

	error = elants_i2c_execute_command(client,
                                       get_physical_scan_cmd,
                                       sizeof(get_physical_scan_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get physical scan command failed: %d\n",
                error);
		return error;
	}

	phy_x = get_unaligned_be16(&resp[2]);

	error = elants_i2c_execute_command(client,
                                       get_physical_drive_cmd,
                                       sizeof(get_physical_drive_cmd),
                                       resp, sizeof(resp));
	if (error) {
		ERR("get physical drive command failed: %d\n",
                error);
		return error;
	}

	phy_y = get_unaligned_be16(&resp[2]);

	DBG("    phy_x=%d, phy_y=%d\n", phy_x, phy_y);

	if (rows == 0 || cols == 0 || osr == 0) {
                 ERR("invalid trace number data: %d, %d, %d\n", rows, cols, osr);
	} else {
		/* translate trace number to TS resolution */
		ts->x_max = ELAN_TS_RESOLUTION(rows, osr);
		ts->x_res = DIV_ROUND_CLOSEST(ts->x_max, phy_x);
		ts->y_max = ELAN_TS_RESOLUTION(cols, osr);
		ts->y_res = DIV_ROUND_CLOSEST(ts->y_max, phy_y);
	}

	return 0;
}

static int elants_i2c_fastboot(struct i2c_client *client)
{
#ifdef ELAN_HID_I2C
	const u8 boot_cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x4D, 0x61, 0x69, 0x6E };
#else
	const u8 boot_cmd[] = { 0x4D, 0x61, 0x69, 0x6E };
#endif
	int error;

	error = elants_i2c_send(client, boot_cmd, sizeof(boot_cmd));
	if (error) {
		ERR("boot failed: %d\n", error);
		return error;
	}

	INF("boot success -- 0x%x\n", client->addr);
	return 0;
}
#endif

static int elants_i2c_initialize(struct elants_data *ts)
{
	struct i2c_client *client = ts->client;
#ifdef ELAN_HID_I2C	
	int error = 0, error2;
#else
	int error, error2, retry_cnt;
	const u8 hello_packet[] = { 0x55, 0x55, 0x55, 0x55 };
	const u8 recov_packet[] = { 0x55, 0x55, 0x80, 0x80 };	
	u8 buf[HEADER_SIZE];
#endif
	INFO("enter elants_i2c_initialize....\n");
	
#ifdef ELAN_HID_I2C
    error2 = CheckISPstatus(client);
    if (error2 == 0x56) {
		ERR("boot failed, in recovery mode: 0x%x\n", error2);
		//goto recovery_mode_fail;
	} else if (error2 < 0) {
		ERR("boot failed, i2c fail: %d\n", error2);
		goto i2c_fail;
	}
#else //Normal I2C
	for (retry_cnt = 0; retry_cnt < MAX_RETRIES; retry_cnt++) {
		error = elants_i2c_sw_reset();
		if (error) {
			/* Continue initializing if it's the last try */
			if (retry_cnt < MAX_RETRIES - 1)
				continue;
		}

		error = elants_i2c_fastboot(client);
		if (error) {
			/* Continue initializing if it's the last try */
			if (retry_cnt < MAX_RETRIES - 1)
				continue;
		}

		/*HID I2C doesn't have hello packet*/
		/* Wait for Hello packet */
		msleep(BOOT_TIME_DELAY_MS);

		error = elants_i2c_read(client, buf, sizeof(buf));
		if (error) {
                        ERR("failed to read 'hello' packet: %d\n", error);
		} else if (!memcmp(buf, hello_packet, sizeof(hello_packet))) {
			ts->iap_mode = ELAN_IAP_OPERATIONAL;
			break;
		} else if (!memcmp(buf, recov_packet, sizeof(recov_packet))) {
			/*
			 * Setting error code will mark device
			 * in recovery mode below.
			 */
			error = -EIO;
			break;
		} else {
			error = -EINVAL;
                        ERR("invalid 'hello' packet: %*ph\n", (int)sizeof(buf), buf);
		}
	}
#endif

	/* hw version is available even if device in recovery state */
	error2 = elants_i2c_query_hw_version(ts);
	if (!error2)
		error2 = elants_i2c_query_bc_version(ts);
	if (!error)
		error = error2;

	if (!error)
		error = elants_i2c_query_fw_version(ts);
	if (!error)
		error = elants_i2c_query_test_version(ts);
	if (!error)
		error = elants_i2c_query_ts_info(ts);

	if (error)
		ts->iap_mode = ELAN_IAP_RECOVERY;

#ifdef ELAN_HID_I2C
//recovery_mode_fail:
i2c_fail:
#endif
	return 0;
}

#ifdef ELAN_HID_I2C
/*
 * Firmware update interface.
 */
int HID_RecoveryISP(struct i2c_client *client)
{
	int len;
	int i;
	const u8 flash_key[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00,
                              0x04, 0x54, 0xc0, 0xe1, 0x5a};
	const u8 check_addr[37] = {0x04, 0x00, 0x23,	0x00, 0x03, 0x00, 0x01, 0x10};
	u8 buf[67] = {0};

	len = elants_i2c_send(client, flash_key, sizeof(flash_key));
	if (len) {
		ERR("%s ERROR: Flash key fail!len=%d\n",__func__, len);
		return -1;
	} else
		DBG("FLASH key cmd = [%2x:%2x:%2x:%2x]\n",
				flash_key[7], flash_key[8],
				flash_key[9], flash_key[10]);

	//mdelay(40);

	len = elants_i2c_send(client, check_addr, sizeof(check_addr));
	if (len) {
		ERR("ERROR: Check Address fail!len=%d\n", len);
		return -1;
	} else
		DBG("Check Address cmd = [%2x:%2x:%2x:%2x]\n",
				check_addr[7], check_addr[8],
				check_addr[9], check_addr[10]);

	//mdelay(20);
	len = elants_i2c_read(client, buf, sizeof(buf));
	if (len) {
		ERR("ERROR: Check Address Read Data error.len=%d\n", len);
		return -1;
	} else {
		DBG("[Check Addr]: ");
		for (i = 0; i < (37+3)/8; i++) {
			DBG("%02x %02x %02x %02x %02x %02x %02x %02x",
                		buf[i*8+0], buf[i*8+1], buf[i*8+2],
                		buf[i*8+3],buf[i*8+4], buf[i*8+5],
                		buf[i*8+6], buf[i*8+7]);
		}
	}
	return 0;
}

int HID_EnterISPMode(struct i2c_client *client)
{
	int len;
	int i;
	const u8 flash_key[37]  = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00,
                               0x04, 0x54, 0xc0, 0xe1, 0x5a};
	const u8 isp_cmd[37]    = {0x04, 0x00, 0x23, 0x00, 0x03, 0x00,
                               0x04, 0x54, 0x00, 0x12, 0x34};
	const u8 check_addr[37] = {0x04, 0x00, 0x23, 0x00, 0x03,
                               0x00, 0x01, 0x10};
	u8 buf[67] = {0};

	len = elants_i2c_send(client, flash_key, sizeof(flash_key));
	if (len) {
		ERR("%s ERROR: Flash key fail!len=%d\r\n",__func__, len);
		return -1;
	} else
		INFO("FLASH key cmd = [%2x, %2x, %2x, %2x]\n",
				flash_key[7], flash_key[8],
				flash_key[9], flash_key[10]);
	//mdelay(20);

	len = elants_i2c_send(client, isp_cmd, sizeof(isp_cmd));
	if (len) {
		ERR("ERROR: EnterISPMode fail!len=%d\r\n", len);
		return -1;
	} else
                 INFO("IAPMode data cmd = [%2x, %2x, %2x, %2x]\n",
                 	isp_cmd[7], isp_cmd[8],
                 	isp_cmd[9], isp_cmd[10]);

	//mdelay(20);
	len = elants_i2c_send(client, check_addr, sizeof(check_addr));
	if (len) {
		ERR("ERROR: Check Address fail!len=%d\r\n", len);
		return -1;
	} else
		INFO("Check Address cmd = [%2x, %2x, %2x, %2x]\n",
				check_addr[7], check_addr[8],
				check_addr[9], check_addr[10]);

	//mdelay(20);
	len = elants_i2c_read(client, buf, sizeof(buf));
	if (len) {
		ERR("ERROR: Check Address Read Data error.len=%d\n", len);
		return -1;
	} else {
		INFO("[Check Addr]: ");
		for (i = 0; i < (37+3)/8; i++)
			INFO("%02x %02x %02x %02x %02x %02x %02x %02x",
					buf[i*8+0], buf[i*8+1], buf[i*8+2],
					buf[i*8+3], buf[i*8+4], buf[i*8+5],
					buf[i*8+6], buf[i*8+7]);
	}

	return 0;
}

int WritePage(struct i2c_client *client, u8 * szPage, int byte, int which)
{
	int len;

	len = elants_i2c_send(client, szPage,  byte);
	if (len) {
		ERR("ERROR: write the %d th page error,len=%d\n", which, len);
		return -1;
	}

	return 0;
}

int GetAckData_HID(struct i2c_client *client)
{
	int len;


	u8 ack_buf[67] = { 0 };
	len = elan_ts_poll();
	if(len){
		ERR("get int failed\n");
		return ACK_Fail;
	}
	//mdelay(100);
	len = elants_i2c_read(client, ack_buf, 67);
	
	DBG("%s: %x,%x\n", __func__, ack_buf[4], ack_buf[5]);

	if (ack_buf[4] == 0xaa && ack_buf[5] == 0xaa)
		return ACK_OK;
	else if (ack_buf[4] == 0x55 && ack_buf[5] == 0x55)
		return ACK_REWRITE;
	else
		return ACK_Fail;
}

int SendEndCmd(struct i2c_client *client)
{
	int len;
	const u8 send_cmd[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x1A};

	len = elants_i2c_send(client, send_cmd, sizeof(send_cmd));
	if (len) {
		ERR("ERROR: Send Cmd fail!len=%d\r\n", len);
		return -1;
	} else
		INFO("check send cmd = [%x, %x, %x, %x, %x, %x]\n",
				send_cmd[0], send_cmd[1], send_cmd[2],
				send_cmd[3], send_cmd[4], send_cmd[5]);
	return 0;
}

static int elants_i2c_validate_remark_id_HID_I2C(struct elants_data *ts,
					 /*const struct firmware *fw*/const u8 *fw_data, int fw_size)
{
	struct i2c_client *client = ts->client;
	int error;
	const u8 cmd[37] = { 0x04, 0x00, 0x23, 0x00, 0x03, 0x00, 0x06,
	CMD_HEADER_ROM_READ, 0x80, 0x1F, 0x00, 0x00, 0x21 };
	u8 resp[67] = { 0 };
	u16 ts_remark_id = 0;
	u16 fw_remark_id = 0;
	/* Compare TS Remark ID and FW Remark ID */
	error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
					resp, sizeof(resp));
	if (error) {
		ERR("failed to query Remark ID: %d\n", error);
		return error;
	}
	ts_remark_id = get_unaligned_be16(&resp[7]);
	fw_remark_id = get_unaligned_le16(&fw_data[fw_size - 4]);
	
	INFO("ts_remark_id=0x%04x, fw_remark_id=0x%04x.\n",
			ts_remark_id, fw_remark_id);
			
	if(ts_remark_id == ELAN_REMARK_ID_OF_NON_REMARK_IC)
	{
		INFO("[ELAN] Pass, Non remark IC.\n");
		return 0;	// Just Pass if Non-Remark IC
	}
	else if(fw_remark_id != ts_remark_id) {
		ERR("Remark ID Mismatched: ts_remark_id=0x%04x, fw_remark_id=0x%04x.\n",
			ts_remark_id, fw_remark_id);
		return -EINVAL;
	}
	else
	{
		INFO("Remark ID matched.\n");
		return 0;
	}
}

static int elants_i2c_do_update_firmware_HID_I2C(struct i2c_client *client,
                                                 /*const struct elan_firmware *fw*/const u8 *fw_data, int fw_size)
{
	struct elants_data *ts = i2c_get_clientdata(client);
	int res = 0;
	int iPage = 0;
	int j = 0;
	int write_times = 142;
	//u8 data;
	int byte_count;
	const u8 *szBuff;
	//const struct firmware *p_fw_entry;
	u8 write_buf[37] = {0x04, 0x00, 0x23, 0x00, 0x03,
                        0x21, 0x00, 0x00, 0x1c};
    u8 cmd_iap_write[37] = {0x04, 0x00, 0x23, 0x00, 0x03, 0x22};
	//const u8 cmd_idel[37] = {0x04, 0x00, 0x23, 0x00, 0x03,
    //                         0x00, 0x04, 0x54, 0x2c, 0x03, 0x01};
	int curIndex = 0;
	int offset = 0;
	int retry_num = 0;
    //	char *fw_name;
	//char fw_local_path[50];
	int PageNum = 0;
	int FlashPageNum = 30;
	int RemainPage;
	int LastStartPage;
	int PageSize = 132;
	int PayloadLen = 28;
	int PayloadLenRemain;
	int PayloadLenRemainLast;
	int error;
	bool check_remark_id = /*true*/ts->iap_version >= 0x60;
	
	PageNum = fw_size/132;
	
	//disable_irq(client->irq);  //disable outside
	//elan_set_irq_status(client->irq, 0);
	
	RemainPage = PageNum % FlashPageNum;
	LastStartPage = PageNum - RemainPage + 1;
	PayloadLenRemain = (FlashPageNum * PageSize) % PayloadLen;
	PayloadLenRemainLast = (RemainPage * PageSize) % PayloadLen;
        INFO("PageNum=%d, FlashPageNum=%d, RemainPage=%d, LastStartPage=%d\n",
             PageNum, FlashPageNum, RemainPage, LastStartPage);
        INFO("PageSize=%d, PayloadLen=%d, PayloadLenRemain=%d, PayloadLenRemainLast=%d\n",
             PageSize, PayloadLen, PayloadLenRemain, PayloadLenRemainLast);
												
 IAP_RESTART:
	//elants_i2c_sw_reset();
	//elants_i2c_hw_reset();
	//msleep(200);
	res = CheckISPstatus(ts->client);
        INFO("  res: 0x%x\n", res);
			 
	//\E8\A7?\AD\A3??
	if (check_remark_id) {
		error = elants_i2c_validate_remark_id_HID_I2C(ts, fw_data, fw_size);
		if (error)
			return error;
	}
		
	if (res == 0x56) { /* 0xa6 recovery mode  */
		//elants_i2c_sw_reset();
		//elants_i2c_hw_reset();
		//mdelay(200);
		INFO("[elan hid iap] Recovery mode\n");
		res = HID_RecoveryISP(ts->client);
	} else if(res == 0x20){
		INFO("[elan hid iap] Normal mode\n");
		res = HID_EnterISPMode(ts->client);/*enter HID ISP mode*/
	}else {
		INFO("[elan hid iap] CheckISPstatus fail\n");
	}
	
	//mdelay(1);
	
	for (iPage = 1; iPage <= PageNum; iPage +=FlashPageNum) {
		offset = 0;
		if (iPage == LastStartPage)
			write_times = (RemainPage * PageSize / PayloadLen) + 1;
		else
			write_times = (FlashPageNum * PageSize / PayloadLen) + 1;  /*30*132=3960, 3960=141*28+12*/

		//mdelay(5);
		for (byte_count = 1; byte_count <= write_times; byte_count++) {
			//mdelay(1);
			if (byte_count != write_times) {
				/* header + data = 9+28=37 bytes*/
				szBuff = fw_data + curIndex;
				/*payload length = 0x1c => 28??*/
				write_buf[8] = PayloadLen;
				write_buf[7] = offset & 0x00ff;/*===>0?*/
				write_buf[6] = offset >> 8;/*==0?*/
				offset += PayloadLen;
				curIndex =  curIndex + PayloadLen;
				for (j = 0; j < PayloadLen; j++)
					write_buf[j+9] = szBuff[j];
				res = WritePage(ts->client, write_buf,
                                37, iPage);
			} else if ((iPage == LastStartPage) && (byte_count == write_times)) {
				/*the final page, header + data = 9+20=29 bytes,
				 *the rest of bytes are the previous page's data
				 */
				INFO("Final Page...\n");
				szBuff = fw_data + curIndex;
				/*payload length = 0x14 => 20*/
				write_buf[8] = PayloadLenRemainLast;
				write_buf[7] = offset & 0x00ff;
				write_buf[6] = offset >> 8;
				curIndex =  curIndex + PayloadLenRemainLast;
				for (j = 0; j < PayloadLenRemainLast; j++)
					write_buf[j+9] = szBuff[j];
				res = WritePage(ts->client, write_buf,
                                37, iPage);
			} else {
				/*last run of this 30 page,
				 *header + data = 9+12=21 bytes,
				 *the rest of bytes are the previous page's data
				 */
				szBuff = fw_data + curIndex;
				/*payload length = 0x0c => 12*/
				write_buf[8] = PayloadLenRemain;
				write_buf[7] = offset & 0x00ff;
				write_buf[6] = offset >> 8;
				curIndex =  curIndex + PayloadLenRemain;
				for (j = 0; j < PayloadLenRemain; j++)
					write_buf[j+9] = szBuff[j];
				res = WritePage(ts->client, write_buf,
                                37, iPage);
			}
		} /*end of for(byte_count=1;byte_count<=17;byte_count++)*/

		//mdelay(200);
		res = WritePage(ts->client, cmd_iap_write,
                        37, iPage);
		//mdelay(200);
		INFO("[iap] iPage=%d :", iPage);
		res = GetAckData_HID(ts->client);
		if (res != ACK_OK) {
			if (retry_num < 1) {
				ERR("Update Firmware retry_num=%d fail!!\n", retry_num);
				retry_num++;
				curIndex = 0;
				goto IAP_RESTART;
			} else {
				ERR("Update Firmware retry_num=%d!!\n", retry_num);
				goto IAP_END;
			}
		}
		//mdelay(1);
	} /*end of for(iPage = 1; iPage <= PageNum; iPage++)*/
	
IAP_END:
	
	res = SendEndCmd(ts->client);
	//mdelay(200);
	//elants_i2c_sw_reset();
	elants_i2c_hw_reset();
	mdelay(200);
	//elants_i2c_send(ts->client, cmd_idel, 37);
	INFO("Update Firmware successfully!\n");
	//enable_irq(client->irq);   //enable outside
	//elan_set_irq_status(client->irq, 1);

	return 0;
}

#else	//for normal I2C
/*
 * Firmware update interface.
 */
static int elants_i2c_fw_write_page(struct i2c_client *client,
                                    const void *page)
{
	const u8 ack_ok[] = { 0xaa, 0xaa };
	u8 buf[2];
	int retry;
	int error;


	for (retry = 0; retry < MAX_FW_UPDATE_RETRIES; retry++) {
		error = elants_i2c_send(client, page, ELAN_FW_PAGESIZE);
		if (error) {
                    ERR("IAP Write Page failed: %d\n", error);
			continue;
		}

		error = elants_i2c_read(client, buf, RSP_LEN);
		if (error) {
                    ERR("IAP Ack read failed: %d\n", error);
			return error;
		}

		if (!memcmp(buf, ack_ok, sizeof(ack_ok)))
			return 0;

		error = -EIO;
		ERR("IAP Get Ack Error [%02x:%02x]\n", buf[0], buf[1]);
	}

	return error;
}

static int elants_i2c_validate_remark_id(struct elants_data *ts,
					 /*const struct firmware *fw*/const u8 *fw_data, int fw_size)
{
	struct i2c_client *client = ts->client;
	int error;
	const u8 cmd[] = { CMD_HEADER_ROM_READ, 0x80, 0x1F, 0x00, 0x00, 0x21 };
	u8 resp[6] = { 0 };
	u16 ts_remark_id = 0;
	u16 fw_remark_id = 0;
	/* Compare TS Remark ID and FW Remark ID */
	error = elants_i2c_execute_command(client, cmd, sizeof(cmd),
					resp, sizeof(resp));
	if (error) {
		ERR("failed to query Remark ID: %d\n", error);
		return error;
	}
	ts_remark_id = get_unaligned_be16(&resp[3]);
	fw_remark_id = get_unaligned_le16(&fw_data[fw_size - 4]);
	INFO("ts_remark_id=0x%04x, fw_remark_id=0x%04x.\n", ts_remark_id, fw_remark_id);
			
	if(ts_remark_id == ELAN_REMARK_ID_OF_NON_REMARK_IC)
	{
		INFO("Pass, Non remark IC.\n");
		return 0;	// Just Pass if Non-Remark IC
	}
	else if(fw_remark_id != ts_remark_id) {
		ERR("Remark ID Mismatched: ts_remark_id=0x%04x, fw_remark_id=0x%04x.\n",
			ts_remark_id, fw_remark_id);
		return -EINVAL;
	}
	else
	{	
		INFO("Remark ID Matched!!\n");
		return 0;
	}
}

static int elants_i2c_do_update_firmware(struct i2c_client *client,
                                         /* const struct firmware *fw */
					 const u8 *fw_data, int fw_size,
                                         bool force)
{
	const u8 enter_iap[] = { 0x45, 0x49, 0x41, 0x50 };
	const u8 enter_iap2[] = { 0x54, 0x00, 0x12, 0x34 };
	const u8 iap_ack[] = { 0x55, 0xaa, 0x33, 0xcc };
	//const u8 close_idle[] = {0x54, 0x2c, 0x01, 0x01};
	u8 buf[HEADER_SIZE];
	u16 send_id;
	int page, n_fw_pages;
	int error;
	bool check_remark_id = /*true*/ts->iap_version >= 0x60;

	/* Recovery mode detection! */
	if (force) {
		INFO("Recovery mode procedure\n");
		if (check_remark_id) {
			error = elants_i2c_validate_remark_id(ts, fw_data, fw_size);
			if (error)
				return error;
		}
		error = elants_i2c_send(client, enter_iap2, sizeof(enter_iap2));
	} else {
		/* Start IAP Procedure */
		INFO("Normal IAP procedure\n");
		/* Close idle mode */
		/*error = elants_i2c_send(client, close_idle, sizeof(close_idle));
		if (error)
			ERR("Failed close idle: %d\n", error);
		msleep(60);
		*/
		elants_i2c_sw_reset();
		msleep(20);
		
		if (check_remark_id) {
			error = elants_i2c_validate_remark_id(ts, fw_data,fw_size);
			if (error)
				return error;
		}
		error = elants_i2c_send(client, enter_iap, sizeof(enter_iap));
	}

	if (error) {
		ERR("failed to enter IAP mode: %d\n", error);
		return error;
	}

	msleep(20);

	/* check IAP state */
	error = elants_i2c_read(client, buf, 4);
	if (error) {
                ERR("failed to read IAP acknowledgement: %d\n", error);
		return error;
	}

	if (memcmp(buf, iap_ack, sizeof(iap_ack))) {
                ERR("failed to enter IAP: %*ph (expected %*ph)\n", (int)sizeof(buf), buf, (int)sizeof(iap_ack), iap_ack);
		return -EIO;
	}

	INFO("successfully entered IAP mode\n");

	send_id = client->addr;
	error = elants_i2c_send(client, &send_id, 1);
	if (error) {
		ERR("sending dummy byte failed: %d\n", error);
		return error;
	}

	/* Clear the last page of Master */
	error = elants_i2c_send(client, fw_data, ELAN_FW_PAGESIZE);
	if (error) {
		ERR("clearing of the last page failed: %d\n", error);
		return error;
	}

	error = elants_i2c_read(client, buf, 2);
	if (error) {
                ERR("failed to read ACK for clearing the last page: %d\n", error);
		return error;
	}

	n_fw_pages = fw_size / ELAN_FW_PAGESIZE;
	DBG("IAP Pages = %d\n", n_fw_pages);

	for (page = 0; page < n_fw_pages; page++) {
		error = elants_i2c_fw_write_page(client,
                                         fw_data + page * ELAN_FW_PAGESIZE);
		if (error) {
                        ERR("failed to write FW page %d: %d\n",page, error);
			return error;
		}
	}

	/* Old iap needs to wait 200ms for WDT and rest is for hello packets */
	msleep(300);

	INFO("firmware update completed\n");
	return 0;
}

#endif

static int elants_i2c_fw_update(struct elants_data *ts)
{

	struct i2c_client *client = ts->client;
	int error;

	if (! firmware_file) {
		ERR("no firmware loaded\n");
		return -EINVAL;;
	}
	if (firmware_size < 1024 || (firmware_size % ELAN_FW_PAGESIZE) != 0) {
		ERR("invalid firmware length: %zu\n", firmware_size);
		return -EINVAL;
	}

	elan_disable_irq();

#ifdef ELAN_HID_I2C
	error = elants_i2c_do_update_firmware_HID_I2C(client, firmware_file, firmware_size);
#else
	error = elants_i2c_do_update_firmware(client, firmware_file, firmware_size,
                                          ts->iap_mode == ELAN_IAP_RECOVERY);
#endif
	if (error) {
		ERR("firmware update failed: %d\n", error);
		ts->iap_mode = ELAN_IAP_RECOVERY;
		goto out_enable_irq;
	}

	error = elants_i2c_initialize(ts);
	if (error) {
                ERR("failed to initialize device after firmware update: %d\n", error);
		ts->iap_mode = ELAN_IAP_RECOVERY;
		goto out_enable_irq;
	}

	ts->iap_mode = ELAN_IAP_OPERATIONAL;

 out_enable_irq:
	ts->state = ELAN_STATE_NORMAL;
	elan_enable_irq();
	msleep(100);

	if (!error)
		elants_i2c_calibrate(ts);
	return error;
}


#ifdef ELAN_HID_I2C
/*
 * HID_I2C Event reporting.
 */

static int elan_ktf_hid_parse_xy(u8 *data, uint16_t *x, uint16_t *y)
{
    *x = *y = 0;

    *x = (data[6]);
    *x <<= 8;
    *x |= data[5];

    *y = (data[10]);
    *y <<= 8;
    *y |= data[9];

    return 0;
}

static int elan_ts_parse_pen(u8 *data, uint16_t *x, uint16_t *y, uint16_t *p)
{

	*x = *y = *p = 0;
	*x = data[5];
	*x <<= 8;
	*x |= data[4];

	*y = data[7];
	*y <<= 8;
	*y |= data[6];

	*p = data[9];
	*p <<= 8;
	*p |= data[8];

	return 0;
}

static uint32_t up_events_pending = 0;

static void elan_up_work_func(struct work_struct *work)
{
	struct input_dev *idev = private_ts->input;
	int i;

	for (i=0; i<5; i++) {
		if (up_events_pending & (1 << i)) {
			input_mt_slot(idev, i);
			input_mt_report_slot_state(idev, MT_TOOL_FINGER, false);
			input_mt_sync(idev);
			INFO("UP %d\n", i);
		}
	}
	if (up_events_pending & (1 << 31)) {
	        DBG("Release ALL Finger\n");
	        input_report_key(idev, BTN_TOUCH, 0); //for all finger up
	}
	if (up_events_pending) {
		input_sync(idev);
		up_events_pending = 0;
	}
}


static void elants_i2c_mt_event_HID_I2C_Finger(struct elants_data *ts, u8 *buf)
{
	//struct input_dev *input = ts->input;
	struct input_dev *idev = ts->input;
	//unsigned int n_fingers;
	//u16 finger_state;
	int i;
	unsigned int idx, num;
	int finger_id;
	int finger_num;
	unsigned int active = 0;
	uint16_t x;
	uint16_t y;
	uint16_t p;

	//printk("[elan]:enter ELAN_HID_I2C_Finger_PKT\n");

	cancel_delayed_work_sync(&ts->ts_up_work);

	finger_num = buf[1];
	//if (finger_num > 5)
    //finger_num = 5;   // support 5 fingers
	idx=3;
    num = finger_num;
	
    for(i = 0; i < finger_num; i++) {
        if ((buf[idx]&0x03) == 0x00)	
			active = 0;   /* 0x03: finger down, 0x00 finger up  */
        else	
			active = 1;

        if ((buf[idx] & 0x03) == 0) 
			num --;
		
        finger_id = (((buf[idx] & 0xfc) >> 2) -1);

	if(active) {
		up_events_pending &= ~(1 << finger_id);
		up_events_pending &= ~(1 << 31);
		input_report_key(idev, BTN_TOUCH, 1);
	        input_mt_slot(idev, finger_id);
	        input_mt_report_slot_state(idev, MT_TOOL_FINGER, true);
		elan_ktf_hid_parse_xy(&buf[idx], &x, &y);
			p = ((((buf[idx + 2] & 0x0f) << 4) |  (buf[idx + 1] & 0x0f)) << 1);
			p = p > 254 ? 254 : p;
			
			if (ts->x_max) x = (x * ts->screen_x_max) / ts->x_max;
			if (ts->y_max) y = (y * ts->screen_y_max) / ts->y_max;
			if (REVERT_X) x = ts->screen_x_max - 1 - x;
			if (REVERT_Y) y = ts->screen_y_max - 1 - y;

            input_report_abs(idev, ABS_MT_TOUCH_MAJOR, p);
            input_report_abs(idev, ABS_MT_PRESSURE, p);
	    convert_xy(ts, &x, &y);
            input_report_abs(idev, ABS_MT_POSITION_X, x);
            input_report_abs(idev, ABS_MT_POSITION_Y, y);
	    input_mt_sync(idev);
            INFO("DOWN %d/%d x=%d y=%d\n", i, finger_num, x, y);
        } else {
		up_events_pending |= (1 << finger_id);
	}
        idx += 11;
    }
    if (num == 0) {
	up_events_pending |= (1 << 31);
    }

    input_sync(idev);
    if (up_events_pending) queue_delayed_work(ts->elan_wq, &ts->ts_up_work, HZ / 20);
}

static void elants_i2c_mt_event_HID_I2C_Pen(struct elants_data *ts, u8 *buf)
{
	struct input_dev *idev = ts->input;
	int pen_hover = 0;
	int pen_down = 0;
	int pen_key = 0;
	uint16_t p = 0;
	uint16_t x = 0;
	uint16_t y = 0;

	pen_hover = buf[3] & 0x1;
	pen_down = buf[3] & 0x03;
	pen_key = buf[3];
	

	input_mt_slot(idev, 0);
	//input_mt_report_slot_state(idev, MT_TOOL_FINGER, pen_hover);
	input_mt_report_slot_state(idev, MT_TOOL_PEN, true);
	if (pen_key) {
		DBG("report pen key %02x\n", pen_key);
		/*elan_ts_report_key(ts,pen_key);*/
	}
	
	if (pen_hover) {
		elan_ts_parse_pen(&buf[0], &x, &y, &p);
		//printk("[elan] ori x = %d, y = %d\n", x, y);
		y = y * ts->y_max / ((ts->cols-1) * 256);
		x = x * ts->x_max / ((ts->rows-1) * 256);
		//printk("[elan] after x = %d, y = %d\n", x, y);
		
		DBG("pen id--------=%d x=%d y=%d\n", p, x, y);
		//input_mt_slot(ts->input, 0);
		//input_mt_report_slot_state(ts->input,MT_TOOL_PEN, true);
		if (pen_down == 0x01) {  /* report hover function  */
			input_report_abs(idev, ABS_MT_PRESSURE, 0);
			input_report_abs(idev, ABS_MT_DISTANCE, 15);
		} else {
			input_report_abs(idev, ABS_MT_TOUCH_MAJOR, p);
			input_report_abs(idev, ABS_MT_PRESSURE, p);
		}

		input_report_key(ts->input, BTN_TOUCH, 1);
        // input_report_abs(ts->input, ABS_MT_TRACKING_ID, 0);
		convert_xy(ts, &x, &y);
		input_report_abs(idev, ABS_MT_POSITION_X, x);
		input_report_abs(idev, ABS_MT_POSITION_Y, y);
#if 0		
		/*report pen key*/
		input_report_key(idev, BTN_STYLUS, buf[3] & 0x04);	//btn1: barrel
		input_report_key(idev, BTN_STYLUS2, buf[3] & 0x10);	//btn2: eraser
#endif
        //	input_mt_sync(ts->input);
			
	} //else
    //input_mt_sync(ts->input);


	DBG("pen %x:%x:%x:%x:%x:%x:%x:%x\n",
            buf[0], buf[1], buf[2], buf[3],
            buf[4], buf[5], buf[6], buf[7]);
	DBG("    x=%d y=%d p=%d\n", x, y, p);

	if (pen_down == 0) {
		/*All Finger Up*/
		//input_report_key(ts->input, BTN_TOUCH, 0);
		//input_report_key(ts->input, BTN_TOOL_PEN, 0);
		//input_mt_sync(ts->input);
		input_mt_slot(idev, 0);
		input_mt_report_slot_state(idev, MT_TOOL_PEN, false);
		input_report_key(idev, BTN_TOUCH, 0); //for all finger up
		//force_release_pos(ts->client);
	}
	input_sync(idev);
}

#else	//for normal I2C
/*
 * Event reporting.
 */
static void elants_i2c_mt_event(struct elants_data *ts, u8 *buf)
{
	struct input_dev *input = ts->input;
	unsigned int n_fingers;
	u16 finger_state;
	int i;

	n_fingers = buf[FW_POS_STATE + 1] & 0x0f;
	finger_state = ((buf[FW_POS_STATE + 1] & 0x30) << 4) |
        buf[FW_POS_STATE];

	DBG("n_fingers: %u, state: %04x\n",  n_fingers, finger_state);

	for (i = 0; i < MAX_CONTACT_NUM && n_fingers; i++) {
		if (finger_state & 1) {
			unsigned int x, y, p, w;
			u8 *pos;

			pos = &buf[FW_POS_XY + i * 3];
			x = (((u16)pos[0] & 0xf0) << 4) | pos[1];
			y = (((u16)pos[0] & 0x0f) << 8) | pos[2];
			p = buf[FW_POS_PRESSURE + i];
			w = buf[FW_POS_WIDTH + i];

			DBG("    %d x=%d y=%d p=%d w=%d\n", i, x, y, p, w);

			if (ts->x_max) x = (x * ts->screen_x_max) / ts->x_max;
			if (ts->y_max) y = (y * ts->screen_y_max) / ts->y_max;
			if (REVERT_X) x = ts->screen_x_max - 1 - x;
			if (REVERT_Y) y = ts->screen_y_max - 1 - y;

			input_mt_slot(input, i);
			input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
	 		convert_xy(ts, &x, &y);
			input_event(input, EV_ABS, ABS_MT_POSITION_X, x);
			input_event(input, EV_ABS, ABS_MT_POSITION_Y, y);
			input_event(input, EV_ABS, ABS_MT_PRESSURE, p);
			input_event(input, EV_ABS, ABS_MT_TOUCH_MAJOR, w);

			n_fingers--;
		}

		finger_state >>= 1;
	}

	input_mt_sync_frame(input);
	input_sync(input);
}


static u8 elants_i2c_calculate_checksum(u8 *buf)
{
	u8 checksum = 0;
	u8 i;

	for (i = 0; i < FW_POS_CHECKSUM; i++)
		checksum += buf[i];

	return checksum;
}

static void elants_i2c_event(struct elants_data *ts, u8 *buf)
{
	u8 checksum = elants_i2c_calculate_checksum(buf);

	if (unlikely(buf[FW_POS_CHECKSUM] != checksum))
		ERR("%s: invalid checksum for packet %02x: %02x vs. %02x\n",
                 __func__, buf[FW_POS_HEADER], checksum, buf[FW_POS_CHECKSUM]);
	else if (unlikely(buf[FW_POS_HEADER] != HEADER_REPORT_10_FINGER))
                ERR("%s: unknown packet type: %02x\n", __func__, buf[FW_POS_HEADER]);
	else
		elants_i2c_mt_event(ts, buf);
}

#endif

static void  elan_ts_work_func(struct work_struct *work)
{
	const u8 wait_packet[] = { 0x64, 0x64, 0x64, 0x64 };
	struct elants_data *ts;// = private_ts;//_dev;
	struct i2c_client *client;// = ts->client;
#ifdef ELAN_HID_I2C
	u8 buf1[PACKET_SIZE] = { 0 };
#else
	int report_count, report_len;
#endif
	int i;
	int len;

	ts = private_ts;
	client = ts->client;

	len = i2c_master_recv(client, ts->buf, 67/*sizeof(ts->buf)*/);
	if (len < 0) {
		ERR("%s: failed to read data: %d\n", __func__, len);
		goto err_recv;
	}

#ifdef ELAN_DEBUG
	{
		char buf[250];
		int jj;
		for (jj=0; jj<len; jj++) sprintf(buf+jj*3, " %02x", ts->buf[jj]);
		DBG("i2c [%s ]\n", buf);
	}
#endif

	if (! ts->tp_enabled) return;

	switch (ts->state) {
	case ELAN_WAIT_RECALIBRATION:
#ifdef ELAN_HID_I2C	
		if (ts->buf[FW_HDR_TYPE + 4] == CMD_HEADER_REK) {
			memcpy(ts->cmd_resp, ts->buf, sizeof(ts->cmd_resp));
			complete(&ts->cmd_done);
			ts->state = ELAN_STATE_NORMAL;

			INFO("[elan] Calibration: %2x,%2x,%2x,%2x,%2x,%2x,%2x,%2x\n", 
				ts->buf[0], ts->buf[1], ts->buf[2], ts->buf[3],
				ts->buf[4], ts->buf[5], ts->buf[6], ts->buf[7]
			);
		}
#else
		if (ts->buf[FW_HDR_TYPE] == CMD_HEADER_REK) {
			memcpy(ts->cmd_resp, ts->buf, sizeof(ts->cmd_resp));
			complete(&ts->cmd_done);
			ts->state = ELAN_STATE_NORMAL;
		}
#endif
		break;

	case ELAN_WAIT_QUEUE_HEADER:
		if (ts->buf[FW_HDR_TYPE] != QUEUE_HEADER_NORMAL)
			break;

		ts->state = ELAN_STATE_NORMAL;
		/* fall through */

	case ELAN_STATE_NORMAL:

		switch (ts->buf[FW_HDR_TYPE]) {
#ifdef ELAN_HID_I2C		
		case CMD_HEADER_HID_I2C:  //0x43
			if (ts->buf[FW_HDR_TYPE + 4] == CMD_HEADER_REK)  //43 00 02 04 66 XX XX XX
				INFO("Calibration:");
			if (ts->buf[FW_HDR_TYPE + 4] == CMD_HEADER_RESP) //43 00 02 04 52 XX XX XX
				INFO("Response:");

			INFO(" %2x,%2x,%2x,%2x,%2x,%2x,%2x,%2x,%2x,%2x\n", 
				ts->buf[0], ts->buf[1], ts->buf[2], ts->buf[3],
				ts->buf[4], ts->buf[5], ts->buf[6], ts->buf[7],
				ts->buf[8], ts->buf[9]
			);	
			break;
#else
		case CMD_HEADER_HELLO:  //filter special packet: 0x55 0x52 0x66
		case CMD_HEADER_RESP:
		case CMD_HEADER_REK:
			break;
#endif	
		case QUEUE_HEADER_WAIT:  //0x64
			if (memcmp(ts->buf, wait_packet, sizeof(wait_packet))) {
				ERR("invalid wait packet %*ph\n", HEADER_SIZE, ts->buf);
			} else {
				ts->state = ELAN_WAIT_QUEUE_HEADER;
				udelay(30);
			}
			break;

#ifdef ELAN_HID_I2C
		case HID_I2C_FINGER_HEADER: //HID_I2C header = 0x3F
			ts->buf[1] = ts->buf[62];  //store finger number
			if(ts->buf[62] > 5)  //more than 5 finger
			{
				 //ERR("%s: second packet buf[62]: %x\n",__func__, ts->buf[62]);
				len = i2c_master_recv(client, buf1, sizeof(buf1));
				if (len < 0) {
				    ERR("%s: failed to read data: %d\n", __func__, len);
				     goto out;
				}
				for (i=3; i<67; i++)
				    ts->buf[55+i] = buf1[i];
			}
			elants_i2c_mt_event_HID_I2C_Finger(ts, ts->buf);
			break;
			
		case HID_I2C_PEN_HEADER: //HID_I2C PEN header = 0x0D
			elants_i2c_mt_event_HID_I2C_Pen(ts, ts->buf);
			break;
#else
		case QUEUE_HEADER_SINGLE:  //no buffer mode = 0x62
			elants_i2c_event(ts, &ts->buf[FW_HDR_TYPE]);
			break;

		case QUEUE_HEADER_NORMAL:  //buffer mode = 0x63
			report_count = ts->buf[FW_HDR_COUNT];
			if (report_count == 0 || report_count > 3) {
	                        ERR("bad report count: %*ph\n", HEADER_SIZE, ts->buf);
				break;
			}

			report_len = ts->buf[FW_HDR_LENGTH] / report_count;
			if (report_len != PACKET_SIZE) {
                                ERR("mismatching report length: %*ph\n", HEADER_SIZE, ts->buf);
				break;
			}

			for (i = 0; i < report_count; i++) {
				u8 *buf = ts->buf + HEADER_SIZE + i * PACKET_SIZE;
				elants_i2c_event(ts, buf);
			}
			break;
#endif
		default:
			ERR("unknown packet: %*ph\n", HEADER_SIZE, ts->buf);
			break;
		}
		break;
	}

 out:
	elan_enable_irq();
	return;// IRQ_HANDLED;

 err_recv:
	/* INT is low, do not enable*/
	queue_delayed_work(ts->elan_wq, &ts->ts_work, HZ/10);
	return;
}

static irqreturn_t elants_i2c_irq(int irq, void *_dev)
{
	struct elants_data *ts = (struct elants_data *)_dev;//private_ts;
	struct device *dev = &(ts->client->dev);
	DBG("*IRQ*\n");
	pm_wakeup_event(dev, ELAN_EVENT_PROCESSING_TIMEOUT);
	set_suspend_lock(500);
	elan_disable_irq();
	if (private_ts->suspend_state == ELAN_SUSPENDED) {
		// wait for full resume
		private_ts->suspend_state = ELAN_SUSPENDED_IRQ;
	} else {
		queue_delayed_work(ts->elan_wq, &ts->ts_work, HZ/1000);
	}
	return IRQ_HANDLED;
}

/*
 * sysfs interface
 */
static ssize_t calibrate_store(struct device *dev,
                               struct device_attribute *attr,
                               const char *buf, size_t count)
{
	struct elants_data *ts = private_ts;
	int error;

	error = mutex_lock_interruptible(&ts->sysfs_mutex);
	if (error)
		return error;

	error = elants_i2c_calibrate(ts);

	mutex_unlock(&ts->sysfs_mutex);
	return error ?: count;
}

/*
static ssize_t write_update_fw(struct device *dev,
                               struct device_attribute *attr,
                               const char *buf, size_t count)
{
	struct elants_data *ts = private_ts;
	int error;

	error = mutex_lock_interruptible(&ts->sysfs_mutex);
	if (error)
		return error;

	error = elants_i2c_fw_update(ts);
	INFO("firmware update result: %d\n", error);

	mutex_unlock(&ts->sysfs_mutex);
	return error ?: count;
}
*/

static ssize_t vendor_show(struct device *dev,
                             struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "Elan EKTH3908\n");
}

static ssize_t show_iap_mode(struct device *dev,
                             struct device_attribute *attr, char *buf)
{
	struct elants_data *ts = private_ts;
	return sprintf(buf, "%s\n",
                   ts->iap_mode == ELAN_IAP_OPERATIONAL ? "Normal" : "Recovery");
}

static ssize_t hw_reset_store(struct device *dev,
		struct device_attribute *attr,
		const char *buf, size_t count)
{
	elants_i2c_hw_reset();
	INFO("HW reset.\n");
	return count;
}

static DEVICE_ATTR(vendor, S_IRUGO, vendor_show, NULL);
static DEVICE_ATTR(calibrate, S_IWUSR, NULL, calibrate_store);
static DEVICE_ATTR(iap_mode, S_IRUGO, show_iap_mode, NULL);
//static DEVICE_ATTR(update_fw, S_IWUSR, NULL, write_update_fw);
static DEVICE_ATTR(reset, S_IWUSR, NULL, hw_reset_store);


struct elants_version_attribute {
	struct device_attribute dattr;
	size_t field_offset;
	size_t field_size;
};

#define __ELANTS_FIELD_SIZE(_field)					\
	sizeof(((struct elants_data *)NULL)->_field)
#define __ELANTS_VERIFY_SIZE(_field)                        \
	(BUILD_BUG_ON_ZERO(__ELANTS_FIELD_SIZE(_field) > 2) +   \
	 __ELANTS_FIELD_SIZE(_field))
#define ELANTS_VERSION_ATTR(_field)                                 \
	struct elants_version_attribute elants_ver_attr_##_field = {	\
		.dattr = __ATTR(_field, S_IRUGO,                            \
                        elants_version_attribute_show, NULL),       \
		.field_offset = offsetof(struct elants_data, _field),       \
		.field_size = __ELANTS_VERIFY_SIZE(_field),                 \
	}

static ssize_t elants_version_attribute_show(struct device *dev,
                                             struct device_attribute *dattr,
                                             char *buf)
{
	struct elants_data *ts = private_ts;
	struct elants_version_attribute *attr =
		container_of(dattr, struct elants_version_attribute, dattr);
	u8 *field = (u8 *)((char *)ts + attr->field_offset);
	unsigned int fmt_size;
	unsigned int val;

	if (attr->field_size == 1) {
		val = *field;
		fmt_size = 2; /* 2 HEX digits */
	} else {
		val = *(u16 *)field;
		fmt_size = 4; /* 4 HEX digits */
	}

	return sprintf(buf, "%0*x\n", fmt_size, val);
}

static ELANTS_VERSION_ATTR(fw_version);
static ELANTS_VERSION_ATTR(hw_version);
static ELANTS_VERSION_ATTR(test_version);
static ELANTS_VERSION_ATTR(solution_version);
static ELANTS_VERSION_ATTR(bc_version);
static ELANTS_VERSION_ATTR(iap_version);

static ssize_t elants_run_update_store(struct device *dev,
                struct device_attribute *attr, const char *buf, size_t count)
{
	int ret;

	if (mutex_lock_interruptible(&private_ts->sysfs_mutex)) return -EBUSY;
        ret = elants_i2c_fw_update(private_ts);
	mutex_unlock(&private_ts->sysfs_mutex);

        return ret==0 ? count : ret;
}
static DEVICE_ATTR(run_update, 0200, NULL, elants_run_update_store);

static ssize_t firmware_binary_read(struct file *f, struct kobject *kobj,
                struct bin_attribute *attr, char *buf, loff_t off, size_t size)
{
        if (off >= firmware_size) return 0;
        if (off + size > firmware_size) size = firmware_size - off;
        memcpy(buf, firmware_file + off, size);
        return size;
}

static ssize_t firmware_binary_write(struct file *f, struct kobject *kobj,
                struct bin_attribute *attr, char *buf, loff_t off, size_t size)
{
        if (! firmware_file) firmware_file = kzalloc(MAX_FIRMWARE_SIZE, GFP_KERNEL);
        if (! firmware_file) return -ENOMEM;
        if (off + size > MAX_FIRMWARE_SIZE) return -EFBIG;
        memcpy(firmware_file+off, buf, size);
        firmware_size = off + size;
        return size;
}

static struct bin_attribute firmware_attribute = {
    .attr = { .name = "firmware", .mode = 0600 },
    .read = firmware_binary_read,
    .write = firmware_binary_write,
    .size = 0,
};


/*
static struct bin_attribute trail_attribute = {
    .attr = { .name = "trail", .mode = 0444 },
    .read = elants_trail_read,
    .size = 0,
};
*/

static struct kobject *android_touch_kobj;

static int elan_touch_sysfs_init(void)
{
	int ret = -1;

	android_touch_kobj = kobject_create_and_add("android_touch", NULL);
	if (android_touch_kobj) {
		ret  = sysfs_create_file(android_touch_kobj, &dev_attr_vendor.attr);
		ret |= sysfs_create_file(android_touch_kobj, &dev_attr_calibrate.attr);
		//ret |= sysfs_create_file(android_touch_kobj, &dev_attr_update_fw.attr);
		ret |= sysfs_create_file(android_touch_kobj, &dev_attr_iap_mode.attr);
		ret |= sysfs_create_file(android_touch_kobj, &dev_attr_reset.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_fw_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_hw_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_test_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_solution_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_bc_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &elants_ver_attr_iap_version.dattr.attr);
		ret |= sysfs_create_file(android_touch_kobj, &dev_attr_run_update.attr);
		ret |= sysfs_create_bin_file(android_touch_kobj, &firmware_attribute);
		//ret |= sysfs_create_bin_file(android_touch_kobj, &trail_attribute);
	}
	if (ret) {
		ERR("sysfs init falied\n");
		return ret;
	}
	return 0;
}

static int elants_i2c_detect(struct i2c_client *client, struct i2c_board_info *info)
{
        struct i2c_adapter *adapter = client->adapter;
        if (DEVICE_I2C_ID == adapter->nr) {
                INFO("detected ektH3908 at adapter %d, address 0x%02x", i2c_adapter_id(adapter), client->addr);
                strcpy(info->type, "ektH3908");
                return 0;
        } else {
                return -ENODEV;
        }
}

static int elants_i2c_probe(struct i2c_client *client,
                            const struct i2c_device_id *id)
{
	union i2c_smbus_data dummy;
	struct elants_data *ts;
	int error;

	INFO("probe...version %s\n", DRV_VERSION);
	
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		ERR("%s: i2c check functionality error\n", DEVICE_NAME);
		return -ENXIO;
	}

	private_ts = ts = devm_kzalloc(&client->dev, sizeof(struct elants_data), GFP_KERNEL);
	if (!ts) return -ENOMEM;

	ts->client = client;
	i2c_set_clientdata(client, ts);

	mutex_init(&ts->sysfs_mutex);
	mutex_init(&ts->irq_mutex);
	init_completion(&ts->cmd_done);

        ts->vcc33 = devm_regulator_get(&client->dev, "vcc-ctp");
        if (IS_ERR(ts->vcc33)) {
		ERR("Failed to get 'vcc33' regulator\n");
                return -ENOENT;
        }

	ts->reset_gpio = of_get_named_gpio_flags(client->dev.of_node, "elan,reset-gpio", 0, NULL);
	if (!gpio_is_valid(ts->reset_gpio)) {
		ERR("failed to get reset_gpio_pin\n");
                return -ENOENT;
	}

        //get int status from dts
        ts->intr_gpio = of_get_named_gpio_flags(client->dev.of_node, "elan,irq-gpio", 0, NULL);
        if (!gpio_is_valid(ts->intr_gpio)) {
                ERR("failed to get intr gpio\n");
		return -ENOENT;
	}

	client->irq = gpio_to_irq(ts->intr_gpio);
	DBG("reset_gpio = %d \n",ts->reset_gpio);
	DBG("intr_gpio = %d \n", ts->intr_gpio);
	DBG("irq_num = %d\n", client->irq);

        error = enable_gpio_wakeup_src(ts->intr_gpio);
        if (error < 0) {
                ERR("%s can't enable wakeup src GPIO:%d\n",__func__,ts->intr_gpio);
        }else{
                DBG(" %s enable wakeup src success gpio=%d\n",__func__,ts->intr_gpio);
        }

        error = gpio_request(ts->intr_gpio, "tp_irq");
        gpio_direction_input(ts->intr_gpio);

	elan_power_on();

        /* Make sure there is something at this address */
        if (i2c_smbus_xfer(client->adapter, client->addr, 0, I2C_SMBUS_READ, 0, I2C_SMBUS_BYTE, &dummy) < 0) {
                ERR("nothing at this address\n");
                return -ENXIO;
        }

        error = elants_i2c_initialize(ts);
        if (error) {
                ERR("failed to initialize: %d\n", error);
                return error;
        }

	ts->input = devm_input_allocate_device(&client->dev);
	if (!ts->input) {
		ERR("Failed to allocate input device\n");
		return -ENOMEM;
	}

	ts->input->name = "Elan Touchscreen";
	ts->input->id.bustype = BUS_I2C;

	ts->screen_x_max = ts->x_max;
	ts->screen_y_max = ts->y_max;

	__set_bit(BTN_TOUCH, ts->input->keybit);
	__set_bit(EV_ABS, ts->input->evbit);
	__set_bit(EV_KEY, ts->input->evbit);
	__set_bit(BTN_TOOL_PEN, ts->input->keybit);

	/* Single touch input params setup */
	input_set_abs_params(ts->input, ABS_X, 0, ts->screen_x_max, 0, 0);
	input_set_abs_params(ts->input, ABS_Y, 0, ts->screen_y_max, 0, 0);
	input_set_abs_params(ts->input, ABS_PRESSURE, 0, 255, 0, 0);
	//input_abs_set_res(ts->input, ABS_X, ts->x_res);
	//input_abs_set_res(ts->input, ABS_Y, ts->y_res);

	/* Multitouch input params setup */
	error = input_mt_init_slots(ts->input, MAX_CONTACT_NUM,
                                INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (error) {
                ERR("failed to initialize MT slots: %d\n", error);
		return error;
	}

	input_set_abs_params(ts->input, ABS_MT_TOOL_TYPE, 0, MT_TOOL_MAX, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_X, 0, ts->screen_x_max, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_Y, 0, ts->screen_y_max, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	//input_abs_set_res(ts->input, ABS_MT_POSITION_X, ts->x_res);
	//input_abs_set_res(ts->input, ABS_MT_POSITION_Y, ts->y_res);
  
	input_set_drvdata(ts->input, ts);
	i2c_set_clientdata(client, ts);

	error = input_register_device(ts->input);
	if (error) {
                ERR("unable to register input device: %d\n", error);
		return error;
	}

	ts->elan_wq = create_singlethread_workqueue("elan_wq");
	if (IS_ERR(ts->elan_wq)) {
		ERR("[elan error] failed to create kernel thread: %d\n", (int)PTR_ERR(ts->elan_wq));
		return error;
	}
	INIT_DELAYED_WORK(&ts->ts_work, elan_ts_work_func);
	INIT_WORK(&ts->reinit_work, elan_reinit_work_func);
	INIT_DELAYED_WORK(&ts->ts_up_work, elan_up_work_func);

	error = elan_touch_sysfs_init();
	if (error) {
		ERR("failed to create sysfs attributes: %d\n", error);
	}

	register_touchpower_callback(tp_enable, is_tp_enabled, ts);

	error = devm_request_threaded_irq(&client->dev, client->irq,
                                      elants_i2c_irq, NULL,
                                      IRQF_TRIGGER_LOW | IRQF_NO_SUSPEND,
                                      client->name, ts);
	if (error) {
		ERR("request irq failed");
		return error;
	}
	ts->tp_enabled = true;
	ts->irq_enabled = true;
	ts->suspend_state = ELAN_ACTIVE;

	device_init_wakeup(&client->dev, true);
	INFO("Touch Screen(I2C BUS) driver probe successfully\n");
	return 0;
}

static int elants_i2c_remove(struct i2c_client *client)
{
	device_init_wakeup(&client->dev, false);
	return 0;
}

static int __maybe_unused elants_i2c_suspend(struct device *dev)
{
	struct elants_data *ts = private_ts;
	struct i2c_client *client = ts->client;

	/* Command not support in IAP recovery mode */
	if (ts->iap_mode != ELAN_IAP_OPERATIONAL)
		return -EBUSY;

	INFO("suspend %s\n", suspend_state_partial ? "normal" : "deep");
	if(suspend_state_partial) {
		enable_irq_wake(client->irq);
		private_ts->suspend_state = ELAN_SUSPENDED;
	} else {
		elan_power_off();
	}
	return 0;
}

static void elan_reinit_work_func(struct work_struct *work)
{
	struct elants_data *ts = private_ts;
	elan_power_on();
	if (ts->tp_enabled) {
		elan_set_active_mode();
	} else {
		elan_set_sleep_mode();
	}
	//elants_i2c_initialize(ts);
	queue_delayed_work(ts->elan_wq, &ts->ts_work, HZ/10);
}

static int __maybe_unused elants_i2c_resume(struct device *dev)
{
	struct elants_data *ts = private_ts;
	struct i2c_client *client = ts->client;

	INFO("resume start\n");
	if(suspend_state_partial) {
		disable_irq_wake(client->irq);
		if (private_ts->suspend_state == ELAN_SUSPENDED_IRQ) {
			private_ts->suspend_state = ELAN_ACTIVE;
			queue_delayed_work(ts->elan_wq, &ts->ts_work, HZ/1000);
		} else {
			private_ts->suspend_state = ELAN_ACTIVE;
		}
	} else {
		queue_work(ts->elan_wq, &ts->reinit_work);
	}
	ts->state = ELAN_STATE_NORMAL;
	INFO("resume complete\n");
	return 0;
}

static SIMPLE_DEV_PM_OPS(elants_i2c_pm_ops,
                         elants_i2c_suspend, elants_i2c_resume);

static const struct i2c_device_id elants_i2c_id[] = {
	{ DEVICE_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, elants_i2c_id);

#ifdef CONFIG_ACPI
static const struct acpi_device_id elants_acpi_id[] = {
	{ "ELAN0001", 0 },
	{ }
};
MODULE_DEVICE_TABLE(acpi, elants_acpi_id);
#endif

#ifdef CONFIG_OF
static const struct of_device_id elants_of_match[] = {
	{ .compatible = "elan,ekth3500" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, elants_of_match);
#endif

static struct i2c_driver elants_i2c_driver = {
	.probe = elants_i2c_probe,
	.remove = elants_i2c_remove,
	.id_table = elants_i2c_id,
	.driver = {
		.name = DEVICE_NAME,
		.pm = &elants_i2c_pm_ops,
		.acpi_match_table = ACPI_PTR(elants_acpi_id),
		.of_match_table = of_match_ptr(elants_of_match),
		.probe_type = PROBE_PREFER_ASYNCHRONOUS, // Linux-4.2 or higher
	},
};
module_i2c_driver(elants_i2c_driver);

module_param(xmax, int, S_IRUGO | S_IWUSR);
module_param(ymax, int, S_IRUGO | S_IWUSR);
module_param(xrevert, int, S_IRUGO | S_IWUSR);
module_param(yrevert, int, S_IRUGO | S_IWUSR);
module_param(xyswap, int, S_IRUGO | S_IWUSR);

MODULE_AUTHOR("Scott Liu <scott.liu@emc.com.tw>");
MODULE_DESCRIPTION("Elan I2c Touchscreen driver");
MODULE_VERSION(DRV_VERSION);
MODULE_LICENSE("GPL");
