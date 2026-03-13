/*
 * sunxi-hall.c 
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
#include <linux/suspend.h>

#ifdef pr_debug
#undef pr_debug
#define pr_debug printk
#endif

static int reg_ctrl_gpio;
//static int reg_otg_gpio;
struct mutex quectel_mutex;
const char *reg_power_ldo;
u32 reg_ldo_power_vol;
struct regulator *quectel_power_ldo;
const char *reg_power_ldo_io;
u32 reg_ldo_power_vol_io;
struct regulator *quectel_power_ldo_io;

static int reg_on_gpio;

/* set 4g power off */
static void quectel_set_pwrkey_off(void)
{
	
	pr_debug("----%s, line:%d---\n",__func__, __LINE__);
	if (gpio_is_valid(reg_on_gpio)) {
		pr_debug("ccz set close 4g success\n");
		gpio_direction_output(reg_on_gpio , 1);
		msleep(680);
					
		gpio_direction_output(reg_on_gpio , 0);
		msleep(10);
		
	} else {
		printk("ccz set close 4g fail\n");
		
	}

}

/* set 4g power on */
static void quectel_set_pwrkey_on(void)
{
	
	pr_debug("----%s, line:%d---\n",__func__, __LINE__);
	/* set 4g pwrkey off */
	if (gpio_is_valid(reg_on_gpio)) {
		pr_debug("ccz set open 4g success\n");
		gpio_direction_output(reg_on_gpio , 1);
		msleep(800);
			
		gpio_direction_output(reg_on_gpio , 0);
		msleep(10);
		
	} else {
		printk("ccz set open 4g fail\n");
		
	}

}

static int quectel_parse_dt(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct gpio_config config;
	struct device_node *np = dev->of_node;
	int rc = 0;
	int ret = -1;
	
	np = of_find_node_by_name(NULL,"Quectel_para");
	if (!np) {
		pr_debug("ERROR! get Quectel_para failed, func:%s, line:%d\n",__func__, __LINE__);
		return -1;
	}
#if 0	
	//4g otg 
	reg_otg_gpio = of_get_named_gpio_flags(np,"reg_otg_gpio", 0,(enum of_gpio_flags *)&config);	
	pr_debug("quectel parse reg_otg_gpio=%d\n",reg_otg_gpio);
	if (reg_otg_gpio < 0) {
		printk("4g reg_otg_gpio is not available\n");
		rc = reg_otg_gpio;
		return rc;
	}
	if (gpio_request(reg_otg_gpio, NULL) != 0){
		pr_debug("reg_otg_gpio gpio_request is failed");
		return ret;
	}
	else{
			pr_debug("reg_otg_gpio init success\n");
			gpio_direction_output(reg_otg_gpio , 1);
			msleep(100);
	}
#endif	
	
	
	//4g usb_vbus
	reg_ctrl_gpio = of_get_named_gpio_flags(np,"reg_ctrl_gpio", 0,(enum of_gpio_flags *)&config);	
	pr_debug("quectel parse reg_ctrl_gpio=%d\n",reg_ctrl_gpio);
	if (reg_ctrl_gpio < 0) {
		printk("4g reg_ctrl_gpio is not available\n");
		rc = reg_ctrl_gpio;
		return rc;
	}
	if (gpio_request(reg_ctrl_gpio, NULL) != 0){
		pr_debug("reg_ctrl_gpio gpio_request is failed");
		return ret;
	}
	else{
			pr_debug("reg_ctrl_gpio init success\n");
			gpio_direction_output(reg_ctrl_gpio , 1);
			msleep(100);
	}

	// 4g pwkey gpio
	reg_on_gpio = of_get_named_gpio_flags(np,"reg_on_gpio", 0,(enum of_gpio_flags *)&config);	
	pr_debug("quectel parse reg_on_gpio=%d \n",reg_on_gpio);
	if (reg_on_gpio < 0) {
		printk("4g reg_on_gpio is not available\n");
		rc = reg_on_gpio;
		return rc;
	}
	if (gpio_request(reg_on_gpio, NULL) != 0){	
		pr_debug("reg_on_gpio gpio_request is failed");
		return ret;
	}
	else{
		pr_debug("reg on gpio init success\n");
		gpio_direction_output(reg_on_gpio , 0);
		msleep(100);
	}

//reg_power_ldo
	ret = of_property_read_string(np,  "reg_power_ldo", &reg_power_ldo);
	if (ret)
		pr_err("get reg_power_ldo is fail, %d\n", ret);
       else{
              printk("%s: get quectel_power_ldo '%s' ",	__func__, reg_power_ldo);
       }
	ret = of_property_read_u32(np, "reg_power_ldo_vol",
							&reg_ldo_power_vol);
	if (ret){
		pr_err("get reg_power_ldo_vol is fail, %d\n", ret);
	}else{
              printk("%s: get reg_ldo_power_vol =%d",	__func__, reg_ldo_power_vol);
       }
	if (reg_power_ldo) {
		quectel_power_ldo = regulator_get(NULL, reg_power_ldo);
		if (IS_ERR(quectel_power_ldo)) {
                    pr_err("%s: could not get quectel_power_ldo '%s' , check",
						__func__, reg_power_ldo);
			pr_err("if ctp independent power supply by ldo,ignore firstly\n");
		} else
			regulator_set_voltage(quectel_power_ldo,
					(int)(reg_ldo_power_vol)*1000,
					(int)(reg_ldo_power_vol)*1000);
	}
//reg_power_ldo_io
	ret = of_property_read_string(np,  "reg_power_ldo_io", &reg_power_ldo_io);
	if (ret)
		pr_err("get reg_power_ldo_io is fail, %d\n", ret);
       else{
              printk("%s: get quectel_power_ldo_io '%s' ",	__func__, reg_power_ldo_io);
       }
	ret = of_property_read_u32(np, "reg_power_ldo_vol_io",
							&reg_ldo_power_vol_io);
	if (ret){
		pr_err("get reg_power_ldo_vol_io is fail, %d\n", ret);
	}else{
              printk("%s: get reg_ldo_power_vol_io =%d",	__func__, reg_ldo_power_vol_io);
       }
	if (reg_power_ldo_io) {
		quectel_power_ldo_io = regulator_get(NULL, reg_power_ldo_io);
		if (IS_ERR(quectel_power_ldo_io)) {
                    pr_err("%s: could not get quectel_power_ldo_io '%s' , check",
						__func__, reg_power_ldo_io);
			pr_err("if ctp independent power supply by ldo,ignore firstly\n");
		} else
			regulator_set_voltage(quectel_power_ldo_io,
					(int)(reg_ldo_power_vol_io)*1000,
					(int)(reg_ldo_power_vol_io)*1000);
	}
	return 0;
}

#if 1
static u32 quectel_mask=0;
static int quectel_Switch = 0;

static u32 quectel_mode_mask=0;
static int quectel_mode_Status = 0;

/*static u32 quectel_pwrkey_mask=0;
static int quectel_pwrkey_Status = 0;
bool connect_tag = false;

static ssize_t
quectel_pwrkey_show(struct class *class, struct class_attribute *attr, char *buf)
{
	char *s = buf;
 
	 pr_debug("====%s show quectel pwrkey Status: %d\n=====\n", __func__,quectel_pwrkey_Status); 
	 s += sprintf(s, "%d\n", quectel_pwrkey_Status);
	 return (s - buf);
}

static ssize_t
quectel_pwrkey_store(struct class *class, struct class_attribute *attr,
  const char *buf, size_t count)
{
	 int pwrkey;
	 pwrkey = simple_strtol(buf, NULL, 10); 
	  pr_debug("====%s perkey: %d \n", __func__,pwrkey);
	 switch (pwrkey)
	 {
			case 0:
				printk("====%s not set pwrkey====\n", __func__);
				quectel_pwrkey_mask=0;
				break;
			case 1:
				quectel_pwrkey_mask=1;
				printk("====%s set pwrkey ====\n", __func__);
				//quectel_set_pwrkey_on(); 
				break;     
			default:  
				break;
			
	 }
	 quectel_pwrkey_Status = quectel_pwrkey_mask;
	 
	 return count;
}*/


static ssize_t
quectel_onoff_show(struct class *class, struct class_attribute *attr, char *buf)
{
	char *s = buf;
 
	 pr_debug("====%s show quectel Status: %d\n=====\n", __func__,quectel_Switch); 
	 s += sprintf(s, "%d\n", quectel_Switch);
	 return (s - buf);
}

static ssize_t
quectel_onoff_store(struct class *class, struct class_attribute *attr,
  const char *buf, size_t count)
{
	 int onoff;
	 int ret = -1;	 
	 onoff = simple_strtol(buf, NULL, 10); 
	 pr_debug("====%s onoff: %d \n", __func__,onoff);
	 switch (onoff)
	 {
			case 0:
				mutex_lock(&quectel_mutex);	
				printk("====%s close 4g switch====\n", __func__);
				quectel_mask=0;
				quectel_set_pwrkey_off(); 
				msleep(3000);
                            if (regulator_is_enabled(quectel_power_ldo)){
								
                                   ret =regulator_disable(quectel_power_ldo);
			              if (IS_ERR((void *)ret)) 
			              {		
				        printk("Unable to disable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
			              }else {
				        msleep(1);
			               }					
				}else{
				     printk("====%s  4g already  switch off ====\n", __func__);
				}
                            if (regulator_is_enabled(quectel_power_ldo_io)){
								
                                   ret =regulator_disable(quectel_power_ldo_io);
			              if (IS_ERR((void *)ret)) 
			              {		
				        printk("Unable to disable vcc_pe_power_ldo_io regulator err = 0x%x\n", ret);
			              }else {
				        msleep(1);
			               }					
				}else{
				     printk("====%s  4g_io already  switch off ====\n", __func__);
				}

				//hxm add for Battery curve
				working_statue_of_4g=0;
				mutex_unlock(&quectel_mutex);	
				break;
			case 1:
				mutex_lock(&quectel_mutex);	
				quectel_mask=1;
				printk("====%s ,open 4g switch ====\n", __func__);

			       if (regulator_is_enabled(quectel_power_ldo)){
				     printk("====%s  4g already  switch on ====\n", __func__);
				}else{
					ret =regulator_enable(quectel_power_ldo);
					if (IS_ERR((void *)ret)) 
					{		
						   printk("Unable to enable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
					}else {
						msleep(100);
					}	
				}
			       if (regulator_is_enabled(quectel_power_ldo_io)){
				     printk("====%s  4g_io already  switch on ====\n", __func__);
				}else{
					ret =regulator_enable(quectel_power_ldo_io);
					if (IS_ERR((void *)ret)) 
					{		
						   printk("Unable to enable vcc_pe_power_ldo_io regulator err = 0x%x\n", ret);
					}else {
						msleep(100);
					}	
				}

				quectel_set_pwrkey_on(); 
				//hxm add for Battery curve
				working_statue_of_4g=1;
				mutex_unlock(&quectel_mutex);					
				break;     
			default:  
				break;
			
	 }
	 quectel_Switch = quectel_mask;
	 
	 return count;
}

static ssize_t
quectel_mode_show(struct class *class, struct class_attribute *attr, char *buf)
{
	char *s = buf;
 
	 pr_debug("====%s show quectel mode Status: %d\n=====\n", __func__,quectel_mode_Status); 
	 s += sprintf(s, "%d\n", quectel_mode_Status);
	 return (s - buf);
}

static ssize_t
quectel_mode_store(struct class *class, struct class_attribute *attr,
  const char *buf, size_t count)
{
	 int mode;
	 mode = simple_strtol(buf, NULL, 10); 
	  pr_debug("====%s mode: %d \n", __func__,mode);
	 switch (mode)
	 {
			case 0:
				printk("====%s Power saving mode====\n", __func__);
				quectel_mode_mask=0;
				break;
			case 1:
				quectel_mode_mask=1;
				printk("====%s Performance mode ====\n", __func__);
				break;     
			default:  
				break;
			
	 }
	 quectel_mode_Status = quectel_mode_mask;
	 
	 return count;
}

static struct class_attribute quectel_class_attrs[] = {
	/*__ATTR(quectel_pwrkey, 0644, quectel_pwrkey_show, quectel_pwrkey_store),*/
	__ATTR(quectel_onoff, 0644, quectel_onoff_show, quectel_onoff_store),
	__ATTR(quectel_mode, 0644, quectel_mode_show, quectel_mode_store),
	__ATTR_NULL,
};

static struct class quectel_class = {
	.name		= "quectel_switch",
	.owner		= THIS_MODULE,
	.class_attrs	= quectel_class_attrs,
};

static int  quectel_class_init(void)
{
	int status;

	status = class_register(&quectel_class);
	if (status < 0)
		pr_err("%s,%d err, status:%d\n", __func__, __LINE__, status);
	else
		pr_info("%s,%d, success\n", __func__, __LINE__);

	return status;
}
#endif

static int sunxi_quectel_probe(struct platform_device *pdev)
{
	pr_debug("----quectel %s, line:%d---\n",__func__, __LINE__);
       quectel_parse_dt(pdev);
	mutex_init(&quectel_mutex);     
	return 0;

}

static int sunxi_quectel_remove(struct platform_device *pdev)
{	
	pr_debug("----quectel %s, line:%d---\n",__func__, __LINE__);
	
	if (gpio_is_valid(reg_ctrl_gpio))
		gpio_free(reg_ctrl_gpio);
	
	if (gpio_is_valid(reg_on_gpio))
		gpio_free(reg_on_gpio);
	return 0;
}
//ccz add
#ifdef CONFIG_PM
static int sunxi_quectel_suspend(struct device *dev)
{
	
	pr_debug("----  suspend, quectel_Switch:%d---\n", quectel_Switch);

	return 0;
}

static int sunxi_quectel_resume(struct device *dev)
{
	
	pr_debug("----  resume, quectel_Switch:%d---\n", quectel_Switch);
	
	return 0;
}

static const struct dev_pm_ops sunxi_quectel_pm_ops = {
	.suspend	= sunxi_quectel_suspend,
	.resume	= sunxi_quectel_resume,
};
#endif

static void sunxi_quectel_shutdown(struct platform_device *pdev)
{	
	int ret = -1;	
	pr_debug("----quectel shutdown quectel_Switch =%d---\n",quectel_Switch);
	if(quectel_Switch)
	{
		pr_debug("quectel shutdown \n");
		quectel_set_pwrkey_off();
        if (regulator_is_enabled(quectel_power_ldo)){
           ret =regulator_disable(quectel_power_ldo);
			   if (IS_ERR((void *)ret)) 
			   {		
				printk("Unable to disable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
			  }else {
			   msleep(1);
			  }					
		      }else{
				printk("====%s  4g already  switch off ====\n", __func__);
		      }
	}
	
	
}
static const struct of_device_id sunxi_quectel_ids[] = {
	{ .compatible = "allwinner,sunxi-quectel" },
	{ /* Sentinel */ }
};

static struct platform_driver sunxi_quectel_driver = {
	.probe	= sunxi_quectel_probe,
	.remove	= sunxi_quectel_remove,
	.shutdown = sunxi_quectel_shutdown,
	.driver	= {
		.owner	= THIS_MODULE,
		.name	= "sunxi-quectel",
		.of_match_table	= sunxi_quectel_ids,
		#ifdef CONFIG_PM
 		.pm	= &sunxi_quectel_pm_ops,
		#endif
	},	
	
};

static int __init sunxi_quectel_init(void){	
	printk("ccz sunxi quectel init  \n");	
	quectel_class_init();
	return platform_driver_register(&sunxi_quectel_driver);
}
static void __exit sunxi_quectel_exit(void){
	printk("ccz sunxi quectel exit \n");
	platform_driver_unregister(&sunxi_quectel_driver);
}
module_init(sunxi_quectel_init);
module_exit(sunxi_quectel_exit);


MODULE_AUTHOR("Soft-Reuuimlla");
MODULE_DESCRIPTION("Driver for Allwinner  4G quectel");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:sunxi-quectel");
