#include <linux/module.h>
#include <linux/init.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/hwmon-sysfs.h>

#include <linux/err.h>
#include <linux/hwmon.h>
#include <linux/fs.h>
#include <linux/input-polldev.h>
#include <linux/device.h>
#include "../init-input.h"
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/device.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/slab.h>
#include <linux/ioctl.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>

#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/suspend.h>
#define ALLWINNER_PLATFORM
#define INT_DEFAULT_LEVEL        0

// device info
#define SENSOR_NAME                   "sc7a20"
#define SENSOR_I2C_ADDR               0x18
#define ABSMIN                             -8096// -512
#define ABSMAX                             8096//512
#define FUZZ                                 2
#define LSG                                  64
#define MAX_DELAY                       500//200

// constant define
#define SC7A20_CHIP_ID                0x2A
#define SC7A20_DATA_READY        0x07

#define SC7A20_RANGE_2G             0x00
#define SC7A20_RANGE_8G             0x01

#define SC7A20_MODE_STANDBY       0x07
#define SC7A20_MODE_ACTIVE        0x47

#define SC7A20_RATE_400HZ           0x00
#define SC7A20_RATE_100HZ           0x01

// register define
#define SC7A20_XOUT			0x29
#define SC7A20_YOUT			0x2B
#define SC7A20_ZOUT			0x2D
#define SC7A20_MODE_REG			0x20
#define SC7A20_MODE1			0x21
#define SC7A20_MODE2			0x22
#define SC7A20_CTRL_REG6		0x25
#define SC7A20_STATUS			0x27
#define SC7A20_WU_CFG                0X30
#define SC7A20_WU_SRC                0X31
#define SC7A20_WU_THS                0X32
#define SC7A20_WU_DUTATION               0X33

#define POLL_INTERVAL_MAX	500
#define POLL_INTERVAL		50
#define INPUT_FUZZ	2
#define INPUT_FLAT	2
#define SENSORS_INONE	0


#define MODE_CHANGE_DELAY_MS 100

// register bits define
#define SC7A20_RANGE_BIT__POS            7
#define SC7A20_RANGE_BIT__LEN            1
#define SC7A20_RANGE_BIT__MSK            0x20
#define SC7A20_RANGE_BIT__REG            SC7A20_MODE_REG

#define SC7A20_MODE_BIT__POS            0
#define SC7A20_MODE_BIT__LEN            7
#define SC7A20_MODE_BIT__MSK            0x47
#define SC7A20_MODE_BIT__REG            SC7A20_MODE_REG

#define SC7A20_RATE_BIT__POS            5
#define SC7A20_RATE_BIT__LEN            1
#define SC7A20_RATE_BIT__MSK            0x80
#define SC7A20_RATE_BIT__REG            SC7A20_MODE_REG


#define SC7A20_GET_BITSLICE(regvar, bitname)\
    ((regvar & bitname##__MSK) >> bitname##__POS)

#define SC7A20_SET_BITSLICE(regvar, bitname, val)\
    ((regvar & ~bitname##__MSK) | ((val<<bitname##__POS)&bitname##__MSK))

static struct sensor_config_info gsensor_info = {
	.input_type = GSENSOR_TYPE,
};

struct SC7A20_acc{
    s16    x;
    s16    y;
    s16    z;
} ;

struct SC7A20_data {
    struct i2c_client *SC7A20_client;
    struct input_dev *input;
    atomic_t delay;
    atomic_t enable;
    struct mutex enable_mutex;
    struct delayed_work work;
#ifdef CONFIG_HAS_EARLYSUSPEND
    struct early_suspend early_suspend;
#endif
    atomic_t position;
    atomic_t calibrated;
    atomic_t fuzz;
     int offset[3];
};

extern int  enable_gpio_wakeup_src(int para);

// cfg data : 1-- used
#define CFG_GSENSOR_USE_CONFIG  1

// calibration file path
#define CFG_GSENSOR_CALIBFILE   "/data/data/com.actions.sensor.calib/files/gsensor_calib.txt"

/*******************************************
* for xml cfg
*******************************************/
#ifdef ACTIONS_PLATFORM
#define CFG_GSENSOR_ADAP_ID          "gsensor.i2c_adap_id"
#define CFG_GSENSOR_POSITION         "gsensor.position"
#define CFG_GSENSOR_CALIBRATION      "gsensor.calibration"
#define CFG_GSENSOR_MOD_POSITION   "gsensor_"SENSOR_NAME".position"
extern int get_config(const char *key, char *buff, int len);
#endif

#ifdef ALLWINNER_PLATFORM
//static union{
//	unsigned short dirty_addr_buf[2];
//	const unsigned short normal_i2c[2];
//}u_i2c_addr = {{0x00},{SENSOR_I2C_ADDR, I2C_CLIENT_END}};
static __u32 twi_id = 0;
//static int sc7A20_pin_hd;
#endif
/*******************************************
* end for xml cfg
*******************************************/
static bool gsensor_i2c_test(struct i2c_client * client)
{
	int ret, retry;
	for(retry=0; retry < 2; retry++)
	{
		printk("gsensor_i2c_test  sc7a20\n");
		ret =i2c_smbus_read_byte_data(client, 0x0f);//who am I	
		printk("gsensor_i2c_test  sc7a20 ret=0x%x\n",ret);
		if (0x11==ret){
			break;
		}
		msleep(5);
	}
	
	return (0x11==ret);
}
/**
 * gsensor_detect - Device detection callback for automatic device creation
 * return value:  
 *                    = 0; success;
 *                    < 0; err
 */
static int gsensor_detect(struct i2c_client *client, struct i2c_board_info *info)
{
	struct i2c_adapter *adapter = client->adapter;
	int ret;
	printk("%s enter \n", __func__);
	ret = i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA);
	if (!ret)
        	return -ENODEV;
	if(twi_id == adapter->nr){
            printk("%s: addr= %x\n",__func__,client->addr);
            ret = gsensor_i2c_test(client);
        	if(!ret){
        		printk("%s:I2C connection might be something wrong or maybe the other gsensor equipment! \n",__func__);
        		return -ENODEV;
        	}else{           	    
            	      printk("I2C connection sucess!\n");
            	      strlcpy(info->type, SENSOR_NAME, I2C_NAME_SIZE);
    		      return 0;	
	       }
	}else{
		return -ENODEV;
	}
}

static int SC7A20_axis_remap(struct i2c_client *client, struct SC7A20_acc *acc);

static int SC7A20_smbus_read_byte(struct i2c_client *client,
        unsigned char reg_addr, unsigned char *data)
{
    s32 dummy;
    dummy = i2c_smbus_read_byte_data(client, reg_addr);
    if (dummy < 0)
        return -1;
    *data = dummy & 0x000000ff;

    return 0;
}

static int SC7A20_smbus_write_byte(struct i2c_client *client,
        unsigned char reg_addr, unsigned char *data)
{
    s32 dummy;
    dummy = i2c_smbus_write_byte_data(client, reg_addr, *data);
    if (dummy < 0)
        return -1;
    return 0;
}

static int SC7A20_smbus_read_byte_block(struct i2c_client *client,
        unsigned char reg_addr, unsigned char *data, unsigned char len)
{
    s32 dummy;
    dummy = i2c_smbus_read_i2c_block_data(client, reg_addr, len, data);
    if (dummy < 0)
        return -1;
    return 0;
}

static int SC7A20_smbus_write_byte_block(struct i2c_client *client,
        unsigned char reg_addr, unsigned char *data, unsigned char len)
{
    s32 dummy;    
    dummy = i2c_smbus_write_i2c_block_data(client, reg_addr, len, data);
        if (dummy < 0)
            return -1;    
    return 0;
}

static int SC7A20_set_mode(struct i2c_client *client, unsigned char mode)
{
    int comres = 0;
    unsigned char data = 0;

    comres = SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);    
    data  = SC7A20_SET_BITSLICE(data, SC7A20_MODE_BIT, mode);
    comres += SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &data);

    return comres;
}

static int SC7A20_get_mode(struct i2c_client *client, unsigned char *mode)
{
    int comres = 0;
    unsigned char data = 0;

    comres = SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);
    *mode  = SC7A20_GET_BITSLICE(data, SC7A20_MODE_BIT);

    return comres;
}

static int SC7A20_set_range(struct i2c_client *client, unsigned char range)
{
    int comres = 0;
    unsigned char data = 0;
    unsigned char mode;

    // save mode
    comres += SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);
    mode = SC7A20_GET_BITSLICE(data, SC7A20_MODE_BIT);    
    if (mode == SC7A20_MODE_ACTIVE) {
        data = SC7A20_SET_BITSLICE(data, SC7A20_MODE_BIT, SC7A20_MODE_STANDBY);
        comres += SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &data);
    }
    
    comres += SC7A20_smbus_read_byte(client, SC7A20_RANGE_BIT__REG, &data);    
    data  = SC7A20_SET_BITSLICE(data, SC7A20_RANGE_BIT, range);
    comres += SC7A20_smbus_write_byte(client, SC7A20_RANGE_BIT__REG, &data);

    // restore mode
    if (mode == SC7A20_MODE_ACTIVE) {
        comres += SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);
        data = SC7A20_SET_BITSLICE(data, SC7A20_MODE_BIT, SC7A20_MODE_ACTIVE);
        comres += SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &data);
    }
    
    return comres;
}

static int SC7A20_get_range(struct i2c_client *client, unsigned char *range)
{
    int comres = 0;
    unsigned char data = 0;

    comres = SC7A20_smbus_read_byte(client, SC7A20_RANGE_BIT__REG, &data);
    *range  = SC7A20_GET_BITSLICE(data, SC7A20_RANGE_BIT);

    return comres;
}

static int SC7A20_set_rate(struct i2c_client *client, unsigned char rate)
{
    int comres = 0;
    unsigned char data = 0;
    unsigned char mode;

    // save mode
    comres += SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);
    mode = SC7A20_GET_BITSLICE(data, SC7A20_MODE_BIT);    
    if (mode == SC7A20_MODE_ACTIVE) {
        data = SC7A20_SET_BITSLICE(data, SC7A20_MODE_BIT, SC7A20_MODE_STANDBY);
        comres += SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &data);
    }
    
    comres += SC7A20_smbus_read_byte(client, SC7A20_RATE_BIT__REG, &data);    
    data = SC7A20_SET_BITSLICE(data, SC7A20_RATE_BIT, rate);
    comres += SC7A20_smbus_write_byte(client, SC7A20_RATE_BIT__REG, &data);

    // restore mode
    if (mode == SC7A20_MODE_ACTIVE) {
        comres += SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &data);
        data = SC7A20_SET_BITSLICE(data, SC7A20_MODE_BIT, SC7A20_MODE_ACTIVE);
        comres += SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &data);
    }
    
    return comres;
}
//set aoi int
static int SC7A20_set_AOI(struct i2c_client *client)
{
    //i2c_smbus_write_byte_data(client,SC7A20_MODE2,0x40);//AOI interrupt to INT1 pin
    //i2c_smbus_write_byte_data(client,SC7A20_WU_CFG,0x0a);
    //i2c_smbus_write_byte_data(client,SC7A20_WU_THS,0x20);//Interrupt thresholds 
    //i2c_smbus_write_byte_data(client,SC7A20_WU_DUTATION,0x03);
////////////////////////////////////////////////////////////////////////////////////
    i2c_smbus_write_byte_data(client,SC7A20_MODE1,0x81);//AOI interrupt to INT1 pin
    i2c_smbus_write_byte_data(client,SC7A20_MODE2,0x40);//AOI interrupt to INT1 pin
    i2c_smbus_write_byte_data(client,0x23,0x88);
    i2c_smbus_write_byte_data(client,0x33,0x01);
    i2c_smbus_write_byte_data(client,SC7A20_WU_CFG,0x0a);
    i2c_smbus_write_byte_data(client,SC7A20_WU_THS,0x05);//Interrupt thresholds 
   // i2c_smbus_write_byte_data(client,SC7A20_WU_DUTATION,0x03);
//hxm add 20200505
{
    unsigned char data = 0;
    SC7A20_smbus_read_byte(client, SC7A20_CTRL_REG6, &data);    
#if INT_DEFAULT_LEVEL
    data=data|0x02;
#else
    data=data& (~0x02);
#endif
    i2c_smbus_write_byte_data(client,SC7A20_CTRL_REG6,data);
}
   
    return 0;
}

static int SC7A20_get_rate(struct i2c_client *client, unsigned char *rate)
{
    int comres = 0;
    unsigned char data = 0;

    comres = SC7A20_smbus_read_byte(client, SC7A20_RATE_BIT__REG, &data);
    *rate  = SC7A20_GET_BITSLICE(data, SC7A20_RATE_BIT);

    return comres;
}


static int SC7A20_hw_init(struct i2c_client *client)
{
    int comres = 0;    
    // sample rate: 100Hz
    comres += SC7A20_set_rate(client, SC7A20_RATE_100HZ);
    
    // range: -2G~+2G
    comres += SC7A20_set_range(client, SC7A20_RANGE_2G);
//IRQ	
    SC7A20_set_AOI(client);
    return comres;
}

static int SC7A20_read_data(struct i2c_client *client, struct SC7A20_acc *acc)
{
   s8 px,py,pz; 
   s32 result;
   result=i2c_smbus_read_byte_data(client, SC7A20_XOUT);
   px=result&0xff;
   result=i2c_smbus_read_byte_data(client, SC7A20_YOUT);
   py=result&0xff;
   result=i2c_smbus_read_byte_data(client, SC7A20_ZOUT);
   pz=result&0xff;	
   acc->x = (((short)px) << 8) >> 8;
   acc->y = (((short)py) << 8) >> 8;
   acc->z = (((short)pz) << 8) >> 8;
   //printk("pga_debug\n");
   return 0;
}

static ssize_t SC7A20_register_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    int address, value;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    sscanf(buf, "[0x%x]=0x%x", &address, &value);    
    if (SC7A20_smbus_write_byte(SC7A20->SC7A20_client, (unsigned char)address,
                (unsigned char *)&value) < 0)
        return -EINVAL;

    return count;
}

static ssize_t SC7A20_register_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);    
    size_t count = 0;
    u8 reg[0x32];
    int i;
    
    for (i = 0 ; i < 0x32; i++) {
        SC7A20_smbus_read_byte(SC7A20->SC7A20_client, i, reg+i);    
        count += sprintf(&buf[count], "0x%x: 0x%x\n", i, reg[i]);
    }
    
    return count;
}

static ssize_t SC7A20_mode_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    unsigned char data;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    if (SC7A20_get_mode(SC7A20->SC7A20_client, &data) < 0)
        return sprintf(buf, "Read error\n");

    return sprintf(buf, "%d\n", data);
}

static ssize_t SC7A20_mode_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
//    int error;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    /*error = strict_strtoul(buf, 10, &data);
    if (error)
        return error;*/
    if (SC7A20_set_mode(SC7A20->SC7A20_client, (unsigned char) data) < 0)
        return -EINVAL;

    return count;
}

static ssize_t SC7A20_rate_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    unsigned char data;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    if (SC7A20_get_rate(SC7A20->SC7A20_client, &data) < 0)
        return sprintf(buf, "Read error\n");

    return sprintf(buf, "%d\n", data);
}

static ssize_t SC7A20_rate_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
    int error;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    /*error = strict_strtoul(buf, 10, &data);
    if (error)
        return error;*/
         data = simple_strtoul(buf, NULL, 10);
    if (SC7A20_set_rate(SC7A20->SC7A20_client, (unsigned char) data) < 0)
        return -EINVAL;

    return count;
}

static ssize_t SC7A20_value_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct input_dev *input = to_input_dev(dev);
    struct SC7A20_data *SC7A20 = input_get_drvdata(input);
    struct SC7A20_acc acc;
    int result;
    int retry = 10;

    while (retry > 0) {
        result = SC7A20_read_data(SC7A20->SC7A20_client, &acc);
        if (result == 0) {
            break;
        }
        retry = retry - 1;
        msleep(20);
    }
    
    if (result == 0) {
        SC7A20_axis_remap(SC7A20->SC7A20_client, &acc);    
        return sprintf(buf, "%d %d %d\n", acc.x, acc.y, acc.z);
    } else {
        return sprintf(buf, "SC7A20_read_data failed!\n");
    }
}

static ssize_t SC7A20_delay_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    return sprintf(buf, "%d\n", atomic_read(&SC7A20->delay));

}

static ssize_t SC7A20_delay_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
    unsigned char rate;
    int error;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    /*error = strict_strtoul(buf, 10, &data);
    if (error)
        return error;*/
          data = simple_strtoul(buf, NULL, 10);

    if (data > MAX_DELAY) {
        data = MAX_DELAY;
    }
    
    atomic_set(&SC7A20->delay, (unsigned int) data);

    // change sample rate
    data = 1000 / data;
    if (data > 200) {
        rate = SC7A20_RATE_400HZ;
    } else if (data > 50) {
        rate = SC7A20_RATE_100HZ;
    }else {
        rate = SC7A20_RATE_100HZ;
    }
    SC7A20_set_rate(SC7A20->SC7A20_client, rate);  
    return count;
}


static ssize_t SC7A20_enable_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    return sprintf(buf, "%d\n", atomic_read(&SC7A20->enable));

}

static void SC7A20_do_enable(struct device *dev, int enable)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    if (enable) {
        SC7A20_set_mode(SC7A20->SC7A20_client, SC7A20_MODE_ACTIVE);
        schedule_delayed_work(&SC7A20->work,
            msecs_to_jiffies(atomic_read(&SC7A20->delay)));
    } else {
        SC7A20_set_mode(SC7A20->SC7A20_client, SC7A20_MODE_STANDBY);
        cancel_delayed_work_sync(&SC7A20->work);
    }
}

static void SC7A20_set_enable(struct device *dev, int enable)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);
	int pre_enable = atomic_read(&SC7A20->enable);

    mutex_lock(&SC7A20->enable_mutex);
    if (enable != pre_enable) {
        SC7A20_do_enable(dev, enable);
        atomic_set(&SC7A20->enable, enable);
    }
    mutex_unlock(&SC7A20->enable_mutex);
}

static ssize_t SC7A20_enable_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
    int error;

    /*error = strict_strtoul(buf, 10, &data);
    if (error)
        return error;*/
          data = simple_strtoul(buf, NULL, 10);
    if ((data == 0) || (data == 1))
        SC7A20_set_enable(dev, data);

    return count;
}

static ssize_t SC7A20_fuzz_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    return sprintf(buf, "%d\n", atomic_read(&SC7A20->fuzz));

}

static ssize_t SC7A20_fuzz_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
    int error;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    /*error = strict_strtoul(buf, 10, &data);
    if (error)
        return error;*/
     data = simple_strtoul(buf, NULL, 10);
    
    atomic_set(&(SC7A20->fuzz), (int) data);
    
    if(SC7A20->input != NULL) {
        SC7A20->input->absinfo[ABS_X].fuzz = data;
        SC7A20->input->absinfo[ABS_Y].fuzz = data;
        SC7A20->input->absinfo[ABS_Z].fuzz = data;
    }

    return count;
}

static ssize_t SC7A20_board_position_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    int data;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    data = atomic_read(&(SC7A20->position));

    return sprintf(buf, "%d\n", data);
}

static ssize_t SC7A20_board_position_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    unsigned long data;
    int error;
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

     /*error = strict_strtol(buf, 10, &data);
    if (error)
        return error;*/
      data = simple_strtoul(buf, NULL, 10);

    atomic_set(&(SC7A20->position), (int) data);

    return count;
}

static ssize_t SC7A20_calibration_run_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);
    struct SC7A20_acc acc;
  	long xyz[3]={0};
    int result,i;
    int retry = 16;
     for(i=0;i<retry;i++)
	 {
      result = SC7A20_read_data(SC7A20->SC7A20_client, &acc);
        xyz[0]+=acc.x;
        xyz[1]+=acc.y;
        xyz[2]+=acc.z;
	 }
	  acc.x=xyz[0]/retry;
	  acc.y=xyz[1]/retry;
	  acc.z=xyz[2]/retry;
	if (acc.z > 0) {
      acc.z -= LSG;
    } 
	else {
        acc.z += LSG;
    }
	/* 
    while (retry > 0) {
        result = SC7A20_read_data(SC7A20->SC7A20_client, &acc);
        if (result == 0) {
            break;
        }
        retry = retry - 1;
        msleep(20);
    }

    if (result == 0) {   
        printk(KERN_INFO "data: %d %d %d\n", acc.x, acc.y, acc.z);
    } else {
        printk(KERN_INFO "run calibration failed!\n");     
        return count;
    }
    
    acc.x = (0 - acc.x) / 2;
    acc.y = (0 - acc.y) / 2;
    if (atomic_read(&SC7A20->position) > 0) {
        acc.z = (LSG - acc.z) / 2;
    } else {
        acc.z = ((-LSG) - acc.z) / 2;
    }
    */
    printk(KERN_INFO "calibration: %d %d %d\n", acc.x, acc.y, acc.z);

    SC7A20->offset[0] = acc.x;
    SC7A20->offset[1] = acc.y;
    SC7A20->offset[2] = acc.z;
    printk(KERN_INFO "run calibration finished\n");
    return count;
}

static ssize_t SC7A20_calibration_reset_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);
    
    memset(&(SC7A20->offset), 0, sizeof(SC7A20->offset));    
    printk(KERN_INFO "reset calibration finished\n");
    return count;
}

static ssize_t SC7A20_calibration_value_show(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    return sprintf(buf, "%d %d %d\n", SC7A20->offset[0], 
                                SC7A20->offset[1], SC7A20->offset[2]);
}

static ssize_t SC7A20_calibration_value_store(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    int data[3];
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);

    sscanf(buf, "%d %d %d", &data[0], &data[1], &data[2]);
    SC7A20->offset[0] = data[0];
    SC7A20->offset[1] = data[1];
    SC7A20->offset[2] = data[2];    
    printk(KERN_INFO "set calibration finished\n");
    return count;
}

static DEVICE_ATTR(reg, /*0555,0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_register_show, SC7A20_register_store);
static DEVICE_ATTR(mode, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_mode_show, SC7A20_mode_store);
static DEVICE_ATTR(rate, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_rate_show, SC7A20_rate_store);
static DEVICE_ATTR(value,/* 0555,/*0666,*/S_IRUGO,
        SC7A20_value_show, NULL);
static DEVICE_ATTR(delay, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_delay_show, SC7A20_delay_store);
static DEVICE_ATTR(enable, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_enable_show, SC7A20_enable_store);
static DEVICE_ATTR(fuzz, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_fuzz_show, SC7A20_fuzz_store);
static DEVICE_ATTR(board_position, /*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_board_position_show, SC7A20_board_position_store);
static DEVICE_ATTR(calibration_run, /*0555,/*0666,*/S_IWUSR|S_IWGRP, //calibration_run
        NULL, SC7A20_calibration_run_store);
static DEVICE_ATTR(calibration_reset,/*0555, /*0666,*/S_IWUSR|S_IWGRP,
        NULL, SC7A20_calibration_reset_store);
static DEVICE_ATTR(calibration_value,/*0555,/*0666,*/S_IRUGO|S_IWUSR|S_IWGRP,
        SC7A20_calibration_value_show,
        SC7A20_calibration_value_store);

static struct attribute *SC7A20_attributes[] = {
    &dev_attr_reg.attr,
    &dev_attr_mode.attr,    
    &dev_attr_rate.attr,
    &dev_attr_value.attr,
    &dev_attr_delay.attr,
    &dev_attr_enable.attr,
    &dev_attr_fuzz.attr,
    &dev_attr_board_position.attr,
    &dev_attr_calibration_run.attr,
    &dev_attr_calibration_reset.attr,
    &dev_attr_calibration_value.attr,
    NULL
};

static struct attribute_group SC7A20_attribute_group = {
    .attrs = SC7A20_attributes
};

static int SC7A20_read_file(char *path, char *buf, int size)
{
    struct file *filp;
    loff_t len, offset;
    int ret=0;
    mm_segment_t fs;

    filp = filp_open(path, O_RDWR, 0777);
    if (IS_ERR(filp)) {
        ret = PTR_ERR(filp);
        goto out;
    }

    len = vfs_llseek(filp, 0, SEEK_END);
    if (len > size) {
        len = size;
    }
    
    offset = vfs_llseek(filp, 0, SEEK_SET);

    fs=get_fs();
    set_fs(KERNEL_DS);

    ret = vfs_read(filp, (char __user *)buf, (size_t)len, &(filp->f_pos));

    set_fs(fs);

    filp_close(filp, NULL);    
out:
    return ret;
}

static int SC7A20_load_user_calibration(struct i2c_client *client)
{
    char buffer[16];
    int ret = 0;
    int data[3];
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);    
    int calibrated = atomic_read(&SC7A20->calibrated);
    
    // only calibrate once
    if (calibrated) {
        goto usr_calib_end;
    } else {
        atomic_set(&SC7A20->calibrated, 1);
    }

    ret = SC7A20_read_file(CFG_GSENSOR_CALIBFILE, buffer, sizeof(buffer));
    if (ret <= 0) {
        printk(KERN_ERR "gsensor calibration file not exist!\n");
        goto usr_calib_end;
    }
    
    sscanf(buffer, "%d %d %d", &data[0], &data[1], &data[2]);
    SC7A20->offset[0] = data[0];
    SC7A20->offset[1] = data[1];
    SC7A20->offset[2] = data[2];    
    printk(KERN_INFO "user cfg_calibration: %d %d %d\n", data[0], data[1], data[2]);
    
usr_calib_end:
    return ret;
}

static int SC7A20_axis_remap(struct i2c_client *client, struct SC7A20_acc *acc)
{
    s16 swap;
    struct SC7A20_data *SC7A20 = i2c_get_clientdata(client);
    int position = atomic_read(&SC7A20->position);

    switch (abs(position)) {
        case 1:
            swap = acc->x;
            acc->x = acc->y;
            acc->y = -swap; 
            break;
        case 2:
            acc->x = -(acc->x);
            acc->y = -(acc->y);
            break;
        case 3:
            swap = acc->x;
            acc->x = -acc->y;
            acc->y = swap;
            break;
        case 4:
            break;
    }
    
    if (position < 0) {
        acc->z = -(acc->z);
        acc->x = -(acc->x);
    }
    
    return 0;
}
static int loops_times=0;
static irqreturn_t SC7A20_isr(int irq, void *dev)
{
	  struct SC7A20_data *SC7A20 = dev;
	  printk("SC7A20_isr come in");
	  cancel_delayed_work(&SC7A20->work);
	  loops_times=0;
         schedule_delayed_work(&SC7A20->work, 100);
	  return IRQ_HANDLED;
}
static void SC7A20_work_func(struct work_struct *work)
{
    struct SC7A20_data *SC7A20 = container_of((struct delayed_work *)work,
            struct SC7A20_data, work);
    static struct SC7A20_acc acc;    
    int result;
    int reg_0x31=0;
    unsigned long delay = msecs_to_jiffies(atomic_read(&SC7A20->delay));
    
    SC7A20_load_user_calibration(SC7A20->SC7A20_client);

    reg_0x31=i2c_smbus_read_byte_data(SC7A20->SC7A20_client, SC7A20_WU_SRC);
    //printk("SC7A20_work_func  reg_0x31=%x\n ",reg_0x31);	

    result = SC7A20_read_data(SC7A20->SC7A20_client, &acc);
	acc.x-=SC7A20->offset[0];
	acc.y-=SC7A20->offset[1];
	acc.z-=SC7A20->offset[2];
    if (result == 0) {
        SC7A20_axis_remap(SC7A20->SC7A20_client, &acc);
        
		acc.x=acc.x<<4;
		acc.y=acc.y<<4;
		acc.z=acc.z<<4;
		
        input_report_abs(SC7A20->input, ABS_X, acc.x);
//hxm change 		
        input_report_abs(SC7A20->input, ABS_Y, acc.y);
//to
       // input_report_abs(SC7A20->input, ABS_Y, 0);
        input_report_abs(SC7A20->input, ABS_Z, acc.z);
        input_sync(SC7A20->input);
		
		//printk("SC7A20_work_func acc.x=%d\n ",acc.x);
		//printk("SC7A20_work_func acc.y=%d\n ",acc.y);
		//printk("SC7A20_work_func acc.z=%d\n ",acc.z);
    }
    if(loops_times<10){
	loops_times++;	
       schedule_delayed_work(&SC7A20->work, delay);
    }
}

static int SC7A20_probe(struct i2c_client *client,
        const struct i2c_device_id *id)
{
    int err = 0;
    struct SC7A20_data *data;
    struct input_dev *dev;
    int cfg_position;
    int cfg_calibration[3];
    unsigned long irq_flags;
    printk("SC7A20_probe");
    if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
        printk(KERN_INFO "i2c_check_functionality error\n");
        goto exit;
    }
    data = kzalloc(sizeof(struct SC7A20_data), GFP_KERNEL);
    if (!data) {
        err = -ENOMEM;
        goto exit;
    }
    i2c_set_clientdata(client, data);
    data->SC7A20_client = client;
    mutex_init(&data->enable_mutex);

    INIT_DELAYED_WORK(&data->work, SC7A20_work_func);
    atomic_set(&data->delay, MAX_DELAY);
#ifdef ALLWINNER_PLATFORM
	//SC7A20_set_enable(&client->dev, 1);
	SC7A20_set_enable(&client->dev, 0);
       atomic_set(&data->enable, 0);
#endif
#ifdef ACTIONS_PLATFORM
    atomic_set(&data->enable, 0);
#endif

#ifdef ACTIONS_PLATFORM
#if CFG_GSENSOR_USE_CONFIG > 0
        /*get xml cfg*/
        err = get_config(CFG_GSENSOR_MOD_POSITION, (char *)(&cfg_position), sizeof(int));
        if (err != 0) {
            err = get_config(CFG_GSENSOR_POSITION, (char *)(&cfg_position), sizeof(int));
            if (err != 0) {
                printk(KERN_ERR"get position %d fail\n", cfg_position);
                goto kfree_exit;
            }
        }
#else
        cfg_position = -3;
#endif
#else
            cfg_position = -3;
#endif
    atomic_set(&data->position, cfg_position);
    atomic_set(&data->calibrated, 0);
    atomic_set(&data->fuzz, FUZZ);
        
    //power on init regs    
    err = SC7A20_hw_init(client); 
    if (err < 0) {
        printk(KERN_ERR"SC7A20 probe fail! err:%d\n", err);
        goto kfree_exit;
    }

    dev = input_allocate_device();
    if (!dev)
        return -ENOMEM;
    dev->name = SENSOR_NAME;
    dev->id.bustype = BUS_I2C;

    input_set_capability(dev, EV_ABS, ABS_MISC);
    input_set_abs_params(dev, ABS_X, ABSMIN, ABSMAX, FUZZ, 3);
    input_set_abs_params(dev, ABS_Y, ABSMIN, ABSMAX, FUZZ, 3);
    input_set_abs_params(dev, ABS_Z, ABSMIN, ABSMAX, FUZZ, 3);
    input_set_drvdata(dev, data);

    err = input_register_device(dev);
    if (err < 0) {
        input_free_device(dev);
        goto kfree_exit;
    }

    data->input = dev;

    err = sysfs_create_group(&data->input->dev.kobj,
            &SC7A20_attribute_group);
    if (err < 0)
        goto error_sysfs;
	//add GPIO wakeup source+
#if INT_DEFAULT_LEVEL
    irq_flags=IRQF_TRIGGER_FALLING | IRQF_ONESHOT;
#else
    irq_flags=IRQF_TRIGGER_RISING | IRQF_ONESHOT;
#endif
	
	err = enable_gpio_wakeup_src(gsensor_info.int_number);
	if (err < 0) {
		printk("gsensor can't enable wakeup src GPIO:%d\n",gsensor_info.int_number);
	}else{
		printk("gsensor enable wakeup src success gpio=%d\n",gsensor_info.int_number);
	}
	client->irq = gpio_to_irq(gsensor_info.int_number);
  err = request_threaded_irq(client->irq , NULL, SC7A20_isr, irq_flags,"sc7a20-irq", data);
	if (err) {
		printk( "ccz %s: request_threaded_irq returned err = %d\n", __func__, err);
	}
	
#ifdef ACTIONS_PLATFORM
#if CFG_GSENSOR_USE_CONFIG > 0
    /*get xml cfg*/
    err = get_config(CFG_GSENSOR_CALIBRATION, (char *)cfg_calibration, sizeof(cfg_calibration));
    if (err != 0) {
        printk(KERN_ERR"get calibration fail\n");
        goto error_sysfs;
    }
#else
    memset(cfg_calibration, 0, sizeof(cfg_calibration));
#endif  
#else
    memset(cfg_calibration, 0, sizeof(cfg_calibration));
#endif
    
    // calibrate offset
    data->offset[0] = (int)cfg_calibration[0];
    data->offset[1] = (int)cfg_calibration[1];
    data->offset[2] = (int)cfg_calibration[2]; 

//HXM ADD ¡¢
{
   uint8_t  temp=0x08;
   SC7A20_smbus_write_byte(client, SC7A20_MODE_BIT__REG, &temp);
   temp=0x0;
   SC7A20_smbus_read_byte(client, SC7A20_MODE_BIT__REG, &temp); 
   printk("printk  SC7A20_MODE_BIT__REG=0x%x",temp);
}
//END	
    return 0;

error_sysfs:
    input_unregister_device(data->input);

kfree_exit:
    kfree(data);
exit:
    return err;
}

static int SC7A20_remove(struct i2c_client *client)
{
    struct SC7A20_data *data = i2c_get_clientdata(client);

    SC7A20_set_enable(&client->dev, 0);
//#ifdef CONFIG_HAS_EARLYSUSPEND
//    unregister_early_suspend(&data->early_suspend);
//#endif
    sysfs_remove_group(&data->input->dev.kobj, &SC7A20_attribute_group);
    input_unregister_device(data->input);
    kfree(data);

    return 0;
}

#ifdef CONFIG_PM
static int SC7A20_suspend(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *data = i2c_get_clientdata(client);  
	  if(suspend_state_partial){
		enable_irq_wake(client->irq);
		return 0;
	  }else{
    SC7A20_do_enable(dev, 0);  
	  input_set_power_enable(&(gsensor_info.input_type),0);
    return 0;
    }
}

static int SC7A20_resume(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct SC7A20_data *data = i2c_get_clientdata(client);
    if(suspend_state_partial){
		disable_irq_wake(client->irq);
		return 0;
	  }else{
    SC7A20_hw_init(data->SC7A20_client);
    SC7A20_do_enable(dev, atomic_read(&data->enable));
    input_set_power_enable(&(gsensor_info.input_type),1);
    return 0;
    }
}


#else

#define SC7A20_suspend        NULL
#define SC7A20_resume        NULL

#endif /* CONFIG_PM */


static SIMPLE_DEV_PM_OPS(SC7A20_pm_ops, SC7A20_suspend, SC7A20_resume);

static const unsigned short  SC7A20_addresses[] = {
    SENSOR_I2C_ADDR,
    I2C_CLIENT_END,
};

static const struct i2c_device_id SC7A20_id[] = {
    { SENSOR_NAME, 0 },
    { }
};

MODULE_DEVICE_TABLE(i2c, SC7A20_id);

static const struct of_device_id sc7A20_of_id[] = {
	{ .compatible = "sc7A20",},
	{},
};


static struct i2c_driver SC7A20_driver = {
    .driver = {
        .owner    = THIS_MODULE,
        .name    = SENSOR_NAME,
        .pm    = &SC7A20_pm_ops,
        .of_match_table = sc7A20_of_id,
    },
    .class        = I2C_CLASS_HWMON,
    .address_list    = SC7A20_addresses,
    .id_table    = SC7A20_id,
    .probe        = SC7A20_probe,
    .remove        = SC7A20_remove,
    .detect = gsensor_detect,
//  #ifdef ALLWINNER_PLATFORM
//  .address_list	= u_i2c_addr.normal_i2c,
//  #endif
};

static struct i2c_board_info SC7A20_board_info={
    .type = SENSOR_NAME, 
    .addr = SENSOR_I2C_ADDR,
};

static struct i2c_client *SC7A20_client;

static int __init SC7A20_init(void)
{
    int ret = -1;

    printk("20190705 ccz test function=%s=========LINE=%d. \n", __func__,__LINE__);

    if(input_sensor_startup(&(gsensor_info.input_type))){
		printk("%s: err.\n", __func__);
		return -1;
    } else
	ret = input_sensor_init(&(gsensor_info.input_type));

    if (0 != ret){
        printk("%s:gsensor.init_platform_resource err. \n", __func__);
    }

	twi_id = gsensor_info.twi_id;
       input_set_power_enable(&(gsensor_info.input_type),1);

    return i2c_add_driver(&SC7A20_driver);
}

static void __exit SC7A20_exit(void)
{
     printk("SC7A20_exit######");
	 
  #ifdef ACTIONS_PLATFORM
    i2c_unregister_device(SC7A20_client);
  #endif
    i2c_del_driver(&SC7A20_driver);
  input_sensor_free(&(gsensor_info.input_type));
}

MODULE_AUTHOR("zhiyi quan <quanzhiyi@silan.com.cn>");
MODULE_DESCRIPTION("SC7A20 3-Axis Orientation/Motion Detection Sensor driver");
MODULE_LICENSE("GPL");

module_init(SC7A20_init);
module_exit(SC7A20_exit);

