#ifndef _PMIC_H_
#define _PMIC_H_

#include <linux/types.h>
#include <linux/init.h>
#include <linux/module.h>
#include "linux/kernel.h"
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/clk.h>
#include <linux/timer.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/regulator/consumer.h>
#include <linux/of_irq.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/of_platform.h>
#include <linux/of_gpio.h>
#include <linux/compat.h>
#include <linux/pm.h>
#include <linux/suspend.h>
#include <linux/sunxi-gpio.h>
#include "../debug.h"

#define EPDC_VDD   -1
#define EPDC_VEE   -2
#define EPDC_VGG   -3
#define EPDC_VPOS  -4
#define EPDC_VNEG  -5
#define EPDC_VCOM  -6
#define EPDC_VHIGH -7

#define EPDC_GPIO(port,pin,inv) (((inv)<<15)|((port)<<8)|(pin))
#define EPDC_GPIO_UNUSED        0xffff
#define EPDC_GPIO_IN            0
#define EPDC_GPIO_OUT           1

#define TEMP_AMBIENT            0xffff

struct epdc_pmic_driver
{
	char *name;
	int revid;
	int  (*init)(struct epdc_pmic_driver *pmic);
	void (*shutdown)(void);
	int  (*suspend)(bool deep);
	void (*resume)(void);
	void (*wakeup)(void);
	void (*pwrseq)(short *upseq, short *downseq, int vhigh_level);
	void (*vdd)(int state);
	void (*vhigh)(int state);
	void (*vcom)(int state);
	void (*vcom_set)(int vcom, int vcomoffset, int permanent);
	int  (*vcom_read)(int permanent);
	void (*vcom_hiz)(int state);
	void (*vcom_acq)(void);
	int  (*temperature)(void);
};

int epdc_pmic_init(void);
char *epdc_pmic_type(void);

int epdc_pmic_suspend(bool deep);
int epdc_pmic_resume(void);

void epdc_pmic_poweron(void);
void epdc_pmic_poweroff(void);

void epdc_pmic_vcom_set(int value);
void epdc_pmic_vcom_read(int *pvalue);

void epdc_pmic_temperature_set(int value);
void epdc_pmic_temperature_read(int *pvalue);

#endif

