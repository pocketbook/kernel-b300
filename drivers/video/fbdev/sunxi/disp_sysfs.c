#include "include.h"
#include "dev_disp.h"
#include "bootlogo.h"
#include "disp_waveform.h"

static struct kobject *epd_kobj;

static void read_next_value(const char **s, unsigned long *ptr, int radix, unsigned long deflt)
{
	const char *p = *s;
	*ptr = deflt;
	while (*p != 0 && *p <= ' ') p++;
	if (*p != 0) *ptr = simple_strtoul(p, (char **)&p, radix);
	*s = p;
}

static ssize_t epd_waveform_name_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%s\n", get_waveform_name());
}

static ssize_t epd_waveform_info_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return get_waveform_info(buf, PAGE_SIZE);
}

static ssize_t epd_vcom_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int vcom = 0;
	epdc_pmic_vcom_read(&vcom);
	return sprintf(buf, "%d\n", vcom);
}

static ssize_t epd_vcom_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	long int vcom;

	if (kstrtol(buf, 10, &vcom))
		return -EINVAL;

	epdc_pmic_vcom_set(vcom);
	return count;
}

static ssize_t epd_temperature_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int t = 0;
	epdc_pmic_temperature_read(&t);
	return sprintf(buf, "%d\n", t);
}

static ssize_t epd_temperature_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (strncmp(buf, "ambient", 7) == 0) {
		epdc_pmic_temperature_set(TEMP_AMBIENT);
	} else if (kstrtoul(buf, 10, &value) == 0) {
		epdc_pmic_temperature_set(value);
	} else {
		return -EINVAL;
	}
	return count;
}

static ssize_t epd_a2ratio_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", get_a2_ratio());
}

static ssize_t epd_a2ratio_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	long value;

	if (kstrtol(buf, 10, &value) == 0) {
		set_a2_ratio(value);
	} else {
		return -EINVAL;
	}
	return count;
}

static ssize_t epd_glxmode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", get_glx_mode());
}

static ssize_t epd_glxmode_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (get_glx_mode() < 0) return -EINVAL; // not supported

	if (kstrtoul(buf, 10, &value) == 0) {
		set_glx_mode(value);
	} else {
		return -EINVAL;
	}
	return count;
}
static ssize_t epd_update_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf,
		"Use: echo X Y W H TYPE >update\n"
	);
}

static ssize_t epd_update_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	int xres, yres;
	long x, y, w, h, wfmode;

	const char *p = buf;
	read_next_value(&p, &x, 0, 0);
	read_next_value(&p, &y, 0, 0);
	read_next_value(&p, &w, 0, 0);
	read_next_value(&p, &h, 0, 0);
	read_next_value(&p, &wfmode, 0, 0x4);

	fb_get_screen_size(&xres, &yres);

	if (x < 0 || y < 0 || w < 1 || h < 1 || x+w > xres || y+h > yres) return -EINVAL;

	disp_send_update(x, y, w, h, wfmode);
	return count;
}

static ssize_t epd_fill_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf,
		"Use: echo X Y W H COLOR >fill\n"
	);
}

static ssize_t epd_fill_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	int xres, yres;
	long x, y, w, h, color;
	uint8_t *fb_addr;
	const char *p = buf;

	fb_get_address_info(&fb_addr, &xres, &yres);

	read_next_value(&p, &x, 0, 0);
	read_next_value(&p, &y, 0, 0);
	read_next_value(&p, &w, 0, 0);
	read_next_value(&p, &h, 0, 0);
	read_next_value(&p, &color, 0, 15);
	color *= 0x11;

	if (x < 0 || y < 0 || w < 1 || h < 1 || x+w > xres || y+h > yres) return -EINVAL;

	while (h-- > 0) {
		memset(fb_addr + y * xres + x, color, w);
		y++;
	}
	return count;
}

static ssize_t epd_override_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%x\n", epdc_override_mode);
}

static ssize_t epd_override_mode_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	long int v;

	if (kstrtol(buf, 16, &v))
		return -EINVAL;

	epdc_override_mode = v;
	return count;
}

static ssize_t pmic_type_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "%s\n", epdc_pmic_type());
}

static ssize_t epd_sync_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	disp_sync();
	return count;
}

static ssize_t epd_logo_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	long int type;

	if (kstrtol(buf, 10, &type))
		return -EINVAL;

	epdc_bootlogo(type);
	return count;
}

static ssize_t epd_regdump_show(struct device *dev, struct device_attribute *attr, char *buf)
{
        return  scnprintf(buf, PAGE_SIZE, "How to use: echo {d|t|e|g|c} offset[=value] >regdump\n");
}

static ssize_t epd_regdump_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
        uintptr_t addr=0;
        unsigned long offset=0, value=0;
        int i;
        const char *p;

        switch (buf[0]) {
                case 'd':
                        addr = epd_regbase_de;
                        break;
                case 't':
                        addr = epd_regbase_lcd;
                        break;
                case 'e':
                        addr = epd_regbase_eink;
                        break;
                case 'g':
                        addr = epd_regbase_gpio;
                        break;
                case 'c':
                        addr = epd_regbase_ccu;
                        break;
                default:
                        return -EINVAL;
        }
        if (kstrtoul(buf+2, 16, &offset)) offset = 0;
        p = buf+2;
        while (*p && *p != '=') p++;
        if (*p == '=') {
                if (kstrtoul(p+2, 16, &value)) return -EINVAL;
                *((volatile uint32_t *)(addr+offset)) = value;
                printk("%c %03x %08x\n", (char)buf[0], (uint32_t) offset, (uint32_t) *((volatile uint32_t *)(addr+offset)));
                return count;
        }
	        for (i=0; i<16*16; i+=16) {
                printk("%c %08x:  %08x %08x %08x %08x\n",
                        (char)buf[0],
			(uint32_t) addr+offset+i,
                        (uint32_t) *((volatile uint32_t *)(addr+offset+i+0)),
                        (uint32_t) *((volatile uint32_t *)(addr+offset+i+4)),
                        (uint32_t) *((volatile uint32_t *)(addr+offset+i+8)),
                        (uint32_t) *((volatile uint32_t *)(addr+offset+i+12))
                );
        }
        return count;
}

static ssize_t epd_debuglevel_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", epdc_debuglevel);
}

static ssize_t epd_debuglevel_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value) == 0) {
		epdc_debuglevel = value;
		return count;
	}
	return -EINVAL;
}
static ssize_t epd_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", epdc_enabled);
}

static ssize_t epd_enable_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	epdc_enabled = (buf[0] == '0') ? 0 : 1;
	return count;
}

static ssize_t epd_dump_updates_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", epdc_dump_updates);
}

static ssize_t epd_dump_updates_store(struct device *dev,struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long value;

	if (kstrtoul(buf, 10, &value) == 0) {
		epdc_dump_updates = value;
		return count;
	}
	return -EINVAL;
}

static ssize_t epd_active_updates_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const char u_types[4] = "QCPS";

	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];
	u64 ulist[64];
	ssize_t count = 0;

	int n = eink_get_active_updates(eink_manager, ulist, 64);
	int i;

	for (i=0; i<n; i++) {
		int x = (int)((ulist[i] >> 0) & 4095);
		int y = (int)((ulist[i] >> 11) & 4095);
		int w = (int)((ulist[i] >> 22) & 4095);
		int h = (int)((ulist[i] >> 33) & 4095);
		int wf = (int)((ulist[i] >> 44) & 15);
		int id = (int)((ulist[i] >> 48) & 31);
		int frames_left = (int)((ulist[i] >> 54) & 255);
		int type = (int)((ulist[i] >> 62) & 3);
		if (type == 0 || type == 1) {
			count += snprintf(buf+count, PAGE_SIZE-count, "%c   %4d %4d %4d %4d %s\n",
					type==0 ? 'Q' : 'C',
					x, y, w, h,
					waveform_mode_names[wf]
			);
		} else  {
			count += snprintf(buf+count, PAGE_SIZE-count, "%c%02d %4d %4d %4d %4d %s %d\n",
					type==2 ? 'P' : 'S',
					id,
					x, y, w, h,
					waveform_mode_names[wf],
					frames_left
			);
		}
	}
	return count;
}

static DEVICE_ATTR(vcom, S_IRUGO|S_IWUSR, epd_vcom_show, epd_vcom_store);
static DEVICE_ATTR(waveform_name, S_IRUGO, epd_waveform_name_show, NULL);
static DEVICE_ATTR(waveform_info, S_IRUGO, epd_waveform_info_show, NULL);
static DEVICE_ATTR(glxmode, S_IRUGO|S_IWUSR, epd_glxmode_show, epd_glxmode_store);
static DEVICE_ATTR(temperature, S_IRUGO|S_IWUSR, epd_temperature_show, epd_temperature_store);
static DEVICE_ATTR(a2ratio, S_IRUGO|S_IWUSR, epd_a2ratio_show, epd_a2ratio_store);
static DEVICE_ATTR(update, S_IRUGO|S_IWUSR, epd_update_show, epd_update_store);
static DEVICE_ATTR(fill, S_IRUGO|S_IWUSR, epd_fill_show, epd_fill_store);
static DEVICE_ATTR(override_mode, S_IRUGO|S_IWUSR, epd_override_mode_show, epd_override_mode_store);
static DEVICE_ATTR(pmic_type, S_IRUGO, pmic_type_show, NULL);
static DEVICE_ATTR(sync, S_IWUSR, NULL, epd_sync_store);
static DEVICE_ATTR(logo, S_IWUSR, NULL, epd_logo_store);
static DEVICE_ATTR(regdump, 0644, epd_regdump_show, epd_regdump_store);
static DEVICE_ATTR(debuglevel, S_IRUGO|S_IWUSR, epd_debuglevel_show, epd_debuglevel_store);
static DEVICE_ATTR(enable, S_IRUGO|S_IWUSR, epd_enable_show, epd_enable_store);
static DEVICE_ATTR(active_updates, S_IRUGO, epd_active_updates_show, NULL);
static DEVICE_ATTR(dump_updates, S_IRUGO|S_IWUSR, epd_dump_updates_show, epd_dump_updates_store);

static struct attribute *epd_attrs[] =
{
	&dev_attr_vcom.attr,
	&dev_attr_waveform_name.attr,
	&dev_attr_waveform_info.attr,
	&dev_attr_temperature.attr,
	&dev_attr_a2ratio.attr,
	&dev_attr_glxmode.attr,
	&dev_attr_update.attr,
	&dev_attr_fill.attr,
	&dev_attr_override_mode.attr,
	&dev_attr_pmic_type.attr,
	&dev_attr_sync.attr,
	&dev_attr_logo.attr,
	&dev_attr_regdump.attr,
	&dev_attr_debuglevel.attr,
	&dev_attr_enable.attr,
	&dev_attr_active_updates.attr,
	&dev_attr_dump_updates.attr,
	NULL
};

static struct attribute_group epd_sysfs_group = { .attrs = epd_attrs };

int disp_sysfs_init(void)
{
	epd_kobj = kobject_create_and_add("epd", NULL) ;
	if (epd_kobj == NULL) {
		ERR("%s: subsystem_register failed\n", __func__);
		return -ENOMEM;
	}

	if (sysfs_create_group(epd_kobj, &epd_sysfs_group)) {
		ERR("%s: sysfs_create_file failed\n", __func__);
	}

	return 0;
}

void disp_sysfs_deinit(void)
{
	sysfs_remove_group(epd_kobj, &epd_sysfs_group);
	kobject_del(epd_kobj);
}	

