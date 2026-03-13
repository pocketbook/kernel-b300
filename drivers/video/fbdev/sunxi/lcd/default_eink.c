/*
 * Allwinner SoCs display driver.
 *
 * Copyright (C) 2016 Allwinner.
 *
 * This file is licensed under the terms of the GNU General Public
 * License version 2.  This program is licensed "as is" without any
 * warranty of any kind, whether express or implied.
 */

#include "default_eink.h"
#include "../pmic/pmic.h"

#define POWEROFF_DELAY       200   // delay from end of update to poweroff process
#define POWEROFF_PREP_DELAY  400   // delay from poweron to poweroff (after wakeup, if no update started)
#define POWEROFF_GUARD_DELAY 2000  // delay from update start to forced poweroff

static struct delayed_work poweron_work;
static struct delayed_work poweroff_work;

static void EINK_cfg_panel_info(struct panel_extend_para *info)
{
	u32 i = 0, j = 0;
	u32 items;
	u8 lcd_gamma_tbl[][2] = {
		/* {input value, corrected value} */
		{0, 0},
		{15, 15},
		{30, 30},
		{45, 45},
		{60, 60},
		{75, 75},
		{90, 90},
		{105, 105},
		{120, 120},
		{135, 135},
		{150, 150},
		{165, 165},
		{180, 180},
		{195, 195},
		{210, 210},
		{225, 225},
		{240, 240},
		{255, 255},
	};

	u32 lcd_cmap_tbl[2][3][4] = {
		{
		 {LCD_CMAP_G0, LCD_CMAP_B1, LCD_CMAP_G2, LCD_CMAP_B3},
		 {LCD_CMAP_B0, LCD_CMAP_R1, LCD_CMAP_B2, LCD_CMAP_R3},
		 {LCD_CMAP_R0, LCD_CMAP_G1, LCD_CMAP_R2, LCD_CMAP_G3},
		 },
		{
		 {LCD_CMAP_B3, LCD_CMAP_G2, LCD_CMAP_B1, LCD_CMAP_G0},
		 {LCD_CMAP_R3, LCD_CMAP_B2, LCD_CMAP_R1, LCD_CMAP_B0},
		 {LCD_CMAP_G3, LCD_CMAP_R2, LCD_CMAP_G1, LCD_CMAP_R0},
		 },
	};

	items = sizeof(lcd_gamma_tbl) / 2;
	for (i = 0; i < items - 1; i++) {
		u32 num = lcd_gamma_tbl[i + 1][0] - lcd_gamma_tbl[i][0];

		for (j = 0; j < num; j++) {
			u32 value = 0;

			value =
			    lcd_gamma_tbl[i][1] +
			    ((lcd_gamma_tbl[i + 1][1] -
			      lcd_gamma_tbl[i][1]) * j) / num;
			info->lcd_gamma_tbl[lcd_gamma_tbl[i][0] + j] =
			    (value << 16) + (value << 8) + value;
		}
	}
	info->lcd_gamma_tbl[255] =
	    (lcd_gamma_tbl[items - 1][1] << 16) +
	    (lcd_gamma_tbl[items - 1][1] << 8) + lcd_gamma_tbl[items - 1][1];

	memcpy(info->lcd_cmap_tbl, lcd_cmap_tbl, sizeof(lcd_cmap_tbl));

}

static struct mutex eink_power_mutex;
static bool eink_powered_on = false;

static void eink_poweron_fn(struct work_struct *work)
{
	DBG("+eink_poweron_fn\n");
	mutex_lock(&eink_power_mutex);
	if (! eink_powered_on) {
		epdc_pmic_poweron();
		sunxi_lcd_power_enable(0, 0);//config lcd_power pin to open lcd power0
		sunxi_lcd_pin_cfg(0, 1);
		eink_powered_on = true;
	}
	mutex_unlock(&eink_power_mutex);
	DBG("-eink_poweron_fn\n");
}

static void eink_poweroff_fn(struct work_struct *work)
{
	DBG("+eink_poweroff_fn\n");
	mutex_lock(&eink_power_mutex);
	if (eink_powered_on) {
		epdc_pmic_poweroff();
		sunxi_lcd_pin_cfg(0, 0);
		sunxi_lcd_power_disable(0, 0);//config lcd_power pin to close lcd power0
		eink_powered_on = false;
	}
	mutex_unlock(&eink_power_mutex);
	DBG("-eink_poweroff_fn\n");
}

void EINK_power_on(void)
{
	DBG("EINK_power_on\n");
	cancel_delayed_work_sync(&poweroff_work);
	schedule_delayed_work(&poweron_work, HZ/1000);
	schedule_delayed_work(&poweroff_work, msecs_to_jiffies(POWEROFF_PREP_DELAY));
}

void EINK_power_off(void)
{
	DBG("EINK_power_off\n");
	cancel_delayed_work_sync(&poweroff_work);
	eink_poweroff_fn(NULL);
}

void EINK_power_request(void)
{
	DBG("EINK_power_request\n");
	cancel_delayed_work(&poweroff_work);
	eink_poweron_fn(NULL);
	schedule_delayed_work(&poweroff_work, msecs_to_jiffies(POWEROFF_GUARD_DELAY));
}

void EINK_lcd_enable(void)
{
	DBG("EINK_lcd_enable\n");
	cancel_delayed_work(&poweroff_work);
	eink_poweron_fn(NULL);
	sunxi_lcd_tcon_enable(0);
}

void EINK_lcd_disable(void)
{
	DBG("EINK_lcd_disable: delay %d ms\n", POWEROFF_DELAY);
	cancel_delayed_work(&poweroff_work);
	sunxi_lcd_tcon_disable(0);
	schedule_delayed_work(&poweroff_work, msecs_to_jiffies(POWEROFF_DELAY));
}

void EINK_lcd_init(void)
{
	DBG("EINK_lcd_init\n");
	mutex_init(&eink_power_mutex);
	INIT_DELAYED_WORK(&poweroff_work, eink_poweroff_fn);
	INIT_DELAYED_WORK(&poweron_work, eink_poweron_fn);
}

struct __lcd_panel default_eink = {
	/* panel driver name, must mach the lcd_drv_name in sys_config.fex */
	.name = "default_eink",
	.func = {
		 .cfg_panel_info = EINK_cfg_panel_info,
	 }
};
