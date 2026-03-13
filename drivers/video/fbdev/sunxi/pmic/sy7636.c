#include "pmic.h"

#define SY7636_I2C_NAME     "sy7636"
#define SY7636_I2C_BUS      1
#define SY7636_I2C_ADDRESS  0x62

#define REG_CTL         0x00
#define REG_VCOM1       0x01
#define REG_VCOM2       0x02
#define REG_VADJ        0x03
#define REG_TDLY        0x06
#define REG_STATUS      0x07
#define REG_TMST        0x08

extern bool bmu1760_battery_temp(int *p_temp);

static struct i2c_client *client = NULL;

static int chip_enabled = 0;
static int vcom_enabled = 1;
static int temperature = 25;
static int rctl;
static uint8_t vadj, vcom1, vcom2;

static int up_delay_before=1, up_delay_after=4;
static int down_delay_before=0, down_delay_after=0;

static int sy7636_vcom_gpio;
static int sy7636_pwrup_gpio;
static int sy7636_pwrgood_gpio;

static struct regulator *sy7636_ldo = NULL;

static void device_en(uint8_t state)
{
	gpio_direction_output(sy7636_pwrup_gpio, state);
	if (state && chip_enabled != state) usleep_range(3000,4000);
	chip_enabled = state;
}

static int device_i2c_write( uint8_t reg,uint8_t data )  
{  
	unsigned char buffer[2];  
	buffer[0] = reg;  
	buffer[1] = data;  
  
	if(2!= i2c_master_send(client,buffer,2) ) {  
		ERR("SY7636A i2c send fail! \n");  
		return -1;  
	}
	//DBG("SY7636: W %02x=%02x\n", reg, data);
	//msleep(10);	
	return 0;  
}
  
int device_i2c_read(uint8_t reg)  
{  
	unsigned char buffer[2];  

	if( 1!= i2c_master_send(client,&reg,1) ) {  
		ERR("SY7636A i2c recv fail! \n");  
		return -1;  
	}  
	//msleep(10);  
	if( 1!= i2c_master_recv(client,buffer,1) ) {  
		ERR("SY7636A i2c recv fail! \n");  
		return -1;  
	}  
	//msleep(10);  
	//DBG("SY7636: R %02x=%02x\n", reg, buffer[0]);
	return buffer[0];  
}

static const struct i2c_board_info sy7636_info =
{ 
	.type = SY7636_I2C_NAME,
	.addr = SY7636_I2C_ADDRESS,
};

static int gpio_from_sysconfig(struct device_node *np, char *name, int *p_gpio)
{
	struct gpio_config gpiocfg;

	gpiocfg.gpio = of_get_named_gpio_flags(np, name, 0, (enum of_gpio_flags *)&gpiocfg);
	if (gpio_is_valid(gpiocfg.gpio)) {
		DBG("gpio_from_sysconfig: [%s] %08x\n", name, gpiocfg.gpio);
		//if (gpio_request(gpiocfg.gpio, "name")) {
		//	printk("gpio_from_sysconfig: [%s] gpio_request failed\n", name);
		//	return -1;
		//}
		*p_gpio = gpiocfg.gpio;
		return 0;
	} else {
		WARN("gpio_from_sysconfig: [%s] error\n", name);
		return -1;
	}
}

static int regulator_from_sysconfig(struct device_node *np, char *name, struct regulator **p_reg)
{
	const char *str;

	if (of_property_read_string(np, name, &str) != 0) {
		ERR("regulator_from_sysconfig: read %s fail\n", name);
		*p_reg = NULL;
		return -1;
	}

	*p_reg = regulator_get(NULL, str);
	if (IS_ERR(*p_reg)) {
		ERR("regulator_from_sysconfig: cannot get %s\n", name);
		*p_reg = NULL;
		return -1;
	}
	DBG("regulator_from_sysconfig: %s = %s\n", name, str);
	return 0;
}

static int sy7636_init(struct epdc_pmic_driver *pmic)
{
	struct i2c_adapter *adap;
	struct device_node *np = NULL;

	DBG("sy7636: init\n");

	np = of_find_node_by_name(NULL, "tps65185");
	if (!np) {
		ERR("sy7636: no pmic config found\n");
		return -1;
	}
	if (!of_device_is_available(np)) {
		ERR("sy7636: pmic is disabled\n");
		return -1;
	}

	if (gpio_from_sysconfig(np, "tps65185_vcom",      &sy7636_vcom_gpio) != 0) return -1;
	if (gpio_from_sysconfig(np, "tps65185_powerup",   &sy7636_pwrup_gpio) != 0) return -1;
	if (gpio_from_sysconfig(np, "tps65185_powergood", &sy7636_pwrgood_gpio) != 0) return -1;

	if (regulator_from_sysconfig(np, "tps65185_ldo", &sy7636_ldo) == 0) {
		if (regulator_set_voltage(sy7636_ldo, 3300*1000, 3300*1000) != 0) {
			ERR("sy7636: regulator_set_voltage failed\n");
			return -1;
		}
		if (regulator_enable(sy7636_ldo) != 0) {
			ERR("sy7636: regulator_enable failed\n");
			return -1;
		}
	} else {
		DBG("sy7636: no regulator defined\n");
	}

	gpio_direction_output(sy7636_vcom_gpio,    0);
	gpio_direction_output(sy7636_pwrup_gpio,   0);
	gpio_direction_input(sy7636_pwrgood_gpio);

	device_en(1);
	adap = i2c_get_adapter(SY7636_I2C_BUS);
	if (! adap) {
		ERR("sy7636: could not get i2c adapter\n");
		goto _err;
	}
	client = i2c_new_device(adap, &sy7636_info);
	if (! client) {
		ERR("sy7636: could not register i2c device\n");
		goto _err;
	}
	rctl = device_i2c_read(REG_CTL);
	if (rctl < 0) {
		ERR("sy7636: could not read PMIC\n");
		//i2c_put_adapter(adap);
		//return -1;
	}
	//rctl &= ~(1 << 6); // VCOM controlled by default pwron sequence
	rctl = 0;
	vadj = 3;
	return 0;	

_err:
	device_en(0);
	if (adap) i2c_put_adapter(adap);
	if (sy7636_ldo) regulator_disable(sy7636_ldo);
	return -1;
}

static void sy7636_shutdown(void)
{
}

static int sy7636_suspend(bool deep)
{
	device_en(0);
	if (sy7636_ldo) regulator_disable(sy7636_ldo);
	return 0;
}

static void sy7636_resume(void)
{
	if (sy7636_ldo) regulator_enable(sy7636_ldo);
}

static void sy7636_pwrseq(short *upseq, short *downseq, int vhigh_level)
{
	if (vhigh_level >= 15250) {
		vadj = 2;
	} else if (vhigh_level >= 15000) {
		vadj = 3;
	} else if (vhigh_level >= 14750) {
		vadj = 4;
	} else if (vhigh_level >= 14500) {
		vadj = 5;
	} else {
		vadj = 6;
	}
}

static void sy7636_wakeup(void)
{
}

static void sy7636_vdd(int state)
{
}

static void sy7636_vhigh(int state)
{
	int i, tpmic, tbat, res, ntry;

	INF("VHIGH %s\n", state ? "on": "off");
	//epdc_log_update('P', -EPDC_VHIGH, state, NULL);
	mdelay(state ? up_delay_before : down_delay_before);
	if (state) {
		device_en(1);
		for (ntry=0; ntry<2; ntry++) {
			res =  device_i2c_write(REG_VCOM1, vcom1);
			res |= device_i2c_write(REG_VCOM2, vcom2);
			res |= device_i2c_write(REG_VADJ, vadj << 5);
			res |= device_i2c_write(REG_TDLY, 0xaf);
			res |= device_i2c_write(REG_CTL, rctl | 0x80);
			if(res) {
				ERR("sy7636_vhigh: i2c write error\n");
				mdelay(50);
				continue;
			}
			for (i=500; i>0; i--) {
				mdelay(1);
				if (device_i2c_read(REG_STATUS) & 1) break;
			}
			if (i == 0) {
				ERR("sy7636_vhigh: powergood timeout, status %02x\n", device_i2c_read(REG_STATUS));
				device_i2c_write(REG_CTL, rctl & ~0x80);
				mdelay(50);
				continue;
			} else {
				INF("sy7636_vhigh: powergood ok, wait count %d\n", i);
				break;
			}
		}
		tpmic = device_i2c_read(REG_TMST);
		if (tpmic >= 0) {
			tpmic = (tpmic < 128) ? tpmic : tpmic - 256;
			INF("sy7636 temperature: %d\n", tpmic);
			temperature = tpmic;
		} else {
			ERR("sy7636_vhigh: cannot read pmic temperature\n");
		}
		if (bmu1760_battery_temp(&tbat)) {
			INF("battery temperature: %d\n", tbat);
			if (tbat > 0) {
				if (tpmic < 0) temperature = tbat;
				if (tbat < temperature) temperature = tbat;
			}
		} else {
			ERR("sy7636_vhigh: cannot read battery temperature\n");
		}
	} else {
		device_i2c_write(REG_CTL, rctl & ~0x80);
	}
	mdelay(state ? up_delay_after : down_delay_after);
}

static void sy7636_vcom(int state)
{
	INF("VCOM %s %s\n", state ? "on" : "off", vcom_enabled ? "" : "(disabled)");
	//epdc_log_update('P', -EPDC_VCOM, state, NULL);
	gpio_direction_output(sy7636_vcom_gpio, vcom_enabled ? state : 0);
	usleep_range(500, 700);
}

static void sy7636_vcom_set(int vcom, int vcomoffset, int permanent)
{
	INF("VCOM %d+(%d)\n", vcom, vcomoffset);
	vcom += vcomoffset;
	if (vcom < 0) vcom = -vcom;;
	//epdc_log_update('V', 0, vcom, NULL);
	if (vcom == 0) {
		vcom_enabled = 0;
	} else {
		vcom_enabled = 1;
		vcom1 = (uint8_t) ((vcom / 10) & 0xff);
		vcom2 = (uint8_t) ((((vcom / 10) >> 8) & 1) << 7);
		if (permanent) ERR("chip does not support VCOM permanent storage\n");
	}
}

static int sy7636_vcom_read(int permanent)
{
	int vcom1, vcom2;

	if (permanent) return 0;

	vcom1 = device_i2c_read(REG_VCOM1);
	vcom2 = device_i2c_read(REG_VCOM2);
	if (vcom1 < 0 || vcom2 < 0) {
		ERR("sy7636_vcom_read failed\n");
		return 0;
	}
	return -(((vcom1 & 0xff) + ((vcom2 & 0x80) << 1)) * 10);
}

static void sy7636_vcom_hiz(int state)
{
}

static void sy7636_vcom_acq(void)
{
}

static int sy7636_temperature(void)
{
	return temperature;
}

struct epdc_pmic_driver epdc_pmic_driver_sy7636 = {
	.name = "SY7636",
	.init = sy7636_init,
	.shutdown = sy7636_shutdown,
	.suspend = sy7636_suspend,
	.resume = sy7636_resume,
	.wakeup = sy7636_wakeup,
	.pwrseq = sy7636_pwrseq,
	.vdd = sy7636_vdd,
	.vhigh = sy7636_vhigh,
	.vcom = sy7636_vcom,
	.vcom_set = sy7636_vcom_set,
	.vcom_read = sy7636_vcom_read,
	.vcom_hiz = sy7636_vcom_hiz,
	.vcom_acq = sy7636_vcom_acq,
	.temperature = sy7636_temperature,
};

EXPORT_SYMBOL(epdc_pmic_driver_sy7636);

