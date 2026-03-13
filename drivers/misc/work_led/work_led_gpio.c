/*
 *
 * Copyright (c) 2016
 * Allwinner Technology Co., Ltd. <www.allwinnertech.com>
 * Wei Li<liwei@allwinnertech.com>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License version 2 as
 *  published by the Free Software Foundation.
 */
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/gpio.h>
#include <linux/err.h>
#include <linux/device.h>
#include <linux/delay.h>
#include <linux/of_gpio.h>
#include <linux/rfkill.h>
#include <linux/clk.h>
#include <linux/regulator/consumer.h>
#include <linux/platform_device.h>
#include <linux/capability.h>
#include <linux/of_irq.h>
#include <asm/io.h>
#include <linux/power/axp_depend.h>
#include <linux/sunxi-gpio.h>
#include <linux/interrupt.h>

static int work_led_gpio;
static int effective_level=-1;

void set_led_onoff(bool onoff){
	 if(onoff){
		if(effective_level){
		   gpio_direction_output(work_led_gpio,1);
		}else{
		   gpio_direction_output(work_led_gpio,0);
		}

	 }else{
		if(effective_level){
		   gpio_direction_output(work_led_gpio,0);
		}else{
		   gpio_direction_output(work_led_gpio,1);
		}
		 
	 }
	
	
}

static int work_gpio_probe(struct platform_device *pdev)
{
    int ret;
	struct device *dev = &pdev->dev;
	struct gpio_config config;

	work_led_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "work_led", 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(work_led_gpio)) {
		dev_err(&pdev->dev, "get work_led failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" work led gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, work_led_gpio,"work_led");		
		if (ret < 0) {
			dev_err(dev, "can't request work_led gpio %d\n",
				work_led_gpio);
			return ret;
		}
		
		ret = of_property_read_u32(pdev->dev.of_node, "effective_level",&effective_level);
		if (ret)
		pr_err("get effective_level is fail, %d\n", ret);
		
		printk("effective_level=%d\n",effective_level);
		
		set_led_onoff(true);
	
	 }
	return 0;
}

static int work_gpio_remove(struct platform_device *pdev)
{	
	printk("work_gpio_remove \n");
	return 0;
}

static int work_led_suspend(struct device *dev)
{
	set_led_onoff(false);
	return 0;
}

static int work_led_resume(struct device *dev)
{
	set_led_onoff(true);
	return 0;
}


static const struct dev_pm_ops work_led_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(work_led_suspend, work_led_resume)
};

static const struct of_device_id work_gpio_ids[] = {
	{ .compatible = "allwinner,sunxi-work-led" },
	{ /* Sentinel */ }
};

static struct platform_driver work_gpio_driver = {
	.probe	= work_gpio_probe,
	.remove	= work_gpio_remove,
	.driver	= {
		.owner	= THIS_MODULE,
		.name	= "sunxi-work-led",
		.of_match_table	= work_gpio_ids,
		.pm		= &work_led_ops,	
	},
};

static int __init work_gpio_init(void){	
	printk("hxm add work gpio init begin \n");	
	return platform_driver_register(&work_gpio_driver);
}
static void __exit work_gpio_exit(void){
	printk("hxm add  work_gpio_exit \n");
	platform_driver_unregister(&work_gpio_driver);
}
module_init(work_gpio_init);
module_exit(work_gpio_exit);


MODULE_AUTHOR("Soft-Reuuimlla");
MODULE_DESCRIPTION("Driver for Allwinner work led controller");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:gpio-sunxi");

