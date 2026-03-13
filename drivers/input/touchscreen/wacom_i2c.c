/*
 * Wacom Penabled Driver for I2C
 *
 * Copyright (c) 2011 - 2013 Tatsunosuke Tobita, Wacom.
 * <tobita.tatsunosuke@wacom.co.jp>
 *
 * This program is free software; you can redistribute it
 * and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software
 * Foundation; either version of 2 of the License,
 * or (at your option) any later version.
 */

#include <linux/module.h>
#include <linux/input.h>
#include <linux/i2c.h>
#include <linux/slab.h>
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>
#include <asm/unaligned.h>
#include <linux/delay.h>
#include "../init-input.h"

#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/suspend.h>

#define    PM1763_REG     0
#if PM1763_REG
extern int pmu1736_gpio_set_data_global(int gpio, int value);
extern int pmu1736_pmx_set_global(int gpio, int mux);
#endif



struct i2c_client *client_wacom;
//hxm add for bldo2 3.3
 struct regulator *vcc_pe_power_ldo;
void set_bld02_3v3(void){
	  vcc_pe_power_ldo=regulator_get(NULL, "vcc-pe");
          if (IS_ERR(vcc_pe_power_ldo)) {
			pr_err("%s: could not get bldo2 ldo '%s' , check",
						__func__, "vcc-pe");
			pr_err("if emr independent power supply by ldo,ignore firstly\n");
		} else{
		        printk("set vcc_pe 3.3V\n");
			regulator_set_voltage(vcc_pe_power_ldo,(int)3300*1000,(int)3300*1000);
			regulator_enable( vcc_pe_power_ldo);
		}
}
//end


#define USE_IN_SUNXI	1

#define WACOM_CMD_QUERY0	0x04
#define WACOM_CMD_QUERY1	0x00
#define WACOM_CMD_QUERY2	0x33
#define WACOM_CMD_QUERY3	0x02
#define WACOM_CMD_THROW0	0x05
#define WACOM_CMD_THROW1	0x00
#define WACOM_QUERY_SIZE	21
#define WACOM_REGULAR_INPUT     10
#define AA_OFFSET               0

#define HID_DESC_REG            0x01

#define KERNEL_OLDER33          0

#define RESET 1
//#define COMPLETE_FLOATING_EVENT

struct feature_support {
	bool height;
	bool tilt;
};

typedef struct hid_descriptor {
	u16 wHIDDescLength;
	u16 bcdVersion;
	u16 wReportDescLength;
	u16 wReportDescRegister;
	u16 wInputRegister;
	u16 wMaxInputLength;
	u16 wOutputRegister;
	u16 wMaxOutputLength;
	u16 wCommandRegister;
	u16 wDataRegister;
	u16 wVendorID;
	u16 wProductID;
	u16 wVersion;
	u16 RESERVED_HIGH;
	u16 RESERVED_LOW;
} HID_DESC;

#ifdef pr_debug
#undef pr_debug
#define pr_debug printk
#endif

struct wacom_features {
	struct feature_support support;
	int x_max;
	int y_max;
	int pressure_max;
	int height_max;
	int tilt_x_max;
	int tilt_y_max;
	unsigned int fw_version;
	HID_DESC hid_desc;
};

struct wacom_i2c {
	struct i2c_client *client;
	struct input_dev *input;
	struct wacom_features features;
	u8 data[WACOM_QUERY_SIZE];
	unsigned int pressure;
	uint16_t z;
	int x, y;
	int16_t tilt_x;
	int16_t tilt_y;
	unsigned char tsw, f1, f2, ers;
	bool prox;
	int tool;
	unsigned char touch_down_flag,added_np_timer,btn_digi;	
	unsigned int np_last_num,np_cur_num,np_flag,np_num;
	unsigned char is_down;
};

#define NP_N  20


#ifdef USE_IN_SUNXI
struct emr_config_info config_info = {
	.input_type = EMR_TYPE,
	.name = NULL,
	.int_number = 0,
};

static int screen_max_x;
static int screen_max_y;
static int revert_x_flag;
static int revert_y_flag;
static int exchange_x_y_flag;
static int twi_id = -1;
#endif
static struct wacom_features w_features;

static unsigned int WacomFwVer = 0;

static int emr_wakeup(int status, int ms);

#define WACOM_BASE_DIR			"wacom"
#define WACOM_INPUT_INFO		"input_num"
#define WACOM_NAME_VER			"name_ver"

static struct proc_dir_entry *WacomBaseDirEntry = NULL;
static struct proc_dir_entry *WacomInputNumEntry = NULL;
static struct proc_dir_entry *WacomNameVerEntry = NULL;


char buf[20] = {0};
char s1[] = "SLEEP_SUPER";
char s2[] = "SLEEP_NORMAL";

static struct timer_list  wacom_timer,np_timer;
#define POINT_NUM  10
#define PRESS_PEROID 10
#define NORMAL_PERIOD 50
int x1[10] = {1500,1400,1300,1200,1100,1100,1000,900,800,700};
int x2[10] = {1400,1300,1200,1100,1000,900,800,700,600,500};


int spec_point_flag[POINT_NUM] = {0};
extern struct timeval spec_point_start_timer[POINT_NUM], spec_point_end_timer[POINT_NUM];

extern int spec_point[POINT_NUM];
int wacom_vsync_irq_flag;

static bool button_is_repor_KEY_BT_BUTTON_8=false;
static bool old_pen_event=false;
#if 1 
static struct wacom_i2c *wac_i2c;

static int report_wacom_data(struct wacom_i2c *data);

static s32 get_delt_ms_timer(struct timeval start_timer,struct timeval end_timer)
{
	return ((end_timer.tv_sec-start_timer.tv_sec)*1000+(end_timer.tv_usec-start_timer.tv_usec)/1000);
}
#endif

extern int  enable_gpio_wakeup_src(int para);



static ssize_t WacomInputNumRead(struct file *pFile, char __user *pBuffer, size_t nCount, loff_t *pPos)
{
	ssize_t nLength = 0;
	u8 nUserTempBuffer[32];
	u16 WacomInputNum = 0;
	
    // If file position is non-zero, then assume the string has been read and indicate there is no more data to be read.
    if (*pPos != 0)
    {
        return 0;
    }

	//WacomInputNum = InputGetWacomInputNum();
	printk("%s,Line:%d,WacomInputNum = %d\n",__func__,__LINE__,WacomInputNum);
	nLength = sprintf(nUserTempBuffer, "%d", WacomInputNum);
    if(copy_to_user(pBuffer, nUserTempBuffer, nLength))
	{
		printk("%s,Line:%d,copy to user error\n",__func__,__LINE__);
        return -EFAULT;
	}	
    *pPos += nLength;
	
	return nLength;

}

static void np_timer_callback(unsigned long a)
{
	mod_timer(&np_timer,jiffies + 100 * HZ /1000);	
	if(wac_i2c->np_flag){
		if(wac_i2c->np_last_num != wac_i2c->np_cur_num){
			wac_i2c->np_last_num = wac_i2c->np_cur_num;
		}else{
			del_timer(&np_timer);
			wac_i2c->btn_digi = 0;
			wac_i2c->is_down = 0;
			wac_i2c->added_np_timer = 0;
			wac_i2c->np_last_num = 0;
			wac_i2c->np_cur_num = 0;
			input_report_key(wac_i2c->input, wac_i2c->tool, wac_i2c->btn_digi);
			input_sync(wac_i2c->input);	
			//printk("wac_i2c->btn_digi=%d\n",wac_i2c->btn_digi);
			if(0==wac_i2c->btn_digi){
		          button_is_repor_KEY_BT_BUTTON_8=false;
			   old_pen_event=false;
			}
	        emr_working_statue=2;      	
	        //enable_irq(client_wacom->irq-2);
		}
	}
}

static void wacom_timer_init(void)
{
	init_timer(&np_timer);
	np_timer.expires = jiffies + 100 * HZ / 1000;
    np_timer.function = &np_timer_callback;
    np_timer.data = ((unsigned long)0);
	
}



static ssize_t WacomInputNumWrite(struct file *pFile, const char __user *pBuffer, size_t nCount, loff_t *pPos)  
{
	char proc_data[32];

	if (copy_from_user(&proc_data, pBuffer, nCount)) 
	{
		printk("%s,Line:%d: Invalid values\n",__func__,__LINE__);
		return -EFAULT;
	}	
    return nCount;
}


static const struct file_operations WacomInputNumOps = 
{ 
    .read = WacomInputNumRead,
	.write = WacomInputNumWrite,
};

static ssize_t WacomNameVerRead(struct file *pFile, char __user *pBuffer, size_t nCount, loff_t *pPos)
{
	ssize_t nLength = 0;
	u8 nUserTempBuffer[32];
	u16 WacomInputNum = 0;
	
    // If file position is non-zero, then assume the string has been read and indicate there is no more data to be read.
    if (*pPos != 0)
    {
        return 0;
    }

	nLength = sprintf(nUserTempBuffer, "WACOM: FW,0x%x", WacomFwVer);
    if(copy_to_user(pBuffer, nUserTempBuffer, nLength))
	{
		printk("%s,Line:%d,copy to user error\n",__func__,__LINE__);
        return -EFAULT;
	}	
    *pPos += nLength;
	
	return nLength;

}

static ssize_t WacomNameVerWrite(struct file *pFile, const char __user *pBuffer, size_t nCount, loff_t *pPos)  
{
	char proc_data[32];

	if (copy_from_user(&proc_data, pBuffer, nCount)) 
	{
		printk("%s,Line:%d: Invalid values\n",__func__,__LINE__);
		return -EFAULT;
	}
	
    return nCount;
}


static const struct file_operations WacomNameVerOps = 
{ 
    .read = WacomNameVerRead,
	.write = WacomNameVerWrite,
};


static s32 WacomCreateProcfsDirEntry(void)
{
	WacomBaseDirEntry = proc_mkdir(WACOM_BASE_DIR, NULL);
	
	WacomInputNumEntry = proc_create(WACOM_INPUT_INFO, 0777, WacomBaseDirEntry, &WacomInputNumOps);
    if (NULL == WacomInputNumEntry)
    {
		printk("%s,Failed to create wacom input number file node(%s)!\n",__func__, WACOM_INPUT_INFO);
    }   
    else 
    {
		printk("%s,Create wacom input number file node(%s) OK!\n", __func__, WACOM_INPUT_INFO);
    }

	WacomNameVerEntry = proc_create(WACOM_NAME_VER, 0777, WacomBaseDirEntry, &WacomNameVerOps);
    if (NULL == WacomNameVerEntry)
    {
		printk("%s,Failed to create wacom name and fw version file node(%s)!\n",__func__, WACOM_NAME_VER);
    }   
    else 
    {
		printk("%s,Create wacom name and fw version file node(%s) OK!\n", __func__, WACOM_NAME_VER);
    }
	
	return 0;
}

static void WacomRemoveProcfsDirEntry(void)
{
	if (WacomInputNumEntry != NULL)
    {
        remove_proc_entry(WACOM_INPUT_INFO, WacomBaseDirEntry);
        WacomInputNumEntry = NULL;
    }

	if (WacomNameVerEntry != NULL)
    {
        remove_proc_entry(WACOM_NAME_VER, WacomBaseDirEntry);
        WacomNameVerEntry = NULL;
    }

	if (WacomBaseDirEntry != NULL)
    {
        remove_proc_entry(WACOM_BASE_DIR, NULL);
        WacomBaseDirEntry = NULL;    		
    }
}
#if 1 //add by for xy_calibration
static volatile int debug_p = 0;
static ssize_t tablet_debug_store(struct class *class, struct class_attribute *attr,const char *buf, size_t count)
{
    int debug_onoff;
	debug_onoff = simple_strtol(buf, NULL, 10); 
	switch (debug_onoff)
	{
        case 0:
			debug_p=0;
            break;
        case 1:
			debug_p=1;
            break;     
        default:		
            break;
        
	}
	return count;
}

u32 pen_irq_mask=1;
static int pen_Status = 1;

static ssize_t
pen_show(struct class *class, struct class_attribute *attr, char *buf)
{
 char *s = buf;
 
// printk("show touch state: %d\n", pen_Status);
 s += sprintf(s, "%d\n", pen_Status);
 return (s - buf);
}

static ssize_t
pen_store(struct class *class, struct class_attribute *attr,
  const char *buf, size_t count)
{
 int onoff;
 onoff = simple_strtol(buf, NULL, 10); 
 switch (onoff)
 {
        case 0:
   pen_irq_mask=0;
            break;
        case 1:
   pen_irq_mask=1;
            break;     
        default:  
            break;
        
 }
 pen_Status = pen_irq_mask;
 
 return count;
}


static volatile int x_calibration = 0;
static volatile int y_calibration = 0;

static ssize_t xy_calibration_store(struct class *class, struct class_attribute *attr,const char *buf, size_t count)
{
        size_t status;
        long x_value, y_value;
        int len;
        char *y, *x ;
        if (debug_p)
            printk("%s\n", buf);
        
        y = strchr(buf, ',');
        if (y)
        	len = y - buf;
        else
        	len = strlen(buf);
        y++;
        
        if (debug_p)
            printk("%s,%d\n", y, len);

        x = buf;
        x[len] = '\0';
        
        status = strict_strtol(x, 0, &x_value);
        if (status)
            return -EINVAL;
        else
            x_calibration = x_value;
        
        status = strict_strtol(y, 0, &y_value);
        if (status)
            return -EINVAL;
        else
            y_calibration = y_value;
        
        if (debug_p)
            printk("x_calibration: %d %ld, y_calibration: %d %ld len: %d\n", x_calibration, x_value,
                    y_calibration, y_value, len);

        return count;
}

static ssize_t xy_calibration_show(struct class *class, struct class_attribute *attr, char *buf)
{
        char *s = buf;
//        int iStatus = 0;

        if (debug_p)
            printk("xy_calibration: x(%d) y(%d)\n", x_calibration, y_calibration);
        s += sprintf(s, "%d,%d", x_calibration, y_calibration);
        
        return (s - buf);
}

static struct class_attribute wacom_class_attrs[] = {
    __ATTR(t_debug, 0644, NULL, tablet_debug_store),
	__ATTR(pen_onoff, 0644, pen_show, pen_store),
	__ATTR(xy_calibration, 0644, xy_calibration_show, xy_calibration_store),
	__ATTR_NULL,
};
static struct class wacom_class = {
	.name		= "pen_switch",
	.owner		= THIS_MODULE,
	.class_attrs	= wacom_class_attrs,
};

static int  wacom_class_init(void)
{
	int status;

	status = class_register(&wacom_class);
	if (status < 0)
		pr_err("%s,%d err, status:%d\n", __func__, __LINE__, status);
	else
		pr_info("%s,%d, success\n", __func__, __LINE__);

	return status;
}
#endif

static int wacom_query_device(struct i2c_client *client,
			      struct wacom_features *features)
{
	int ret;
	u8 cmd_hid_desc[] = {HID_DESC_REG, 0x00};
	u8 cmd1[] = { WACOM_CMD_QUERY0, WACOM_CMD_QUERY1,
			WACOM_CMD_QUERY2, WACOM_CMD_QUERY3 };
	u8 cmd2[] = { WACOM_CMD_THROW0, WACOM_CMD_THROW1 };
	u8 data[WACOM_QUERY_SIZE];
	struct i2c_msg msgs[] = {
		{
			.addr = client->addr,
			.flags = 0,
			.len = sizeof(cmd1),
			.buf = cmd1,
		},
		{
			.addr = client->addr,
			.flags = 0,
			.len = sizeof(cmd2),
			.buf = cmd2,
		},
		{
			.addr = client->addr,
			.flags = I2C_M_RD,
			.len = sizeof(data),
			.buf = data,
		},
	};

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		return ret;
	if (ret != ARRAY_SIZE(msgs))
		return -EIO;

	features->x_max = get_unaligned_le16(&data[3]);
	features->y_max = get_unaligned_le16(&data[5]);
	features->pressure_max = get_unaligned_le16(&data[11]);
	features->fw_version = get_unaligned_le16(&data[13]);
	features->height_max = data[15];
	features->tilt_x_max = get_unaligned_le16(&data[17]);
	features->tilt_y_max =  get_unaligned_le16(&data[19]);

	if (features->height_max)
		features->support.height = true;
	else
		features->support.height = false;

	if (features->tilt_x_max && features->tilt_y_max)
		features->support.tilt = true;
	else
		features->support.tilt = false;

	ret = i2c_master_send(client, cmd_hid_desc, sizeof(cmd_hid_desc));
	if (ret < 0) {
		dev_err(&client->dev, "cannot send register info\n");
		return ret;
	}

	ret = i2c_master_recv(client, (char *)&features->hid_desc, sizeof(HID_DESC));
	if (ret < 0) {
		dev_err(&client->dev, "cannot receive register info\n");
		return ret;
	}

	WacomFwVer = features->fw_version;

	#if 0
	printk("davidpeng,input report length %d \n", features->hid_desc.wMaxInputLength);
	printk("davidpeng,x_max:%d, y_max:%d, pressure:%d, fw:0x%x\n",
		features->x_max, features->y_max,
		features->pressure_max, features->fw_version);
	printk("davidpeng,height:%d, tilt_x:%d, tilt_y:%d\n",
		features->height_max, features->tilt_x_max,
		features->tilt_y_max);
	#endif

	return 0;
}

/*Eliminating the digitizer AA offset; this makes the coordination exactly fit to the LCD size*/
static void set_offset(int *x, int *y, int x_max, int y_max)
{
	int temp_coord = *x - AA_OFFSET;
	
	if (temp_coord < 0)
		*x = 0;
	else if (temp_coord > x_max)
		*x = x_max;
	else
		*x = temp_coord;
	
	temp_coord = *y - AA_OFFSET;
	
	if (temp_coord < 0)
		*y = 0;
	else if (temp_coord > y_max)
		*y = y_max;
	else
		*y = temp_coord;
}

static int g_wacom_presure = 0, g_wacom_x = 0, g_wacom_y = 0;
//static void update_eink_position_info(int presure, int x, int y)
//{
//	g_wacom_presure = presure;
//	g_wacom_x = x;
//	g_wacom_y = y;
//}

void get_input_info_from_device(int *presure, int *x, int *y)
{
	if (NULL != presure) {
		*presure = g_wacom_presure;
	}
	if (NULL != x) {
		*x = g_wacom_x;
	}
	if (NULL != y) {
		*y = g_wacom_y;
	}
}
EXPORT_SYMBOL(get_input_info_from_device);
static int report_wacom_data(struct wacom_i2c *data)
{
	#if 1 //add by xy_calibration
	 if ((data->x>=0) && (data->x<=screen_max_x) && (data->y>=0) && (data->y<=screen_max_y)) {
			data->x += x_calibration;
			data->y += y_calibration;
			 if (data->x < 0)
                {
                    data->x = 0;
                } else if (data->x > screen_max_x - 1)
                {
                    data->x = screen_max_x - 1;
                }

                if (data->y  < 0)
                {
                    data->y  = 0;
                } else if (data->y  > screen_max_y - 1)
                {
                   data->y  = screen_max_y - 1;
                }
	 }
	#endif
//	printk("data->btn_digi=%d,data->ers=%d, data->tsw=%d\n",data->btn_digi,data->ers, data->tsw);
	if((data->btn_digi>0)&& (false==old_pen_event) ){
	    if(2==data->f1){
	    button_is_repor_KEY_BT_BUTTON_8	=true;	
	    }
	   old_pen_event=true;
	}
	 if(button_is_repor_KEY_BT_BUTTON_8){
           data->tool=BTN_TOOL_RUBBER;
	 }	
	input_report_key(data->input, BTN_TOUCH, data->ers || data->tsw);
	input_report_key(data->input, data->tool, data->btn_digi);	
	input_report_key(data->input, BTN_STYLUS, data->f1);
	input_report_key(data->input, BTN_STYLUS2, data->f2);
	input_report_abs(data->input, ABS_X, data->x);
	input_report_abs(data->input, ABS_Y, data->y);
	input_report_abs(data->input, ABS_PRESSURE, data->pressure);
	//printk("WACOM event %d %d\n", data->x, data->y);

	//input_report_abs(data->input, ABS_DISTANCE, (int)(data->z));
	input_report_abs(data->input, ABS_TILT_X, (int)(data->tilt_x));
	input_report_abs(data->input, ABS_TILT_Y, (int)(data->tilt_y));
	input_sync(data->input);
#if 0	
	//printk("data->f1=%d,data->f2=%d\n", data->f1,data->f2);	
	if((2==data->f1)&&(!button_is_repor_KEY_BT_BUTTON_8)){
		button_is_repor_KEY_BT_BUTTON_8=true;
		input_report_key(data->input, KEY_BT_BUTTON_8, 1);	
		input_sync(data->input);		
		input_report_key(data->input, KEY_BT_BUTTON_8, 0);	
		input_sync(data->input);
	}else if((0==data->f1)&&button_is_repor_KEY_BT_BUTTON_8){
	       button_is_repor_KEY_BT_BUTTON_8=false;
		input_report_key(data->input, KEY_BT_BUTTON_7, 1);	
		input_sync(data->input);		
		input_report_key(data->input, KEY_BT_BUTTON_7, 0);	
		input_sync(data->input);
	}
#endif	
	return 0;
}


static int reset_timer(struct timeval *a_timer,struct timeval *b_timer)
{
	a_timer->tv_sec = b_timer->tv_sec;
	a_timer->tv_usec = b_timer->tv_usec;
	return 0;
}


static irqreturn_t wacom_i2c_irq(int irq, void *dev_id)
{
	int idx = 0;
	wac_i2c = dev_id;
	u8 *data = wac_i2c->data;
	int data_len = wac_i2c->features.hid_desc.wMaxInputLength;
	int error;
	error = i2c_master_recv(wac_i2c->client,wac_i2c->data, data_len);
	if (error < 0){
		goto out;
	}	
	wac_i2c->tsw = data[3] & 0x01;
	wac_i2c->ers = data[3] & 0x04;
	wac_i2c->f1 = data[3] & 0x02;
	wac_i2c->f2 = data[3] & 0x10;
	wac_i2c->x = le16_to_cpup((__le16 *)&data[4]);
	wac_i2c->y = le16_to_cpup((__le16 *)&data[6]);
	wac_i2c->pressure = le16_to_cpup((__le16 *)&data[8]);
	
	wac_i2c->tilt_x = (le16_to_cpup((__le16 *)&data[11]));
	wac_i2c->tilt_y = (le16_to_cpup((__le16 *)&data[13]));
	wac_i2c->z = (le16_to_cpup((__le16 *)&data[15]));

	set_offset(&wac_i2c->x, &wac_i2c->y, wac_i2c->features.x_max, wac_i2c->features.y_max);

	if (!wac_i2c->prox){
		wac_i2c->tool = (data[3] & 0x0c) ? BTN_TOOL_RUBBER : BTN_TOOL_PEN;
	}
#ifdef USE_IN_SUNXI
	wac_i2c->prox = data[3] & 0x20;
	wac_i2c->x = wac_i2c->x * screen_max_x / w_features.x_max;
	wac_i2c->y = wac_i2c->y * screen_max_y / w_features.y_max;
	if (revert_x_flag) {
		wac_i2c->x = screen_max_x - wac_i2c->x;
	}
	if (revert_y_flag) {
		wac_i2c->y = screen_max_y - wac_i2c->y;
	}
	if (exchange_x_y_flag) {
		int tmp = wac_i2c->x;
		wac_i2c->x = wac_i2c->y;
		wac_i2c->y = tmp;
	}
#endif

	if(!wac_i2c->is_down){
		printk(KERN_EMERG "WACOM down first\n");
		wac_i2c->is_down = 1;
		wac_i2c->btn_digi = 1;
	}

	if(wac_i2c->pressure == 0){
		if (! wac_i2c->np_flag) printk(KERN_EMERG "WACOM up\n");
		wac_i2c->np_cur_num++;
		wac_i2c->np_flag = 1;
		if(!wac_i2c->added_np_timer){
			wac_i2c->added_np_timer = 1;
			add_timer(&np_timer);
		}
		wac_i2c->np_num++;
		if(wac_i2c->np_num > NP_N){
			wac_i2c->np_num = 0;
			report_wacom_data(wac_i2c);
		}	
	}else{
		if (wac_i2c->np_flag) printk(KERN_EMERG "WACOM down\n");
		wac_i2c->np_flag = 0;
		wac_i2c->np_cur_num = 0;
		wac_i2c->np_last_num = 0;
		wac_i2c->np_num = NP_N;
		report_wacom_data(wac_i2c);
	}

	
//	update_eink_position_info(wac_i2c->pressure, wac_i2c->x, wac_i2c->y);
	if(wacom_vsync_irq_flag){
		wacom_vsync_irq_flag = 0;		
	}

out:
	return IRQ_HANDLED;
}



static int wacom_i2c_open(struct input_dev *dev)
{
	struct wacom_i2c *wac_i2c = input_get_drvdata(dev);
	struct i2c_client *client = wac_i2c->client;

	enable_irq(client->irq);

	return 0;
}

static void wacom_i2c_close(struct input_dev *dev)
{
	struct wacom_i2c *wac_i2c = input_get_drvdata(dev);
	struct i2c_client *client = wac_i2c->client;

	disable_irq(client->irq);
}


#ifdef CONFIG_PM_SLEEP
static int wacom_i2c_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	int ret = -1;
	
	if(suspend_state_partial){
		enable_irq_wake(client->irq);
		printk("++%s suspend_state_partial=%d green mode++\n", __func__,suspend_state_partial);
		return 0;
	}
	else{
#if 0
      disable_irq(client->irq);
#else
              pin_config_set_fun_and_pull(config_info.irq_gpio.gpio,0,2);
#endif

		msleep(1);
		input_set_power_enable(&(config_info.input_type), 0);
		msleep(1);
#if PM1763_REG
             pmu1736_pmx_set_global(1, 1);
             pmu1736_gpio_set_data_global(1, 0);
#else
		gpio_direction_input(config_info.wakeup_gpio.gpio);
		msleep(1);
		__gpio_set_value(config_info.wakeup_gpio.gpio,0);	
#endif	
//hxm add
		ret =regulator_disable( vcc_pe_power_ldo);
		if (IS_ERR((void *)ret)) 
		{		
			   printk("Unable to disable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
		}else {
			msleep(1);
		}	
//end
		return 0;
	}
	return 0;
}


static int wacom_i2c_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct wacom_i2c *wac_i2c = i2c_get_clientdata(client);
	int ret = -1;

	if(suspend_state_partial){
		disable_irq_wake(client->irq);
		printk("### %s green mode###\n",__func__);
		return 0;
	}else{
//hxm add
		ret =regulator_enable( vcc_pe_power_ldo);
		if (IS_ERR((void *)ret)) 
		{		
			   printk("Unable to enable vcc_pe_power_ldo regulator err = 0x%x\n", ret);
		}else {
			msleep(1);
		}	
//end	
		input_set_power_enable(&(config_info.input_type), 1);
		msleep(1);
		emr_wakeup(1, 10);
#if 0		
		enable_irq(client->irq);
#else
              pin_config_set_fun_and_pull(config_info.irq_gpio.gpio,6,1);
#endif
		return 0;
	}

	return 0;
}

static SIMPLE_DEV_PM_OPS(wacom_i2c_pm, wacom_i2c_suspend, wacom_i2c_resume);
#endif //CONFIG_PM_SLEEP

#if RESET
static int wacom_i2c_reset(struct i2c_client *client)
{
	int ret = -1;
	const char CMD_SIZE = 4;
	char cmd[4] = {0x04, 0x00, 0x00, 0x01};
	char buf[2] = {0xff, 0xff};

	printk("%s \n", __func__);

	ret = i2c_master_send(client, cmd, CMD_SIZE);
	if (ret != CMD_SIZE) {
		printk("%s: Sending reset command failed \n", __func__);
		goto err;
	}

	msleep(100);

	ret = i2c_master_recv(client, buf, 2); /*Confirm zero'd 2 byte data is recieved for HID over I2C spec*/
	if (ret != 2 || (buf[0] & 0xff) || (buf[1] & 0xff)) {
		printk("%s: Receving data failed \n", __func__);
		goto err;
	}

	ret = 0;
 err:
	return ret;
}
#endif

static int wacom_i2c_probe(struct i2c_client *client,
				     const struct i2c_device_id *id)
{
	struct wacom_i2c *wac_i2c;
	struct input_dev *input;
	struct wacom_features features = { 0 };
	int error;
    int ret = -1;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		dev_err(&client->dev, "i2c_check_functionality error\n");
		return -EIO;
	}

	error = wacom_query_device(client, &features);
	if (error)
	{
		input_set_power_enable(&(config_info.input_type), 0);
		emr_wakeup(0, 0);
		return error;
	}
	//modified by pengwei 20181113 end

	wac_i2c = kzalloc(sizeof(*wac_i2c), GFP_KERNEL);
	input = input_allocate_device();
	if (!wac_i2c || !input) {
		error = -ENOMEM;
		goto err_free_mem;
	}

	wac_i2c->client = client;
	wac_i2c->input = input;
       client_wacom= client;
	input->name = "Wacom I2C Digitizer";
	input->id.bustype = BUS_I2C;
	input->id.vendor = features.hid_desc.wVendorID;
	input->id.product = features.hid_desc.wProductID;
	input->id.version = features.hid_desc.wVersion;
	input->dev.parent = &client->dev;
	input->open = wacom_i2c_open;
	input->close = wacom_i2c_close;

	input->evbit[0] |= BIT_MASK(EV_KEY) | BIT_MASK(EV_ABS);

	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	__set_bit(BTN_TOOL_PEN, input->keybit);
	__set_bit(BTN_TOOL_RUBBER, input->keybit);
	__set_bit(BTN_STYLUS, input->keybit);
	__set_bit(BTN_STYLUS2, input->keybit);
	__set_bit(BTN_TOUCH, input->keybit);
	__set_bit(KEY_BT_BUTTON_8, input->keybit);
	__set_bit(KEY_BT_BUTTON_7, input->keybit);
	/*Setting maximum coordinate values  */
	/*eliminating 1mm offset on each side*/
	features.x_max -= (AA_OFFSET * 2);
	features.y_max -= (AA_OFFSET * 2);
	wac_i2c->features = features;
	printk("%s feature_xmax: %d feature_ymax: %d \n", 
	       __func__, wac_i2c->features.x_max, wac_i2c->features.y_max);

	input_set_abs_params(input, ABS_X, 0, config_info.screen_max_x, 0, 0); //features.x_max, 0, 0);
	input_set_abs_params(input, ABS_Y, 0, config_info.screen_max_y, 0, 0);
	input_set_abs_params(input, ABS_PRESSURE,
			     0, features.pressure_max, 0, 0);

	if (features.support.height)
		input_set_abs_params(input, ABS_DISTANCE, 0, features.height_max, 0, 0);

	if (features.support.tilt) 
	{
		input_set_abs_params(input, ABS_TILT_X, 
				     -features.tilt_x_max, features.tilt_x_max, 0, 0);
		input_set_abs_params(input, ABS_TILT_Y, 
				     -features.tilt_y_max, features.tilt_y_max, 0, 0);
	}

	input_set_drvdata(input, wac_i2c);
#if 0	
//hxm add for pull up
{
			char pin_name[SUNXI_PIN_NAME_MAX_LEN];
			unsigned long config_set;
			unsigned long config_get;
			int pull =1;
			sunxi_gpio_to_name(config_info.irq_gpio.gpio , pin_name);
			printk(" gpio name: %s\n",pin_name);//00: Pull-up/down disable 01: Pull-up 10: Pull-down 


                     config_get = SUNXI_PINCFG_PACK(SUNXI_PINCFG_TYPE_PUD, 0XFFFF);

                            if (config_info.irq_gpio.gpio< SUNXI_PL_BASE)
			             pin_config_get(SUNXI_PINCTRL, pin_name, &config_get);

				else
			             pin_config_get(SUNXI_R_PINCTRL, pin_name, &config_get);

		      printk(" hxm add get pud (config_get) 333= %d\n",SUNXI_PINCFG_UNPACK_VALUE(config_get));
			  
                    if (pull != SUNXI_PINCFG_UNPACK_VALUE(config_get)) {
				printk("gpio set: gpio pull up \n");
				/* set id gpio pull up */
				config_set = SUNXI_PINCFG_PACK(
							SUNXI_PINCFG_TYPE_PUD,
							pull);
				if (config_info.irq_gpio.gpio< SUNXI_PL_BASE)
					pin_config_set(SUNXI_PINCTRL,
							pin_name,
							config_set);
				else
					pin_config_set(SUNXI_R_PINCTRL,
							pin_name,
							config_set);

				config_get = SUNXI_PINCFG_PACK(
							SUNXI_PINCFG_TYPE_PUD,
							0XFFFF);
				if (config_info.irq_gpio.gpio < SUNXI_PL_BASE)
					pin_config_get(SUNXI_PINCTRL,
							pin_name,
							&config_get);
				else
					pin_config_get(SUNXI_R_PINCTRL,
							pin_name,
							&config_get);

				if (pull != SUNXI_PINCFG_UNPACK_VALUE(config_get)) {
					printk("gpio ERR: id gpio pull up failed\n");
				}
			}
}
#else
		   pin_config_set_fun_and_pull(config_info.irq_gpio.gpio,6,1);
#endif
//end

	//add GPIO wakeup source+
	ret = enable_gpio_wakeup_src(config_info.int_number);
	if (ret < 0) {
		printk("wacom can't enable wakeup src GPIO:%d\n",config_info.int_number);
	}else{
		printk("===ccz wacom enable wakeup src success gpio=%d\n",config_info.int_number);
	}

	client->irq = gpio_to_irq(config_info.int_number);
	error = request_threaded_irq(client->irq, NULL, wacom_i2c_irq,
				     IRQF_TRIGGER_LOW | IRQF_ONESHOT,
				     "wacom_i2c", wac_i2c);
	if (error) {
		dev_err(&client->dev,
			"Failed to enable IRQ, error: %d\n", error);
		goto err_free_mem;
	}

	/* Disable the IRQ, we'll enable it in wac_i2c_open() */
	disable_irq(client->irq);
	error = input_register_device(wac_i2c->input);
	if (error) {
		dev_err(&client->dev,
			"Failed to register input device, error: %d\n", error);
		goto err_free_irq;
	}

	i2c_set_clientdata(client, wac_i2c);
	w_features = features;
	WacomCreateProcfsDirEntry();
	return 0;

err_free_irq:
	free_irq(client->irq, wac_i2c);
err_free_mem:
	input_free_device(input);
	kfree(wac_i2c);
	input_set_power_enable(&(config_info.input_type), 0);
	return error;
}

static int wacom_i2c_remove(struct i2c_client *client)
{
	struct wacom_i2c *wac_i2c = i2c_get_clientdata(client);
	free_irq(client->irq, wac_i2c);
	input_unregister_device(wac_i2c->input);
	kfree(wac_i2c);
	WacomRemoveProcfsDirEntry();
	return 0;
}



#ifdef USE_IN_SUNXI
#define EMR_NAME	"wacom_i2c"
static int wacom_detect(struct i2c_client *client, struct i2c_board_info *info)
{
	struct i2c_adapter *adapter = client->adapter;
	int ret = -ENODEV;

	if (!i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA))
		return ret;

	if (twi_id == adapter->nr) {
		strlcpy(info->type, EMR_NAME, I2C_NAME_SIZE);
		pr_info("%s: addr= %x\n", __func__, client->addr);
		ret = 0;
	}
	return ret;
}
static const unsigned short normal_i2c[2] = {0x09, I2C_CLIENT_END};
#endif

static const struct i2c_device_id wacom_i2c_id[] = {
	{ EMR_NAME, 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, wacom_i2c_id);

#ifdef CONFIG_OF
static const struct of_device_id wacom_i2c_dt_ids[] = {
         {.compatible = "allwinner,wacom-i2c" },
         {}
};
#endif

static struct i2c_driver wacom_i2c_driver = {
	.class = I2C_CLASS_HWMON,
	.driver	= {
		.name	= EMR_NAME,
		.owner	= THIS_MODULE,
		.pm	= &wacom_i2c_pm,
#ifdef CONFIG_OF
		.of_match_table = wacom_i2c_dt_ids,
#endif
	},
	.probe		= wacom_i2c_probe,
	.remove		= wacom_i2c_remove,
	.id_table	= wacom_i2c_id,
#ifdef USE_IN_SUNXI
	.detect   	= wacom_detect,
	.address_list	= normal_i2c,
#endif
};
#ifndef USE_IN_SUNXI
module_i2c_driver(wacom_i2c_driver);
#else

static void emr_print_info(struct emr_config_info info)
{
	pr_debug("info.emr_used:%d\n", info.emr_used);
	pr_debug("info.emr_name:%s\n", info.name);
	pr_debug("info.twi_id:%d\n", info.twi_id);
	pr_debug("info.screen_max_x:%d\n", info.screen_max_x);
	pr_debug("info.screen_max_y:%d\n", info.screen_max_y);
	pr_debug("info.revert_x_flag:%d\n", info.revert_x_flag);
	pr_debug("info.revert_y_flag:%d\n", info.revert_y_flag);
	pr_debug("info.exchange_x_y_flag:%d\n", info.exchange_x_y_flag);
	pr_debug("info.irq_gpio_number:%d\n", info.irq_gpio.gpio);
	pr_debug("info.wakeup_gpio_number:%d\n", info.wakeup_gpio.gpio);
}
#if PM1763_REG
static int emr_wakeup(int status, int ms)
{
	pr_debug("***emr*** %s:status:%d,ms = %d\n", __func__, status, ms);
       pmu1736_pmx_set_global(2, 1);	   
	if (status == 0) 
	{

		if (ms == 0) 
		{
                 pmu1736_gpio_set_data_global(1, 0);
		} 
		else 
		{
                     pmu1736_gpio_set_data_global(1, 0);
			msleep(ms);
                     pmu1736_gpio_set_data_global(1, 1);
		}
	}
	if (status == 1) 
	{
		if (ms == 0) 
		{
                     pmu1736_gpio_set_data_global(1, 1);
		} 
		else 
		{
                     pmu1736_gpio_set_data_global(1, 1);

			msleep(ms);
                     pmu1736_gpio_set_data_global(1, 0);
		}
	}
	usleep_range(5000, 6000);

	return 0;
}
#else
static int emr_wakeup(int status, int ms)
{
	pr_debug("***emr*** %s:status:%d,ms = %d\n", __func__, status, ms);

	if (status == 0) 
	{

		if (ms == 0) 
		{
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 0);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 0);
		} 
		else 
		{
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 0);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 0);
			msleep(ms);
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 1);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 1);
		}
	}
	if (status == 1) 
	{
		if (ms == 0) 
		{
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 1);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 1);
		} 
		else 
		{
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 1);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 1);
			msleep(ms);
			//__gpio_set_value(config_info.wakeup_gpio.gpio, 0);
			gpio_direction_output(config_info.wakeup_gpio.gpio, 0);
		}
	}
	usleep_range(5000, 6000);

	return 0;
}
#endif
static int emr_get_system_config(void)
{
	emr_print_info(config_info);

	twi_id = config_info.twi_id;
	screen_max_x = config_info.screen_max_x;
	screen_max_y = config_info.screen_max_y;
	revert_x_flag = config_info.revert_x_flag;
	revert_y_flag = config_info.revert_y_flag;
	exchange_x_y_flag = config_info.exchange_x_y_flag;
	if ((screen_max_x == 0) || (screen_max_y == 0)) {
		pr_debug("%s:read config error!\n", __func__);
		return 0;
	}

	return 1;
}


static int __init wacom_emr_init(void)
{
	int ret = -1;

	pr_debug("*******************************************\n");
        set_bld02_3v3();	
		msleep(50);
	if (input_sensor_startup(&(config_info.input_type))) {
		pr_debug("%s: emr_startup err.\n", __func__);
		return 0;
	} else {
		ret = input_sensor_init(&(config_info.input_type));
		if (ret != 0)
			pr_debug("%s:emr_ops.init err.\n", __func__);

	}
	if (config_info.emr_used == 0) {
		pr_debug("*** emr_used set to 0 !\n");
		pr_debug("if use ctp,please put the sys_config.fex emr_used set to 1.\n");
		return 0;
	}
	if (!emr_get_system_config()) {
		pr_debug("%s:read config fail!\n", __func__);
		return ret;
	}
	input_set_power_enable(&(config_info.input_type), 1);
	msleep(20);
	emr_wakeup(1, 10);
	msleep(100);
	wacom_timer_init();
	wacom_class_init();
	ret = i2c_add_driver(&wacom_i2c_driver);
	pr_debug("***************************************************\n");
	return ret;
}

static void __exit wacom_emr_exit(void)
{
	pr_debug("==gsl_ts_exit==\n");
	input_set_power_enable(&(config_info.input_type), 0);
	i2c_del_driver(&wacom_i2c_driver);
	input_sensor_free(&(config_info.input_type));
}

module_init(wacom_emr_init);
module_exit(wacom_emr_exit);
#endif

MODULE_AUTHOR("Tatsunosuke Tobita <tobita.tatsunosuke@wacom.co.jp>");
MODULE_DESCRIPTION("WACOM EMR I2C Driver");
MODULE_LICENSE("GPL");
