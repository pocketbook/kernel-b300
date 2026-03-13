#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mm.h>
#include <asm/io.h>
#include <linux/proc_fs.h>
#include <linux/slab.h>
#include <linux/regulator/consumer.h>
#include <linux/delay.h>
#include <linux/uaccess.h>

#ifdef DEBUG
#define DBG(msg, ...) do { \
	printk("[%s] "msg"\n",__func__, ## __VA_ARGS__); \
} while (0)
#else
#define DBG(msg, ...) {}
#endif

#define INF(msg, ...) do { \
		printk("[%s] "msg"\n",__func__, ## __VA_ARGS__); \
} while (0)

#define ERR(msg, ...) do { \
		printk("[%s] ERROR "msg"\n",__func__, ## __VA_ARGS__); \
} while (0)


int get_b300_gpadc(void);
int get_b300_lradc(void);

extern int touch_irq_late_detect;

static const struct {
	const char *ver;
	int vmin;
	int vmax;
} PCB_versions[] = {
	{ "1.0", 100, 200 },
	{ "1.1", 250, 350 },
	{ "1.2", 400, 500 },
	{ "1.3", 550, 650 },
	{ "1.4", 700, 800 },
	{ "1.5", 850, 950 },
	{ "1.6", 1000, 1100 },
	{ "1.7", 1150, 1250 },
	{ "1.8", 1300, 1400 },
	{ "1.9", 1450, 1550 },
	{ "2.0", 1600, 1700 },
	{ "2.1", 1750, 1800 },
	{ NULL }
};

static const struct {
	const char *mfg;
	int vmin;
	int vmax;
} Battery_IDs[] = {
	{ "0", 0, 100 },
	{ "1", 150, 250 },
	{ "2", 350, 450 },
	{ "3", 550, 650 },
	{ "4", 750, 850 },
	{ "5", 950, 1050 },
	{ "6", 1150, 1250 },
	{ "7", 1300, 1350 }, //no battery
	{ NULL }
};

/*
 * Detects PCB version by GPADC value
 */
const char *GetPCBVersion(void)
{
	const char *ret = "unknown";
	int v = get_b300_gpadc() / 1000;
	int i;
	pr_debug("gpadc voltage = %d\n", v);
	for (i=0; PCB_versions[i].ver; i++) {
		if (v >= PCB_versions[i].vmin && v <= PCB_versions[i].vmax) {
			ret = PCB_versions[i].ver;
			break;
		}
	}
	pr_debug("[%s] PCB version = %s\n",__func__,ret);
	return ret;
}
EXPORT_SYMBOL(GetPCBVersion);

/*
 * Detects Battery ID by LRADC value
 */
const char *GetBatteryID(void)
{
	const char *ret = "unknown";
	int v = get_b300_lradc() / 1000;
	int i;
	pr_debug("lradc voltage = %d\n", v);
	for (i=0; Battery_IDs[i].mfg; i++) {
		if (v >= Battery_IDs[i].vmin && v <= Battery_IDs[i].vmax) {
			ret = Battery_IDs[i].mfg;
			break;
		}
	}
	pr_debug("[%s] battery_id = %s\n",__func__,ret);
	return ret;
}
EXPORT_SYMBOL(GetBatteryID);

static ssize_t proc_pcb_read(struct file *filp, char *buf, size_t count, loff_t *offp )
{
	int err;

	const char *ver = GetPCBVersion();
	int len = strlen(ver);

	if ((int)*offp > 0) return 0;
	if (count < len) return 0;
	if (copy_to_user(buf, ver, len))  return -EFAULT;
	*offp = len;
	return len;
}

static ssize_t proc_battery_read(struct file *filp, char *buf, size_t count, loff_t *offp )
{
	int err;

	const char *ver = GetBatteryID();
	int len = strlen(ver);

	if ((int)*offp > 0) return 0;
	if (count < len) return 0;
	if (copy_to_user(buf, ver, len))  return -EFAULT;
	*offp = len;
	return len;
}

static struct file_operations proc_pcb_fops = {
    .read = proc_pcb_read,
};

static struct file_operations proc_battery_fops = {
    .read = proc_battery_read,
};

int pcb_version_init(void)
{
	struct proc_dir_entry *file;

	file = proc_create_data("pcb_version", 0444, NULL, &proc_pcb_fops, NULL);
	if (!file) {
		ERR("could not create /proc/pcb_version\n");
		return -1;
	}
	file = proc_create_data("battery_id", 0444, NULL, &proc_battery_fops, NULL);
	if (!file) {
		ERR("could not create /proc/battery_id\n");
		return -1;
	}

	pr_debug("[%s] registered\n",__func__);
	return 0;
}

late_initcall(pcb_version_init);

/*
 * touch screen power (enable\disable) api
 */
struct hwpower_s {
	struct mutex mut;
	struct proc_dir_entry *file;
	struct file_operations proc_fops;
	void *data_cb; //context
	int (*state)(void *data_cb); //read power state
	int (*enable)(void *data_cb, bool onOff); //set power state
};
static struct hwpower_s *touch;

static ssize_t proc_touch_write(struct file *filp, const char __user * buffer, size_t count, loff_t *pos) {
	char buf[16];
	int current_state = -1;

	struct hwpower_s *d = PDE_DATA(file_inode(filp));

	if (count > sizeof(buf) -1)
		return -EINVAL;

	if (!count)
		return 0;

	if (copy_from_user(buf, buffer, count))
		return -EFAULT;

	buf[count] = '\0';

	mutex_lock(&d->mut);
	if(d->state)
		current_state = (d->state)(d->data_cb);

	switch (buf[0]) {
	case '0':
		if (current_state != 0 && (d->enable))
			(d->enable)(d->data_cb,false);
		touch_irq_late_detect = 0;
		break;
	case '1':
		if (current_state != 1 && (d->enable))
			(d->enable)(d->data_cb,true);
		touch_irq_late_detect = 1;
		break;
	default:
		ERR("wrong input");
		break;
	}
	mutex_unlock(&d->mut);
	return count;
}

static ssize_t proc_touch_read(struct file *filp, char *buf, size_t count, loff_t *offp ) {
	int err;
	int state = -1;
	char tbuf[16];
	int len;

	//exit if buffer is not empty
	if ((int)*offp > 0)
		return 0;

	struct hwpower_s *d = PDE_DATA(file_inode(filp));

	mutex_lock(&d->mut);
	if(d->state)
		state = (d->state)(d->data_cb);

	len = snprintf(tbuf, sizeof(tbuf), "%i\n", state);
	mutex_unlock(&d->mut);

	if (count < len)
		return 0;

	err = copy_to_user(buf, tbuf, len);
	if (err)
		return -EFAULT;

	*offp = len;
	return len;
}

/*
 * register touch screen callbacks set power state and get power state
 * unregister callbacks make call register_keylock_callback(NULL,NULL,NULL)
 */
int register_touchpower_callback(int (*touch_enable_cb)(void *data, bool onOff), int (*touch_state_cb)(void *data), void *touch_context) {
	if (touch == NULL)
		return -ENOENT;

	mutex_lock(&touch->mut);
	touch->data_cb = touch_context;
	touch->enable = touch_enable_cb;
	touch->state = touch_state_cb;
	mutex_unlock(&touch->mut);
	return 0;
}
EXPORT_SYMBOL(register_touchpower_callback);

static int proc_hwpower_init(void) {
	struct proc_dir_entry *dir, *file;

	dir = proc_mkdir("power", NULL);
	if (!dir) {
		ERR("could not create /proc/power");
		return -1;
	}

	touch = kmalloc(sizeof(struct hwpower_s), __GFP_ZERO);
	if (!touch) {
		remove_proc_entry("power",NULL);
		return -2;
	}
	touch->proc_fops.read = proc_touch_read;
	touch->proc_fops.write = proc_touch_write;

	file = proc_create_data("touch", 0666, dir, &(touch->proc_fops), touch);
	if (!file) {
		ERR("could not create /proc/power/touch\n");
		remove_proc_entry("touch",dir);
		remove_proc_entry("power",NULL);
		return -3;
	}

	mutex_init(&(touch->mut));
	touch->file = file;

	return 0;
}

late_initcall(proc_hwpower_init);
