#include "../dev_disp.h"
#include "pmic.h"

extern struct epdc_pmic_driver epdc_pmic_driver_tps65185;
extern struct epdc_pmic_driver epdc_pmic_driver_sy7636;

static short UP3[16] = { 1, EPDC_VEE, 6, EPDC_VNEG, 6, EPDC_VPOS, 6, EPDC_VGG, 4, 0 };
static short DN3[16] = { EPDC_VGG, 6, EPDC_VPOS, 6, EPDC_VNEG, 48, EPDC_VEE, 0 };

static struct epdc_pmic_driver *g_pmic = NULL;

static int temp_override = TEMP_AMBIENT;
static int temp_current = 22;
static unsigned long temp_read_time;

static bool pmic_powered_on = false;

static struct epdc_pmic_driver *pmic_drivers[] =
{
	&epdc_pmic_driver_sy7636,
	&epdc_pmic_driver_tps65185,
	NULL
};

int epdc_pmic_init(void)
{
	int i;

	if (g_pmic) return 0;

	for (i=0; pmic_drivers[i]; i++) {
		g_pmic = pmic_drivers[i];
		if (g_pmic->init(g_pmic) == 0) {
			temp_read_time = jiffies;
			return 0;
		}
	}
	ERR("PMIC init failed\n");
	g_pmic = NULL;
	return -ENODEV;
}

int epdc_pmic_suspend(bool deep)
{
	if (epdc_pmic_init() == 0) {
		g_pmic->suspend(deep);
	}
}

int epdc_pmic_resume(void)
{
	if (epdc_pmic_init() == 0) {
		g_pmic->resume();
	}
}

void epdc_pmic_poweron(void)
{
	if (epdc_pmic_init() == 0 && ! pmic_powered_on) {
		g_pmic->wakeup();
		g_pmic->pwrseq(UP3, DN3, 15000);
		g_pmic->vdd(1);
		g_pmic->vhigh(1);
		g_pmic->vcom(1);
		pmic_powered_on = true;
	}
}

void epdc_pmic_poweroff(void)
{
	if (epdc_pmic_init() == 0 && pmic_powered_on) {
		g_pmic->vcom(0);
		g_pmic->vhigh(0);
		g_pmic->vdd(0);
		pmic_powered_on = false;
	}
}

void epdc_pmic_vcom_set(int value)
{
	if (epdc_pmic_init() == 0) {
		g_pmic->vcom_set(value, 0, 0);
	}
}

void epdc_pmic_vcom_read(int *pvalue)
{
	if (epdc_pmic_init() == 0) {
		*pvalue = g_pmic->vcom_read(0);
	}
}


void epdc_pmic_temperature_set(int value)
{
	temp_override = value;
	temp_read_time = jiffies;
}

void epdc_pmic_temperature_read(int *pvalue)
{
	if (temp_override != TEMP_AMBIENT) {
		DBG("Temperature override: %d\n", temp_override);
		temp_current = temp_override;
	} else if (time_after(jiffies, temp_read_time)) {
		DBG("Temperature read\n");
		temp_read_time = jiffies + msecs_to_jiffies(5000);
		temp_current = (epdc_pmic_init() == 0) ? g_pmic->temperature() : 25;
	}
	*pvalue = temp_current;
}

char *epdc_pmic_type(void)
{
	return g_pmic->name;
}
