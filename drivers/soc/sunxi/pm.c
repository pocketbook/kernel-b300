/*
 * drivers/soc/sunxi/pm.c
 * (C) Copyright 2017-2023
 * Allwinner Technology Co., Ltd. <www.allwinnertech.com>
 * fanqinghua <fanqinghua@allwinnertech.com>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 */

#include <linux/of.h>
#include <linux/module.h>
#include <linux/suspend.h>
#include <linux/sunxi-gpio.h>
#include <linux/bitops.h>
#include <linux/io.h>
#include <linux/regulator/consumer.h>
#include <linux/arisc/arisc.h>
#include <asm/cpuidle.h>
#include <asm/io.h>
#include <asm/cacheflush.h>
#include "pm.h"

static unsigned long gpio_enable_bitmap;
static unsigned long time_to_wakeup_ms;
module_param_named(time_to_wakeup_ms, time_to_wakeup_ms,
	ulong, S_IRUGO | S_IWUSR);

static super_standby_t *super_standby_para;
static extended_standby_t *extend_standby_para;
static unsigned int standby_space_size;
static DEFINE_SPINLOCK(data_lock);

static struct kobject *standby_kobj;

#define STANDBY_PARAM(name, radix, var, descr) \
	static ssize_t name##_show(struct device *dev, struct device_attribute *attr, char *buf) { \
		ssize_t len = sprintf(buf, (radix==16) ? "%08x" : "%d", var); \
		const char **__d = descr; \
		int b; \
		for (b=0; __d && __d[b]; b++) { \
			if ((var) & (1 << b)) len += sprintf(buf+len, " %s", __d[b]); \
		} \
		return len + sprintf(buf+len, "\n"); \
	} \
	static ssize_t name##_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) { \
		unsigned long value; \
		if (kstrtoul(buf, radix, &value)) return -EINVAL; \
		var = value; \
		return count; \
	} \
	static DEVICE_ATTR(name, S_IRUGO|S_IWUSR, name##_show, name##_store);

static const char *pwr_descr[] = { "CPUA","CPUB","DRAM","GPU","SYS","VPU","CPUS","DRAMPLL","ADC","PL","PM","IO","CPVDD","LDOIN","PLL","LPDDR","TEST",NULL };
static const char *osc_descr[] = { "LDO0","LDO1","LOSC","HOSC", NULL };
static const char *pll_descr[] = { "C0","C1","AUDIO","VIDEO0","VE","DRAM","PERIPH","GPU","HSIC","DE","VIDEO1","PERIPH1","DRAM1","MIPI",NULL };

static const char *gpio_descr[] = { 
	"PL0","PL1","PL2","PL3","PL4","PL5","PL6","PL7","PL8","PL9","PL10","PL11","PL12",
	"PM0","PM1","PM2","PM3","PM4","PM5","PM6","PM7","PM8","PM9","PM10",
	"AXP0","AXP1","AXP2","AXP3","AXP4","AXP5","AXP6",NULL
};

static const char *gpiog_descr[] = { "A","B","C","D","E","F","G","H",NULL };

STANDBY_PARAM(timeout,         10, super_standby_para->timeout, NULL);
STANDBY_PARAM(gpio_enable,     16, gpio_enable_bitmap, gpio_descr);
STANDBY_PARAM(cpux_gpiog,      16, super_standby_para->cpux_gpiog_bitmap, gpiog_descr);

STANDBY_PARAM(pwr_state,       16, extend_standby_para->soc_pwr_dm_state.state, pwr_descr);
STANDBY_PARAM(pwr_sysmask,     16, extend_standby_para->soc_pwr_dm_state.sys_mask, pwr_descr);
STANDBY_PARAM(pwr_vdd_cpua,    10, extend_standby_para->soc_pwr_dm_state.volt[VDD_CPUA_BIT], NULL);
STANDBY_PARAM(pwr_vdd_cpub,    10, extend_standby_para->soc_pwr_dm_state.volt[VDD_CPUB_BIT], NULL);
STANDBY_PARAM(pwr_vcc_dram,    10, extend_standby_para->soc_pwr_dm_state.volt[VCC_DRAM_BIT], NULL);
STANDBY_PARAM(pwr_vdd_gpu,     10, extend_standby_para->soc_pwr_dm_state.volt[VDD_GPU_BIT], NULL);
STANDBY_PARAM(pwr_vdd_sys,     10, extend_standby_para->soc_pwr_dm_state.volt[VDD_SYS_BIT], NULL);
STANDBY_PARAM(pwr_vdd_vpu,     10, extend_standby_para->soc_pwr_dm_state.volt[VDD_VPU_BIT], NULL);
STANDBY_PARAM(pwr_vdd_cpus,    10, extend_standby_para->soc_pwr_dm_state.volt[VDD_CPUS_BIT], NULL);
STANDBY_PARAM(pwr_vdd_drampll, 10, extend_standby_para->soc_pwr_dm_state.volt[VDD_DRAMPLL_BIT], NULL);
STANDBY_PARAM(pwr_vcc_adc,     10, extend_standby_para->soc_pwr_dm_state.volt[VCC_ADC_BIT], NULL);
STANDBY_PARAM(pwr_vcc_pl,      10, extend_standby_para->soc_pwr_dm_state.volt[VCC_PL_BIT], NULL);
STANDBY_PARAM(pwr_vcc_pm,      10, extend_standby_para->soc_pwr_dm_state.volt[VCC_PM_BIT], NULL);
STANDBY_PARAM(pwr_vcc_io,      10, extend_standby_para->soc_pwr_dm_state.volt[VCC_IO_BIT], NULL);
STANDBY_PARAM(pwr_vcc_cpvdd,   10, extend_standby_para->soc_pwr_dm_state.volt[VCC_CPVDD_BIT], NULL);
STANDBY_PARAM(pwr_vcc_ldoin,   10, extend_standby_para->soc_pwr_dm_state.volt[VCC_LDOIN_BIT], NULL);
STANDBY_PARAM(pwr_vcc_pll,     10, extend_standby_para->soc_pwr_dm_state.volt[VCC_PLL_BIT], NULL);
STANDBY_PARAM(pwr_vcc_lpddr,   10, extend_standby_para->soc_pwr_dm_state.volt[VCC_LPDDR_BIT], NULL);
STANDBY_PARAM(pwr_vdd_test,    10, extend_standby_para->soc_pwr_dm_state.volt[VDD_TEST_BIT], NULL);
STANDBY_PARAM(dram_selfresh,   16, extend_standby_para->soc_dram_state.selfresh_flag, NULL);
STANDBY_PARAM(io_hold,         16, extend_standby_para->soc_io_state.hold_flag, NULL);
STANDBY_PARAM(io_paddr0,       16, extend_standby_para->soc_io_state.io_state[0].paddr, NULL);
STANDBY_PARAM(io_mask0,        16, extend_standby_para->soc_io_state.io_state[0].value_mask, NULL);
STANDBY_PARAM(io_value0,       16, extend_standby_para->soc_io_state.io_state[0].value, NULL);
STANDBY_PARAM(io_paddr1,       16, extend_standby_para->soc_io_state.io_state[1].paddr, NULL);
STANDBY_PARAM(io_mask1,        16, extend_standby_para->soc_io_state.io_state[1].value_mask, NULL);
STANDBY_PARAM(io_value1,       16, extend_standby_para->soc_io_state.io_state[1].value, NULL);
STANDBY_PARAM(cpux_oscen,      16, extend_standby_para->cpux_clk_state.osc_en, osc_descr);
STANDBY_PARAM(cpux_pll_dis,    16, extend_standby_para->cpux_clk_state.init_pll_dis, pll_descr);
STANDBY_PARAM(cpux_pll_en,     16, extend_standby_para->cpux_clk_state.exit_pll_en, pll_descr);
STANDBY_PARAM(cpux_pll_change, 16, extend_standby_para->cpux_clk_state.pll_change, pll_descr);
STANDBY_PARAM(cpux_bus_change, 16, extend_standby_para->cpux_clk_state.bus_change, NULL);

static struct attribute *standby_attrs[] =
{
	&dev_attr_timeout.attr,
	&dev_attr_gpio_enable.attr,
	&dev_attr_cpux_gpiog.attr,
	&dev_attr_pwr_state.attr,
	&dev_attr_pwr_sysmask.attr,
	&dev_attr_pwr_vdd_cpua.attr,
	&dev_attr_pwr_vdd_cpub.attr,
	&dev_attr_pwr_vcc_dram.attr,
	&dev_attr_pwr_vdd_gpu.attr,
	&dev_attr_pwr_vdd_sys.attr,
	&dev_attr_pwr_vdd_vpu.attr,
	&dev_attr_pwr_vdd_cpus.attr,
	&dev_attr_pwr_vdd_drampll.attr,
	&dev_attr_pwr_vcc_adc.attr,
	&dev_attr_pwr_vcc_pl.attr,
	&dev_attr_pwr_vcc_pm.attr,
	&dev_attr_pwr_vcc_io.attr,
	&dev_attr_pwr_vcc_cpvdd.attr,
	&dev_attr_pwr_vcc_ldoin.attr,
	&dev_attr_pwr_vcc_pll.attr,
	&dev_attr_pwr_vcc_lpddr.attr,
	&dev_attr_pwr_vdd_test.attr,
	&dev_attr_dram_selfresh.attr,
	&dev_attr_io_hold.attr,
	&dev_attr_io_paddr0.attr,
	&dev_attr_io_mask0.attr,
	&dev_attr_io_value0.attr,
	&dev_attr_io_paddr1.attr,
	&dev_attr_io_mask1.attr,
	&dev_attr_io_value1.attr,
	&dev_attr_cpux_oscen.attr,
	&dev_attr_cpux_pll_dis.attr,
	&dev_attr_cpux_pll_en.attr,
	&dev_attr_cpux_pll_change.attr,
	&dev_attr_cpux_bus_change.attr,
        NULL
};

static struct attribute_group standby_sysfs_group = { .attrs = standby_attrs };

int enable_gpio_wakeup_src(int para)
{
	spin_lock(&data_lock);
	super_standby_para->event |= CPUS_WAKEUP_GPIO;
	if (para >= AXP_PIN_BASE) {
		printk("enable_gpio_wakeup_src: AXP%d\n", para - AXP_PIN_BASE);
		gpio_enable_bitmap |= (WAKEUP_GPIO_AXP((para - AXP_PIN_BASE)));
	} else if (para >= SUNXI_PM_BASE) {
		printk("enable_gpio_wakeup_src: PM%d\n", para - SUNXI_PM_BASE);
		gpio_enable_bitmap |= (WAKEUP_GPIO_PM((para - SUNXI_PM_BASE)));
	} else if (para >= SUNXI_PL_BASE) {
		printk("enable_gpio_wakeup_src: PL%d\n", para - SUNXI_PL_BASE);
		gpio_enable_bitmap |= (WAKEUP_GPIO_PL((para - SUNXI_PL_BASE)));
	} else if (para >= SUNXI_PH_BASE) {
		printk("enable_gpio_wakeup_src: PH%d\n", para - SUNXI_PH_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('H'));
	} else if (para >= SUNXI_PG_BASE) {
		printk("enable_gpio_wakeup_src: PG%d\n", para - SUNXI_PG_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('G'));
	} else if (para >= SUNXI_PF_BASE) {
		printk("enable_gpio_wakeup_src: PF%d\n", para - SUNXI_PF_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('F'));
	} else if (para >= SUNXI_PE_BASE) {
		printk("enable_gpio_wakeup_src: PE%d\n", para - SUNXI_PE_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('E'));
	} else if (para >= SUNXI_PD_BASE) {
		printk("enable_gpio_wakeup_src: PD%d\n", para - SUNXI_PD_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('D'));
	} else if (para >= SUNXI_PC_BASE) {
		printk("enable_gpio_wakeup_src: PC%d\n", para - SUNXI_PC_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('C'));
	} else if (para >= SUNXI_PB_BASE) {
		printk("enable_gpio_wakeup_src: PB%d\n", para - SUNXI_PB_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('B'));
	} else if (para >= SUNXI_PA_BASE) {
		printk("enable_gpio_wakeup_src: PA%d\n", para - SUNXI_PA_BASE);
		super_standby_para->cpux_gpiog_bitmap |= (WAKEUP_GPIO_GROUP('A'));
	} else {
		printk("enable_gpio_wakeup_src: %d?\n", para);
	}
	spin_unlock(&data_lock);

	return 0;
}
EXPORT_SYMBOL_GPL(enable_gpio_wakeup_src);

int disable_gpio_wakeup_src(int para)
{
	spin_lock(&data_lock);
	super_standby_para->event |= (CPUS_WAKEUP_GPIO);
	if (para >= AXP_PIN_BASE) {
		printk("disable_gpio_wakeup_src: AXP%d\n", para - AXP_PIN_BASE);
		gpio_enable_bitmap &= ~(WAKEUP_GPIO_AXP((para - AXP_PIN_BASE)));
	} else if (para >= SUNXI_PM_BASE) {
		printk("disable_gpio_wakeup_src: PM%d\n", para - SUNXI_PM_BASE);
		gpio_enable_bitmap &= ~(WAKEUP_GPIO_PM((para - SUNXI_PM_BASE)));
	} else if (para >= SUNXI_PL_BASE) {
		printk("disable_gpio_wakeup_src: PL%d\n", para - SUNXI_PL_BASE);
		gpio_enable_bitmap &= ~(WAKEUP_GPIO_PL((para - SUNXI_PL_BASE)));
	} else if (para >= SUNXI_PH_BASE) {
		printk("disable_gpio_wakeup_src: PH%d\n", para - SUNXI_PH_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('H'));
	} else if (para >= SUNXI_PG_BASE) {
		printk("disable_gpio_wakeup_src: PG%d\n", para - SUNXI_PG_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('G'));
	} else if (para >= SUNXI_PF_BASE) {
		printk("disable_gpio_wakeup_src: PF%d\n", para - SUNXI_PF_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('F'));
	} else if (para >= SUNXI_PE_BASE) {
		printk("disable_gpio_wakeup_src: PE%d\n", para - SUNXI_PE_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('E'));
	} else if (para >= SUNXI_PD_BASE) {
		printk("disable_gpio_wakeup_src: PD%d\n", para - SUNXI_PD_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('D'));
	} else if (para >= SUNXI_PC_BASE) {
		printk("disable_gpio_wakeup_src: PC%d\n", para - SUNXI_PC_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('C'));
	} else if (para >= SUNXI_PB_BASE) {
		printk("disable_gpio_wakeup_src: PB%d\n", para - SUNXI_PB_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('B'));
	} else if (para >= SUNXI_PA_BASE) {
		printk("disable_gpio_wakeup_src: PA%d\n", para - SUNXI_PA_BASE);
		super_standby_para->cpux_gpiog_bitmap &= ~(WAKEUP_GPIO_GROUP('A'));
	} else {
		printk("disable_gpio_wakeup_src: %d?\n", para);
	}
	spin_unlock(&data_lock);

	return 0;
}
EXPORT_SYMBOL_GPL(disable_gpio_wakeup_src);

static int sunxi_suspend_valid(suspend_state_t state)
{
	pr_debug("%s\n", __func__);

	if (!((state > PM_SUSPEND_ON) && (state < PM_SUSPEND_MAX))) {
		pr_err("state (%d) invalid!\n", state);
		return 0;
	}

	return 1;
}

static int __sunxi_suspend_enter(void)
{
	super_standby_para->event |= CPUS_MEM_WAKEUP;

	if (time_to_wakeup_ms > 0) {
		super_standby_para->event |= CPUS_WAKEUP_TIMEOUT;
		super_standby_para->timeout = time_to_wakeup_ms;
	}
#ifdef CONFIG_AW_AXP
	if (unlikely(axp_regulator_debug & 0x02)) {
		printk(KERN_INFO "power status as follow:");
		axp_regulator_dump();
	}
#endif

	if (suspend_state_partial) {
		super_standby_para->gpio_enable_bitmap = gpio_enable_bitmap;
		extend_standby_para->soc_pwr_dm_state.state = (1 << DM_CPUS) | (1 << DM_DRAM) | (1 << DM_LPDDR) | (1 << DM_PL);
	} else {
		super_standby_para->gpio_enable_bitmap = gpio_enable_bitmap;
		extend_standby_para->soc_pwr_dm_state.state = (1 << DM_CPUS) | (1 << DM_DRAM) | (1 << DM_LPDDR) | (1 << DM_PL);
	}

	pr_info("enter standby, pwrstate:%x osc:%x wakesrc:%x gpioen:%x iohold:%d timeout:%d\n",
		extend_standby_para->soc_pwr_dm_state.state,
		extend_standby_para->cpux_clk_state.osc_en,
		super_standby_para->event,
		super_standby_para->gpio_enable_bitmap,
		extend_standby_para->soc_io_state.hold_flag,
		super_standby_para->timeout);

	__dma_flush_area(super_standby_para, standby_space_size);
	arm_cpuidle_suspend(3);

	return 0;
}

static int sunxi_suspend_enter(suspend_state_t state)
{
	/*
	 * This local variable may be calculated with virt_to_phys
	 * in the function of arisc_query_wakeup_source,so it must
	 * be located in data section.
	 */
	static unsigned int wakeup_events;

	if (__sunxi_suspend_enter()) {
		pr_err("sunxi suspend failed, need to resume");
		return -1;
	}

	arisc_query_wakeup_source(&wakeup_events);
	pr_info("platform wakeup, standby wakesource is:0x%x\n",
				wakeup_events);

	return 0;
}

static const struct platform_suspend_ops sunxi_suspend_ops = {
	.valid        = sunxi_suspend_valid,
	.enter        = sunxi_suspend_enter,
};

static extended_standby_t sun8iw15_superstandby = {
	.id = 0x8,
	.soc_pwr_dm_state.state =
		BIT(VCC_DRAM_BIT) |
		BIT(VDD_CPUS_BIT) |
		BIT(VCC_LPDDR_BIT) |
		BIT(VCC_PL_BIT),
	.soc_pwr_dm_state.volt[0]      = 0x0,
	.cpux_clk_state.osc_en         = 0x0,
	.cpux_clk_state.init_pll_dis   = BIT(PM_PLL_DRAM),
	.cpux_clk_state.exit_pll_en    = 0x0,
	.cpux_clk_state.pll_change     = 0x0,
	.cpux_clk_state.bus_change     = 0x0,
	.soc_dram_state.selfresh_flag = 0x1,
	.soc_io_state.hold_flag = 0x1,
};

static extended_standby_t sun8iw15_usbstandby = {
	.id = 0x2,
	/* note: vcc_io for phy; */
	.soc_pwr_dm_state.state =
		BIT(VCC_DRAM_BIT) |
		BIT(VDD_CPUS_BIT) |
		BIT(VCC_LPDDR_BIT) |
		BIT(VCC_PL_BIT) |
		BIT(VDD_SYS_BIT) |
		BIT(VCC_IO_BIT) |
		BIT(VCC_PLL_BIT),
	.soc_pwr_dm_state.volt[0] = 0x0,
	.cpux_clk_state.osc_en =
		BIT(OSC_LOSC_BIT) |
		BIT(OSC_HOSC_BIT) |
		BIT(OSC_LDO0_BIT) |
		BIT(OSC_LDO1_BIT),
	.cpux_clk_state.init_pll_dis = BIT(PM_PLL_DRAM),
	/* mean PLL_DRAM is shutdowned & open by dram driver. */
	/* hsic pll can be disabled,
	 * cpus can change cci400 clk from hsic_pll.
	 */
	.cpux_clk_state.exit_pll_en = 0x0,
	.soc_dram_state.selfresh_flag = 0x1,
	.soc_io_state.hold_flag = 0x0,
};

static const struct of_device_id pm_of_match[] __initconst = {
	{
		.compatible = "allwinner,sun8iw15-superstandby",
		.data = (extended_standby_t *)&sun8iw15_superstandby,
	},
	{
		.compatible = "allwinner,sun8iw15-usbstandby",
		.data = (extended_standby_t *)&sun8iw15_usbstandby,
	},
	{},
};

static int __init sunxi_suspend_init(void)
{
	struct device_node *np;
	const struct of_device_id *matched_np;
	const extended_standby_t *extended_standby_info;
	int ret = 0;
	unsigned int value[3] = { 0, 0, 0 };

	pr_debug("%s\n", __func__);

	np = of_find_matching_node_and_match(NULL, pm_of_match,
				&matched_np);
	if (IS_ERR_OR_NULL(np)) {
		pr_err("get [allwinner,standby_space] device node error\n");
		return -ENODEV;
	}

	//extended_standby_info = (extended_standby_t *)matched_np->data;
	extended_standby_info = &sun8iw15_superstandby;

	ret = of_property_read_u32_array(np, "space1", value,
				ARRAY_SIZE(value));
	if (ret) {
		pr_err("get standby_space1 err.\n");
		return -EINVAL;
	}

	pr_err("%s, 0x%x, 0x%x, 0x%x\n", __FUNCTION__,
			value[0], value[1], value[2]);
	super_standby_para = (super_standby_t *)phys_to_virt(value[0]);
	super_standby_para->pextended_standby = value[0] + 0x400;
	extend_standby_para =
	(extended_standby_t *)((char *)super_standby_para + 0x400);
	*extend_standby_para = *extended_standby_info;
	extend_standby_para->soc_pwr_dm_state.sys_mask = (1 << DM_CPUA) |
		(1 << DM_DRAM) |
		(1 << DM_SYS) |
		(1 << DM_CPUS) |
		(1 << DM_LPDDR) |
		(1 << DM_PL) |
		(1 << DM_PLL) |
		(1 << DM_IO);
	standby_space_size = value[2];
	super_standby_para->event = 0;
	suspend_set_ops(&sunxi_suspend_ops);

	standby_kobj = kobject_create_and_add("standby", NULL);
	if (standby_kobj) {
		if (sysfs_create_group(standby_kobj, &standby_sysfs_group) != 0) {
			pr_err("sysfs_create_group error\n");
		}
	}

	return ret;
}
module_init(sunxi_suspend_init);

static void __exit sunxi_suspend_exit(void)
{
	pr_debug("%s\n", __func__);
	suspend_set_ops(NULL);
}
module_exit(sunxi_suspend_exit);
