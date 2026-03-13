#include "pt_regs.h"
#include "pt_platform.h"
#include <linux/regulator/consumer.h>

#define RESET_ACTIVE_LEVEL 1

int pt_xres(struct pt_core_platform_data *pdata,
		struct device *dev)
{
	int rst_gpio = pdata->rst_gpio;
	int rc = 0;

	gpio_set_value(rst_gpio, !RESET_ACTIVE_LEVEL);
	msleep(50);
	gpio_set_value(rst_gpio, RESET_ACTIVE_LEVEL);
	msleep(100);
	gpio_set_value(rst_gpio, !RESET_ACTIVE_LEVEL);
	msleep(50);
	dev_info(dev,
		"%s: RESET CYTTSP gpio=%d r=%d\n", __func__,
		pdata->rst_gpio, rc);
	return rc;
}

int pt_init(struct pt_core_platform_data *pdata,
		int on, struct device *dev)
{
	int rst_gpio = pdata->rst_gpio;
	int irq_gpio = pdata->irq_gpio;
	int rc = 0;

	if (on) {
		rc = gpio_request(rst_gpio, NULL);
		if (rc < 0) {
			gpio_free(rst_gpio);
			rc = gpio_request(rst_gpio, NULL);
		}
		if (rc < 0) {
			dev_err(dev,
				"%s: Fail request gpio=%d\n", __func__,
				rst_gpio);
		} else {
			rc = gpio_direction_output(rst_gpio, 1);
			if (rc < 0) {
				pr_err("%s: Fail set output gpio=%d\n",
					__func__, rst_gpio);
				gpio_free(rst_gpio);
			} else {
				rc = gpio_request(irq_gpio, NULL);
				if (rc < 0) {
					gpio_free(irq_gpio);
					rc = gpio_request(irq_gpio,
						NULL);
				}
				if (rc < 0) {
					dev_err(dev,
						"%s: Fail request gpio=%d\n",
						__func__, irq_gpio);
					gpio_free(rst_gpio);
				} else {
					gpio_direction_input(irq_gpio);
				}
			}
		}
	} else {
		gpio_free(rst_gpio);
		gpio_free(irq_gpio);
	}

	dev_info(dev, "%s: INIT CYTTSP RST gpio=%d and IRQ gpio=%d r=%d\n",
		__func__, rst_gpio, irq_gpio, rc);
	return rc;
}

static int pt_wakeup(struct pt_core_platform_data *pdata,
		struct device *dev, atomic_t *ignore_irq)
{
	return 0;
}

static int pt_sleep(struct pt_core_platform_data *pdata,
		struct device *dev, atomic_t *ignore_irq)
{
	return 0;
}

int pt_power(struct pt_core_platform_data *pdata,
                int on, struct device *dev, atomic_t *ignore_irq)
{
	printk("PT_POWER: %d\n", on);
}

int pt_power_on(struct pt_core_platform_data *pdata)
{
	printk("PT_POWER_ON\n");
	gpio_direction_output(pdata->rst_gpio, RESET_ACTIVE_LEVEL);
	regulator_enable(pdata->vcc33);
	msleep(100);
	gpio_direction_output(pdata->rst_gpio, !RESET_ACTIVE_LEVEL); // HIGH
	msleep(50);
	return 0;
}

int pt_power_off(struct pt_core_platform_data *pdata)
{
	printk("PT_POWER_OFF\n");
	gpio_set_value_cansleep(pdata->rst_gpio, RESET_ACTIVE_LEVEL);
	regulator_disable(pdata->vcc33);
	return 0;
}

int pt_irq_stat(struct pt_core_platform_data *pdata,
		struct device *dev)
{
	return gpio_get_value(pdata->irq_gpio);
}
