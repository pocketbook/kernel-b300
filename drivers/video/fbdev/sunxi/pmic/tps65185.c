#include "pmic.h"

#define TPS65185_I2C_NAME     "tps65185"
#define TPS65185_I2C_BUS      1
#define TPS65185_I2C_ADDRESS  0x68

#define REG_TMST        0x00
#define REG_ENABLE      0x01
#define REG_VADJ        0x02
#define REG_VCOM1       0x03
#define REG_VCOM2       0x04
#define REG_INTEN1      0x05
#define REG_INTEN2      0x06
#define REG_INT1        0x07
#define REG_INT2        0x08
#define REG_UPSEQ0      0x09
#define REG_UPSEQ1      0x0a
#define REG_DOWNSEQ0    0x0b
#define REG_DOWNSEQ1    0x0c
#define REG_TMST1       0x0d
#define REG_TMST2       0x0e
#define REG_PWRGOOD     0x0f
#define REG_REVID       0x10

#define ACTIVE_MASK     0x80
#define STANDBY_MASK    0x40
#define V3P3_EN_MASK    0x20
#define VCOM_EN_MASK    0x10
#define VGG_EN_MASK     0x08
#define VPOS_EN_MASK    0x04
#define VEE_EN_MASK     0x02
#define VNEG_EN_MASK    0x01
#define VHIGH_EN_MASK   0x0f

static struct i2c_client *client = NULL;

static int up_delay_before=1, up_delay_after=4;
static int down_delay_before=0, down_delay_after=0;
static u32 upseq0=0xe4, upseq1=0x55, downseq0=0x1e, downseq1=0xe0;
static int vcom_enabled = 1;
static int wakeup_state = 0;
static int vadj = 3;
static int tps_locked = 0;
static int current_vcom = 0;

static int tps65185_wakeup_gpio;
static int tps65185_vcom_gpio;
static int tps65185_pwrup_gpio;
static int tps65185_pwrgood_gpio;

static struct regulator *tps65185_ldo = NULL;

static inline int pmic_reg_write(uint8_t reg, uint8_t value)
{
	DDBG("REG%02x:=%02x\n", reg, value);
	return i2c_smbus_write_byte_data(client, reg, value);
}

static inline int pmic_reg_read(uint8_t reg)
{
	int value = i2c_smbus_read_byte_data(client, reg);
	DDBG("REG%02x?=%02x\n", reg, value);
	return value;
}

static void tps_write_registers(void)
{
	int res = 0;
	res |= pmic_reg_write(REG_VADJ, vadj);
	res |= pmic_reg_write(REG_UPSEQ0, upseq0);
	res |= pmic_reg_write(REG_UPSEQ1, upseq1);
	res |= pmic_reg_write(REG_DOWNSEQ0, downseq0);
	res |= pmic_reg_write(REG_DOWNSEQ1, downseq1);
	if (res) {
		ERR("tps_write_registers: i2c error\n");
	}
}

static void set_wakeup(int state)
{
	DBG("WAKEUP:%d (was %d)\n", state, wakeup_state);
	gpio_direction_output(tps65185_wakeup_gpio, state);
	if (state != wakeup_state) {
		if (state) {
			msleep(2);
			tps_write_registers();
		} else {
			// forget vcom value
			current_vcom = 0;
		}
		wakeup_state = state;
	}
}

static const struct i2c_board_info tps65185_info =
{ 
	.type = TPS65185_I2C_NAME,
	.addr = TPS65185_I2C_ADDRESS,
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
		return -1;
	}

	*p_reg = regulator_get(NULL, str);
	if (IS_ERR(*p_reg)) {
		ERR("regulator_from_sysconfig: cannot get %s\n", name);
		return -1;
	}
	DBG("regulator_from_sysconfig: %s = %s\n", name, str);
	return 0;
}

static int tps65185_init(struct epdc_pmic_driver *pmic)
{
	struct i2c_adapter *adap;
	struct device_node *np = NULL;
	int revid = 0;

	DBG("epdc_pmic_init\n");

	np = of_find_node_by_name(NULL, "tps65185");
	if (!np) {
		ERR("tps65185: no pmic config found\n");
		return -1;
	}
	if (!of_device_is_available(np)) {
		ERR("tps65185: pmic is disabled\n");
		return -1;
	}

	if (gpio_from_sysconfig(np, "tps65185_vcom",      &tps65185_vcom_gpio) != 0) return -1;
	if (gpio_from_sysconfig(np, "tps65185_powerup",   &tps65185_pwrup_gpio) != 0) return -1;
	if (gpio_from_sysconfig(np, "tps65185_wakeup",    &tps65185_wakeup_gpio) != 0) return -1;
	if (gpio_from_sysconfig(np, "tps65185_powergood", &tps65185_pwrgood_gpio) != 0) return -1;

	if (regulator_from_sysconfig(np, "tps65185_ldo", &tps65185_ldo) == 0) {

		if (regulator_set_voltage(tps65185_ldo, 3300*1000, 3300*1000) != 0) {
			ERR("tps65185: regulator_set_voltage failed\n");
			return -1;
		}
		if (regulator_enable(tps65185_ldo) != 0) {
			ERR("tps65185: regulator_enable failed\n");
			return -1;
		}
	} else {
		DBG("tps65185: no regulator defined\n");
	}

	gpio_direction_output(tps65185_vcom_gpio,    0);
	gpio_direction_output(tps65185_pwrup_gpio,   0);
	gpio_direction_output(tps65185_wakeup_gpio,  1);
	gpio_direction_input(tps65185_pwrgood_gpio);

	msleep(2);

	adap = i2c_get_adapter(TPS65185_I2C_BUS);
	if (! adap) {
		ERR("tps65185: could not get i2c adapter\n");
		goto _err;
	}
	client = i2c_new_device(adap, &tps65185_info);
	if (! client) {
		ERR("tps65185: could not register i2c device\n");
		goto _err;
	}
	revid = pmic_reg_read(REG_REVID);
	if (revid < 0) {
		ERR("tps65185: could not read PMIC revision\n");
		goto _err;
	}
	DBG("TPS65185: revid=%x\n", revid);
	if ((revid & 15) >= 6) pmic->name = "TPS651851";
	pmic->revid = revid;

	set_wakeup(1);
	return 0;

_err:
        if (adap) i2c_put_adapter(adap);
        if (tps65185_ldo) regulator_disable(tps65185_ldo);
        return -1;
}

static void tps65185_shutdown(void)
{
}
static int tps65185_suspend(bool deep)
{
	set_wakeup(0);
	if (tps65185_ldo) regulator_disable(tps65185_ldo);
	return 0;
}

static void tps65185_resume(void)
{
	if (tps65185_ldo) regulator_enable(tps65185_ldo);
}

static void tps65185_pwrseq(short *upseq, short *downseq, int vhigh_level)
{
	int vgg_s, vpos_s, vee_s, vneg_s, ns, dly[4];
	short  seq[16], *sp;

	memcpy(seq, upseq, 16 * sizeof(short));
	ns = up_delay_before = up_delay_after = 0;
	for (sp=seq; *sp; sp++) ;
	while (sp > 0 && *(sp-1) > 0) up_delay_after += *(--sp);
	*sp = 0;
	sp = seq;
	while (*sp > 0) up_delay_before += *(sp++);
	vgg_s = vpos_s = vee_s = vneg_s = 3;
	dly[0] = dly[1] = dly[2] = dly[3] = 0;
	while (*sp) {
		switch (*sp) {
			case EPDC_VGG:  vgg_s  = ns; break;
			case EPDC_VPOS: vpos_s = ns; break;
			case EPDC_VEE:  vee_s  = ns; break;
			case EPDC_VNEG: vneg_s = ns; break;
			default:
				if (*sp > 0 && ns < 3) {
					dly[ns] = 0;
					if (*sp > 3) dly[ns] = 1;
					if (*sp > 6) dly[ns] = 2;
					if (*sp > 9) dly[ns] = 3;
					ns++;
				}
				break;
		}
		sp++;
	}
	upseq0 = (vgg_s << 6) | (vpos_s << 4) | (vee_s << 2) | vneg_s;
	upseq1 = (dly[2] << 6) | (dly[1] << 4) | (dly[0] << 2);

	memcpy(seq, downseq, 16 * sizeof(short));
	ns = down_delay_before = down_delay_after = 0;
	for (sp=seq; *sp; sp++) ;
	while (sp > 0 && *(sp-1) > 0) down_delay_after += *(--sp);
	*sp = 0;
	sp = seq;
	while (*sp > 0) down_delay_before += *(sp++);
	vgg_s = vpos_s = vee_s = vneg_s = 0;
	dly[0] = dly[1] = dly[2] = dly[3] = 0;
	while (*sp) {
		switch (*sp) {
			case EPDC_VGG:  vgg_s  = ns; break;
			case EPDC_VPOS: vpos_s = ns; break;
			case EPDC_VEE:  vee_s  = ns; break;
			case EPDC_VNEG: vneg_s = ns; break;
			default:
				if (*sp > 0 && ns < 3) {
					dly[ns] = 0;
					if (*sp > 6) dly[ns] = 1;
					if (*sp > 12) dly[ns] = 2;
					if (*sp > 24) dly[ns] = 3;
					ns++;
				}
				break;
		}
		sp++;
	}
	downseq0 = (vgg_s << 6) | (vpos_s << 4) | (vee_s << 2) | vneg_s;
	downseq1 = (dly[2] << 6) | (dly[1] << 4) | (dly[0] << 2);

	if (vhigh_level >= 15000) {
		vadj = 3;
	} else if (vhigh_level >= 14750) {
		vadj = 4;
	} else if (vhigh_level >= 14500) {
		vadj = 5;
	} else if (vhigh_level >= 14250) {
		vadj = 6;
	} else {
		vadj = 7;
	}

	DBG("epdc_pmic_pwrseq: UPSEQ0=%x UPSEQ1=%x DOWNSEQ0=%x DOWNSEQ1=%x VADJ=%d\n",
		upseq0, upseq1, downseq0, downseq1, vadj
	);
	if (wakeup_state) tps_write_registers();
}

static void tps65185_wakeup(void)
{
	set_wakeup(1);
}

static void tps65185_vdd(int state)
{
	int v;
	if (tps_locked && state == 0) return;
	DBG("VDD %s\n", state ? "on": "off");
	//epdc_log_update('P', -EPDC_VDD, state, NULL);
	set_wakeup(1);
	/*
	v = pmic_reg_read(REG_ENABLE);
	if (v < 0) {
		ERR("epdc_pmic_vdd(%d): read failed\n", state);
		return;
	}
	v = (state == 0) ? (v & ~V3P3_EN_MASK) : (v | V3P3_EN_MASK);
	if (pmic_reg_write(REG_ENABLE, v) < 0) {
		ERR("epdc_pmic_vdd(%d): write failed\n", state);
	}
	*/
}

static void tps65185_vhigh(int state)
{
	int i;

	DBG("VHIGH %s\n", state ? "on": "off");
	//gpio_get_value(tps65185_pwrgood_gpio);
	mdelay(state ? up_delay_before : down_delay_before);
	//gpio_direction_output(tps65185_pwrup_gpio, state);
	uint8_t v = (state ? ACTIVE_MASK : STANDBY_MASK) | (V3P3_EN_MASK | VHIGH_EN_MASK);
	if (pmic_reg_write(REG_ENABLE, v) < 0) {
		ERR("epdc_pmic_vhigh(%d): write failed\n", state);
	}

	if (state) {	
		for (i=25; i>0; i--) {
			mdelay(10);
			int res = pmic_reg_read(REG_PWRGOOD);
			if ((res & 0xfa) == 0xfa) break;
			INF("PG: %02x\n", res);
		}
		if (i == 0) {
			ERR("epdc_pmic_vhigh(%d): timeout waiting for pwrgood\n", state);
			ERR("epdc_pmic_vhigh(%d): status %02x %02x\n", state, pmic_reg_read(REG_INT1), pmic_reg_read(REG_INT2));
		}
	}
	mdelay(state ? up_delay_after : down_delay_after);
}

static void tps65185_vcom(int state)
{
	DBG("VCOM %s %s\n", state ? "on" : "off", vcom_enabled ? "" : "(disabled)");
	gpio_direction_output(tps65185_vcom_gpio, vcom_enabled ? state : 0);
	usleep_range(500, 700);
}

static void tps65185_vcom_set(int vcom, int vcomoffset, int permanent)
{
	int i, vcom1, vcom2;

	DBG("VCOM %d+(%d)\n", vcom, vcomoffset);
	vcom += vcomoffset;
	if (vcom < 0) vcom = -vcom;
	if (vcom == 0) {
		vcom_enabled = 0;
	} else {
		vcom_enabled = 1;
		if (permanent || vcom != current_vcom) {
			current_vcom = vcom;
			vcom1 = (vcom / 10) & 0xff;
			vcom2 = ((vcom / 10) >> 8) & 1;
			set_wakeup(1);
			if (pmic_reg_write(REG_VCOM1, vcom1) != 0 || pmic_reg_write(REG_VCOM2, vcom2) != 0
			) {
				ERR("epdc_pmic_vcom_set: could not write vcom value\n");
			}
			if (permanent) {
				vcom2 |= (1 << 6); // PROG
				pmic_reg_write(REG_VCOM2, vcom2);
				for (i=0; i<20; i++) {
					vcom2 = pmic_reg_read(REG_VCOM2);
					if (vcom2 >= 0 && (vcom2 & (1 << 6)) == 0) return;
					msleep(5);
				}
				ERR("epdc_pmic_vcom_set: timeout\n");
			}
		}
	}
}

static int tps65185_vcom_read(int permanent)
{
	int vcom1, vcom2;

	set_wakeup(1);
	vcom1 = pmic_reg_read(REG_VCOM1);
	vcom2 = pmic_reg_read(REG_VCOM2);
	if (vcom1 < 0 || vcom2 < 0) {
		ERR("epdc_pmic_vcom_read failed\n");
		return 0;
	}
	return -(((vcom1 & 0xff) + ((vcom2 & 1) << 8)) * 10);
}

static void tps65185_vcom_hiz(int state)
{
	int vcom2;

	set_wakeup(1);
	vcom2 = pmic_reg_read(REG_VCOM2);
	if (vcom2 < 0) {
		ERR("epdc_pmic_vcom_hiz: vcom2 read failed\n");
		return;
	}
	vcom2 = state ? (vcom2 | (1 << 5)) : (vcom2 & ~(1 << 5));
	if (pmic_reg_write(REG_VCOM2, vcom2) != 0)
	{
		ERR("epdc_pmic_vcom_hiz: could not write vcom2 value\n");
	}
}

static void tps65185_vcom_acq(void)
{
	int vcom2, i;

	set_wakeup(1);
	vcom2 = pmic_reg_read(REG_VCOM2);
	if (vcom2 < 0) {
		ERR("epdc_pmic_vcom_acq: vcom2 read failed\n");
		return;
	}
	vcom2 &= ~(3 << 3);
	vcom2 |= (2 << 3);
	pmic_reg_write(REG_VCOM2, vcom2);
	vcom2 |= (1 << 7);
	pmic_reg_write(REG_VCOM2, vcom2);
	for (i=0; i<20; i++) {
		vcom2 = pmic_reg_read(REG_VCOM2);
		if (vcom2 >= 0 && (vcom2 & (1 << 7)) == 0) return;
	msleep(5);
	}
	ERR("epdc_pmic_vcom_acq: timeout\n");
}

static int tps65185_temperature(void)
{
	int i, v=25, stat;

	set_wakeup(1);
	pmic_reg_write(REG_TMST1, 0x80);
	for (i=50; i>0; i--) {
		mdelay(1);
		stat = pmic_reg_read(REG_TMST1);
		if (stat < 0) {
			ERR("epdc_pmic_temperature: error reading register\n");
			return v;
		}
		if (stat & 0x20) break;
	}
	if (i == 0) {
		ERR("epdc_pmic_temperature: timeout\n");
		return v;
	} else {
		v = pmic_reg_read(REG_TMST);
		if (v < 0) {
			ERR("epdc_pmic_temperature: error reading register\n");
			return 25;
		}
	}
	v = (v < 128) ? v : v - 256;
	INF("TEMPERATURE %d\n", v);
	return v;
}

struct epdc_pmic_driver epdc_pmic_driver_tps65185 = {
	.name = "TPS65185",
	.init = tps65185_init,
	.shutdown = tps65185_shutdown,
	.suspend = tps65185_suspend,
	.resume = tps65185_resume,
	.wakeup = tps65185_wakeup,
	.pwrseq = tps65185_pwrseq,
	.vdd = tps65185_vdd,
	.vhigh = tps65185_vhigh,
	.vcom = tps65185_vcom,
	.vcom_set = tps65185_vcom_set,
	.vcom_read = tps65185_vcom_read,
	.vcom_hiz = tps65185_vcom_hiz,
	.vcom_acq = tps65185_vcom_acq,
	.temperature = tps65185_temperature,
};

EXPORT_SYMBOL(epdc_pmic_driver_tps65185);

