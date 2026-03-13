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
//#include <linux/clk-private.h>
#include <linux/regulator/consumer.h>
#include <linux/platform_device.h>
#include <linux/capability.h>
#include <linux/of_irq.h>
#include <asm/io.h>
#include <linux/power/axp_depend.h>
//#include <linux/sys_config.h>
//#include <linux/power/scenelock.h>
#include <linux/sunxi-gpio.h>
#include <linux/interrupt.h>
#include "sunxi-hall.h"
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/input.h>
static int hall_int_gpio;
static int irq_number;
#define PMU_NUM (0)
//extern int  aw_send_hall_sensor_near_key(void);
//extern int  aw_send_hall_sensor_leave_key(void);

extern int  enable_gpio_wakeup_src(int para);

static int hall_gpio_status(void)
{
	int status = 0;
	
	status = gpio_get_value(hall_int_gpio);
	
	return status;
}
//hxm add
bool is_hall_sensor_suspend=false;
bool is_hall_sensor_wakeup=false;
struct hallsesor_key {
	struct device *dev;
	struct workqueue_struct *workqueue;
	struct work_struct work;
	struct input_dev *hall_input;
};
struct hallsesor_key *h_key;

static void hallsensor_irq_work(struct work_struct *work){
	int status;
	status = hall_gpio_status();
	if(status == 1)
	printk("1-----------------------likai--leave------------------------\n");
	if(status == 0)
	printk("2-----------------------kaojin--near------------------------\n");
	if(status == 1 /*&& (check_scene_locked(SCENE_SUPER_STANDBY) == 0)*/){
		if (!h_key->hall_input)
		return;
		input_report_key(h_key->hall_input, KEY_HALL_SENSOR_LEAVE, 1);
		input_sync(h_key->hall_input);
		printk("report a powerkey to system ------------------\n");
		input_report_key(h_key->hall_input, KEY_HALL_SENSOR_LEAVE, 0);
		input_sync(h_key->hall_input);
		printk("3----------------------likai--leave and super standby wakeup system---------\n");
	}
	if(status == 0/* && (check_scene_locked(SCENE_SUPER_STANDBY) == 1)*/){
		if (!h_key->hall_input)
		return; 
		input_report_key(h_key->hall_input, KEY_HALL_SENSOR_NEAR, 1);
		input_sync(h_key->hall_input);
		printk("report a powerkey to system ------------------\n");
		input_report_key(h_key->hall_input, KEY_HALL_SENSOR_NEAR, 0);
		input_sync(h_key->hall_input);
		printk("4----------------------kaojin--near and super standby wakeup system---------\n");
	}
}
static unsigned int gpio_irq_handler(int irq, void *data)
{	

       if(is_hall_sensor_suspend){
          is_hall_sensor_wakeup=true;
	}else{
         queue_work(h_key->workqueue, &h_key->work);
	}
	return 0;
}


static int enable_gpio_irq(struct platform_device *pdev)
{
	int ret;
	struct device *dev = &pdev->dev;
	struct gpio_config config;
	

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int", 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
#if 1 //debug ccz 2018.11.2
		ret = enable_gpio_wakeup_src(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev, "can't enable wakeup src for hall int %d\n",
				hall_int_gpio);
			return ret;
		}
#endif		
	 }
	 
	 
	 irq_number = gpio_to_irq(hall_int_gpio);
	if (IS_ERR_VALUE(irq_number))
		dev_err(&pdev->dev, "map gpio [%d] to virq failed, errno = %d\n",
			hall_int_gpio, irq_number);
			
	ret = devm_request_irq(dev, irq_number, gpio_irq_handler,
						IRQF_TRIGGER_FALLING | IRQF_TRIGGER_RISING |IRQF_ONESHOT| IRQF_NO_SUSPEND, "hall int", NULL);
	if(ret < 0){
		dev_err(dev,"request virq %d failed, errno = %d\n",
							irq_number, ret);
		return ret;
	}


	printk("pn_debug request irq ok !\n");
	return 0;
}

//#define readaddr(addr)		(*((volatile unsigned int  *)(addr)))
volatile unsigned int * PL_FUN_reg;
volatile unsigned int *PL_PULL_reg;
int read_gpio_fun_and_pull_control_reg(char *func, u32 line_num)
{	
    PL_FUN_reg=(u32*)ioremap(0x07022000+0x04,1);	
    PL_PULL_reg =(u32*)ioremap(0x07022000+0x1c,1);
    printk("%s L%d: PL_FUN_reg=0x%08x, PL_PULL_reg=0x%08x\n", func, line_num, PL_FUN_reg, PL_PULL_reg);
    printk("%s L%d: *PL_FUN_reg=0x%08x, *PL_PULL_reg=0x%08x\n", func, line_num, *PL_FUN_reg, *PL_PULL_reg);
}

static int pL_gpio_input_pull_dwon(struct platform_device *pdev)
{
	int ret;
	struct device *dev = &pdev->dev;
	struct gpio_config config;

       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);

	printk("ccz pL_gpio_input_pull_dwon \n");
	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int0" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);
	unsigned long config_io;
	char pin_name[32];
       sunxi_gpio_to_name(config.gpio, pin_name);
	config_io = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_FUNC,0);
	pin_config_set(SUNXI_R_PINCTRL, pin_name, config_io);
	printk("pin[%s] set function: = 0\n",pin_name);
	printk("config_io= %lu;\n", config_io);
       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);
	/* set pull value*/
	config_io = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_PUD, 2);
	pin_config_set(SUNXI_R_PINCTRL, pin_name, config_io);
	printk("pin[%s] set pull:2;\n", pin_name);
	printk("config_io= %lu;\n", config_io);

       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);
	 }

	printk("ccz pL_gpio_input_pull_dwon hall_int1 \n");
      hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int1" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);


		
       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);				
	unsigned long config_io;
	char pin_name[32];
       sunxi_gpio_to_name(config.gpio, pin_name);
	config_io = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_FUNC, 0);
	pin_config_set(SUNXI_R_PINCTRL, pin_name, config_io);
	printk("pin[%s] set function:     %x;\n",pin_name, config.mul_sel);
	printk("config_io= %lu;\n", config_io);
       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);
	/*check function config */
	//config_io = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_FUNC, 0xFFFF);
	//pin_config_get(SUNXI_PINCTRL, pin_name, &config_io);
	//printk("pin[%s] get function:     %x;\n",pin_name, SUNXI_PINCFG_UNPACK_VALUE(config_io));
	/* set pull value*/
	config_io = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_PUD, 2);
	pin_config_set(SUNXI_R_PINCTRL, pin_name, config_io);
	printk("pin[%s] set pull: %0x ;\n", pin_name,config.pull);
	printk("config_io= %lu;\n", config_io);
	}
       read_gpio_fun_and_pull_control_reg(__func__, __LINE__);
	
	printk("ccz pL_gpio_input_pull_dwon hall_int2 \n");
#if 0
	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int2" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int2");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int2=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int3" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int3");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int3=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int4" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int4");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int4=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int5" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int5");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int5=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int6" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int6");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int6=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

	hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int7" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int7");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int7=%d !\n", __gpio_get_value(hall_int_gpio));


	 }

		hall_int_gpio = of_get_named_gpio_flags(pdev->dev.of_node, "hall_int8" , 0, (enum of_gpio_flags *)&config);
	if (!gpio_is_valid(hall_int_gpio)) {
		dev_err(&pdev->dev, "get gpio hall int failed\n");
		return -EINVAL;
	}
	else
	 {
		printk(
				" CCZ hall sensor int gpio=%d  mul-sel=%d  pull=%d  drv_level=%d  data=%d\n",
				config.gpio,
				config.mul_sel,
				config.pull,
				config.drv_level,
				config.data);
				
				
		ret = devm_gpio_request(dev, hall_int_gpio,
				"hall_int8");		
		if (ret < 0) {
			dev_err(dev, "can't request hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}

		gpio_direction_input(hall_int_gpio);
		if (ret < 0) {
			dev_err(dev,
				"can't request input direction hall int gpio %d\n",
				hall_int_gpio);
			return ret;
		}
		msleep(1);
             __gpio_set_value(hall_int_gpio,0);
	      printk("hall_int8=%d !\n",__gpio_get_value(hall_int_gpio));


	 }

     
	printk("pn_debug request irq ok !\n");
#endif	
	return 0;
}

static int disable_gpio_irq(struct platform_device *pdev)
{
	int ret;
	struct device *dev = &pdev->dev;
	devm_free_irq(dev, irq_number, NULL);
	printk("hall gpio irq disable ok \n");
	return 0;
}

static int sunxi_gpio_probe(struct platform_device *pdev)
{
	printk("ccz sunxi hall gpio probe \n");
      struct input_dev *input;	
     int err;
	h_key = kzalloc(sizeof(struct hallsesor_key), GFP_KERNEL);
	if (!h_key)
		return -ENOMEM;

//hxm add
	input = input_allocate_device();
	if (!input) {
		dev_dbg(&pdev->dev, "Can't allocate hallsensor button\n");
		err = -ENOMEM;
		goto free_hall_key;
	}
	input->name =" hall_key";
	input->phys = "hall_key/input1";
	input->id.bustype = BUS_HOST;	
	input->id.vendor = 0x0001;
	input->id.product = 0x0001;
	input->id.version = 0x0100;

	
	set_bit(KEY_HALL_SENSOR_LEAVE, input->keybit);	
	set_bit(KEY_HALL_SENSOR_NEAR, input->keybit);
	input->evbit[0] = BIT_MASK(EV_KEY);

	err = input_register_device(input);
	if (err) {
		dev_dbg(&pdev->dev, "Can't register power key: %d\n", err);
		goto exit_free;
	}
	
	printk("[%s,%d] 1\n",__func__,__LINE__);
	
	h_key->hall_input = input;
//end
	h_key->workqueue = create_singlethread_workqueue("hallsensor_key");
	INIT_WORK(&h_key->work, hallsensor_irq_work);
	enable_gpio_irq(pdev);
	platform_set_drvdata(pdev, h_key);
	return 0;
//	pL_gpio_input_pull_dwon(pdev);
exit_free:
	kfree(h_key);
free_input_dev:
	input_free_device(input);
free_hall_key:
	kfree(input);	
	return 0;
}

static int sunxi_gpio_remove(struct platform_device *pdev)
{	
	printk("sunxi_gpio_remove \n");
	disable_gpio_irq(pdev);
	return 0;
}

//hxm add
#ifdef CONFIG_PM
static int hall_sensor_suspend(struct device *dev)
{

	struct hallsesor_key *info = dev_get_drvdata(dev);
	is_hall_sensor_suspend=true;
	printk("HZQ :%s %s: \n",__FILE__,__func__);
	cancel_work_sync(&info->work);
	flush_workqueue(info->workqueue);
	return 0;
}

static int hall_sensor_resume(struct device *dev)
{
	struct hallsesor_key *info = dev_get_drvdata(dev);
	printk("HZQ :%s %s: \n",__FILE__,__func__);
	is_hall_sensor_suspend=false;
	if(is_hall_sensor_wakeup){
          is_hall_sensor_wakeup=false;
	  queue_work(info->workqueue, &info->work);
	}
	return 0;
}

static const struct dev_pm_ops hall_sensor_pm_ops = {
	.suspend	= hall_sensor_suspend,
	.resume	= hall_sensor_resume,
};
#endif

//end
static const struct of_device_id sunxi_gpio_ids[] = {
	{ .compatible = "allwinner,sunxi-hall" },
	{ /* Sentinel */ }
};

static struct platform_driver sunxi_gpio_driver = {
	.probe	= sunxi_gpio_probe,
	.remove	= sunxi_gpio_remove,
	.driver	= {
		.owner	= THIS_MODULE,
		.name	= "sunxi-hall",
		.of_match_table	= sunxi_gpio_ids,
#ifdef CONFIG_PM
 		.pm	= &hall_sensor_pm_ops,
#endif
	},

};

static int __init sunxi_gpio_init(void){	
	printk("ccz sunxi hall gpio init begin \n");	
	return platform_driver_register(&sunxi_gpio_driver);
}
static void __exit sunxi_gpio_exit(void){
	printk("sunxi hall gpi exit \n");
	platform_driver_unregister(&sunxi_gpio_driver);
}
module_init(sunxi_gpio_init);
//late_initcall(sunxi_gpio_init);
module_exit(sunxi_gpio_exit);


MODULE_AUTHOR("Soft-Reuuimlla");
MODULE_DESCRIPTION("Driver for Allwinner hall gpio irq controller");
MODULE_LICENSE("GPL");
MODULE_VERSION(DRV_VERSION);
MODULE_ALIAS("platform:gpio-sunxi");

