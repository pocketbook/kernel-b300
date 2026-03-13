#include <linux/module.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/async.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/ioport.h>
#include <asm/irq.h>
#include <asm/io.h>
#include <asm/uaccess.h>
#include <linux/kthread.h>

#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/jiffies.h>
#include <linux/miscdevice.h>

#include <linux/cdev.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <asm/ioctl.h>

#include "../init-input.h"
//#include <linux/sys_config.h>

#include <linux/gpio.h>
#include <linux/suspend.h>

//#define DBG(s...)
#define DBG(s...) printk(s)
#define INF(s...) printk(s)
#define ERR(s...) printk(s)

#define KX122_NAME "kx122"

#define KX122_I2C_ADDR 0x1e

//#define KX122_SWAP_XY

#define KX122_DEFAULT_RATE            12
#define KX122_DEFAULT_INT_DELAY       4
#define KX122_DEFAULT_TILT_LL         0x0c
#define KX122_DEFAULT_TILT_HL         0x2a
#define KX122_DEFAULT_TILT_HYST       0x14

#define KX122_REG_XOUTL    0x06
#define KX122_REG_XOUTH    0x07
#define KX122_REG_YOUTL    0x08
#define KX122_REG_YOUTH    0x09
#define KX122_REG_ZOUTL    0x0a
#define KX122_REG_ZOUTH    0x0b
#define KX122_REG_WHOAMI   0x0f
#define KX122_REG_INTREL   0x17
#define KX122_REG_CNTL1    0x18
#define KX122_REG_CNTL2    0x19
#define KX122_REG_CNTL3    0x1a
#define KX122_REG_ODCNTL   0x1b
#define KX122_REG_INTC1    0x1c
#define KX122_REG_INTC2    0x1d
#define KX122_REG_INTC3    0x1e
#define KX122_REG_INTC4    0x1f
#define KX122_REG_INTC5    0x20

#define KX122_REG_TILTPOS  0x10
#define KX122_REG_TILTPREV 0x11
#define KX122_REG_TILTTM   0x22
#define KX122_REG_TILTLL   0x32
#define KX122_REG_TILTHL   0x33
#define KX122_REG_HYSTSET  0x34

#define CNTL1_PC1   (1UL << 7)  // 0=standby 1=operating
#define CNTL1_HIRES (1UL << 6)  // 0=8bit 1=16bit
#define CNTL1_DRDYE (1UL << 5)  // 1=int on new data ready
#define CNTL1_GS_2G (0UL << 3)
#define CNTL1_GS_4G (1UL << 3)
#define CNTL1_GS_8G (2UL << 3)
#define CNTL1_TDTE  (1UL << 2)  // 1=single/double tap enable
#define CNTL1_WUFE  (1UL << 1)  // 1=motion detection enable
#define CNTL1_TPE   (1UL << 0)  // 1=tilt detect enable

#define CNTL2_SRST  (1UL << 7)  // 1=reboot
#define CNTL2_COTC  (1UL << 6)  // 1=test
#define CNTL2_LEM   (1UL << 5)  // 1=generate int on LE tilt
#define CNTL2_RIM   (1UL << 4)  // 1=generate int on RI tilt
#define CNTL2_DOM   (1UL << 3)  // 1=generate int on DO tilt
#define CNTL2_UPM   (1UL << 2)  // 1=generate int on UP tilt
#define CNTL2_FDM   (1UL << 1)  // 1=generate int on FD tilt
#define CNTL2_FUM   (1UL << 0)  // 1=generate int on FU tilt

#define CNTL3_TPDR_1HZ5   (0UL << 6) // tilt pos data rate
#define CNTL3_TPDR_6HZ25  (1UL << 6)
#define CNTL3_TPDR_12HZ5  (2UL << 6)
#define CNTL3_TPDR_50HZ   (3UL << 6)

#define CNTL3_OTDT_50HZ   (0UL << 3) // tap detect data rate
#define CNTL3_OTDT_100HZ  (1UL << 3)
#define CNTL3_OTDT_200HZ  (2UL << 3)
#define CNTL3_OTDT_400HZ  (3UL << 3)
#define CNTL3_OTDT_12HZ5  (4UL << 3)
#define CNTL3_OTDT_25HZ   (5UL << 3)
#define CNTL3_OTDT_800HZ  (6UL << 3)
#define CNTL3_OTDT_1600HZ (7UL << 3)

#define CNTL3_OWUF_0HZ781 (0UL << 0) // motion detect data rate
#define CNTL3_OWUF_1HZ563 (1UL << 0)
#define CNTL3_OWUF_3HZ125 (2UL << 0)
#define CNTL3_OWUF_6HZ25  (3UL << 0)
#define CNTL3_OWUF_12HZ5  (4UL << 0)
#define CNTL3_OWUF_25HZ   (5UL << 0)
#define CNTL3_OWUF_50HZ   (6UL << 0)
#define CNTL3_OWUF_100HZ  (7UL << 0)

#define ODCNTL_FILTER_ON    (0UL << 7)
#define ODCNTL_FILTER_OFF   (1UL << 7)
#define ODCNTL_FREQ_ODR9    (0UL << 6) // filter corner freq = ODR/9
#define ODCNTL_FREQ_ODR2    (1UL << 6) // filter corner freq = ODR/2
#define ODCNTL_ODR_12HZ5    (0UL << 0)
#define ODCNTL_ODR_25HZ     (1UL << 0)
#define ODCNTL_ODR_50HZ     (2UL << 0)
#define ODCNTL_ODR_100HZ    (3UL << 0)
#define ODCNTL_ODR_200HZ    (4UL << 0)
#define ODCNTL_ODR_400HZ    (5UL << 0)
#define ODCNTL_ODR_800HZ    (6UL << 0)
#define ODCNTL_ODR_1600HZ   (7UL << 0)
#define ODCNTL_ODR_0HZ781   (8UL << 0)
#define ODCNTL_ODR_1HZ563   (9UL << 0)
#define ODCNTL_ODR_3HZ125  (10UL << 0)
#define ODCNTL_ODR_6HZ25   (11UL << 0)
#define ODCNTL_ODR_3200HZ  (12UL << 0)
#define ODCNTL_ODR_6400HZ  (13UL << 0)
#define ODCNTL_ODR_12800HZ (14UL << 0)
#define ODCNTL_ODR_25600HZ (15UL << 0)

#define INTC1_PW1_50US      (0UL << 6)
#define INTC1_PW1_1ODR      (1UL << 6)
#define INTC1_PW1_2ODR      (2UL << 6)
#define INTC1_PW1_4ODR      (3UL << 6)
#define INTC1_INT1EN        (1UL << 5) // 1=enable int
#define INTC1_INT1POL       (1UL << 4) // 0=low 1=high
#define INTC1_INT1PULSE     (1UL << 3) // 0=latch 1=pulse

#define INTC2_AOI           (1UL << 6)  // 0=OR 1=AND
#define INTC2_XN            (1UL << 5)  // -X motion int
#define INTC2_XP            (1UL << 4)  // +X motion int
#define INTC2_YN            (1UL << 3)  // -Y motion int
#define INTC2_YP            (1UL << 2)  // +Y motion int
#define INTC2_ZN            (1UL << 1)  // -Z motion int
#define INTC2_ZP            (1UL << 0)  // +Z motion int

#define INTC3_TLE           (1UL << 5)  // -X tap int
#define INTC3_TRI           (1UL << 4)  // +X tap int
#define INTC3_TDO           (1UL << 3)  // -Y tap int
#define INTC3_TUP           (1UL << 2)  // +Y tap int
#define INTC3_TFD           (1UL << 1)  // -Z tap int
#define INTC3_TFU           (1UL << 0)  // +Z tap int

#define INTC4_FFI1          (1UL << 7)  // free fall int
#define INTC4_BFI1          (1UL << 6)  // buffer full int
#define INTC4_WMI1          (1UL << 5)  // watermark int
#define INTC4_DRDYI1        (1UL << 4)  // data ready int
#define INTC4_TDTI1         (1UL << 2)  // tap/doubletap int
#define INTC4_WUFI1         (1UL << 1)  // motion detect int
#define INTC4_TPI1          (1UL << 0)  // tilt position int

#define INTC5_PW2_50US      (0UL << 6)
#define INTC5_PW2_1ODR      (1UL << 6)
#define INTC5_PW2_2ODR      (2UL << 6)
#define INTC5_PW2_4ODR      (3UL << 6)
#define INTC5_INT2EN        (1UL << 5) // 1=enable int
#define INTC5_INT2POL       (1UL << 4) // 0=low 1=high
#define INTC5_INT2PULSE     (1UL << 3) // 0=latch 1=pulse
#define INTC5_ACLR2         (1UL << 1) // 1=autoclear int2 src
#define INTC5_ACLR1         (1UL << 0) // 1=autoclear int1 src

#define INTC6_FFI2          (1UL << 7)  // free fall int
#define INTC6_BFI2          (1UL << 6)  // buffer full int
#define INTC6_WMI2          (1UL << 5)  // watermark int
#define INTC6_DRDYI2        (1UL << 4)  // data ready int
#define INTC6_TDTI2         (1UL << 2)  // tap/doubletap int
#define INTC6_WUFI2         (1UL << 1)  // motion detect int
#define INTC6_TPI2          (1UL << 0)  // tilt position int

#define TILTPOS_LE          (1UL << 5)  // -X tilt
#define TILTPOS_RI          (1UL << 4)  // +X tilt
#define TILTPOS_DO          (1UL << 3)  // -Y tilt
#define TILTPOS_UP          (1UL << 2)  // +Y tilt
#define TILTPOS_FD          (1UL << 1)  // -Z tilt
#define TILTPOS_FU          (1UL << 0)  // +Z tilt


static struct sensor_config_info gsensor_info =
{
	.input_type = GSENSOR_TYPE,
};

struct kx122_data {
	struct i2c_client *client;
	struct input_dev *input_dev;
	struct workqueue_struct *wq;
	struct delayed_work work;
	int x;
	int y;
	int z;
	int enable;
	volatile int suspended;
	int irq_enabled;
	int irq_pending;
	int button;
	int orientation;
	int intmask;
	int rate;
	int delay;
	int sensitivity;
	int tilt_ll;
	int tilt_hl;
	int tilt_hyst;
};

static struct kx122_data *kx;

static int sensor_started = 0;

static uint32_t btn_xm;
static uint32_t btn_xp;
static uint32_t btn_ym;
static uint32_t btn_yp;

static const unsigned short kx122_i2c_addr[] = { KX122_I2C_ADDR,I2C_CLIENT_END };

static int kx122_write_reg(uint8_t addr, uint8_t data)
{
	return i2c_smbus_write_byte_data(kx->client, addr, data);
}

static int kx122_read_reg(uint8_t addr)
{
	return i2c_smbus_read_byte_data(kx->client, addr);
}

static int kx122_read_regs(uint8_t addr, uint8_t *data, int len)
{
	struct i2c_client *client = kx->client;
        struct i2c_msg msgs[] = {
                {
                        .addr = client->addr,
                        .flags = client->flags,
                        .len = 1,
                        .buf = &addr,
                },
                {
                        .addr = client->addr,
                        .flags = client->flags | I2C_M_RD,
                        .len = len,
                        .buf = data,
                },
        };
        return i2c_transfer(client->adapter, msgs, 2);
}

static void kx122_read_position(void)
{
	uint8_t data[6] = { 0,0,0,0,0,0 };
	kx122_read_regs(KX122_REG_XOUTL, data, 6);
	kx->x = data[0] + (data[1] << 8); if (kx->x >=32768) kx->x -= 65536;
	kx->y = data[2] + (data[3] << 8); if (kx->y >=32768) kx->y -= 65536;
	kx->z = data[4] + (data[5] << 8); if (kx->z >=32768) kx->z -= 65536;
}

static int kx122_read_direction(void)
{
	int tilt = kx122_read_reg(KX122_REG_TILTPOS);
	if (tilt & TILTPOS_LE) {
		return btn_xm;
	} else if (tilt & TILTPOS_RI) {
		return btn_xp;
	} else if (tilt & TILTPOS_DO) {
		return btn_ym;
	} else if (tilt & TILTPOS_UP) {
		return btn_yp;
	} else {
		return BTN_Z;
	}
}

static int button_to_orientation(int btn)
{
	switch (btn) {
		default:        return 0;
		case BTN_NORTH: return 3;
		case BTN_WEST:  return 1;
		case BTN_EAST:  return 2;
		case BTN_Z:     return -1;
	}
}

int kx122_detect(struct i2c_client *client, struct i2c_board_info *info)
{
	struct i2c_adapter *adapter = client->adapter;
	int devid;

	DBG("detect @%d\n", adapter->nr);

	if (! sensor_started) {

		if (input_sensor_startup(&(gsensor_info.input_type))) {
			ERR("input_sensor_startup failed\n");
	                return -1;
		}
	        if (input_sensor_init(&(gsensor_info.input_type))) {
			ERR("input_sensor_init failed\n");
			return -1;
		}

		input_set_power_enable(&(gsensor_info.input_type), 1);
		sensor_started = 1;
	}

	if (gsensor_info.twi_id != adapter->nr) return -ENODEV;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		ERR("%s: i2c check functionality error\n", __func__);
		return -ENODEV;
	}

	devid = i2c_smbus_read_byte_data(client, KX122_REG_WHOAMI);
	if (devid != 0x1b) {
		ERR("%s: unknown device id %x\n", __func__, devid);
		return -ENODEV;
	}

	INF("Detected chip %02x at adapter %d, address 0x%02x\n",
		devid, i2c_adapter_id(adapter), client->addr);

	strlcpy(info->type, KX122_NAME, I2C_NAME_SIZE);
	return 0;
}

static void kx122_disable(void)
{
	kx122_write_reg(KX122_REG_CNTL1, 0);
	kx->x = kx->y = kx->z = 0;
}

static void kx122_setup(void)
{
	uint8_t ctl1, ctl2, ctl3, dr;

	kx122_disable();
	if (! kx->enable) return;

	if (kx->rate < 1) {
		kx->rate = 0; dr = ODCNTL_ODR_0HZ781;
	} else if (kx->rate <= 2) {
		kx->rate = 2; dr = ODCNTL_ODR_1HZ563;
	} else if (kx->rate <= 4) {
		kx->rate = 4; dr = ODCNTL_ODR_3HZ125;
	} else if (kx->rate <= 6) {
		kx->rate = 6; dr = ODCNTL_ODR_6HZ25;
	} else if (kx->rate <= 12) {
		kx->rate = 12; dr = ODCNTL_ODR_12HZ5;
	} else if (kx->rate <= 25) {
		kx->rate = 25; dr = ODCNTL_ODR_25HZ;
	} else if (kx->rate <= 50) {
		kx->rate = 50; dr = ODCNTL_ODR_50HZ;
	} else if (kx->rate <= 100) {
		kx->rate = 100; dr = ODCNTL_ODR_100HZ;
	} else if (kx->rate <= 200) {
		kx->rate = 200; dr = ODCNTL_ODR_200HZ;
	} else if (kx->rate <= 400) {
		kx->rate = 400; dr = ODCNTL_ODR_400HZ;
	} else if (kx->rate <= 800) {
		kx->rate = 800; dr = ODCNTL_ODR_800HZ;
	} else {
		kx->rate = 1600; dr = ODCNTL_ODR_1600HZ;
	}
	if (kx->delay > 127) kx->delay = 127;

	ctl1 = CNTL1_HIRES | CNTL1_GS_4G | CNTL1_TPE;
	ctl2 = CNTL2_LEM | CNTL2_RIM | CNTL2_DOM | CNTL2_UPM | CNTL2_FDM | CNTL2_FUM;
	ctl3 = CNTL3_TPDR_12HZ5;

	kx122_write_reg(KX122_REG_CNTL1, ctl1);
	kx122_write_reg(KX122_REG_CNTL2, ctl2);
	kx122_write_reg(KX122_REG_CNTL3, ctl3);
	kx122_write_reg(KX122_REG_ODCNTL, ODCNTL_FILTER_ON | ODCNTL_FREQ_ODR2 | dr);
	kx122_write_reg(KX122_REG_INTC1, INTC1_INT1EN);
	kx122_write_reg(KX122_REG_INTC2, 0);
	kx122_write_reg(KX122_REG_INTC3, 0);
	kx122_write_reg(KX122_REG_INTC4, INTC4_TPI1);
	kx122_write_reg(KX122_REG_INTC5, 0 /*INTC5_ACLR2 | INTC5_ACLR1*/);
	kx122_write_reg(KX122_REG_TILTTM, kx->delay);
	kx122_write_reg(KX122_REG_TILTLL, kx->tilt_ll);
	kx122_write_reg(KX122_REG_TILTHL, kx->tilt_hl);
	kx122_write_reg(KX122_REG_HYSTSET, kx->tilt_hyst);

	kx122_write_reg(KX122_REG_CNTL1, CNTL1_PC1 | ctl1);
}

static ssize_t kx122_vendor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%s\n", "KX122");
}

static ssize_t kx122_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->enable);
}

static ssize_t kx122_enable_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->enable = value ? 1 : 0;
	kx122_setup();
	return count;
}

static ssize_t kx122_position_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	kx122_read_position();
	#ifndef KX122_SWAP_XY
	return sprintf(buf, "%d %d %d\n", kx->x, kx->y, -kx->z);
	#else
	return sprintf(buf, "%d %d %d\n", kx->y, kx->x, -kx->z);
	#endif
}

static ssize_t kx122_orientation_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int btn = kx122_read_direction();
	kx->orientation = button_to_orientation(btn);
	return sprintf(buf, "%d\n", kx->orientation);
}

static ssize_t kx122_rate_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->rate);
}

static ssize_t kx122_rate_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->rate = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_delay_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->delay);
}

static ssize_t kx122_delay_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->delay = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_sensitivity_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->sensitivity);
}

static ssize_t kx122_sensitivity_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->sensitivity = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_tilt_ll_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->tilt_ll);
}

static ssize_t kx122_tilt_ll_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->tilt_ll = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_tilt_hl_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->tilt_hl);
}

static ssize_t kx122_tilt_hl_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->tilt_hl = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_tilt_hyst_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kx->tilt_hyst);
}

static ssize_t kx122_tilt_hyst_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value))
		return -EINVAL;

	kx->tilt_hyst = value;
	kx122_setup();
	return count;
}

static ssize_t kx122_reg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	uint8_t data[0x40];
	int reg, len=0;

	kx122_read_regs(0, data, sizeof(data));
	for (reg=0; reg<0x40; reg++) {
		len += snprintf(buf+len, 4096-len, "%02x: %02x\n", reg, data[reg]);
	}
	return len;
}

static ssize_t kx122_reg_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int reg, val;
	int ret;

 	if (sscanf(buf, "%x %x", &reg, &val) < 2) return -EINVAL;
	ret = kx122_write_reg(reg, val);
	return (ret == 0) ? count : ret;
}

static DEVICE_ATTR(vendor, S_IRUGO, kx122_vendor_show, NULL);
static DEVICE_ATTR(enable, S_IRUGO|S_IWUSR, kx122_enable_show, kx122_enable_store);
static DEVICE_ATTR(position, S_IRUGO, kx122_position_show, NULL);
static DEVICE_ATTR(orientation, S_IRUGO, kx122_orientation_show, NULL);
static DEVICE_ATTR(rate, S_IRUGO|S_IWUSR, kx122_rate_show, kx122_rate_store);
static DEVICE_ATTR(delay, S_IRUGO|S_IWUSR, kx122_delay_show, kx122_delay_store);
static DEVICE_ATTR(sensitivity, S_IRUGO|S_IWUSR, kx122_sensitivity_show, kx122_sensitivity_store);
static DEVICE_ATTR(tilt_ll, S_IRUGO|S_IWUSR, kx122_tilt_ll_show, kx122_tilt_ll_store);
static DEVICE_ATTR(tilt_hl, S_IRUGO|S_IWUSR, kx122_tilt_hl_show, kx122_tilt_hl_store);
static DEVICE_ATTR(tilt_hyst, S_IRUGO|S_IWUSR, kx122_tilt_hyst_show, kx122_tilt_hyst_store);
static DEVICE_ATTR(reg, S_IRUGO|S_IWUSR, kx122_reg_show, kx122_reg_store);

static struct attribute *kx122_attrs[] = {

	&dev_attr_vendor.attr,
	&dev_attr_enable.attr,
	&dev_attr_position.attr,
	&dev_attr_orientation.attr,
	&dev_attr_rate.attr,
	&dev_attr_delay.attr,
	&dev_attr_sensitivity.attr,
	&dev_attr_tilt_ll.attr,
	&dev_attr_tilt_hl.attr,
	&dev_attr_tilt_hyst.attr,
	&dev_attr_reg.attr,
	NULL

};

static struct attribute_group gsensor_sysfs_group = { .attrs = kx122_attrs };

static struct kobject *gsensor_kobj;

static int kx122_sysfs_init(void)
{
	gsensor_kobj = kobject_create_and_add("gsensor", NULL) ;
	if (gsensor_kobj == NULL) {
		ERR("%s: subsystem_register failed\n", __func__);
		return -ENOMEM;
	}

	if (sysfs_create_group(gsensor_kobj, &gsensor_sysfs_group)) {
		ERR("%s: sysfs_create_file failed\n", __func__);
	}

	return 0 ;
}

static void kx122_sysfs_deinit(void)
{
	sysfs_remove_group(gsensor_kobj, &gsensor_sysfs_group);
	kobject_del(gsensor_kobj);
}	

static void kx122_report(int key)
{
	DBG("KX122: report key %d\n", key);
	input_report_key(kx->input_dev, key, 1);
	input_sync(kx->input_dev);
	input_report_key(kx->input_dev, key, 0);
	input_sync(kx->input_dev);
}

static void kx122_set_irq_enable(bool en)
{
	if (en != kx->irq_enabled) {
		if (en) {
			enable_irq(kx->client->irq);
		} else {
			disable_irq_nosync(kx->client->irq);
		}
		kx->irq_enabled = en;
	}
}

static void kx122_work_func(struct work_struct *work)
{
	int button = kx122_read_direction();
	kx122_read_position();
	kx122_read_reg(KX122_REG_INTREL); /* clear interrupt */

	if (button != kx->button) {
		kx->button = button;
		kx122_report(kx->button);
		kx->orientation = button_to_orientation(kx->button);
	}

	DBG("KX122: x=%d y=%d z=%d button %d\n", kx->x, kx->y, kx->z, button);

	//queue_delayed_work(kx->wq, &kx->work, HZ/5);
	kx->irq_pending = 0;
	kx122_set_irq_enable(1);
	return;
}

irqreturn_t kx122_irq_handler(int irq, void *dev_id)
{
	DBG("KX122: *GS.IRQ*\n");
	kx122_set_irq_enable(0);
	kx->irq_pending = 1;
	queue_delayed_work(kx->wq, &kx->work, HZ/20);
	return IRQ_HANDLED;
}

static int kx122_register_interrupt(struct i2c_client *client)
{
	int ret = -1;

	client->irq = gpio_to_irq(gsensor_info.int_number);
	ret = request_threaded_irq(client->irq, kx122_irq_handler, NULL, (IRQF_TRIGGER_LOW | IRQF_NO_SUSPEND), "kx122-irq", kx);
	if (ret) ERR("request irq failed\n");
	return ret;
}

static int kx122_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	int err = 0;

	DBG("kx122_probe\n");	

	kx = kzalloc(sizeof(struct kx122_data), GFP_KERNEL);
	if (kx == NULL) {
		ERR("%s: allocate data failed\n", __func__);
		err = -ENOMEM;
		goto err_alloc_data_failed;
	}

	kx->wq = create_singlethread_workqueue("kx122_wq");
	if (!kx->wq) {
		ERR("%s: create workqueue failed\n", __func__);
		err = -ENOMEM;
		goto err_create_wq_failed;
	}

	INIT_DELAYED_WORK(&kx->work, kx122_work_func);
	kx->client = client;
	i2c_set_clientdata(client, kx);

	kx->input_dev = input_allocate_device();
	if (kx->input_dev == NULL) {
		err = -ENOMEM;
		ERR("kx122: Failed to allocate input device\n");
		goto err_input_dev_alloc_failed;
	}
	kx->input_dev->name = KX122_NAME;
	kx->input_dev->id.bustype = BUS_I2C;
	kx->input_dev->dev.parent = &client->dev;
	input_set_drvdata(kx->input_dev, kx);

	set_bit(EV_KEY, kx->input_dev->evbit);
	kx->input_dev->keybit[BIT_WORD(BTN_NORTH)] |= BIT_MASK(BTN_NORTH);
	kx->input_dev->keybit[BIT_WORD(BTN_SOUTH)] |= BIT_MASK(BTN_SOUTH);
	kx->input_dev->keybit[BIT_WORD(BTN_EAST)] |= BIT_MASK(BTN_EAST);
	kx->input_dev->keybit[BIT_WORD(BTN_WEST)] |= BIT_MASK(BTN_WEST);
	kx->input_dev->keybit[BIT_WORD(BTN_Z)] |= BIT_MASK(BTN_Z);

	#if (CONFIG_PB_DEVICE == 743)
		btn_xm = BTN_NORTH;  // -x
		btn_xp = BTN_SOUTH;  // +x
		btn_ym = BTN_EAST;   // -y
		btn_yp = BTN_WEST;   // +y
	#elif (CONFIG_PB_DEVICE == 802)
		btn_xm = BTN_NORTH;  // -x
		btn_xp = BTN_SOUTH;  // +x
		btn_ym = BTN_EAST;   // -y
		btn_yp = BTN_WEST;   // +y
	#else
		#error KX122 orientation not defined for this device
	#endif

	err = input_register_device(kx->input_dev);
	if (err) {
		ERR("unable to register input device\n");
		goto err_input_register_device_failed;
	}

	gsensor_info.dev = &kx->input_dev->dev;
	
	kx122_register_interrupt(kx->client);

	kx122_sysfs_init();

	kx->enable = 1;
	kx->suspended = 0;
	kx->rate = KX122_DEFAULT_RATE;
	kx->delay = KX122_DEFAULT_INT_DELAY;
	kx->tilt_ll = KX122_DEFAULT_TILT_LL;
	kx->tilt_hl = KX122_DEFAULT_TILT_HL;
	kx->tilt_hyst = KX122_DEFAULT_TILT_HYST;
	kx->sensitivity = 0;
	kx122_setup();

	INF("Start g-sensor in interrupt mode\n");

	device_init_wakeup(&client->dev, 1);
	queue_delayed_work(kx->wq, &kx->work, HZ/10);
	return 0;

err_input_register_device_failed:
err_input_dev_alloc_failed:
	if (kx->input_dev)
		input_free_device(kx->input_dev);

err_create_wq_failed:
	if (kx->wq)
		destroy_workqueue(kx->wq);

err_alloc_data_failed:
	kfree(kx);

err_check_functionality_failed:
	return err;
}

static int kx122_remove(struct i2c_client *client)
{
	kx122_sysfs_deinit();
	input_free_int(&(gsensor_info.input_type), kx);
	if (kx->wq) destroy_workqueue(kx->wq);
	input_unregister_device(kx->input_dev);
	kfree(kx);
	input_sensor_free(&(gsensor_info.input_type));
	return 0;
}


static int kx122_suspend(struct device *dev)
{
	INF("suspend %s\n", suspend_state_partial ? "normal" : "deep");
	if (kx->irq_pending) return -EBUSY;
	kx->suspended = 1;
	cancel_delayed_work_sync(&kx->work);

	if (suspend_state_partial) {
		//enable_irq_wake(client->irq);
	} else {
		kx122_disable();
	}
	return 0;
}

static int kx122_resume(struct device *dev)
{
	INF("wakeup\n");
	kx->suspended = 0;
	if (suspend_state_partial) {
		//disable_irq_wake(client->irq);
	} else {
		kx122_setup();
	}

	queue_delayed_work(kx->wq, &kx->work, HZ/5);
	return 0;
}

static const struct i2c_device_id kx122_id[] = {
	{ KX122_NAME, 0 },
	{ }
};

static SIMPLE_DEV_PM_OPS(kx122_pm_ops, kx122_suspend, kx122_resume);

static struct i2c_driver kx122_driver = {
	.class          = I2C_CLASS_HWMON,
	.probe		= kx122_probe,
	.remove		= kx122_remove,
	.id_table	= kx122_id,
	.detect         = kx122_detect,
	.driver		= {
		.name   = KX122_NAME,
		.owner  = THIS_MODULE,
		.pm     = &kx122_pm_ops,
	},
	.address_list   = kx122_i2c_addr,
};

module_i2c_driver(kx122_driver);

MODULE_DESCRIPTION("KX122 g-sensor driver");
MODULE_LICENSE("GPL");
