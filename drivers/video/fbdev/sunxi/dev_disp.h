/*
 * Allwinner SoCs display driver.
 *
 * Copyright (C) 2016 Allwinner.
 *
 * This file is licensed under the terms of the GNU General Public
 * License version 2.  This program is licensed "as is" without any
 * warranty of any kind, whether express or implied.
 */

#ifndef __DEV_DISP_H__
#define __DEV_DISP_H__

//#include "dev_disp_debugfs.h"
#include "bsp_display.h"
#include "disp_display.h"
#include "disp_manager.h"
#ifdef CONFIG_HAS_EARLYSUSPEND
#include <linux/earlysuspend.h>
#endif

#ifdef CONFIG_ION_SUNXI
//#include "../../../../../staging/android/ion/ion.h"
#include <linux/ion_sunxi.h>	//for import global variable "sunxi_ion_client_create"
#include <linux/dma-mapping.h>	//just include"PAGE_SIZE" macro
#define FB_RESERVED_MEM
#endif

#include "memory.h"

enum disp_standby_flags {
	DISPLAY_NORMAL = 0,
	DISPLAY_LIGHT_SLEEP = 1,
	DISPLAY_DEEP_SLEEP = 2,
	DISPLAY_BLANK = 4,
};

struct info_mm {
	void *info_base;	/* Virtual address */
	uintptr_t mem_start;	/* Start of frame buffer mem */
	/* (physical address) */
	u32 mem_len;		/* Length of frame buffer mem */
};

struct proc_list {
	void (*proc)(u32 screen_id);
	struct list_head list;
};

struct disp_init_para {
	bool b_init;
	enum disp_init_mode disp_mode;

	/* for screen0/1/2 */
	enum disp_output_type output_type[1];
	unsigned int output_mode[1];
	enum disp_csc_type      output_format[1];
	enum disp_data_bits     output_bits[1];
	enum disp_eotf          output_eotf[1];
	enum disp_color_space   output_cs[1];
	enum disp_dvi_hdmi	    output_dvi_hdmi[1];
	enum disp_color_range	output_range[1];
	enum disp_scan_info		output_scan[1];
	unsigned int			output_aspect_ratio[1];
	bool using_device_config[1];
	unsigned int            reserve1;
	unsigned int            reserve2;

	/* for fb0/1/2 */
	unsigned int buffer_num[1];
	enum disp_pixel_format format[1];
	unsigned int fb_width[1];
	unsigned int fb_height[1];

	unsigned int chn_cfg_mode;
};

struct disp_drv_info {
	struct device *dev;
	uintptr_t reg_base[DISP_MOD_NUM];
	u32 irq_no[DISP_MOD_NUM];
	struct clk *mclk[DISP_MOD_NUM];

	struct disp_init_para disp_init;
	struct disp_manager *mgr[1];
	struct disp_eink_manager *eink_manager[1];
	struct proc_list sync_proc_list;
	struct proc_list sync_finish_proc_list;
	struct mutex mlock;
	struct work_struct resume_work[1];
	//struct work_struct start_work;

	u32 exit_mode;		/* 0:clean all  1:disable interrupt */
	bool b_lcd_enabled[1];
	bool inited;		/* indicate driver if init */
	struct disp_bsp_init_para para;
#if defined(CONFIG_ION_SUNXI) && defined(DISP_ION_MEM)
	struct disp_ion_mgr ion_mgr;
#endif

};

struct sunxi_disp_mod {
	enum disp_mod_id id;
	char name[32];
};

struct __fb_addr_para {
	uintptr_t fb_paddr;
	int fb_size;
};

extern struct mutex indexcalc_mutex;

extern uintptr_t epd_regbase_de, epd_regbase_lcd, epd_regbase_eink, epd_regbase_gpio, epd_regbase_ccu;
extern uint32_t epd_irqno_lcd, epd_irqno_de, epd_irqno_eink;
extern struct clk *epd_clk_de, *epd_clk_extra, *epd_clk_lcd, *epd_clk_eink, *epd_clk_edma;

int disp_open(struct inode *inode, struct file *file);
int disp_release(struct inode *inode, struct file *file);
int disp_mmap(struct file *file, struct vm_area_struct *vma);
long disp_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

int disp_suspend(struct device *dev);
int disp_resume(struct device *dev);

extern s32 composer_init(struct disp_drv_info *psg_disp_drv);
extern unsigned int composer_dump(char *buf);
extern s32 disp_tv_register(struct disp_tv_func *func);
s32 disp_set_edp_func(struct disp_tv_func *func);

extern struct disp_drv_info g_disp_drv;

extern int sunxi_disp_get_source_ops(struct sunxi_disp_source_ops *src_ops);
extern s32 disp_lcd_open(u32 sel);
extern s32 disp_lcd_close(u32 sel);
extern s32 fb_init(struct platform_device *pdev);
void fb_get_address_info(uint8_t **vaddr, int *pw, int *ph);
void fb_get_screen_size(int *px, int *py);
extern s32 fb_exit(void);
extern int lcd_init(void);

s32 disp_set_hdmi_func(struct disp_device_func *func);
s32 disp_set_vdpo_func(struct disp_tv_func *func);
s32 sunxi_get_fb_addr_para(struct __fb_addr_para *fb_addr_para);
unsigned int disp_boot_para_parse(const char *name);
const char *disp_boot_para_parse_str(const char *name);
int disp_get_parameter_for_cmdlind(char *cmdline, char *name, char *value);
extern s32 bsp_disp_shadow_protect(u32 disp, bool protect);
extern int disp_attr_node_init(void);

int disp_send_update(int x, int y, int w, int h, int wf_mode);
void disp_sync(void);

#if defined(SUPPORT_VDPO)
extern s32 disp_vdpo_set_config(struct disp_device *p_vdpo,
			 struct disp_vdpo_config *p_cfg);
#endif /*endif SUPPORT_VDPO */

#if defined(CONFIG_SUNXI_IOMMU)
#define DE_MASTOR_ID 0
extern void sunxi_enable_device_iommu(unsigned int mastor_id, bool flag);
#endif

#endif
