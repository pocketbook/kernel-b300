/*
 *  mma7660.c - Linux kernel modules for 3-Axis Orientation/Motion
 *  Detection Sensor 
 *
 *  Copyright (C) 2009-2010 Freescale Semiconductor Ltd.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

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
#include <linux/input-polldev.h>
#include <linux/device.h>
#include <linux/input.h>
#include <linux/of_gpio.h>
#include <linux/of.h>
#include <linux/cdev.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/leds.h> 
#include <linux/slab.h>
#include <linux/sunxi-gpio.h>
#include <linux/miscdevice.h>

#define LM3630A_NAME "LM3630A"
#if defined(CONFIG_HAS_EARLYSUSPEND) || defined(CONFIG_PM)
#include <linux/pm.h>
#endif

#define REG_CTRL	0x00
#define REG_BOOST	0x02
#define REG_CONFIG	0x01
#define REG_BRT_A	0x03
#define REG_BRT_B	0x04
#define REG_I_A		0x05
#define REG_I_B		0x06
#define REG_INT_STATUS	0x09
#define REG_INT_EN	0x0A
#define REG_FAULT	0x0B
#define REG_PWM_OUTLOW	0x12
#define REG_PWM_OUTHIGH	0x13
#define REG_FILTER_STRENGTH	0x50
#define REG_MAX		0x50


static const unsigned short normal_i2c[2] = {0x36, I2C_CLIENT_END};

static __u32 twi_id = 1;
static bool  lm3630a_is_disable=false;
//static u8   cold_warm_Duty_cycle=0;
//static u8   last_brightness=0;
//static u8   current_brightness=0;
static u8    set_warm_light=0;
static u8    set_cold_light=0;


struct gpio_config lm3630a_enable_gpio;


int LM3630a_Duty_cycle_set(int value);
int LM3630a_Brightness_set(int value);
static int LM3630a_warm_light_set(int value);//warm light
static int LM3630a_cold_light_set(int value) ;//cold light


//hxm add node 
#define  LM3630A_DRIVER_VERSION    "V0.0.1 <2020/06/17>"
static ssize_t lm3630a_version_show(struct class *class,
			struct class_attribute *attr,   char *buf){
	return sprintf(buf, "%s\n", LM3630A_DRIVER_VERSION);
}

static ssize_t lm3630a_warm_show(struct class *class,
			struct class_attribute *attr,   char *buf){		
      char *s = buf;
      s += sprintf(s, "%d\n", set_warm_light);
      return (s - buf);			
}
static ssize_t lm3630a_warm_store(struct class *class,
			struct class_attribute *attr,
			const char *buf, size_t count){
	int warm_light;
	warm_light = simple_strtol(buf, NULL, 10); 
	printk("warm_light ===== %d\n",warm_light);
	warm_light=warm_light&0xff;
	LM3630a_warm_light_set(warm_light);
       return count;
}

static ssize_t lm3630a_cold_show(struct class *class,
			struct class_attribute *attr,   char *buf){		
      char *s = buf;
      s += sprintf(s, "%d\n", set_cold_light);
      return (s - buf);			
}
static ssize_t lm3630a_cold_store(struct class *class,
			struct class_attribute *attr,
			const char *buf, size_t count){
	u8 cold_light = simple_strtol(buf, NULL, 10); 
	printk("cold_light ===== %d\n",cold_light);
	LM3630a_cold_light_set(cold_light);
       return count;
}


static struct class_attribute Lm3630a_class_attrs[] = {
	__ATTR(lm3630a_version,   S_IRUGO, lm3630a_version_show, NULL),
	__ATTR(lm3630a_warm_light,   S_IRUGO|S_IWUSR,lm3630a_warm_show,	 lm3630a_warm_store),
	__ATTR(lm3630a_cold_light,   S_IRUGO|S_IWUSR,lm3630a_cold_show,	 lm3630a_cold_store),
	__ATTR_NULL

};

struct class lm3630a_class = {
	.name = "lm3630a",
	.class_attrs = Lm3630a_class_attrs,
};


//end
void set_lm3630a_enable(void)
{
	if (!gpio_is_valid(lm3630a_enable_gpio.gpio)){
		pr_err("%s: lm3630a_enable is invalid. \n",__func__ );
	}else{
		gpio_direction_output(lm3630a_enable_gpio.gpio,1);
	}
}

void set_lm3630a_disable(void)
{		
	if (!gpio_is_valid(lm3630a_enable_gpio.gpio)){
		pr_err("%s: lm3630a_enable is invalid. \n",__func__ );
	}else{
		gpio_direction_output(lm3630a_enable_gpio.gpio,0);
	}	 
}

static int i2c_write_bytes(struct i2c_client *client, uint8_t *data, uint16_t len)
{
	struct i2c_msg msg;
	int ret=-1;
	
	msg.flags = !I2C_M_RD;
	msg.addr = client->addr;
	msg.len = len;
	msg.buf = data;		
	
	ret=i2c_transfer(client->adapter, &msg,1);
	return ret;
}
static bool LM3630A_i2c_test(struct i2c_client * client)
{
	int ret, retry;
	uint8_t test_data[1] = { 0x1F };	//only write a data address.
	
	for(retry=0; retry < 2; retry++)
	{
		ret =i2c_write_bytes(client, test_data, 1);	//Test i2c.
		if (ret == 1)
			break;
		msleep(5);
	}
	
	return ret==1 ? true : false;
}

/**
 * gsensor_detect - Device detection callback for automatic device creation
 * return value:  
 *                    = 0; success;
 *                    < 0; err
 */
static int LM3630A_detect(struct i2c_client *client, struct i2c_board_info *info)
{
	struct i2c_adapter *adapter = client->adapter;
	int ret;
	
	printk( "%s enter \n", __func__);
	
	ret = i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA);
	if (!ret){
        	return -ENODEV;
	}
    
	if(twi_id == adapter->nr){
            pr_info("%s: addr= %x\n",__func__,client->addr);

            ret = LM3630A_i2c_test(client);
        	if(!ret){
        		pr_info("%s:I2C connection might be something wrong or maybe the other gsensor equipment! \n",__func__);
        		return -ENODEV;
        	}else{           	    
            	pr_info(" LM3630A_i2c_test I2C connection sucess!\n");
            	strlcpy(info->type, LM3630A_NAME, I2C_NAME_SIZE);
    		    return 0;	
	             }

	}else{
		return -ENODEV;
	}
}
static struct i2c_client *LM3060Aclient=NULL;
static struct delayed_work LM3060A_work;
static bool     LM3060A_work_enable=false;

//u32 lm3630a_enable_gpio;

void  LM3630a_lcd_backlight_enable_hxm(void){
	set_lm3630a_enable();
       msleep(50);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x50, 0x03);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x01, 0x18);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x02, 0x78);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x05, 0x1F);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x06, 0x1F);
	i2c_smbus_write_byte_data(LM3060Aclient, 0x00, 0x06);
}

void LM3630a_lcd_backlight_disable_hxm(void){
       i2c_smbus_write_byte_data(LM3060Aclient, 0x03,0x00);
       i2c_smbus_write_byte_data(LM3060Aclient, 0x04,0x00);
       set_lm3630a_disable();	
}


void LM3630a_lcd_backlight_disable_hxm_atuo(void){
	int result;
      result= i2c_smbus_read_byte_data(LM3060Aclient, 0x03);
      result |=i2c_smbus_read_byte_data(LM3060Aclient, 0x04);
      if(0==result){
      set_lm3630a_disable();	
       lm3630a_is_disable=true;
      }
}

void LM3630a_lcd_backlight_enable_hxm_atuo(void){
      if(lm3630a_is_disable){
       LM3630a_lcd_backlight_enable_hxm();
       lm3630a_is_disable=false;
      }
}





#define blDelay 5
#define STEP     5

#define COLD_REG   0x03
#define warm_REG   0x04


void set_brightness_sub(void){
	    int current_cold_brightness=0;
	    int current_warm_brightness=0;
           bool is_cold_can_stop=false,is_warm_can_stop=false;
           int state;
           while(1){
                  current_cold_brightness=i2c_smbus_read_byte_data(LM3060Aclient, COLD_REG);	
		    if(current_cold_brightness<0){
                     break;
		    }
                  current_warm_brightness=i2c_smbus_read_byte_data(LM3060Aclient, warm_REG);
		    if(current_warm_brightness<0){
                     break;
		    }
               if(set_cold_light>current_cold_brightness){
                  current_cold_brightness=current_cold_brightness+STEP;
                  if(set_cold_light>current_cold_brightness){
		     state=i2c_smbus_write_byte_data(LM3060Aclient, COLD_REG, current_cold_brightness);
		     if(state<0){
                     break;
		     }	 
		    }else{
		    state= i2c_smbus_write_byte_data(LM3060Aclient, COLD_REG, set_cold_light);
		     if(state<0){
                     break;
		     }	 	
		     is_cold_can_stop=true;	 
	           }
	       }else{
		     current_cold_brightness=current_cold_brightness-STEP;
		     if(current_cold_brightness>set_cold_light){
		     i2c_smbus_write_byte_data(LM3060Aclient, COLD_REG, current_cold_brightness);
		     if(state<0){
                     break;
		     }	 			 
		     }	 	
		     else{
		     i2c_smbus_write_byte_data(LM3060Aclient, COLD_REG, set_cold_light);
		     if(state<0){
                     break;
		     }	 			 
		     is_cold_can_stop=true;	 			 
		     }
	      }

               if(set_warm_light>current_warm_brightness){
                  current_warm_brightness=current_warm_brightness+STEP;
                  if(set_warm_light>current_warm_brightness){
		     i2c_smbus_write_byte_data(LM3060Aclient, warm_REG, current_warm_brightness);
                    if(state<0){
                     break;
		     }	 			 
		    }else{
		     i2c_smbus_write_byte_data(LM3060Aclient, warm_REG, set_warm_light);
                    if(state<0){
                     break;
		     }	 			 
		     is_warm_can_stop=true; 
	           }
	           }else{
		     current_warm_brightness=current_warm_brightness-STEP;
		     if(current_warm_brightness>set_warm_light){
		     i2c_smbus_write_byte_data(LM3060Aclient, warm_REG, current_warm_brightness);
                    if(state<0){
                     break;
		     }	 			 
		     }	 	
		     else{
		     i2c_smbus_write_byte_data(LM3060Aclient, warm_REG, set_warm_light);
                    if(state<0){
                     break;
		     }	 			 
		     is_warm_can_stop=true; 			 
		     }
		     			 
	      }
               if(is_cold_can_stop&is_warm_can_stop) {
               break;
	        }	
		 msleep(blDelay);	
		   
	 }		 

}

static void set_brightness(void)
{
      int current_cold_brightness=0;
      int current_warm_brightness=0;
       printk("set_cold_light =%X\n",set_cold_light);	   
       printk("set_warm_light =%X\n",set_warm_light);	 
       LM3630a_lcd_backlight_enable_hxm_atuo();
retry:		   
       set_brightness_sub();
       current_cold_brightness=i2c_smbus_read_byte_data(LM3060Aclient, COLD_REG);	
       current_warm_brightness=i2c_smbus_read_byte_data(LM3060Aclient, warm_REG);	
       if((current_cold_brightness!=set_cold_light)||(current_warm_brightness!=set_warm_light)){
	     if((current_cold_brightness>=0)&&(current_warm_brightness>=0))	
            goto retry;
       }
       LM3630a_lcd_backlight_disable_hxm_atuo();	 
}

static void LM3060A_work_func(struct work_struct *work)
{
     set_brightness();
     LM3060A_work_enable=false;      	 
}

void work_start(void){
      //cancel_delayed_work_sync(&LM3060A_work);
      if(!LM3060A_work_enable){
	LM3060A_work_enable=true;  	
       schedule_delayed_work(&LM3060A_work, 0);
      }
}

static int LM3630a_warm_light_set(int value)//warm light
{
       //int resule=0;
       printk("LM3630a_warm_light_set value=%X\n",value);	 
	value=value&0xff;	   
       if(value==set_warm_light){
	return 0;
	}	   
	if(NULL!=LM3060Aclient) {  
       set_warm_light=value;	   
       work_start();	  
	}else{
	printk("%s =LM3060Aclient=NULL. \n", __func__);
	}
       return 0;   
}


static int LM3630a_cold_light_set(int value) //cold light
{
       printk("LM3630a_cold_light_set value=%X\n",value);
	value=value&0xff;
       if(value==set_cold_light){
	return 0;
	}
       if(NULL!=LM3060Aclient) {  
	set_cold_light=value;
       work_start();	  	
       }else{
	printk("%s =LM3060Aclient=NULL. \n", __func__);
	}
	return 0;
}

int LM3630a_Duty_cycle_set(int value)
{
       //int resule=0;
       printk("LM3630a_Duty_cycle_set value=%X\n",value);	 
       return 0;   
}

EXPORT_SYMBOL(LM3630a_Duty_cycle_set);

int LM3630a_Brightness_set(int value)
{
       printk("LM3630a_Brightness_set value=%X\n",value);	   
	return 0;
}
EXPORT_SYMBOL(LM3630a_Brightness_set);
static int LM3630A_suspend( struct device *dev)
{
	//struct i2c_client *client = to_i2c_client(dev);
	//LM3630a_lcd_backlight_disable_hxm();
	return 0;
}

static int LM3630A_resume(struct device *dev)
{
	//int result;
	//int war_val, col_val;
	//struct i2c_client *client = to_i2c_client(dev);
	//LM3630a_lcd_backlight_enable_hxm();
       return 0;
}
//hxm add backlight node
#define	DEVICE_NAME 		"lm3630a"
#define	DEVICE_MINJOR		113

#define  LM3630A_MAGIC 'y' //定义幻数
#define  LM3630A_MAX_NR 4 //定义命令的最大序�?
#define  LM3630A_SET_COLD_LIGHT                              _IO(LM3630A_MAGIC, 1)
#define  LM3630A_SET_WARM_LIGHT                             _IO(LM3630A_MAGIC, 2)
#define  LM3630A_GET_COLD_LIGHT                              _IO(LM3630A_MAGIC, 3)
#define  LM3630A_GET_WARM_LIGHT                             _IO(LM3630A_MAGIC, 4)

static int LM3630A_app_open(struct inode *inode,struct file *filp)
{
	printk("%s %s %d =%d\n ",__FILE__,__func__,__LINE__);
	return 0;
}

static int LM3630A_app_release(struct inode *inode,struct file *filp)
{
	printk("%s %s %d \n",__FILE__,__func__,__LINE__);
	return 0;
}

static long LM3630A_app_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int retval = 0;
	int light=0;
	//printk("%s %s %d cmd=%d \n",__FILE__,__func__,__LINE__,cmd);
	//printk("%s %s %d _IOC_TYPE(cmd)=%d \n",__FILE__,__func__,__LINE__,_IOC_TYPE(cmd));
      // printk("%s %s %d TEST_MAGIC=%d \n",__FILE__,__func__,__LINE__,LM3630A_MAGIC);
	
//	if(_IOC_TYPE(cmd) != LM3630A_MAGIC)
//		return - EINVAL;
//      if(_IOC_NR(cmd) > LM3630A_MAX_NR)   
//		return - EINVAL;

	switch(cmd)
	{
	case LM3630A_SET_COLD_LIGHT: 
	       //printk("%s %s %d cmd=LM3630A_SET_COLD_LIGHT \n",__FILE__,__func__,__LINE__);
		if (copy_from_user(&light, (void __user *)arg,sizeof(int))){
		printk("LM3630A_SET_COLD_LIGHT copy_to_user fail\n");
		return  -EFAULT;
		}
	       printk("%s %s %d LM3630A_SET_COLD_LIGHT=%d \n",__FILE__,__func__,__LINE__,light);	
              LM3630a_cold_light_set(light) ;//cold light
		 break;
	case LM3630A_SET_WARM_LIGHT:
	       //printk("%s %s %d cmd=LM3630A_SET_WARM_LIGHT \n",__FILE__,__func__,__LINE__);
		if (copy_from_user(&light,(void __user *)arg, sizeof(int))){
		printk("LM3630A_SET_WARM_LIGHT copy_to_user fail\n");
		return  -EFAULT;
		}		
	       printk("%s %s %d LM3630A_SET_WARM_LIGHT=%d \n",__FILE__,__func__,__LINE__,light);			
		LM3630a_warm_light_set(light);//warm light
		break;
	default: 
		printk("%s %s %d \n",__FILE__,__func__,__LINE__);
		break;
	}
	return retval;
}	

static struct file_operations LM3630A_app_driver= {
	.owner  	=   THIS_MODULE,
	.open   	=   	LM3630A_app_open,
	.unlocked_ioctl	        =  	LM3630A_app_ioctl,
	.release   =   	LM3630A_app_release,
};

static struct miscdevice LM3630A_app_device = {
	.minor		= DEVICE_MINJOR,
	.name		= DEVICE_NAME,
	.fops		= &LM3630A_app_driver,
};

static int __init LM3630A_app_ioctl_init(void)
{
	int ret = -1;
	ret = misc_register(&LM3630A_app_device);
	if (ret < 0) {
		printk("pvi_io: can't get major number\n");
		return ret;
	}
	return 0;
}
static void __exit LM3630A_app_ioctl_exit(void) {
	printk("%s %s %d \n",__FILE__,__func__,__LINE__);
	misc_deregister(&LM3630A_app_device);
}

//end
/*
 * Initialization function
 */
static int LM3630A_probe(struct i2c_client *client,
				   const struct i2c_device_id *id)
{
	printk("======%s=========. \n", __func__);
	LM3060Aclient=client;
	LM3630a_lcd_backlight_enable_hxm();
	printk("== LM3630A_probe ok");
       INIT_DELAYED_WORK(&LM3060A_work, LM3060A_work_func);
	//hxm add 
	LM3630A_app_ioctl_init();
	
       class_register(&lm3630a_class);
       //end
   //hxm add 20201222
    LM3630a_lcd_backlight_disable_hxm();
    lm3630a_is_disable=true;
   //end    
	return 0;
}

static int LM3630A_remove(struct i2c_client *client) {
	printk("LM3630A_remove...");
	//hxm add 
       class_register(&lm3630a_class);
       //end
	return 0;
}


 /* CONFIG_HAS_EARLYSUSPEND */

static const struct i2c_device_id LM3630A_id[] = {
	{ LM3630A_NAME, 1 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, LM3630A_id);

static SIMPLE_DEV_PM_OPS(lm3630a_i2c_pm, LM3630A_suspend, LM3630A_resume);

static struct i2c_driver  LM3630A_driver = {
	.class = I2C_CLASS_HWMON,
	.driver = {
		.name	= LM3630A_NAME,
		.owner	= THIS_MODULE,
		//.of_match_table = "allwinner,lm3630a",
		.pm	= &lm3630a_i2c_pm,
	},
	.probe	= LM3630A_probe,
	.remove = LM3630A_remove,
	.id_table = LM3630A_id,
	.detect = LM3630A_detect,
	.address_list	= normal_i2c,
};


int lm3630a_enable_gpio_sysconfig_para(void)
{
       struct device_node *np = NULL;	
	int ret = -1;
	printk("======ccz 2019.4.22 %s=========. \n", __func__);
	np = of_find_node_by_name(NULL,"LM3630A_para");
	if (!np) {
		pr_err("ERROR! get SPEAKER_PARA failed, func:%s, line:%d\n",__FUNCTION__, __LINE__);
		goto devicetree_get_item_err;
	}
	lm3630a_enable_gpio.gpio = of_get_named_gpio_flags(np, "lm3630a_enable", 0, (enum of_gpio_flags *)(&lm3630a_enable_gpio));
	if (!gpio_is_valid(lm3630a_enable_gpio.gpio)){
		pr_err("%s: lm3630a_enable is invalid. \n",__func__ );
	}else {

		ret = gpio_request(lm3630a_enable_gpio.gpio, "lm3630a_enable");
		if (ret) {
			printk("Failed to request fl_en gpio :%d, ERRNO:%d", (int)lm3630a_enable_gpio.gpio, ret);
		}
		///default is high
		ret = gpio_direction_output(lm3630a_enable_gpio.gpio,1);
		if (ret) {
			//ret = -ENODEV;
			printk("Failed to output fl_en gpio :%d, ERRNO:%d", (int)lm3630a_enable_gpio.gpio, ret);
			//goto devicetree_get_item_err;
		}
   }
		msleep(100);
	
	return 0;
devicetree_get_item_err:
	pr_notice("=========script_get_item_err=====%s, %s line=%d=======\n",__FILE__,__FUNCTION__,__LINE__);
  
	return ret;

}


static int __init LM3630A_init(void)
{
	int ret = -1;
	printk("======ccz %s 2018.12.14=========. \n", __func__);
	ret=lm3630a_enable_gpio_sysconfig_para();
	if(ret!=0){
	printk("======hxm add  %s 2019.08.23=========.sysconfig_para error",__FUNCTION__);
	return -ENODEV;	
	}
	
	ret = i2c_add_driver(&LM3630A_driver);
	if (ret < 0) {
		printk(KERN_INFO "add LM3630A_driver i2c driver failed\n");
		return -ENODEV;
	}
	printk("add LM3630A_driver i2c driver\n");
	return ret;
}

static void __exit LM3630A_exit(void)
{
	printk(KERN_INFO "remove LM3630A i2c driver.\n");
	i2c_del_driver(&LM3630A_driver);
}

MODULE_AUTHOR("Chen Gang <gang.chen@freescale.com>");
MODULE_DESCRIPTION("LM3630A 3-Axis Orientation/Motion  driver");
MODULE_LICENSE("GPL");
MODULE_VERSION("1.1");

module_init(LM3630A_init);
module_exit(LM3630A_exit);

