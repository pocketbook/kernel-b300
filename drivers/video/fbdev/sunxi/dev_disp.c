/*
 * Allwinner SoCs display driver.
 *
 * Copyright (C) 2016 Allwinner.
 *
 * This file is licensed under the terms of the GNU General Public
 * License version 2.  This program is licensed "as is" without any
 * warranty of any kind, whether express or implied.
 */

#include "dev_disp.h"
#include <linux/pm_runtime.h>
#if defined(CONFIG_DEVFREQ_DRAM_FREQ_WITH_SOFT_NOTIFY)
#include <linux/sunxi_dramfreq.h>
#endif
#include "bootlogo.h"

#define DISP_MEM_NUM 10
struct disp_drv_info g_disp_drv;

static u32 suspend_output_type[4] = {0};
/*
 * 0:normal;
 * suspend_status&1 != 0:in early_suspend;
 * suspend_status&2 != 0:in suspend;
 */
static u32 suspend_status;
/* 0:after early suspend; 1:after suspend; 2:after resume;3:after late resume */
static u32 suspend_prestep = 3;
static u32 power_status_init;

static struct cdev *my_cdev;
static dev_t devid;
static struct class *disp_class;
static struct device *display_dev;

static bool g_pm_runtime_enable;

static int g_disp_w, g_disp_h;

int epdc_enabled = 1;
int epdc_debuglevel = DEFAULT_DEBUGLEVEL;
int epdc_dump_updates = 0;
int last_wait_state = 0;
int epdc_override_mode = 0;

uint32_t epd_disp_minimal=0;
EXPORT_SYMBOL(epd_disp_minimal);

uintptr_t epd_regbase_de=0, epd_regbase_lcd=0, epd_regbase_eink=0, epd_regbase_gpio=0, epd_regbase_ccu=0;
EXPORT_SYMBOL(epd_regbase_de);
EXPORT_SYMBOL(epd_regbase_lcd);
EXPORT_SYMBOL(epd_regbase_eink);
EXPORT_SYMBOL(epd_regbase_gpio);
EXPORT_SYMBOL(epd_regbase_ccu);

uint32_t epd_irqno_lcd=0, epd_irqno_de=0, epd_irqno_eink=0;
EXPORT_SYMBOL(epd_irqno_lcd);
EXPORT_SYMBOL(epd_irqno_de);
EXPORT_SYMBOL(epd_irqno_eink);

struct clk *epd_clk_de=NULL, *epd_clk_extra=NULL, *epd_clk_lcd=NULL, *epd_clk_eink=NULL, *epd_clk_edma=NULL;
EXPORT_SYMBOL(epd_clk_de);
EXPORT_SYMBOL(epd_clk_extra);
EXPORT_SYMBOL(epd_clk_lcd);
EXPORT_SYMBOL(epd_clk_eink);
EXPORT_SYMBOL(epd_clk_edma);

struct disp_layer_config_inner *eink_para = NULL;

static spinlock_t sync_finish_lock;

#ifndef CONFIG_OF
static struct sunxi_disp_mod disp_mod[] = {
	{DISP_MOD_DE, "de"},
	{DISP_MOD_LCD0, "lcd0"},
	{DISP_MOD_DSI0, "dsi0"},
};

static struct resource disp_resource[] = {
};
#endif

unsigned int disp_boot_para_parse(const char *name)
{
	unsigned int value = 0;

	if (of_property_read_u32(g_disp_drv.dev->of_node, name, &value) < 0)
		DBG("of_property_read disp.%s fail\n", name);

	DBG("%s:0x%x\n", name, value);
	return value;
}
EXPORT_SYMBOL(disp_boot_para_parse);

unsigned int disp_boot_para_parse_array(const char *name, unsigned int *value,
							  unsigned int count)
{
	unsigned int ret = 0;

	ret = of_property_read_u32_array(g_disp_drv.dev->of_node, name,
							  value, count);
	if (ret)
		DBG("of_property_read_array disp.%s fail\n", name);

	return ret;
}
EXPORT_SYMBOL(disp_boot_para_parse_array);


const char *disp_boot_para_parse_str(const char *name)
{
	const char *str;

	if (!of_property_read_string(g_disp_drv.dev->of_node, name, &str))
		return str;

	DBG("of_property_read_string disp.%s fail\n", name);

	return NULL;
}
EXPORT_SYMBOL(disp_boot_para_parse_str);

static s32 parser_disp_init_para(const struct device_node *np,
				 struct disp_init_para *init_para)
{
	int value;

	memset(init_para, 0, sizeof(struct disp_init_para));

	if (of_property_read_u32(np, "disp_init_enable", &value) < 0) {
		DBG("of_property_read disp_init.disp_init_enable fail\n");
		return -1;
	}
	init_para->b_init = value;

	if (of_property_read_u32(np, "disp_mode", &value) < 0) {
		DBG("of_property_read disp_init.disp_mode fail\n");
		return -1;
	}
	init_para->disp_mode = value;

	/* screen0 */
	if (of_property_read_u32(np, "screen0_output_type", &value) < 0) {
		DBG("of_property_read disp_init.screen0_output_type fail\n");
		return -1;
	}
	if (value == 0) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_NONE;
	} else if (value == 1) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_LCD;
	} else if (value == 2) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_TV;
	} else if (value == 3) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_HDMI;
	} else if (value == 4) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_VGA;
	} else if (value == 5) {
		init_para->output_type[0] = DISP_OUTPUT_TYPE_VDPO;
	} else {
		WARN("invalid screen0_output_type %d\n",
		      init_para->output_type[0]);
		return -1;
	}

	if (of_property_read_u32(np, "screen0_output_mode", &value) < 0) {
		DBG("of_property_read disp_init.screen0_output_mode fail\n");
		return -1;
	}

	if (init_para->output_type[0] != DISP_OUTPUT_TYPE_NONE &&
		init_para->output_type[0] != DISP_OUTPUT_TYPE_LCD)
		init_para->output_mode[0] = value;

	if (of_property_read_u32(np, "screen0_output_format", &value) < 0) {
		DBG("of_property_read screen0_output_format fail\n");
	} else {
		init_para->output_format[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_bits", &value) < 0) {
		DBG("of_property_read screen0_output_bits fail\n");
	} else {
		init_para->output_bits[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_eotf", &value) < 0) {
		DBG("of_property_read screen0_output_eotf fail\n");
	} else {
		init_para->output_eotf[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_cs", &value) < 0) {
		DBG("of_property_read screen0_output_cs fail\n");
	} else {
		init_para->output_cs[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_dvi_hdmi", &value) < 0) {
		DBG("of_property_read screen0_output_dvi_hdmi fail\n");
	} else {
		init_para->output_dvi_hdmi[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_range", &value) < 0) {
		DBG("of_property_read screen0_output_range fail\n");
	} else {
		init_para->output_range[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_scan", &value) < 0) {
		DBG("of_property_read screen0_output_scan fail\n");
	} else {
		init_para->output_scan[0] = value;
		init_para->using_device_config[0] = true;
	}

	if (of_property_read_u32(np, "screen0_output_aspect_ratio", &value) < 0) {
		DBG("of_property_read screen0_output_aspect_ratio fail\n");
	} else {
		init_para->output_aspect_ratio[0] = value;
		init_para->using_device_config[0] = true;
	}

	/* fb0 */
	init_para->buffer_num[0] = 2;
	if (of_property_read_u32(np, "fb0_buffer_num", &value) == 0)
		init_para->buffer_num[0] = value;

	if (of_property_read_u32(np, "fb0_format", &value) < 0) {
		DBG("of_property_read disp_init.fb0_format fail\n");
		return -1;
	}
	init_para->format[0] = value;

	if (of_property_read_u32(np, "fb0_width", &value) < 0) {
		DBG("of_property_read fb0_width fail\n");
		return -1;
	}
	init_para->fb_width[0] = value;

	if (of_property_read_u32(np, "fb0_height", &value) < 0) {
		DBG("of_property_read fb0_height fail\n");
		return -1;
	}
	init_para->fb_height[0] = value;
	return 0;
}


static void resume_proc(unsigned int disp, struct disp_manager *mgr)
{
	if (!mgr || !mgr->device)
		return;

	if (mgr->device->type == DISP_OUTPUT_TYPE_LCD)
		mgr->device->fake_enable(mgr->device);
}

static void resume_work_0(struct work_struct *work)
{
	resume_proc(0, g_disp_drv.mgr[0]);
}

int disp_device_set_config(struct disp_init_para *init,
					unsigned int screen_id)
{
	struct disp_device_config config;

	memset(&config, 0, sizeof(struct disp_device_config));
	config.type = init->output_type[screen_id];
	config.mode = init->output_mode[screen_id];
	config.format = init->output_format[screen_id];
	config.bits = init->output_bits[screen_id];
	config.eotf = init->output_eotf[screen_id];
	config.cs = init->output_cs[screen_id];
	config.dvi_hdmi = init->output_dvi_hdmi[screen_id];
	config.range = init->output_range[screen_id];
	config.scan = init->output_scan[screen_id];
	config.aspect_ratio = init->output_aspect_ratio[screen_id];
	if (!init->using_device_config)
		return bsp_disp_device_switch(screen_id,
					      config.type,
					      config.mode);
	else
		return bsp_disp_device_set_config(screen_id, &config);
}

/*
static void start_work(struct work_struct *work)
{
	int num_screens;
	int screen_id;
	int count = 0;

	num_screens = de_feat_get_num_screens();
	while ((g_disp_drv.inited == 0) && (count < 5)) {
		count++;
		msleep(20);
	}
	if (count >= 5) WARN("%s, timeout\n", __func__);

	if (g_disp_drv.para.boot_info.sync == 0) {
		for (screen_id = 0; screen_id < num_screens; screen_id++) {
			int disp_mode = g_disp_drv.disp_init.disp_mode;
			int output_type =
			    g_disp_drv.disp_init.output_type[screen_id];
			int output_mode =
			    g_disp_drv.disp_init.output_mode[screen_id];
			int lcd_registered =
			    bsp_disp_get_lcd_registered(screen_id);
			int hdmi_registered = bsp_disp_get_hdmi_registered();

			INF("sel=%d, output_type=%d, lcd_reg=%d,hdmi_reg=%d\n",
			     screen_id, output_type, lcd_registered,
			     hdmi_registered);
			if (((disp_mode == DISP_INIT_MODE_SCREEN0)
			     && (screen_id == 0))
			    || ((disp_mode == DISP_INIT_MODE_SCREEN1)
				&& (screen_id == 1))) {
				if (output_type == DISP_OUTPUT_TYPE_LCD) {
					if (lcd_registered &&
					    bsp_disp_get_output_type(screen_id)
					    != DISP_OUTPUT_TYPE_LCD) {
						bsp_disp_device_switch(screen_id, output_type, output_mode);
						suspend_output_type[screen_id] =
						    output_type;
					}
				} else if (output_type
				    == DISP_OUTPUT_TYPE_HDMI) {
					if (hdmi_registered &&
					    bsp_disp_get_output_type(screen_id)
					    != DISP_OUTPUT_TYPE_HDMI) {
						msleep(600);
						bsp_disp_device_switch(screen_id, output_type, output_mode);
						suspend_output_type[screen_id] =
						    output_type;
					}
				} else {
					bsp_disp_device_switch(screen_id,
							       output_type,
							       output_mode);
					suspend_output_type[screen_id] =
					    output_type;
				}
			}
		}
	} else {
		if ((g_disp_drv.para.boot_info.type == DISP_OUTPUT_TYPE_HDMI)
		    && !bsp_disp_get_hdmi_registered())
			return;
		if (bsp_disp_get_output_type(g_disp_drv.para.boot_info.disp) !=
		    g_disp_drv.para.boot_info.type) {
			bsp_disp_sync_with_hw(&g_disp_drv.para);
			suspend_output_type[g_disp_drv.para.boot_info.disp] =
			    g_disp_drv.para.boot_info.type;
		}
	}
}
*/

static s32 start_process(void)
{
	//flush_work(&g_disp_drv.start_work);
	return 0;
}

static s32 disp_sync_finish_process(u32 screen_id)
{
	struct proc_list *ptr;
	unsigned long flags;

	spin_lock_irqsave(&sync_finish_lock, flags);
	list_for_each_entry(ptr, &g_disp_drv.sync_finish_proc_list.list, list) {
		if (ptr->proc)
			ptr->proc(screen_id);
	}
	spin_unlock_irqrestore(&sync_finish_lock, flags);

	return 0;
}

static s32 disp_init(struct platform_device *pdev)
{
	struct disp_bsp_init_para *para;
	int i, disp, num_screens;
	unsigned int value, value1, value2, output_type, output_mode;
	unsigned int output_format, output_bits, output_eotf, output_cs;

	INF("disp_init\n");

	INIT_WORK(&g_disp_drv.resume_work[0], resume_work_0);

	/* INIT_WORK(&g_disp_drv.resume_work[2], resume_work_2); */
	//INIT_WORK(&g_disp_drv.start_work, start_work);
	INIT_LIST_HEAD(&g_disp_drv.sync_proc_list.list);
	INIT_LIST_HEAD(&g_disp_drv.sync_finish_proc_list.list);
	mutex_init(&g_disp_drv.mlock);
	spin_lock_init(&sync_finish_lock);
	parser_disp_init_para(pdev->dev.of_node, &g_disp_drv.disp_init);
	para = &g_disp_drv.para;

	memset(para, 0, sizeof(struct disp_bsp_init_para));
	for (i = 0; i < DISP_MOD_NUM; i++) {
		para->reg_base[i] = g_disp_drv.reg_base[i];
		para->irq_no[i] = g_disp_drv.irq_no[i];
		para->mclk[i] = g_disp_drv.mclk[i];
		DBG("mod %d, base=0x%lx, irq=%d, mclk=0x%p\n", i, para->reg_base[i], para->irq_no[i], para->mclk[i]);
	}

	para->disp_int_process = disp_sync_finish_process;
	para->vsync_event = NULL; // drv_disp_vsync_event;
	para->start_process = start_process;

	value = disp_boot_para_parse("boot_disp");
	value1 = disp_boot_para_parse("boot_disp1");
	value2 = disp_boot_para_parse("boot_disp2");
	output_type = (value >> 8) & 0xff;
	output_mode = (value) & 0xff;

	output_format = (value1 >> 0) & 0xff;
	output_bits = (value1 >> 8) & 0xff;
	output_cs = (value1 >> 16) & 0xffff;
	output_eotf = (value2 >> 0) & 0xff;

	if (output_type != (int)DISP_OUTPUT_TYPE_NONE) {
		para->boot_info.sync = 1;
		para->boot_info.disp = 0;	/* disp0 */
		para->boot_info.type = output_type;
		para->boot_info.mode = output_mode;
		para->boot_info.format = output_format;
		para->boot_info.bits = output_bits;
		para->boot_info.cs = output_cs;
		para->boot_info.eotf = output_eotf;
	} else {
		output_type = (value >> 24) & 0xff;
		output_mode = (value >> 16) & 0xff;
		if (output_type != (int)DISP_OUTPUT_TYPE_NONE) {
			para->boot_info.sync = 1;
			para->boot_info.disp = 1;	/* disp1 */
			para->boot_info.type = output_type;
			para->boot_info.mode = output_mode;
			para->boot_info.format = output_format;
			para->boot_info.bits = output_bits;
			para->boot_info.cs = output_cs;
			para->boot_info.eotf = output_eotf;
		}
	}

	para->boot_info.dvi_hdmi =
		g_disp_drv.disp_init.output_dvi_hdmi[para->boot_info.disp];
	para->boot_info.range =
		g_disp_drv.disp_init.output_range[para->boot_info.disp];
	para->boot_info.scan =
		g_disp_drv.disp_init.output_scan[para->boot_info.disp];
	para->boot_info.aspect_ratio =
		g_disp_drv.disp_init.output_aspect_ratio[para->boot_info.disp];

	if (para->boot_info.sync == 1) {
		DBG("smooth display screen:%d type:%d", para->boot_info.disp, para->boot_info.type);
		g_disp_drv.disp_init.disp_mode = para->boot_info.disp;
		g_disp_drv.disp_init.output_type[para->boot_info.disp] =
		    output_type;
		g_disp_drv.disp_init.output_mode[para->boot_info.disp] =
								output_mode;
		g_disp_drv.disp_init.output_format[para->boot_info.disp] =
								output_format;
		g_disp_drv.disp_init.output_bits[para->boot_info.disp] =
								output_bits;
		g_disp_drv.disp_init.output_cs[para->boot_info.disp] =
								output_cs;
		g_disp_drv.disp_init.output_eotf[para->boot_info.disp] =
								output_eotf;
	} else {
#if defined(CONFIG_SUNXI_IOMMU)
		sunxi_enable_device_iommu(DE_MASTOR_ID, true);
#endif
	}

	bsp_disp_init(para);

	/*if (bsp_disp_check_device_enabled(para) == 0)
		para->boot_info.sync = 0;
	*/
	num_screens = de_feat_get_num_screens();
	for (disp = 0; disp < num_screens; disp++)
		g_disp_drv.mgr[disp] = disp_get_layer_manager(disp);
	g_disp_drv.eink_manager[0] = disp_get_eink_manager(0);
	lcd_init();
	bsp_disp_open();

	fb_init(pdev);
	g_disp_drv.inited = true;
	start_process();

	epdc_bootlogo(LOGO_NORMAL);

	INF("disp_init finish\n");
	return 0;
}

int sunxi_disp_get_source_ops(struct sunxi_disp_source_ops *src_ops)
{
	memset((void *)src_ops, 0, sizeof(struct sunxi_disp_source_ops));

	src_ops->sunxi_lcd_set_panel_funs = bsp_disp_lcd_set_panel_funs;
	src_ops->sunxi_lcd_delay_ms = disp_delay_ms;
	src_ops->sunxi_lcd_delay_us = disp_delay_us;
	src_ops->sunxi_lcd_power_enable = bsp_disp_lcd_power_enable;
	src_ops->sunxi_lcd_power_disable = bsp_disp_lcd_power_disable;
	src_ops->sunxi_lcd_tcon_enable = bsp_disp_lcd_tcon_enable;
	src_ops->sunxi_lcd_tcon_disable = bsp_disp_lcd_tcon_disable;
	src_ops->sunxi_lcd_pin_cfg = bsp_disp_lcd_pin_cfg;
	src_ops->sunxi_lcd_gpio_set_value = bsp_disp_lcd_gpio_set_value;
	src_ops->sunxi_lcd_gpio_set_direction = bsp_disp_lcd_gpio_set_direction;
	src_ops->sunxi_lcd_cpu_write = tcon0_cpu_wr_16b;
	src_ops->sunxi_lcd_cpu_write_data = tcon0_cpu_wr_16b_data;
	src_ops->sunxi_lcd_cpu_write_index = tcon0_cpu_wr_16b_index;
	src_ops->sunxi_lcd_cpu_set_auto_mode = tcon0_cpu_set_auto_mode;

	return 0;
}

static int disp_probe(struct platform_device *pdev)
{
	static u64 disp_dmamask = DMA_BIT_MASK(32);

	int i;
	int ret;
	int counter = 0;

	INF("disp_probe\n");
	memset(&g_disp_drv, 0, sizeof(struct disp_drv_info));

	g_disp_drv.dev = &pdev->dev;
	pdev->dev.dma_mask = &disp_dmamask;

	/* iomap */
	/* de - [device(tcon-top)] - lcd0/1/2.. - dsi */
	counter = 0;
	epd_regbase_de = g_disp_drv.reg_base[DISP_MOD_DE] =
	    (uintptr_t __force) of_iomap(pdev->dev.of_node, counter);
	if (!g_disp_drv.reg_base[DISP_MOD_DE]) {
		dev_err(&pdev->dev, "unable to map de registers\n");
		ret = -EINVAL;
		goto err_iomap;
	}
	counter++;

#if defined(HAVE_DEVICE_COMMON_MODULE)
	// 1
	g_disp_drv.reg_base[DISP_MOD_DEVICE] =
	    (uintptr_t __force) of_iomap(pdev->dev.of_node, counter);
	if (!g_disp_drv.reg_base[DISP_MOD_DEVICE]) {
		dev_err(&pdev->dev,
			"unable to map device common module registers\n");
		ret = -EINVAL;
		goto err_iomap;
	}
	counter++;
#endif
	// 2
	for (i = 0; i < DISP_DEVICE_NUM; i++) {
		epd_regbase_lcd = g_disp_drv.reg_base[DISP_MOD_LCD0 + i] =
		    (uintptr_t __force) of_iomap(pdev->dev.of_node, counter);
		if (!g_disp_drv.reg_base[DISP_MOD_LCD0 + i]) {
			dev_err(&pdev->dev,
				"unable to map timing controller %d registers\n",
				i);
			ret = -EINVAL;
			goto err_iomap;
		}
		counter++;
	}

#if defined(SUPPORT_DSI)
	// 3
	for (i = 0; i < DEVICE_DSI_NUM; ++i) {
		g_disp_drv.reg_base[DISP_MOD_DSI0 + i] = (uintptr_t __force)
			of_iomap(pdev->dev.of_node, counter);
		if (!g_disp_drv.reg_base[DISP_MOD_DSI0 + i]) {
			dev_err(&pdev->dev, "unable to map dsi registers\n");
			ret = -EINVAL;
			goto err_iomap;
		}
		counter++;
	}
#endif

	// 4
	epd_regbase_eink = g_disp_drv.reg_base[DISP_MOD_EINK] =
		   (uintptr_t __force)of_iomap(pdev->dev.of_node, counter);
	if (!g_disp_drv.reg_base[DISP_MOD_EINK]) {
		dev_err(&pdev->dev, "unable to map eink registers\n");
		ret = -EINVAL;
		goto err_iomap;
	}
	counter++;

        epd_regbase_gpio =
                   (uintptr_t __force)of_iomap(pdev->dev.of_node, counter);
        if (! epd_regbase_gpio) {
                ERR("unable to map gpio registers\n");
                ret = -EINVAL;
                goto err_iomap;
        }
        counter++;

        epd_regbase_ccu =
                   (uintptr_t __force)of_iomap(pdev->dev.of_node, counter);
        if (! epd_regbase_ccu) {
                ERR("unable to map ccu registers\n");
                ret = -EINVAL;
                goto err_iomap;
        }
        counter++;


	/* parse and map irq */
	/* lcd0/1/2.. - dsi */
	counter = 0;
	for (i = 0; i < DISP_DEVICE_NUM; i++) {
		g_disp_drv.irq_no[DISP_MOD_LCD0 + i] =
		    irq_of_parse_and_map(pdev->dev.of_node, counter);
		if (!g_disp_drv.irq_no[DISP_MOD_LCD0 + i])
			dev_err(&pdev->dev,
				"get irq %d fail for timing controller%d\n",
				counter, i);

		counter++;
	}
#if defined(SUPPORT_DSI)
	for (i = 0; i < DEVICE_DSI_NUM; ++i) {
		g_disp_drv.irq_no[DISP_MOD_DSI0 + i] = irq_of_parse_and_map(
						 pdev->dev.of_node, counter);
		if (!g_disp_drv.irq_no[DISP_MOD_DSI0 + i])
			dev_err(&pdev->dev,
				"irq_of_parse_and_map irq %d fail for dsi\n",
				i);
		counter++;
	}
#endif

#if defined(SUPPORT_VDPO)
	g_disp_drv.irq_no[DISP_MOD_VDPO] =
	    irq_of_parse_and_map(pdev->dev.of_node, counter);
	if (!g_disp_drv.irq_no[DISP_MOD_DSI0])
		dev_err(&pdev->dev,
			"irq_of_parse_and_map irq fail for vdpo\n");
	++counter;
#endif /*endif SUPPORT_VDPO */

	g_disp_drv.irq_no[DISP_MOD_DE] =
	    irq_of_parse_and_map(pdev->dev.of_node, counter);
	if (!g_disp_drv.irq_no[DISP_MOD_DE])
		dev_err(&pdev->dev,
			"irq_of_parse_and_map de irq %d fail for de\n", i);
	counter++;

	g_disp_drv.irq_no[DISP_MOD_EINK] =
	    irq_of_parse_and_map(pdev->dev.of_node, counter);
	if (!g_disp_drv.irq_no[DISP_MOD_EINK])
		dev_err(&pdev->dev,
			"irq_of_parse_and_map eink irq %d fail for ee\n", i);
	counter++;

	/* get clk */
	/* de - [device(tcon-top)] - lcd0/1/2.. - lvds - dsi */
	counter = 0;
	g_disp_drv.mclk[DISP_MOD_DE] = of_clk_get(pdev->dev.of_node, counter);
	if (IS_ERR(g_disp_drv.mclk[DISP_MOD_DE]))
		dev_err(&pdev->dev, "fail to get clk for de\n");
	counter++;

#if defined(HAVE_DEVICE_COMMON_MODULE)
	g_disp_drv.mclk[DISP_MOD_DEVICE] =
	    of_clk_get(pdev->dev.of_node, counter);
	if (IS_ERR(g_disp_drv.mclk[DISP_MOD_DEVICE]))
		dev_err(&pdev->dev,
			"fail to get clk for device common module\n");
	counter++;
#endif

	for (i = 0; i < DISP_DEVICE_NUM; i++) {
		g_disp_drv.mclk[DISP_MOD_LCD0 + i] =
		    of_clk_get(pdev->dev.of_node, counter);
		if (IS_ERR(g_disp_drv.mclk[DISP_MOD_LCD0 + i]))
			dev_err(&pdev->dev,
				"fail to get clk for timing controller%d\n", i);
		counter++;
	}

#if defined(SUPPORT_LVDS)
	g_disp_drv.mclk[DISP_MOD_LVDS] = of_clk_get(pdev->dev.of_node, counter);
	if (IS_ERR(g_disp_drv.mclk[DISP_MOD_LVDS]))
		dev_err(&pdev->dev, "fail to get clk for lvds\n");
	counter++;
#endif

#if defined(SUPPORT_DSI)
	for (i = 0; i < CLK_DSI_NUM; ++i) {
		g_disp_drv.mclk[DISP_MOD_DSI0 + i] = of_clk_get(
				       pdev->dev.of_node, counter);
		if (IS_ERR(g_disp_drv.mclk[DISP_MOD_DSI0 + i]))
			dev_err(&pdev->dev, "fail to get clk %d for dsi\n", i);
		counter++;
	}

#endif

	g_disp_drv.mclk[DISP_MOD_EINK] = of_clk_get(pdev->dev.of_node, counter);
	if (IS_ERR(g_disp_drv.mclk[DISP_MOD_EINK]))
		dev_err(&pdev->dev, "fail to get clk for eink\n");
	counter++;

	g_disp_drv.mclk[DISP_MOD_EDMA] = of_clk_get(pdev->dev.of_node, counter);
	if (IS_ERR(g_disp_drv.mclk[DISP_MOD_EDMA]))
		dev_err(&pdev->dev, "fail to get clk for edma\n");
	counter++;

	disp_init(pdev);

	power_status_init = 1;
	//device_enable_async_suspend(&pdev->dev);

	INF("disp_probe finish\n");

	return 0;

err_iomap:
	for (i = 0; i < DISP_DEVICE_NUM; i++) {
		if (g_disp_drv.reg_base[i])
			iounmap((char __iomem *)g_disp_drv.reg_base[i]);
	}

	return ret;
}

static int disp_remove(struct platform_device *pdev)
{
	return 0;
}

int disp_suspend(struct device *dev)
{
	u32 screen_id = 0;
	int num_screens;
	struct disp_manager *mgr = NULL;
	struct disp_device *dispdev = NULL;

	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];
	CHECK_PARAM_NOT_NULL(eink_manager);

	INF("disp_suspend\n");

	if (eink_manager->suspend(eink_manager) != 0) return -EBUSY;

	CHECK_PARAM_NOT_NULL(g_disp_drv.dev);

	num_screens = de_feat_get_num_screens();
	if (g_pm_runtime_enable) {

		for (screen_id = 0; screen_id < num_screens;
		     screen_id++) {
			mgr = g_disp_drv.mgr[screen_id];
			if (!mgr || !mgr->device)
				continue;

			dispdev = mgr->device;
			if (suspend_output_type[screen_id] ==
			    DISP_OUTPUT_TYPE_LCD)
				flush_work(&g_disp_drv.
					   resume_work[screen_id]);
			if (suspend_output_type[screen_id] !=
			    DISP_OUTPUT_TYPE_NONE) {
				if (dispdev->is_enabled(dispdev))
					dispdev->disable(dispdev);
			}
		}
	} else {
		for (screen_id = 0; screen_id < num_screens;
		     screen_id++) {
			mgr = g_disp_drv.mgr[screen_id];
			if (!mgr || !mgr->device)
				continue;

			dispdev = mgr->device;
			if (suspend_output_type[screen_id] !=
			    DISP_OUTPUT_TYPE_NONE) {
				if (dispdev->is_enabled(dispdev))
					dispdev->disable(dispdev);
			}
		}
	}

	/*suspend for all display device */
	if (LCD->suspend) LCD->suspend(LCD);

	epdc_pmic_suspend(!suspend_state_partial);

	/* FIXME: hdmi suspend */
	suspend_status |= DISPLAY_DEEP_SLEEP;
	suspend_prestep = 1;
	INF("disp_suspend finish\n");

	return 0;

}

int disp_resume(struct device *dev)
{
	u32 screen_id = 0;
	int num_screens = de_feat_get_num_screens();
	struct disp_manager *mgr = NULL;
	struct disp_device_config config;
	struct disp_eink_manager *eink_manager = NULL;

	INF("disp_resume\n");

	epdc_pmic_resume();

	memset(&config, 0, sizeof(struct disp_device_config));
	if (LCD->resume) LCD->resume(LCD);

	for (screen_id = 0; screen_id < num_screens; screen_id++) {
		mgr = g_disp_drv.mgr[screen_id];
		if (!mgr || !mgr->device)
			continue;

		if (suspend_output_type[screen_id] != DISP_OUTPUT_TYPE_NONE) {
			if (mgr->device->set_static_config &&
					mgr->device->get_static_config) {
				mgr->device->get_static_config(mgr->device,
								&config);

				mgr->device->set_static_config(mgr->device,
								&config);
			}
			mgr->device->enable(mgr->device);
		}
	}

	suspend_status &= (~DISPLAY_DEEP_SLEEP);
	suspend_prestep = 2;

	eink_manager = g_disp_drv.eink_manager[0];
	CHECK_PARAM_NOT_NULL(eink_manager);

	eink_manager->resume(eink_manager);

	INF("disp_resume finish\n");
	return 0;
}

static const struct dev_pm_ops disp_runtime_pm_ops = {
	.suspend = disp_suspend,
	.resume = disp_resume,
};

static void init_layer_config(void)
{
	struct disp_layer_config2 *layer_config;
	int i=0, j, k;

	if (eink_para) return;

	fb_get_screen_size(&g_disp_w, &g_disp_h);
	INF("init_layer_config: %dx%d\n", g_disp_w, g_disp_h);

	layer_config = vmalloc(16 * sizeof(struct disp_layer_config2));
	memset(layer_config, 0, 16 * sizeof(struct disp_layer_config2));

	eink_para = vmalloc(16 * sizeof(struct disp_layer_config_inner));
	memset(eink_para, 0, 16 * sizeof(struct disp_layer_config_inner));

	layer_config[0].enable = 1;
	for (j = 0; j < 4; j++) {
		for (k = 0; k < 4; k++) {
			layer_config[i].channel = j;
			layer_config[i].layer_id = k;
			layer_config[i].info.zorder = i/4;
			layer_config[i].info.alpha_mode = 1; //global alpha
			layer_config[i].info.alpha_value = 0xff;
			layer_config[i].info.mode = LAYER_MODE_BUFFER;
			layer_config[i].info.fb.format = DISP_FORMAT_8BIT_GRAY; //DISP_FORMAT_ARGB_8888;
			layer_config[i].info.fb.crop.x = ((long long)0) << 32;
			layer_config[i].info.fb.crop.y = ((long long)0) << 32;
			layer_config[i].info.fb.crop.width = ((long long)g_disp_w) << 32;
			layer_config[i].info.fb.crop.height = ((long long)g_disp_h) << 32;
			layer_config[i].info.fb.align[0]= 2;
			layer_config[i].info.fb.align[1]= 2;
			layer_config[i].info.fb.align[2]= 2;
			layer_config[i].info.screen_win.x = 0;
			layer_config[i].info.screen_win.y = 0;

			layer_config[i].info.fb.flags = DISP_BF_NORMAL;
			layer_config[i].info.fb.scan = DISP_SCAN_PROGRESSIVE;
			layer_config[i].info.fb.size[0].width = g_disp_w;
			layer_config[i].info.fb.size[0].height = g_disp_h;
			layer_config[i].info.fb.size[1].width = g_disp_w;
			layer_config[i].info.fb.size[1].height = g_disp_h;
			layer_config[i].info.fb.size[2].width = g_disp_w;
			layer_config[i].info.fb.size[2].height = g_disp_h;
			layer_config[i].info.fb.color_space = DISP_BT601;

			layer_config[i].info.screen_win.height = g_disp_h;
			layer_config[i].info.screen_win.width = g_disp_w;

			i++;
		}
	}

	for (i = 0; i < 16; i++)
		__disp_config2_transfer2inner(&eink_para[i], &layer_config[i]);

	vfree(layer_config);

}

static void dump_update(struct area_info *area, int mode)
{
	#define BMHSIZE (14+40+4*256)
	#define U2(v) ((v)&0xff),(((v)>>8)&0xff)
	#define U4(v) ((v)&0xff),(((v)>>8)&0xff),(((v)>>16)&0xff),(((v)>>24)&0xff)

	static uint8_t bmheader[BMHSIZE] = {
		'B','M',U4(0),U4(0),U4(BMHSIZE),U4(40),U4(0),U4(0),
		U2(1),U2(8),U4(0),U4(0),U4(0),U4(0),U4(256),U4(256)
	};

	uint8_t *vaddr;
	char filename[120];
	struct file *fp;
	mm_segment_t old_fs;
	struct timespec ts;
	loff_t pos = 0;
	int i, y, sw, sh;

	int w = area->x_bottom + 1 - area->x_top;
	int h = area->y_bottom + 1 - area->y_top;
	int scan = (w + 3) & ~3;
	int datasize = scan * h;

	fb_get_address_info(&vaddr, &sw, &sh);
	disp_eink_cache_sync(vaddr + area->y_top * sw, vaddr + (area->y_bottom + 1) * sw);

	get_monotonic_boottime(&ts);
	sprintf(filename, "/tmp/%04d.%03d_%d_%d.%d_%d.%d_%x%s.bmp",
		(int)ts.tv_sec, (int)ts.tv_nsec / 1000000,
		current->pid,
		area->x_top, area->y_top, w, h,
		mode,
		last_wait_state ? "W" : ""
	);
	last_wait_state = 0;
	fp = filp_open(filename, O_WRONLY|O_CREAT, 0644);
	if(IS_ERR(fp)) return;

	old_fs = get_fs();
	set_fs(KERNEL_DS);

	*((uint16_t *)(bmheader+0x2)) = BMHSIZE + datasize; 
	*((uint16_t *)(bmheader+0x12)) = w; 
	*((uint16_t *)(bmheader+0x16)) = h; 
	for (i=0; i<256; i++) {
		*(bmheader + 14 + 40 + i*4 + 0) = i;
		*(bmheader + 14 + 40 + i*4 + 1) = i;
		*(bmheader + 14 + 40 + i*4 + 2) = i;
	}
	vfs_write(fp, bmheader, BMHSIZE, &pos);
	for (y=area->y_bottom; y>=(int)area->y_top; y--) {
		uint8_t *p = vaddr + y * sw + area->x_top;
		vfs_write(fp, p, scan, &pos);
	}
	filp_close(fp, NULL);
	set_fs(old_fs);
}

static char *mode_name(int mode)
{
	switch (mode & 0xff) {
		case EINK_INIT_MODE:  return "INIT";
		case EINK_DU_MODE:    return "DU";
		case EINK_GC16_MODE:  return "GC16";
		case EINK_GC4_MODE:   return "GC4";
		case EINK_A2_MODE:    return "A2";
		case EINK_A2IN_MODE:  return "A2IN";
		case EINK_GL16_MODE:  return "GL16";
		case EINK_GLR16_MODE: return "GLR16";
		case EINK_GLN16_MODE: return "GLN16";
		case EINK_GU16_MODE:  return "GU16";
		case EINK_CLEAR_MODE: return "GC16+";
		case EINK_GC4L_MODE:  return "GU4";
		case EINK_GCC16_MODE: return "GCC16";
		case EINK_GUC16_MODE: return "GCC16L";
		default:              return "AUTO";
	}
}

int disp_send_update(int x, int y, int w, int h, int wf_mode)
{
	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];
	struct area_info area;

	CHECK_PARAM_NOT_NULL(eink_manager);

	INF("SEND_UPDATE %d,%d,%d,%d [%x %s]\n", x, y, w, h, wf_mode, mode_name(wf_mode));

	init_layer_config();

	area.x_top = x;
	area.y_top = y;
	area.x_bottom = x + w - 1;
	area.y_bottom = y + h - 1;

	if (epdc_dump_updates) dump_update(&area, wf_mode);
	eink_manager->eink_update(eink_manager, &eink_para[0], 1, wf_mode, area, 0);
	return 0;
}

void disp_sync(void)
{
	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];
	eink_manager->eink_wait_for_complete(eink_manager);
	last_wait_state = 1;
}

int disp_is_busy(void)
{
	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];
	return eink_manager->eink_is_busy(eink_manager);
}

long disp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	unsigned long ubuffer[4] = { 0 };
	s32 ret = 0;
	struct disp_eink_manager *eink_manager = g_disp_drv.eink_manager[0];

	if (!eink_manager) return -ENODEV;

	if (!epdc_enabled) return 0;

	if (DISPLAY_DEEP_SLEEP & suspend_status) {
		WARN("ioctl:%x fail when in suspend!\n", cmd);
		return -1;
	}

	switch (cmd) {

	case DISP_EINK_UPDATE2:
		{
			struct eink_config eink_cfg;

			init_layer_config();

			if (copy_from_user((void *)ubuffer, (void __user *)arg, 4 * sizeof(unsigned long))) {
				ERR("copy_from_user fail (karg)\n");
				return -EFAULT;
			}
			if (copy_from_user(&eink_cfg, (void __user *)ubuffer[0], sizeof(struct eink_config))) {
				ERR("copy_from_user fail (eink_config)\n");
				return -EFAULT;
			}

			INF("EPDC:UPDATE %d,%d,%d,%d [%x %s]\n",
				eink_cfg.area.x_top, eink_cfg.area.y_top,
				eink_cfg.area.x_bottom+1-eink_cfg.area.x_top, eink_cfg.area.y_bottom+1-eink_cfg.area.y_top,
				eink_cfg.upd_mode, mode_name(eink_cfg.upd_mode)
			);

			if (IS_AUTO_MODE(eink_cfg.upd_mode) && get_glx_mode() == 1) {
				INF("UPDATE2 glxmode 1: using GLR16\n");
				eink_cfg.upd_mode = EINK_GLR16_MODE;
			} else if (IS_AUTO_MODE(eink_cfg.upd_mode) && get_glx_mode() == 2) {
				INF("UPDATE2 glxmode 2: using GLN16\n");
				eink_cfg.upd_mode = EINK_GLN16_MODE;
			} else if (IS_AUTO_MODE(eink_cfg.upd_mode)) {
				INF("UPDATE2 using GU16\n");
				eink_cfg.upd_mode = EINK_GU16_MODE | 0x400;
			}
			if (eink_cfg.area.x_top > eink_cfg.area.x_bottom) return -EINVAL;
			if (eink_cfg.area.y_top > eink_cfg.area.y_bottom) return -EINVAL;
			if (eink_cfg.area.x_top >= g_disp_w) eink_cfg.area.x_top = g_disp_w - 1;
			if (eink_cfg.area.y_top >= g_disp_h) eink_cfg.area.y_top = g_disp_h - 1;
			if (eink_cfg.area.x_bottom >= g_disp_w) eink_cfg.area.x_bottom = g_disp_w - 1;
			if (eink_cfg.area.y_bottom >= g_disp_h) eink_cfg.area.y_bottom = g_disp_h - 1;
			if (eink_cfg.area.x_top == eink_cfg.area.x_bottom) return 0;
			if (eink_cfg.area.y_top == eink_cfg.area.y_bottom) return 0;

			if (epdc_dump_updates) dump_update(&eink_cfg.area, eink_cfg.upd_mode);
			ret = eink_manager->eink_update(eink_manager, &eink_para[0], 1, eink_cfg.upd_mode, eink_cfg.area, eink_cfg.is_HandWrite);
			break;
		}
	case DISP_EINK_SYNC:
		{
			INF("EPDC:SYNC\n");
			disp_sync();
			break;
		}
	case DISP_EINK_STATE:
		{
			int *userp = (int __user *) arg;
			int v = disp_is_busy();
			put_user(v, userp);
			break;
		}
	case DISP_EINK_GET_ACTIVE_UPDATES:
		{
			uint64_t ulist[32];
			int *userp = (int __user *) arg;
			ret = eink_get_active_updates(eink_manager, ulist, 32);
			if (copy_to_user(userp, ulist, sizeof(ulist))) {
				return -EFAULT;
			}
			break;
		}
	case DISP_EINK_HELLO:
		{
			char tmpbuf[128];
			int ii;
			for (ii=0; ii<sizeof(tmpbuf); ii++) {
				if (get_user(tmpbuf[ii], (char __user *)((char *)arg + ii))) return -EFAULT;
				if (tmpbuf[ii] == 0) break;
			}
			INF("%s\n", tmpbuf);
			break;
		}
	default:
		ret = -1;	
		break;
	}

	return ret;
}

static const struct file_operations disp_fops = {
	.owner          = THIS_MODULE,
	.unlocked_ioctl = disp_ioctl,
};

static const struct of_device_id sunxi_disp_match[] = {
	{.compatible = "allwinner,sun8iw10p1-disp",},
	{.compatible = "allwinner,sun50i-disp",},
	{.compatible = "allwinner,sunxi-disp",},
	{},
};

static struct platform_driver disp_driver = {
	.probe    = disp_probe,
	.remove   = disp_remove,
	.driver   = {
		  .name           = "disp",
		  .owner          = THIS_MODULE,
		  .pm             = &disp_runtime_pm_ops,
		  .of_match_table = sunxi_disp_match,
	},
};

static int __init disp_module_init(void)
{
	int ret = 0, err;

	INF("disp_module_init\n");

	alloc_chrdev_region(&devid, 0, 1, "disp");
	my_cdev = cdev_alloc();
	cdev_init(my_cdev, &disp_fops);
	my_cdev->owner = THIS_MODULE;
	err = cdev_add(my_cdev, devid, 1);
	if (err) {
		ERR("cdev_add fail\n");
		return -1;
	}

	disp_class = class_create(THIS_MODULE, "disp");
	if (IS_ERR(disp_class)) {
		 ERR("class_create fail\n");
		 return -1;
	}

	display_dev = device_create(disp_class, NULL, devid, NULL, "disp");
	if (ret == 0)
		ret = platform_driver_register(&disp_driver);

	disp_sysfs_init();

	INF("disp_module_init finish\n");

	return ret;
}

static void __exit disp_module_exit(void)
{
}

module_param_named(debuglevel, epdc_debuglevel, int, 0600);

module_init(disp_module_init);
module_exit(disp_module_exit);

MODULE_AUTHOR("tan");
MODULE_DESCRIPTION("display driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:disp");
