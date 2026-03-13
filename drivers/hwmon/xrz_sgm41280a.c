#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/hwmon-sysfs.h>
#include <linux/err.h>
#include <linux/hwmon.h>
#include <linux/random.h>
#include <linux/platform_device.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>

#include <linux/delay.h>
#include <asm/unaligned.h>
#include <linux/sunxi-gpio.h>
#include <linux/pinctrl/consumer.h>
#include <linux/workqueue.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/suspend.h>
#include <linux/regulator/consumer.h>


#define TSS_TIME         42 //MS
#define TSTOP_TIME       2 //MS
#define TOFF_TIME        10 //MS
#define TOFF_HOLD_TIME   40 //MS
#define TPULSE_TIME      1000 //US
#define TBLK_TIME        80 //MS
#define TD_TIME          85 //MS
#define TPWRUP_TIME      12 //MS


//hxm add for bldo2 3.3
 struct regulator *vcc_PF_power_ldo;
void set_cldo2_3v3(void){
	  vcc_PF_power_ldo=regulator_get(NULL, "vcc-pf");
          if (IS_ERR(vcc_PF_power_ldo)) {
			pr_err("%s: could not get pmu1736_cldo2 '%s' , check",
						__func__, "vcc-pf");
			pr_err("if emr independent power supply by ldo,ignore firstly\n");
		} else{
		  printk("set vcc_pf 3.3V\n");
			regulator_set_voltage(vcc_PF_power_ldo,(int)3300*1000,(int)3300*1000);
			regulator_enable( vcc_PF_power_ldo);
			msleep(10);
		}
}
//end




static struct platform_device sgm41280a_device= {
	.name = "sgm41280a",
	.id = -1,
	.dev = {
		.platform_data = "sgm41280a_ic",
	}
};

static int __init sgm41280a_virtual_init(void)
{
	int ret=-1;
	printk("sgm41280a_virtual_init\n");
	ret = platform_device_register(&sgm41280a_device);
	if (ret)
		goto creat_devices_failed;
	return 0;

creat_devices_failed:
		platform_device_unregister((&sgm41280a_device));
	return ret;
}

static void __exit sgm41280a_virtual_exit(void)
{
		printk("sgm41280a_virtual_exit\n");
		platform_device_unregister(&sgm41280a_device);
}

///////////////////////////////////////////////////////////////////////////////////

struct sgm41280a{
  u32 used;
  struct gpio_config gpio_vs;
	bool value;
};


static ssize_t sgm41280a_show(struct device *dev,
	struct device_attribute *attr, char *buf)
{
	struct sgm41280a *sgm41280adata = dev_get_drvdata(dev);
	return snprintf(buf, PAGE_SIZE, "%d\n",sgm41280adata->value);
}
static ssize_t sgm41280a_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	struct sgm41280a *sgm41280adata = dev_get_drvdata(dev);
  int i=0;
	int value = simple_strtol(buf,NULL,0);
	printk("value=%d\n",value);
	if(value>0){
	
	if(value > 5)
	   value=5;
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	msleep(TBLK_TIME);
	for(i=0;i<value+1;i++){
  gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	udelay(TPULSE_TIME/2);
  }
  	
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	mdelay(TSTOP_TIME);		

	sgm41280adata->value = true;
	}
	else{
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	mdelay(TSTOP_TIME);
	mdelay(TOFF_TIME);	
	mdelay(TOFF_HOLD_TIME);	
	sgm41280adata->value = false;
	}
	return count;
}

static DEVICE_ATTR(sgm41280a_value, 0644, sgm41280a_show, sgm41280a_store);

static struct attribute *sgm41280a_value_attributes[] = {
	&dev_attr_sgm41280a_value.attr,
	NULL
};

static const struct attribute_group sgm41280a_group = {
	.attrs = sgm41280a_value_attributes,
};



static const struct of_device_id sgm41280a_ids[] = {
	{ .compatible = "sgm41280a,ic" },
	{ /* Sentinel */ }
};

MODULE_DEVICE_TABLE(of, sgm41280a_ids);

#ifdef CONFIG_PM
static int sgm41280a_suspend(struct device *dev)
{
	int ret=0;
	struct sgm41280a *sgm41280adata = dev_get_drvdata(dev);
	printk("HZQ :%s %s: \n",__FILE__,__func__);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	mdelay(TSTOP_TIME);
	mdelay(TOFF_TIME);	
	mdelay(TOFF_HOLD_TIME);	

	//hxm add
		ret =regulator_disable( vcc_PF_power_ldo);
		if (IS_ERR((void *)ret)) 
		{		
			   printk("Unable to disable vcc_PF_power_ldo regulator err = 0x%x\n", ret);
		}else {
			msleep(1);
		}	
//end

		
	return 0;
}

static int sgm41280a_resume(struct device *dev)
{
	int i=0,ret=0;
	struct sgm41280a *sgm41280adata = dev_get_drvdata(dev);
	//hxm add
		ret =regulator_enable( vcc_PF_power_ldo);
		if (IS_ERR((void *)ret)) 
		{		
			   printk("Unable to enable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
		}else {
			msleep(1);
		}	
//end	

	
	printk("HZQ :%s %s: \n",__FILE__,__func__);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	msleep(TBLK_TIME);
	for(i=0;i<6;i++){
  gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	udelay(TPULSE_TIME/2);
  }
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	mdelay(TSTOP_TIME);		
	return 0;
}

static const struct dev_pm_ops sgm41280a_pm_ops = {
	.suspend	= sgm41280a_suspend,
	.resume	  = sgm41280a_resume,
};

#endif


int sgm41280a_sysconfig_para(struct sgm41280a *sgm41280adata)
{
	struct device_node *np = NULL;	
	int ret = -1;
	np = of_find_node_by_name(NULL,"sgm41280a_para");
	if (!np) {
	pr_err("ERROR! get sgm41280a_sysconfig_para failed, func:%s, line:%d\n",__FUNCTION__, __LINE__);
	goto devicetree_get_item_err;
	}
	sgm41280adata->gpio_vs.gpio = of_get_named_gpio_flags(np, "gpio_vs", 0, (enum of_gpio_flags *)(&(sgm41280adata->gpio_vs)));
	if (!gpio_is_valid(sgm41280adata->gpio_vs.gpio)){
		pr_err("%s: sgm41280adata->gpio_vs.gpio invalid. \n",__func__ );
		goto devicetree_get_item_err;
	}
	return 0;
devicetree_get_item_err:
	pr_notice("=========script_get_item_err=====%s, %s line=%d=======\n",__FILE__,__FUNCTION__,__LINE__);
	return ret;
}


static int sgm41280a_probe(struct platform_device *pdev)
{
	int ret = 0,i=0;
	struct sgm41280a *sgm41280adata=NULL;

	sgm41280adata = kzalloc(sizeof(struct sgm41280a),GFP_ATOMIC);
	if (!sgm41280adata)
	return -ENOMEM;
	ret=sgm41280a_sysconfig_para(sgm41280adata);
	printk("[%s,%d],ret=%d\n",__func__,__LINE__,ret);
	if(ret < 0)
	goto exit_free;
	ret = sysfs_create_group(&pdev->dev.kobj, &sgm41280a_group);
	if (ret)
		goto exit_free;
	platform_set_drvdata(pdev,sgm41280adata);
	set_cldo2_3v3();
	//start-up
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	msleep(TBLK_TIME);
	//SET V(5)
	for(i=0;i<6;i++){
  gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	udelay(TPULSE_TIME/2);
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,0);	
	udelay(TPULSE_TIME/2);
  }
  	
	gpio_direction_output(sgm41280adata->gpio_vs.gpio,1);	
	mdelay(TSTOP_TIME);		

	sgm41280adata->value = true;		
	return ret;

exit_free:
	kfree(sgm41280adata);
	return -1;

}

static int sgm41280a_remove(struct platform_device *pdev)
{
	struct sgm41280a *sgm41280adata = platform_get_drvdata(pdev);

	sysfs_remove_group(&pdev->dev.kobj, &sgm41280a_group);

	kfree(sgm41280adata);


	return 0;
}

static struct platform_driver sgm41280a_driver = {
	.probe =  sgm41280a_probe,
	.remove = sgm41280a_remove,
	.driver = {
		.name = "sgm41280a",
		.owner  = THIS_MODULE,
		.of_match_table	= of_match_ptr(sgm41280a_ids),
		#ifdef CONFIG_PM
 		.pm	= &sgm41280a_pm_ops,
    #endif
	},
};

static int __init sgm41280a_driver_init(void)
{
	int ret;
  sgm41280a_virtual_init();
  
	ret = platform_driver_register(&sgm41280a_driver);
	if (ret)
		return -ENOMEM;
	return ret;
}

static void __exit sgm41280a_driver_exit(void)
{
  sgm41280a_virtual_exit();
	platform_driver_unregister(&sgm41280a_driver);
}
module_init(sgm41280a_driver_init);
module_exit(sgm41280a_driver_exit);

MODULE_AUTHOR("xrz Semiconductor, Inc.");
MODULE_DESCRIPTION("xrz sgm41280a");
MODULE_LICENSE("GPL");


