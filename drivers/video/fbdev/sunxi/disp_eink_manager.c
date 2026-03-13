/*
 * Copyright (C) 2015 Allwinnertech, z.q <zengqi@allwinnertech.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */
#include "disp_eink.h"
#include "disp_lcd.h"
#include <linux/prefetch.h>
#include <asm/cacheflush.h>
#include <linux/memory.h>
#include <linux/string.h>
#include <linux/sunxi-sid.h>
#include <linux/freezer.h>
#include "memory.h"
#include <asm/neon.h>
#include <generated/compile.h>

#ifdef SUPPORT_EINK
#include <linux/sched.h>

#ifdef CONFIG_TPS65185_VCOM
#include <linux/ebc.h>
extern int tps65185_vcom_set(int vcom_mv);
#endif


#define MAX_EINK_ENGINE 1

#define START_LOCK_FAIL_MAX_CNT	200
#define REQUST_PIPE_FAIL_MAX_CNT	200
#define INIT_PIPE_FAIL_MAX_CNT		20

static struct delayed_work pix_work;

extern struct index_manager *disp_get_index_manager(unsigned int id);
extern struct format_manager *disp_get_format_manager(unsigned int id);

struct disp_eink_manager *eink_manager;
static u32 image_order;

DEFINE_MUTEX(indexcalc_mutex);
DEFINE_MUTEX(pixprocess_mutex);

static int atoi_float(char *buf)
{
	int num = 0;
	int i = 0;
	int point_pos = -1;
	int pow = 0;

	while (buf[i] != '\0') {

		if (buf[i] >= '0' && buf[i] <= '9')	{
			if ((point_pos < 0) || ((point_pos >= 0) && ((point_pos + 4) > i))) {
				num = num * 10 + (buf[i] - '0');
			} else {
				//drop the left char
				break;
			}
		}

		if (buf[i] == '.') {
			point_pos = i;
		}
		i++;
	}

	//auto *1000
	if ((point_pos >= 0) && ((point_pos + 4) > i)) {
		pow = (point_pos + 4 - i);
		while (pow > 0) {
			num = num * 10;
			pow--;
		}
	}

	if (buf[0] == '-')
		num = num * (-1);

	return num;
}

bool rectangle_is_zero(struct area_info update_area)
{
	if ((update_area.x_bottom == 0) && (update_area.x_top == 0) && (update_area.y_bottom == 0) && (update_area.y_top == 0))
		return true;
	else
		return false;
}
EXPORT_SYMBOL(rectangle_is_zero);

bool is_whole_screen_update(struct eink_panel_info panel_info, struct area_info update_area)
{
	bool ret = false;

	ret = (update_area.x_top == 0) &&
		(update_area.y_top == 0) &&
		(panel_info.width <= (update_area.x_bottom + 1)) &&
		(panel_info.height <= (update_area.y_bottom + 1));

	return ret;
}

struct disp_eink_manager *disp_get_eink_manager(unsigned int disp)
{
	return &eink_manager[disp];
}

int __eink_clk_init(struct disp_eink_manager *manager)
{
	return 0;
}

int __eink_clk_disable(struct disp_eink_manager *manager)
{
	int ret = 0;

	if (manager->eink_clk)
		clk_disable(manager->eink_clk);

	if (manager->edma_clk)
		clk_disable(manager->edma_clk);

	return ret;
}

int __eink_clk_enable(struct disp_eink_manager *manager)
{
	int ret = 0;

	if (manager->eink_clk) {
		ret = clk_prepare_enable(manager->eink_clk);
	}

	if (manager->edma_clk) {
		ret = clk_prepare_enable(manager->edma_clk);
	}

	return ret;
}

static int __eink_get_sys_config(u32 disp, struct eink_panel_info *panel_info)
{
	int  ret;

	struct disp_panel_para info;

	CHECK_PARAM_NOT_NULL(panel_info);

	memset(&info, 0, sizeof(info));
	ret = LCD->get_panel_info(LCD, &info);
	if (ret == 0) {
		memcpy(panel_info, &info.eink_timing, sizeof(*panel_info));
	}

	return ret;
}


static void __print_panel_info(u32 disp, struct eink_panel_info info)
{
	INF("print %d panel info\n", disp);
	INF("width=%d, height=%d, fresh_hz=%d\n",
		info.width, info.height, info.fresh_hz);
	INF("sdck=%d, bit_num=%d, data_len=%d\n",
		info.sdck, info.bit_num, info.data_len);
	INF("lsl=%d, lbl=%d, ldl=%d, lel=%d, gdck_sta=%d, lgonl=%d\n",
		info.lsl, info.lbl, info.ldl, info.lel, info.gdck_sta, info.lgonl);
	INF("fsl=%d, fbl=%d, fdl=%d, fel=%d\n",
		info.fsl, info.fbl, info.fdl, info.fel);
}

static void __eink_get_waveform_path(u32 disp, char *path)
{
	memcpy(path, DEFAULT_WAVEFORM_PATH, strnlen(DEFAULT_WAVEFORM_PATH, MAX_PATH_LEN));
	INF("waveform path=%s\n", path);
}

static void __eink_get_vcom_path(u32 disp, char *path)
{
	memcpy(path, DEFAULT_VCOM_FILE_PATH, strnlen(DEFAULT_VCOM_FILE_PATH, MAX_PATH_LEN));
	INF("vcom path=%s\n", path);
}

static void __eink_get_convert_scale(u32 disp, struct format_manager *mgr)
{
	int  value = 0;
	char primary_key[20];
	int  ret;

	sprintf(primary_key, "lcd%d", disp);

	ret = disp_sys_script_get_item(primary_key, "eink_cvt_scale", &value, 1);
	if (ret != 1) {
		mgr->wb_scale = 1;
		pr_info("get wb_scale fail, set default scale = 0\n");
	} else {
		mgr->wb_scale = value;
		pr_info("%s:wb_scale = %d\n", value);
	}
}
static int __get_vcom_from_file(char *path, int *vcom)
{
	struct file *fp = NULL;
	char vcombuf[64] = {0};
	__s32 file_len = 0;
	__s32 read_len = 0;
	mm_segment_t fs;
	loff_t pos;
	int nVcomVoltage = 0;
	int ret = 0;

	CHECK_PARAM_NOT_NULL(vcom);
	CHECK_PARAM_NOT_NULL(path);

	fp = filp_open(path, O_RDONLY, 0);
	if (IS_ERR(fp)) {
		ERR("VCOM: fail to open %s\n", path);
		return -2;
	}

	//get vcom voltage
	fs = get_fs();
	set_fs(KERNEL_DS);
	pos = 0;
	file_len = fp->f_path.dentry->d_inode->i_size;

	read_len = vfs_read(fp, (char *)vcombuf, file_len, &pos);
	if (read_len != file_len) {
		ERR("read file(%s) error(read=%d byte, file=%d byte)\n", path, read_len, file_len);
		ret = -3;
		goto out;
	}

	nVcomVoltage = atoi_float(vcombuf);
	*vcom = nVcomVoltage;
	DBG("get nVcomVoltage = %d\n", nVcomVoltage);
	ret = 0;

out:
	if (fp) {
		filp_close(fp, NULL);
		set_fs(fs);
	}
	return ret;
}

static int eink_set_vcom_voltage(int vcom)
{
	int ret = -1;
#ifdef CONFIG_TPS65185_VCOM
	ret = tps65185_vcom_set(vcom);		//unit is mv
	if (ret != 0) {
		ERR("%s: set vcom fail, ret=%d\n", __func__, ret);
	}
#else
	//other method
	epdc_pmic_vcom_set(vcom);
	ret = 0;
#endif
	return ret;
}

static int __get_vcom_config_value(struct disp_eink_manager *manager, char *path)
{
	int vcom = 0;
	int ret  = -1;

	ret = __get_vcom_from_file(path, &vcom);
	if (ret != 0) {
		WARN("fail to get vcom from file, use default value\n");
		vcom = DEFAULT_VCOM_VOLTAGE;
	}
	eink_set_vcom_voltage(vcom);
	return ret;
}
static int eink_get_vcom_voltage(int disp)
{
	struct disp_eink_manager *manager;

	manager = disp_get_eink_manager(disp);
	if (manager == NULL) {
		return 0;
	}

	return manager->vcom_voltage;
}

unsigned int g_decode_eframe_cnt;

static irqreturn_t __eink_interrupt_proc(int irq, void *parg)
{
	struct disp_eink_manager *manager = NULL;
	struct index_manager *idx_mgr = NULL;
	struct pipeline_manager *pmgr = NULL;
	unsigned int disp;
	int irq_type = 0;

	manager = (struct disp_eink_manager *)parg;
	if (manager == NULL)
		return DISP_IRQ_RETURN;

	idx_mgr = manager->idx_mgr;
	pmgr = manager->pipeline_mgr;
	if ((idx_mgr == NULL) || (pmgr == NULL))
		return DISP_IRQ_RETURN;

	disp = manager->disp;
	irq_type = disp_al_eink_irq_query(manager->disp);

	switch (irq_type) {
	case 1:	//index calculate finish irq
		DDBG("*IDX IRQ*\n");
		if (idx_mgr->index_irq_hdl)
			idx_mgr->index_irq_hdl(idx_mgr->disp);
		break;
	case 0:	//decode one frame finish irq

		#ifdef SUPPORT_DEC_TIMER
		if (g_decode_eframe_cnt < MAX_TOTAL_FRAME) {
			do_gettimeofday(&pmgr->list.dec_etimer[g_decode_eframe_cnt]);
			g_decode_eframe_cnt++;
		}
		#endif

		//queue_work(pmgr->hi_workqueue, &pmgr->decode_ctrl_work);
		//tasklet_schedule(&pmgr->decode_ctrl_work);

		DDBG("*DEC IRQ*\n");
		if (pmgr->decode_ctrl_func)
			pmgr->decode_ctrl_func(0);
		else
			WARN("decode_ctrl_func is null\n");

		break;
	default:
		WARN("unkown irq type(%d)\n", irq_type);
		break;
	}

	return DISP_IRQ_RETURN;
}

int eink_tcon_irq(struct disp_eink_manager *manager)
{
	struct pipeline_manager *pmgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(pmgr);

	if (pmgr->tcon_vblank_control) pmgr->tcon_vblank_control(pmgr);
	return 0;
}

int eink_line_irq(struct disp_eink_manager *manager)
{
	struct pipeline_manager *pmgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(pmgr);

	if (pmgr->tcon_line_control) pmgr->tcon_line_control(pmgr);
	return 0;
}

static int copy_area_buffer(unsigned char *dest_index_vaddr, unsigned char *src_index_vaddr,
			unsigned int pitch, struct area_info copy_area)
{
	unsigned char *tmp_src_index_vaddr = NULL;
	unsigned char *tmp_dest_index_vaddr = NULL;
	unsigned int h = 0;
	unsigned int size = 0;

	CHECK_PARAM_NOT_NULL(src_index_vaddr);
	CHECK_PARAM_NOT_NULL(dest_index_vaddr);

	DBG("copy_area_buffer %x -> %x [%d.%d ~ %d.%d]\n",
		src_index_vaddr, dest_index_vaddr,
		copy_area.x_top, copy_area.y_top,
		copy_area.x_bottom, copy_area.y_bottom
	);

	size = copy_area.x_bottom - copy_area.x_top + 1;
	for (h = copy_area.y_top; h <= copy_area.y_bottom; h++) {
		tmp_src_index_vaddr = src_index_vaddr + (h * pitch + copy_area.x_top);
		tmp_dest_index_vaddr = dest_index_vaddr + (h * pitch + copy_area.x_top);
		memcpy(tmp_dest_index_vaddr, tmp_src_index_vaddr, size);
	}
	return 0;
}

#define I_TOP_WAVEFORM_INDEX		31 //31
#define I_FULL_WAVEFORM_INDEX	29
enum CARDINAL {
	NORTH = 0,
	SOUTH = 1,
	EAST = 2,
	WEST = 3,
	MAX_CARDINAL_NUM
};

#define ITOP_DETECT_VERSION	3
#define IFULL_DETECT_VERSION	ITOP_DETECT_VERSION
#define SIT					1

static inline bool is_cardinal_neighbors_match_itop_v1(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}

static inline bool is_cardinal_neighbors_match_itop_v2(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}

static inline bool is_cardinal_neighbors_match_itop_v3(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	u16 north_cur_data = *(cardinal_cur_data + NORTH);
	u16 south_cur_data = *(cardinal_cur_data + SOUTH);
	u16 east_cur_data = *(cardinal_cur_data + EAST);
	u16 west_cur_data = *(cardinal_cur_data + WEST);

	u16 north_next_data = *(cardinal_next_data + NORTH);
	u16 south_next_data = *(cardinal_next_data + SOUTH);
	u16 east_next_data = *(cardinal_next_data + EAST);
	u16 west_next_data = *(cardinal_next_data + WEST);

	ret = ((north_next_data == 15) && (south_next_data == 15) && (east_next_data == 15) && (west_next_data == 15)) &&
		((north_cur_data != 15) || (south_cur_data != 15) || (east_cur_data != 15) || (west_cur_data != 15));

	return ret;
}

static inline bool is_cardinal_neighbors_match_itop_v4(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}

static inline bool is_cardinal_neighbors_match_itop(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;

#if (ITOP_DETECT_VERSION == 1)
	ret = is_cardinal_neighbors_match_itop_v1(cardinal_cur_data, cardinal_next_data);
#elif (ITOP_DETECT_VERSION == 2)
	ret = is_cardinal_neighbors_match_itop_v2(cardinal_cur_data, cardinal_next_data);
#elif (ITOP_DETECT_VERSION == 3)
	ret = is_cardinal_neighbors_match_itop_v3(cardinal_cur_data, cardinal_next_data);
#elif (ITOP_DETECT_VERSION == 4)
	ret = is_cardinal_neighbors_match_itop_v4(cardinal_cur_data, cardinal_next_data);
#else
#error "ITOP_DETECT_VERSION is not right"
#endif

	return ret;
}

static inline bool is_cardinal_neighbors_match_ifull_v1(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}

static inline bool is_cardinal_neighbors_match_ifull_v2(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}

static inline bool is_cardinal_neighbors_match_ifull_v3(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	u16 cur_data = 0, next_data = 0;
	u8 i = 0, cnt = 0;

	for (i = 0; i < MAX_CARDINAL_NUM; i++) {
		cur_data = *(cardinal_cur_data + i);
		next_data = *(cardinal_next_data + i);
		if ((cur_data != 15) || (next_data != 15)) {
			cnt++;
			if (cnt >= SIT) {
				ret = true;
				break;
			}
		}
	}
	return ret;
}

static inline bool is_cardinal_neighbors_match_ifull_v4(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;
	return ret;
}


static inline bool is_cardinal_neighbors_match_ifull(u16 *cardinal_cur_data, u16 *cardinal_next_data)
{
	bool ret = false;

#if (IFULL_DETECT_VERSION == 1)
	ret = is_cardinal_neighbors_match_ifull_v1(cardinal_cur_data, cardinal_next_data);
#elif (IFULL_DETECT_VERSION == 2)
	ret = is_cardinal_neighbors_match_ifull_v2(cardinal_cur_data, cardinal_next_data);
#elif (IFULL_DETECT_VERSION == 3)
	ret = is_cardinal_neighbors_match_ifull_v3(cardinal_cur_data, cardinal_next_data);
#elif (IFULL_DETECT_VERSION == 4)
	ret = is_cardinal_neighbors_match_ifull_v4(cardinal_cur_data, cardinal_next_data);
#else
#error "IFULL_DETECT_VERSION is not right"
#endif

	return ret;
}

static inline bool is_need_special_waveform(u16 *cardinal_index_data, u16 *spec_index)
{
	u16 cardinal_cur_data[MAX_CARDINAL_NUM] = {0}, cardinal_next_data[MAX_CARDINAL_NUM] = {0};

	register u16 east_index_data = 0, west_index_data = 0, north_index_data = 0, south_index_data = 0;
	bool ret = false;

	east_index_data = *(cardinal_index_data + EAST);
	cardinal_cur_data[EAST] = (east_index_data & 0x1f) >> 1;
	cardinal_next_data[EAST] =  ((east_index_data & 0x3e0) >> 6);

	west_index_data = *(cardinal_index_data + WEST);
	cardinal_cur_data[WEST] = (west_index_data & 0x1f) >> 1;
	cardinal_next_data[WEST] = ((west_index_data & 0x3e0) >> 6);

	north_index_data = *(cardinal_index_data + NORTH);
	cardinal_cur_data[NORTH] = (north_index_data & 0x1f) >> 1;
	cardinal_next_data[NORTH] = ((north_index_data & 0x3e0) >> 6);

	south_index_data = *(cardinal_index_data + SOUTH);
	cardinal_cur_data[SOUTH] = (south_index_data & 0x1f) >> 1;
	cardinal_next_data[SOUTH] = ((south_index_data & 0x3e0) >> 6);

	if (is_cardinal_neighbors_match_itop(cardinal_cur_data, cardinal_next_data)) {
		//use iTop waveform
		*spec_index = I_TOP_WAVEFORM_INDEX;	//update index buffer
		ret = true;
	} else if (is_cardinal_neighbors_match_ifull(cardinal_cur_data, cardinal_next_data)) {
		//use iFull waveform
		*spec_index = I_FULL_WAVEFORM_INDEX;	//update index buffer
		ret = true;
	} else {
		//G30->G30 normal waveform, do nothing
	}

	return ret;
}

/*
This function MUST call after cacl index by HW, and it will take less time to process
*/
static int fix_index_for_special_waveform(struct disp_eink_manager *manager, struct pipe_info *pinfo)
{
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	unsigned long new_index_vaddr = 0;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	char *update_buffer_vaddr = pinfo->img->vaddr;
	char *tmp_wb = NULL, *tmp_ub = NULL;
	u16 *tmp_mid_ib = NULL;
	u16 *tmp_north_ib = NULL;
	u16 *tmp_south_ib = NULL;
	u16 cur_data = 0, next_data = 0;
	u16 cardinal_cur_data[MAX_CARDINAL_NUM] = {0}, cardinal_next_data[MAX_CARDINAL_NUM] = {0};
	u16 cardinal_index_data[MAX_CARDINAL_NUM] = {0};
	u16 north_index_data = 0, south_index_data = 0, east_index_data = 0, west_index_data = 0, mid_index_data = 0;
	u16 spec_index = 0;
	struct area_info *update_area = &pinfo->update_area;
	unsigned int panel_width = manager->panel_info.width;
	unsigned int panel_height = manager->panel_info.height;
	unsigned int i = 0, j = 0, offset = 0;
	unsigned char pipe_id = 0;
	int mode = pinfo->mode & 0xff;
	unsigned int index_buffer_size = 0;

	DBG("fix_index_for_special_waveform %x IDX:%d\n", pinfo->mode, new_index_id);

	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	for (i = (update_area->y_top + 1); i < (update_area->y_bottom - 1); i++) {
		offset = i * panel_width + update_area->x_top + 1;
		tmp_mid_ib = (u16 *)new_index_vaddr + offset;
		tmp_north_ib = tmp_mid_ib - panel_width;
		tmp_south_ib = tmp_mid_ib + panel_width;
		for (j = (update_area->x_top + 1); j < (update_area->x_bottom - 1); j++) {
			mid_index_data = *tmp_mid_ib;

			//check special waveform
			if (mid_index_data == 0x3de) {
				cardinal_index_data[EAST] = *(tmp_mid_ib + 1);
				cardinal_index_data[WEST] = *(tmp_mid_ib - 1);
				cardinal_index_data[SOUTH] = *tmp_south_ib;
				cardinal_index_data[NORTH] = *tmp_north_ib;

				if (is_need_special_waveform(cardinal_index_data, &spec_index)) {
					*tmp_mid_ib = (mid_index_data & 0x3e0) | (spec_index);	//update index buffer
				}
			} else {
				//normal waveform, do nothing
			}

			tmp_mid_ib++;
			tmp_south_ib++;
			tmp_north_ib++;
		}
	}


	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));
	return 0;
}


int calc_index_for_non_overlap_part_hw(struct disp_eink_manager *manager, struct pipe_info *pinfo)
{
	struct eink_8bpp_image last_image;
	struct eink_8bpp_image cur_image;
	struct area_info *update_area = NULL;
	u8 new_data = 0, old_data = 0, index_data = 0;
	u32 offset = 0;
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	unsigned long old_index_paddr = 0;
	unsigned long new_index_paddr = 0;
	unsigned long old_index_vaddr = 0;
	unsigned long new_index_vaddr = 0;
	unsigned int working_buffer_paddr = manager->work_buffer.workbuffer_paddr;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	unsigned char unit_size = 0;
	unsigned int index_buffer_size = 0, working_buffer_size = 0;
	int ret = -1;

	old_index_id = (new_index_id)?0:1;

	old_index_paddr = manager->index_buffer.index_paddr[old_index_id];
	new_index_paddr = manager->index_buffer.index_paddr[new_index_id];
	old_index_vaddr = manager->index_buffer.index_vaddr[old_index_id];
	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	// current image
	memset(&cur_image, 0, sizeof(cur_image));
	memcpy(&cur_image, pinfo->img, sizeof(cur_image));
	memcpy(&cur_image.update_area, &pinfo->update_area, sizeof(pinfo->update_area));	// non-overlap update area

	// last image
	memset(&last_image, 0, sizeof(last_image));
	last_image.vaddr = working_buffer_vaddr;
	last_image.paddr = working_buffer_paddr;

	DBG("calc_index_hw: order %d IDX:%d CUR UPD:(%d,%d)~(%d,%d), LAST UPD:(%d,%d)~(%d,%d)\n",
				pinfo->update_order,
				new_index_id,
				cur_image.update_area.x_top, cur_image.update_area.y_top,
				cur_image.update_area.x_bottom,	cur_image.update_area.y_bottom,
				last_image.update_area.x_top, last_image.update_area.y_top,
				last_image.update_area.x_bottom, last_image.update_area.y_bottom);

	memcpy(&last_image.size, &cur_image.size, sizeof(cur_image.size));
	memcpy(&last_image.update_area, &cur_image.update_area, sizeof(cur_image.update_area));

	ret = idx_mgr->start_calc_index(manager->disp,
				    old_index_paddr,
				    new_index_paddr,
				    &last_image,
				    &cur_image);
	DBG("calc_index_hw: after CUR UPD:(%d,%d)~(%d,%d)\n", __func__, pinfo->update_order,
				cur_image.update_area.x_top, cur_image.update_area.y_top,
				cur_image.update_area.x_bottom,	cur_image.update_area.y_bottom);
	if (ret) {
		WARN("calculate index buffer fail, ret=%d\n", ret);
	} else {
		copy_area_buffer(working_buffer_vaddr, cur_image.vaddr,
					cur_image.size.width, cur_image.update_area);
	}


	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));

	working_buffer_size = manager->work_buffer.workbuffer_size;
	disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));

	return ret;
}

/*
calculate index for 4 pixel in one loop
*/
#define PIXEL_NUM_PER_LOOP	4
static int calc_index_for_non_overlap_part_sw(struct disp_eink_manager *manager, struct pipe_info *pinfo)
{
	struct area_info *update_area = &pinfo->update_area;
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	char *update_buffer_vaddr = pinfo->img->vaddr;
	unsigned long old_index_vaddr = 0;
	unsigned long new_index_vaddr = 0;
	unsigned int index_buffer_size = 0, working_buffer_size = 0;

	register u32 x_top = 0, y_top = 0, x_bottom = 0, y_bottom = 0;
	register u32 x_top_align = 0, x_bottom_align = 0, x_top_left = 0, x_bottom_left = 0;
	register u32 h = 0, w = 0, j = 0, panel_width = 0, panel_height = 0, offset = 0;
	register u32 tmp_new_data = 0, tmp_old_data = 0;
	register u16 tmp_new_data_u16 = 0, tmp_old_data_u16 = 0;

	u32 *new_data = NULL, *old_data = NULL;
	u8 *new_data_u8 = NULL, *old_data_u8 = NULL;
	u32 *new_index = NULL;
	u16 *new_index_u16 = NULL;
	u32 index_data[4] = {0};

	int ret = -1;

	DBG("calc_index_sw: order %d IDX:%d CUR UPD:(%d,%d)~(%d,%d)\n",
				pinfo->update_order,
				new_index_id,
				pinfo->update_area.x_top, pinfo->update_area.y_top,
				pinfo->update_area.x_bottom, pinfo->update_area.y_bottom
	);

	//printk("%s: sw index\n", __func__);
	old_index_id = (new_index_id) ? 0 : 1;
	old_index_vaddr = manager->index_buffer.index_vaddr[old_index_id];
	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	if (false == is_whole_screen_update(manager->panel_info, *update_area)) {
		memcpy(new_index_vaddr, old_index_vaddr, manager->index_buffer.index_buf_size);
	}

	panel_width = manager->panel_info.width;
	panel_height = manager->panel_info.height;
	if ((update_area->x_bottom - update_area->x_top) < (3 * PIXEL_NUM_PER_LOOP)) {
		x_top = update_area->x_top;
		y_top = update_area->y_top;
		x_bottom = update_area->x_bottom;
		y_bottom = update_area->y_bottom;

		DBG("area too small, calc directly\n");
		for (h = y_top; h <= y_bottom; h++) {
			offset = (panel_width * h + x_top);
			new_index_u16 = (u16 *)new_index_vaddr + offset;
			new_data_u8 = (u8 *)update_buffer_vaddr + offset;
			old_data_u8 = (u8 *)working_buffer_vaddr + offset;

			/*calc 1 pixel per loop*/
			for (w = x_top; w <= x_bottom; w += 1) {
				tmp_new_data_u16 = *new_data_u8;
				tmp_old_data_u16 = *old_data_u8;
				*old_data_u8 = *new_data_u8;
				*new_index_u16 = (((tmp_old_data_u16) & 0xf0) << 2) | (((tmp_new_data_u16) & 0xf0) >> 3);
				new_index_u16++;
				new_data_u8++;
				old_data_u8++;
			}
		}
	} else {
		/* x_top <= x_top_align */
		x_top_left = update_area->x_top % PIXEL_NUM_PER_LOOP;
		if (x_top_left) {
			x_top = update_area->x_top;
			x_top_align = ALIGN(update_area->x_top, PIXEL_NUM_PER_LOOP);
		} else {
			x_top = update_area->x_top;
			x_top_align = update_area->x_top;
		}

		/* x_bottom_align <= x_bottom */
		x_bottom_left = (update_area->x_bottom + 1) % PIXEL_NUM_PER_LOOP;
		if (x_bottom_left) {
			x_bottom = update_area->x_bottom;
			x_bottom_align = update_area->x_bottom - x_bottom_left;
		} else {
			x_bottom = update_area->x_bottom;
			x_bottom_align = update_area->x_bottom;
		}

		y_top = update_area->y_top;
		y_bottom = update_area->y_bottom;

		DBG("x_top=%d,x_top_a=%d,x_bottom_a=%d, x_bottom=%d\n",
			x_top, x_top_align, x_bottom_align, x_bottom);
		for (h = y_top; h <= y_bottom; h++) {
			/* x_top <= x_top_align < x_bottom_align <= x_bottom*/
			offset = (panel_width * h + x_top);
			new_index_u16 = (u16 *)new_index_vaddr + offset;
			new_data_u8 = (u8 *)update_buffer_vaddr + offset;
			old_data_u8 = (u8 *)working_buffer_vaddr + offset;

			/*calc 1 pixel per loop*/
			for (w = x_top; w < x_top_align; w += 1) {
				tmp_new_data_u16 = *new_data_u8;
				tmp_old_data_u16 = *old_data_u8;
				*old_data_u8 = *new_data_u8;
				*new_index_u16 = (((tmp_old_data_u16) & 0xf0) << 2) | (((tmp_new_data_u16) & 0xf0) >> 3);
				new_index_u16++;
				new_data_u8++;
				old_data_u8++;
			}

			/*calc 4 pixel per loop*/
			new_index = (u32 *)new_index_u16;
			new_data = (u32 *)new_data_u8;
			old_data = (u32 *)old_data_u8;
			/*
			asm ("PLD [%0, #128]"::"rw" (new_index));
			asm ("PLD [%0, #128]"::"r" (new_data));
			asm ("PLD [%0, #128]"::"r" (old_data));
			*/
			for (w = x_top_align; w < x_bottom_align; w += PIXEL_NUM_PER_LOOP) {
				tmp_new_data = *new_data;
				tmp_old_data = *old_data;
				*old_data = *new_data;
				new_data++;
				old_data++;

				index_data[0] = (((tmp_old_data) & 0xf0) << 2) | (((tmp_new_data) & 0xf0) >> 3);
				index_data[1] = (((tmp_old_data >> 8) & 0xf0) << 2) | (((tmp_new_data >> 8) & 0xf0) >> 3);
				index_data[2] = (((tmp_old_data >> 16) & 0xf0) << 2) | (((tmp_new_data >> 16) & 0xf0) >> 3);
				index_data[3] = (((tmp_old_data >> 24) & 0xf0) << 2) | (((tmp_new_data >> 24) & 0xf0) >> 3);

				*new_index = (index_data[1] << 16) | index_data[0];
				new_index++;
				*new_index = (index_data[3] << 16) | index_data[2];
				new_index++;
			}

			/*calc 1 pixel per loop*/
			if (x_bottom_align < x_bottom) {
				new_index_u16 = (u16 *)new_index;
				new_data_u8 = (u8 *)new_data;
				old_data_u8 = (u8 *)old_data;
				for (w = (x_bottom_align + 1); w <= x_bottom; w += 1) {
					tmp_new_data_u16 = *new_data_u8;
					tmp_old_data_u16 = *old_data_u8;
					*old_data_u8 = *new_data_u8;
					*new_index_u16 = (((tmp_old_data_u16) & 0xf0) << 2) | (((tmp_new_data_u16) & 0xf0) >> 3);
					new_index_u16++;
					new_data_u8++;
					old_data_u8++;
				}
			}
		}
	}

	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));

	working_buffer_size = manager->work_buffer.workbuffer_size;
	disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));
	return 0;
}

int calc_index_for_overlap_part_for_5bit(struct disp_eink_manager *manager,
		struct pipe_info *pinfo, struct area_info *collision_area)
{
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	unsigned long old_index_vaddr = 0;
	unsigned long new_index_vaddr = 0;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	char *update_buffer_vaddr = pinfo->img->vaddr;
	char *tmp_wb = NULL, *tmp_ub = NULL; //  *tmp_mask = NULL;
	u16 *tmp_ib = NULL;
	u16 new_data = 0, begin_data = 0, end_data = 0;
	u16 index_new_data = 0, index_old_data = 0;
	struct area_info overlap_area_align;
	struct area_info *overlap_area = NULL;
	struct area_info *overlap_org_area = &pinfo->overlap_area;
	unsigned int pitch = manager->panel_info.width;
	unsigned int w = 0, h = 0, offset = 0;
	unsigned int mask_offset = 0, mask_pitch = 0, x = 0, y = 0;
	unsigned char pipe_id = 0;
	int mode = pinfo->mode & 0xff;
	unsigned int index_buffer_size = 0, working_buffer_size = 0;

	collision_area->x_top = (unsigned int)(-1);
	collision_area->y_top = (unsigned int)(-1);
	collision_area->x_bottom = (unsigned int)(0);
	collision_area->y_bottom = (unsigned int)(0);

	overlap_area = &overlap_area_align;
	align_area(pinfo->overlap_area, &overlap_area_align, 8);

	DBG("calc_index_overlap_sw: order %d IDX:%d PIPE:(%d,%d)~(%d,%d) OVL:(%d,%d)~(%d,%d)\n",
				pinfo->update_order,
				new_index_id,
				pinfo->update_area.x_top, pinfo->update_area.y_top,
				pinfo->update_area.x_bottom, pinfo->update_area.y_bottom,
				overlap_area_align.x_top,    overlap_area_align.y_top,
				overlap_area_align.x_bottom, overlap_area_align.y_bottom
	);

	old_index_id = (new_index_id) ? 0 : 1;
	old_index_vaddr = manager->index_buffer.index_vaddr[old_index_id];
	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	mask_pitch = overlap_area->x_bottom - overlap_area->x_top + 1;

	for (h = overlap_area->y_top; h <= overlap_area->y_bottom; h++) {
		offset = h * pitch + overlap_org_area->x_top;
		tmp_wb = working_buffer_vaddr + offset;
		tmp_ub = update_buffer_vaddr + offset;
		tmp_ib = (u16 *)new_index_vaddr + offset;

		mask_offset = (h - overlap_area->y_top) * mask_pitch + (overlap_org_area->x_top - overlap_area->x_top);
		//tmp_mask = (char *)pinfo->update_image_mask + mask_offset;

		for (w = overlap_org_area->x_top; w <= overlap_org_area->x_bottom; w++) {
			new_data = *tmp_ub >> 3;
			end_data = *tmp_wb >> 3;

			if (GETMASKVALUE(pinfo->update_image_mask, mask_offset) == 0) {
				*tmp_ib = (end_data << 5) | new_data;	//update index buffer
				*tmp_wb = *tmp_ub;				//update working buffer
			} else {
				index_new_data = *tmp_ib & 0x1f;
				index_old_data = *tmp_ib >> 5;
				begin_data = index_old_data;

				if (index_new_data != end_data) {	//for debug
					DBG("index_new_data(%d) not equal to end_data(%d),pos(%d,%d)\n",
					      index_new_data, end_data, w, h);
				}

				//this pixel may not overlap with other pipe
				if (new_data == end_data) {
					//working buffer no need to update, mask this pixel
					//*tmp_mask = 0x3;
					SETMASKVALUE(pinfo->update_image_mask, mask_offset, 3);
				} else if (begin_data == end_data) {
					//update working buffer with mask buffer
					//*tmp_mask = 0;					//update mask buffer
					SETMASKVALUE(pinfo->update_image_mask, mask_offset, 0);
					*tmp_ib = (end_data << 5) | new_data;	//update index buffer
					*tmp_wb = *tmp_ub;				//update working buffer

				} else{

					pipe_id = GETMASKVALUE(pinfo->update_image_mask, mask_offset) - 1;
					//*tmp_mask = 0x3;
					SETMASKVALUE(pinfo->update_image_mask, mask_offset, 3);
					pinfo->collision_flag |= (1 << pipe_id);

					collision_area->x_top = min(collision_area->x_top, w);
					collision_area->y_top = min(collision_area->y_top, h);
					collision_area->x_bottom = max(collision_area->x_bottom, w);
					collision_area->y_bottom = max(collision_area->y_bottom, h);


				}
			}

			tmp_wb++;
			tmp_ub++;
			tmp_ib++;
			//tmp_mask++;
			mask_offset++;
		}
	}

	if ((collision_area->x_top == ((u32)(-1))) && (collision_area->y_top == ((u32)(-1))) &&
		(collision_area->x_bottom == 0) && (collision_area->y_bottom == 0)) {
		pinfo->collision_flag = 0;
	}

	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));

	working_buffer_size = manager->work_buffer.workbuffer_size;
	disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));
	DBG("calc_index_overlap_sw end\n");
	return 0;
}


int new_process_calc_index_for_overlap_part_for_du_5bit(struct disp_eink_manager *manager, struct pipe_info *pinfo, struct area_info *collision_area)
{
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	unsigned long old_index_vaddr = 0;
	unsigned long new_index_vaddr = 0;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	char *update_buffer_vaddr = pinfo->img->vaddr;
	char *tmp_wb = NULL, *tmp_ub = NULL; // *tmp_mask = NULL;
	u16 *tmp_ib = NULL;
	u16 new_data = 0, begin_data = 0, end_data = 0;
	u16 index_new_data = 0, index_old_data = 0;
	struct area_info overlap_area_align;
	struct area_info *overlap_area = NULL;
	struct area_info *overlap_org_area = &pinfo->overlap_area;
	unsigned int pitch = manager->panel_info.width;
	unsigned int w = 0, h = 0, offset = 0;
	unsigned int mask_offset = 0, mask_pitch = 0, x = 0, y = 0;
	unsigned char pipe_id = 0;
	int mode = pinfo->mode & 0xff;
	unsigned int index_buffer_size = 0, working_buffer_size = 0;
	u32 total_pixel = 0, skip_pixel = 0, show_pixel = 0;

	collision_area->x_top = (unsigned int)(-1);
	collision_area->y_top = (unsigned int)(-1);
	collision_area->x_bottom = (unsigned int)(0);
	collision_area->y_bottom = (unsigned int)(0);

	overlap_area = &overlap_area_align;
	#if SUPPORT_NEON_ALGORITHM
	align_area(pinfo->overlap_area, &overlap_area_align, NEON_DATA_ALIGN);
	#else
	align_area(pinfo->overlap_area, &overlap_area_align, 8);
	#endif

	DBG("calc_index_overlap_sw_du_new: order %d IDX:%d PIPE:(%d,%d)~(%d,%d) OVL:(%d,%d)~(%d,%d)\n",
				pinfo->update_order,
				new_index_id,
				pinfo->update_area.x_top, pinfo->update_area.y_top,
				pinfo->update_area.x_bottom, pinfo->update_area.y_bottom,
				overlap_area_align.x_top,    overlap_area_align.y_top,
				overlap_area_align.x_bottom, overlap_area_align.y_bottom
	);

	old_index_id = (new_index_id) ? 0 : 1;
	old_index_vaddr = manager->index_buffer.index_vaddr[old_index_id];
	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	mask_pitch = overlap_area->x_bottom - overlap_area->x_top + 1;
	for (h = overlap_area->y_top; h <= overlap_area->y_bottom; h++) {
		offset = h * pitch + overlap_org_area->x_top;
		tmp_wb = working_buffer_vaddr + offset;
		tmp_ub = update_buffer_vaddr + offset;
		tmp_ib = (u16 *)new_index_vaddr + offset;

		mask_offset = (h - overlap_area->y_top) * mask_pitch + (overlap_org_area->x_top - overlap_area->x_top);
		//tmp_mask = (char *)pinfo->update_image_mask + mask_offset;
		for (w = overlap_org_area->x_top; w <= overlap_org_area->x_bottom; w++) {

			new_data = *tmp_ub;
			end_data = *tmp_wb;
			if ((new_data - end_data) > 3 || (end_data - new_data) > 3) {
				new_data = new_data >> 7;
				end_data = end_data >> 7;
				//*tmp_mask = 0x0;
				SETMASKVALUE(pinfo->update_image_mask, mask_offset, 0);
				*tmp_ib = (end_data << 9) | (new_data << 4);
				*tmp_wb = *tmp_ub;
			} else {
				//*tmp_mask = 0x3;
				SETMASKVALUE(pinfo->update_image_mask, mask_offset, 3);
			}


			tmp_wb++;
			tmp_ub++;
			tmp_ib++;
			//tmp_mask++;
			mask_offset++;
		}
	}

	if ((collision_area->x_top == ((u32)(-1))) && (collision_area->y_top == ((u32)(-1))) &&
		(collision_area->x_bottom == 0) && (collision_area->y_bottom == 0)) {
		pinfo->collision_flag = 0;
	}

	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));

	working_buffer_size = manager->work_buffer.workbuffer_size;
	disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));

	DBG("calc_index_overlap_sw_du_new end\n");
	return 0;
}

int calc_index_for_overlap_part_for_du_5bit(struct disp_eink_manager *manager, struct pipe_info *pinfo, struct area_info *collision_area)
{
	struct index_manager *idx_mgr = manager->idx_mgr;
	unsigned char new_index_id = manager->index_buffer.cur_index;
	unsigned char old_index_id = 0;
	unsigned long old_index_vaddr = 0;
	unsigned long new_index_vaddr = 0;
	char *working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	char *update_buffer_vaddr = pinfo->img->vaddr;
	char *tmp_wb = NULL, *tmp_ub = NULL; //  *tmp_mask = NULL;
	u16 *tmp_ib = NULL;
	u16 new_data = 0, begin_data = 0, end_data = 0;
	u16 index_new_data = 0, index_old_data = 0;
	struct area_info overlap_area_align;
	struct area_info *overlap_area = NULL;
	struct area_info *overlap_org_area = &pinfo->overlap_area;
	unsigned int pitch = manager->panel_info.width;
	unsigned int w = 0, h = 0, offset = 0;
	unsigned int mask_offset = 0, mask_pitch = 0, x = 0, y = 0;
	unsigned char pipe_id = 0;
	int mode = pinfo->mode & 0xff;
	unsigned int index_buffer_size = 0, working_buffer_size = 0;
	u32 total_pixel = 0, skip_pixel = 0, show_pixel = 0;

	collision_area->x_top = (unsigned int)(-1);
	collision_area->y_top = (unsigned int)(-1);
	collision_area->x_bottom = (unsigned int)(0);
	collision_area->y_bottom = (unsigned int)(0);

	overlap_area = &overlap_area_align;
	#if SUPPORT_NEON_ALGORITHM
	align_area(pinfo->overlap_area, &overlap_area_align, NEON_DATA_ALIGN);
	#else
	align_area(pinfo->overlap_area, &overlap_area_align, 8);
	#endif

	DBG("calc_index_overlap_sw_du: order %d IDX:%d PIPE:(%d,%d)~(%d,%d) OVL:(%d,%d)~(%d,%d)\n",
				pinfo->update_order,
				new_index_id,
				pinfo->update_area.x_top, pinfo->update_area.y_top,
				pinfo->update_area.x_bottom, pinfo->update_area.y_bottom,
				overlap_area_align.x_top,    overlap_area_align.y_top,
				overlap_area_align.x_bottom, overlap_area_align.y_bottom
	);

	old_index_id = (new_index_id) ? 0 : 1;
	old_index_vaddr = manager->index_buffer.index_vaddr[old_index_id];
	new_index_vaddr = manager->index_buffer.index_vaddr[new_index_id];

	mask_pitch = overlap_area->x_bottom - overlap_area->x_top + 1;
	for (h = overlap_area->y_top; h <= overlap_area->y_bottom; h++) {
		offset = h * pitch + overlap_org_area->x_top;
		tmp_wb = working_buffer_vaddr + offset;
		tmp_ub = update_buffer_vaddr + offset;
		tmp_ib = (u16 *)new_index_vaddr + offset;

		mask_offset = (h - overlap_area->y_top) * mask_pitch + (overlap_org_area->x_top - overlap_area->x_top);
		//tmp_mask = (char *)pinfo->update_image_mask + mask_offset;
		for (x = overlap_org_area->x_top; x <= overlap_org_area->x_bottom; x++) {
			new_data = *tmp_ub >> 3;
			end_data = *tmp_wb >> 3;
			if (new_data != end_data) {
				//*tmp_mask = 0x0;
				SETMASKVALUE(pinfo->update_image_mask, mask_offset, 0);
				*tmp_ib = ((end_data) << 5) | (new_data << 0);
				*tmp_wb = *tmp_ub;
			} else {
				//*tmp_mask = 0x3;
				SETMASKVALUE(pinfo->update_image_mask, mask_offset, 3);
			}
			tmp_wb++;
			tmp_ub++;
			tmp_ib++;
			mask_offset++;
		}
	}

	if ((collision_area->x_top == ((u32)(-1))) && (collision_area->y_top == ((u32)(-1))) &&
		(collision_area->x_bottom == 0) && (collision_area->y_bottom == 0)) {
		pinfo->collision_flag = 0;
	}

	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(new_index_vaddr, (new_index_vaddr + index_buffer_size));

	working_buffer_size = manager->work_buffer.workbuffer_size;
	disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));

	DBG("calc_index_overlap_sw_du end\n");
	return 0;
}



/*
rectangle A include rectangle B, then return true;otherwise, return false
*/
static bool rect_include_judge(struct area_info a_rect, struct area_info b_rect)
{
	if ((a_rect.x_top <= b_rect.x_top) &&
		(a_rect.x_bottom >= b_rect.x_bottom) &&
		(a_rect.y_top <= b_rect.y_top) &&
		(a_rect.y_bottom >= b_rect.y_bottom)) {
		return true;
	} else {
		return false;
	}
}

static void __disp_get_special_waveform(char *wf, u32 total_frame, u8 old_gray, u8 new_gray)
{
	u8 data[100] = {0};
	u32 f = 0, offset = 0;
	char buf[100] = {0}, tmp_buf[20] = {0};
	char *p = NULL;

	p = buf;
	memset(buf, 0, sizeof(buf));
	memset(tmp_buf, 0, sizeof(tmp_buf));

	sprintf(tmp_buf, "G%d->G%d:", old_gray, new_gray);
	strncat(p, tmp_buf, strlen(tmp_buf));
	p = p + strlen(tmp_buf);

	for (f = 0; f < total_frame; f++) {
		offset = (f << 10) + ((old_gray << 5) | new_gray);
		data[f] = *((u8 *)wf + offset);

		memset(tmp_buf, 0, sizeof(tmp_buf));
		sprintf(tmp_buf, "%d", data[f]);
		strncat(p, tmp_buf, strlen(tmp_buf));
		p = p + strlen(tmp_buf);
	}

	printk("%s\n", buf);
}

static void __disp_set_special_waveform(char *wf, u32 total_frame, u8 old_gray, u8 new_gray, u8 *data)
{
	u32 f = 0, offset = 0;

	for (f = 0; f < total_frame; f++) {
		offset = (f << 10) + ((old_gray << 5) | new_gray);
		*((u8 *)wf + offset) = *(data + f);
	}
}


//#define TRACE_INDEX_BUFFER
//#define SPECIAL_WAVEFORM_DEBUG


static struct timeval index_stimer, index_etimer;

bool calc_index_and_start_update(struct image_buffer_node *img_node, bool is_new, bool use_softpipe)
{
	int ret = -1;

	unsigned int index_paddr = 0;
	unsigned char *index_vaddr = NULL;
	unsigned int index_buffer_size = 0;

	struct disp_eink_manager *manager = disp_get_eink_manager(0);
	struct eink_buffer_manager *buf_mgr = manager->buffer_mgr;
	struct pipeline_manager *pipe_mgr = manager->pipeline_mgr;

	struct eink_8bpp_image *img =  img_node->img;
	u32 order = img_node->update_order;

	struct pipe_info pinfo;
	struct area_info collision_area;
	int delt_update_time = 0;
	int cur_update_mode = 0;
	int temperature = 25;
	unsigned int fail_request_cnt = 0, fail_start_cnt = 0, fail_init_cnt = 0;
	int pipe_id = -1;
	struct frame_cnt frame;
	struct timeval cur_update_timer;

	/********************************************************************************************
	 *	a. update mask create and make every pixel can be controled
	 *	b. output update area/overlap area, mask buffer, index data
	 *	c. output collision flag, if collision happened, add it to collision list(and update smaller update area)
	 *	d. index and mask ok, then enable pipe to display it
	 ***********************************************************************************************/

	memset(&pinfo, 0, sizeof(pinfo));
	pinfo.img = img;
	memcpy(&pinfo.org_update_area, &img->update_area, sizeof(img->update_area));
	pinfo.mode = img->update_mode;
	pinfo.update_order = order;

	DBG("calc_index_and_start_update: %s %s order %d mode=%x\n",
		use_softpipe ? "soft" : "hard",
		is_new ? "new" : "",
		order,
		img->update_mode
	);

	ret = use_softpipe ?
		pipe_mgr->soft_pipe_get_collision_relationship(pipe_mgr, &pinfo) :
		pipe_mgr->get_collision_relationship(pipe_mgr, &pinfo);

	//if (pinfo.collision_flag) {
	//	memcpy(&(img->collision_area), &(pinfo.org_update_area), sizeof(pinfo.org_update_area));
	//	img_node->collision_flag = pinfo.collision_flag;
	//	buf_mgr->add_image_to_collision_list(buf_mgr, img_node);
	//}
	if (rectangle_is_zero(pinfo.overlap_area) && rectangle_is_zero(pinfo.update_area) &&
		(pinfo.img->empty_frame_flag != true)) {
			DBG("whole area collision, overlap type=%d\n", pinfo.overlap_type);
			free_image_mask(&pinfo);
			return false;
	}

	do_gettimeofday(&index_stimer);

	pipe_mgr_ensure_frames(pipe_mgr);

	//calculate index by HW for non-overlap part
	mutex_lock(&indexcalc_mutex);
	ret = calc_index_for_non_overlap_part_hw(manager, &pinfo);
	mutex_unlock(&indexcalc_mutex);
	if (ret) {
		//TODO: deal with fail
		WARN("calc index by HW fail, ret=%d\n", ret);
	}

	//calculate collision relationship in overlap area
	if (false == rectangle_is_zero(pinfo.overlap_area)) {
		if (pinfo.update_image_mask == NULL) {
			WARN("update_image_mask is null, something is wrong\n");
		} else {
			mutex_lock(&indexcalc_mutex);
			if ((pinfo.mode & 0xff) == EINK_DU_MODE) {
				ret = (is_new ? new_process_calc_index_for_overlap_part_for_du_5bit : calc_index_for_overlap_part_for_du_5bit)(manager, &pinfo, &collision_area);
			} else {
				ret = calc_index_for_overlap_part_for_5bit(manager, &pinfo, &collision_area);
			}
			mutex_unlock(&indexcalc_mutex);
			if (pinfo.collision_flag) {
				DBG("collision area(%d,%d)~(%d,%d) in overlap area(%d,%d)~(%d,%d)\n", \
					collision_area.x_top, collision_area.y_top, collision_area.x_bottom, collision_area.y_bottom, \
					pinfo.overlap_area.x_top, pinfo.overlap_area.y_top, pinfo.overlap_area.x_bottom, pinfo.overlap_area.y_bottom);
				memcpy(&(pinfo.img->update_area), &collision_area, sizeof(collision_area));
				memcpy(&(pinfo.img->collision_area), &collision_area, sizeof(collision_area));
				img_node->collision_flag = pinfo.collision_flag;
				buf_mgr->add_image_to_collision_list(buf_mgr, img_node);
				if (rect_include_judge(collision_area, pinfo.overlap_area)) {
					pinfo.overlap_type = OVERLAP_WHOLE_COLLISION;
					free_image_mask(&pinfo);
					memset(&pinfo.overlap_area, 0, sizeof(pinfo.overlap_area));
				} else {
					pinfo.overlap_type = OVERLAP_PARTIAL_COLLISION;
				}
			}
		}
	}

	index_vaddr = manager->index_buffer.index_vaddr[manager->index_buffer.cur_index];
	index_buffer_size = manager->index_buffer.index_buf_size;
	disp_eink_cache_sync(index_vaddr, (index_vaddr + index_buffer_size));

	//working_buffer_vaddr = manager->work_buffer.workbuffer_vaddr;
	//working_buffer_size = manager->work_buffer.workbuffer_size;
	//disp_eink_cache_sync(working_buffer_vaddr, (working_buffer_vaddr + working_buffer_size));
	do_gettimeofday(&index_etimer);

	if (rectangle_is_zero(pinfo.overlap_area) && rectangle_is_zero(pinfo.update_area) && (pinfo.img->empty_frame_flag != true)) {

		DDBG("order=%d, overlap part is collision, overlap type=%d\n", order, pinfo.overlap_type);
		free_image_mask(&pinfo);
		return false;
	}

	DBG("order=%d, update index&WB for overlap takes %d ms\n",	order, get_delt_ms_timer(index_stimer, index_etimer));

	//whole screen update too fast
	do_gettimeofday(&cur_update_timer);
	delt_update_time = get_delt_ms_timer(manager->last_update_timer, cur_update_timer);
	cur_update_mode = GET_UPDATE_MODE(pinfo.mode);

	manager->last_update_mode = cur_update_mode;
	memcpy(&manager->last_update_area_info, &pinfo.update_area, sizeof(pinfo.update_area));
	memcpy(&manager->last_update_timer, &cur_update_timer, sizeof(cur_update_timer));

	epdc_pmic_temperature_read(&temperature);
	disp_al_get_waveform_data(manager->disp, GET_UPDATE_MODE(pinfo.mode),
		temperature, &pinfo.total_frames, &pinfo.waveform_paddr, &pinfo.waveform_vaddr);

	fail_request_cnt = 0;
	fail_start_cnt = 0;
	fail_init_cnt = 0;
	pipe_id = -1;

	do {
		ret = pipe_mgr->image_update_start();
		if (ret) {
			fail_start_cnt++;
			msleep(5);
			continue;
		}

		if (pipe_id < 0) {
			pipe_id = use_softpipe ? pipe_mgr->request_soft_pipe(pipe_mgr) : pipe_mgr->request_pipe(pipe_mgr);
			if (pipe_id < 0) {
				fail_request_cnt++;
				pipe_mgr->image_update_end();
				msleep(5);
				continue;
			}
		}

		use_softpipe ? pipe_mgr->init_soft_pipe(pipe_mgr, pipe_id, pinfo) : pipe_mgr->init_pipe(pipe_mgr, pipe_id, pinfo);

		index_paddr = manager->index_buffer.index_paddr[manager->index_buffer.cur_index];
		index_vaddr = manager->index_buffer.index_vaddr[manager->index_buffer.cur_index];

		ret = use_softpipe ?
			pipe_mgr->update_and_active_soft_pipe(pipe_mgr, pipe_id, index_paddr, index_vaddr, pinfo, &frame) :
			pipe_mgr->update_and_active_pipe(pipe_mgr, pipe_id, index_paddr, index_vaddr, pinfo, &frame);


		if (ret) {
			pipe_mgr->image_update_end();
			WARN("pipe(%d) too late to insert(t=%d,d=%d,f=%d), wait for power off\n",
				pipe_id, frame.all_total_frames, frame.all_decode_frame_cnt, frame.all_fresh_frame_cnt);
			msleep(100);
			fail_init_cnt++;
		}
	} while ((ret != 0) && (fail_start_cnt < START_LOCK_FAIL_MAX_CNT) && (fail_request_cnt < REQUST_PIPE_FAIL_MAX_CNT) && (fail_init_cnt < INIT_PIPE_FAIL_MAX_CNT));

	DDBG("order=%d, update %s pipe(%d) ok, wait for power on\n", order, use_softpipe ? "soft":"hard", pipe_id);

	if (fail_init_cnt < INIT_PIPE_FAIL_MAX_CNT) {
		//init pipe ok, and wait for eink power on
		ret = pipe_mgr->wait_for_eink_power_on(pipe_mgr);
	} else {
		if (! use_softpipe) pipe_mgr->release_pipe(pipe_mgr, pipe_id);
		WARN("active pipe fail for a long time, ignore this update\n");
	}

	//index addr has updated to pipeline manager, switch old index and new index buffer
	DBG("switch index: %d->%d\n", manager->index_buffer.cur_index, (manager->index_buffer.cur_index)?0:1);
	manager->index_buffer.cur_index = (manager->index_buffer.cur_index)?0:1;

	pipe_mgr->image_update_end();
	DBG("calc_index_and_start_update end\n");
	return true;
}

/*
* 1. detect image buffer/collision list is empty or not, if empty, go to sleep
* 2. if image buffer is not empty, request one pipe to display it
* 3. calc index buffer and update working buffer
* 4. config pipe and active it
* 5. got to step 1 and check image buffer
*/

void start_process_work(unsigned long delay)
{
	schedule_delayed_work(&pix_work, delay);
}

void stop_process_work(void)
{
	cancel_delayed_work_sync(&pix_work);
}

static void eink_pixel_process_work(struct work_struct *work)
{
	bool valid_update_flag = false;
	unsigned int update_master = 0;
	unsigned int free_pipe_state = 0;
	struct image_buffer_node *img_node = NULL;
	struct pipe_info pinfo;
	struct eink_8bpp_image *img = NULL;
	u32 order = 0;
	int last_work_counter = 0;

	struct disp_eink_manager *manager = disp_get_eink_manager(0);
	struct eink_buffer_manager *buf_mgr = manager->buffer_mgr;
	struct pipeline_manager *pipe_mgr = manager->pipeline_mgr;

	mutex_lock(&pixprocess_mutex);

_try_next:

	if (buf_mgr->is_collision_list_empty(buf_mgr) && buf_mgr->is_empty(buf_mgr)) {
		goto _exit;
	}		

	free_pipe_state = pipe_mgr->query_free_pipe(pipe_mgr);
	if (! free_pipe_state) {
		DBG("pixel_process no free pipes\n");
		goto _exit;
	}
	valid_update_flag = buf_mgr->update_collision_state(buf_mgr, free_pipe_state);

	if (!((valid_update_flag) || (false == buf_mgr->is_empty(buf_mgr)))) {
		DBG("pixel_process complete 2\n");
		goto _exit;
	}

	img_node = buf_mgr->get_current_image(buf_mgr);
	if (img_node == NULL) {
		img_node = buf_mgr->get_current_image_from_collision_list(buf_mgr);
		if (img_node != NULL) {
			update_master = 1;
		} else {
			goto _exit;
		}
	} else {
		update_master = 0;
		//img_node->img->update_mode = EINK_GU_MODE;
	}

	EINK_power_request();

	img = img_node->img;
	order = img_node->update_order;


	/********************************************************************************************
	 *	a. update mask create and make every pixel can be controled
	 *	b. output update area/overlap area, mask buffer, index data
	 *	c. output collision flag, if collision happened, add it to collision list(and update smaller update area)
	 *	d. index and mask ok, then enable pipe to display it
	 ***********************************************************************************************/
	memset(&pinfo, 0, sizeof(pinfo));
	pinfo.img = img;
	memcpy(&pinfo.org_update_area, &img->update_area, sizeof(img->update_area));
	pinfo.mode = img->update_mode;
	pinfo.update_order = order;

	pipe_mgr->get_collision_relationship(pipe_mgr, &pinfo);

	if (pinfo.collision_flag) {
		memcpy(&(img->collision_area), &(pinfo.org_update_area), sizeof(pinfo.org_update_area));
		img_node->collision_flag = pinfo.collision_flag;
		buf_mgr->add_image_to_collision_list(buf_mgr, img_node);
	}

	DBG("pixel_process: %s (%d.%d)~(%d.%d) mode:%x coll:%d\n",
		update_master ? "collision" : "main",
		img->update_area.x_top, img->update_area.y_top,
		img->update_area.x_bottom, img->update_area.y_bottom,
		img->update_mode,
		pinfo.collision_flag
	);

	if (rectangle_is_zero(pinfo.overlap_area) && rectangle_is_zero(pinfo.update_area) && (pinfo.img->empty_frame_flag != true)) {
		DBG("whole area collision, overlap type=%d\n", pinfo.overlap_type);
		free_image_mask(&pinfo);
		goto _exit;
	}

	bool use_softpipe = ((pinfo.mode & 0xff) == EINK_DU_MODE && (pinfo.mode & EINK_HWC_MODE));
	if (! calc_index_and_start_update(img_node, false, use_softpipe)) {
		DBG("calc_index_and_start_update error\n");
		goto _exit;
	}

	last_work_counter = 0;

	//free image node
	//set_current_state(TASK_INTERRUPTIBLE);
	switch (update_master) {
		case 0:
			if ((pinfo.collision_flag == 0) || (pinfo.img->empty_frame_flag)) {
				buf_mgr->dequeue_image(buf_mgr, img_node);
			}
			break;
		case 1:
			if ((pinfo.collision_flag == 0) || (pinfo.img->empty_frame_flag)) {
				buf_mgr->remove_image_from_collision_list(buf_mgr, img_node);
			}
			break;
		default:
			WARN("unkown update master(%d)\n", update_master);
			goto _exit;
	}

_exit:
	if (last_work_counter < 50) {
		if (last_work_counter++ > 0) usleep_range(1000, 1500);
		goto _try_next;
	}

	mutex_unlock(&pixprocess_mutex);
	start_process_work(HZ/100);
	return;
}


#if 0

static int eink_pixel_process_thread(void *parg)
{
	int ret = -1;
	int new_process_flag = 0;
	unsigned int update_master = 0;
	unsigned int index_buffer_size = 0;
	struct disp_eink_manager *manager;
	struct eink_buffer_manager *buf_mgr = NULL;
	struct image_buffer_node *img_node = NULL;
	struct pipeline_manager *pipe_mgr = NULL;
	struct index_manager *idx_mgr = NULL;
	struct pipe_info pinfo;
	unsigned int free_pipe_state = 0;
	int update_mode = 0;
	bool valid_update_flag = false;
	struct eink_8bpp_image *img = NULL;
	u32 order = 0;

	manager = (struct disp_eink_manager *) parg;
	CHECK_PARAM_NOT_NULL(manager);

	buf_mgr = manager->buffer_mgr;
	pipe_mgr = manager->pipeline_mgr;
	idx_mgr = manager->idx_mgr;

	CHECK_PARAM_NOT_NULL(buf_mgr);
	CHECK_PARAM_NOT_NULL(pipe_mgr);
	CHECK_PARAM_NOT_NULL(idx_mgr);

	for (;;) {
		if (kthread_should_stop()) {
			break;
		}

		try_to_freeze();
		set_current_state(TASK_INTERRUPTIBLE);
		if (buf_mgr->new_process_flag) {
			schedule();
		}

		if (buf_mgr->is_collision_list_empty(buf_mgr) && buf_mgr->is_empty(buf_mgr)) {
			msleep(1); //buffer_mgr income fps<=30
			continue;
		}

		free_pipe_state = pipe_mgr->query_free_pipe(pipe_mgr);
		valid_update_flag = buf_mgr->update_collision_state(buf_mgr, free_pipe_state);

		if (!((valid_update_flag) || (false == buf_mgr->is_empty(buf_mgr)))) {
			msleep(1);
			continue;
		}

		img_node = buf_mgr->get_current_image_from_collision_list(buf_mgr);
		if (img_node == NULL) {
			img_node = buf_mgr->get_current_image(buf_mgr);
			if (img_node != NULL) {
				update_master = 0;
			} else {
				msleep(1);
				continue;
			}
		} else {
			update_master = 1;
			//img_node->img->update_mode = EINK_GU_MODE;
		}

		img = img_node->img;
		order = img_node->update_order;

		/********************************************************************************************
		 *	a. update mask create and make every pixel can be controled
		 *	b. output update area/overlap area, mask buffer, index data
		 *	c. output collision flag, if collision happened, add it to collision list(and update smaller update area)
		 *	d. index and mask ok, then enable pipe to display it
		 ***********************************************************************************************/
		memset(&pinfo, 0, sizeof(pinfo));
		pinfo.img = img;
		memcpy(&pinfo.org_update_area, &img->update_area, sizeof(img->update_area));
		pinfo.mode = img->update_mode;
		pinfo.update_order = order;

		ret = pipe_mgr->get_collision_relationship(pipe_mgr, &pinfo);

		if (pinfo.collision_flag) {
			memcpy(&(img->collision_area), &(pinfo.overlap_area), sizeof(pinfo.overlap_area));
			img_node->collision_flag = pinfo.collision_flag;
			buf_mgr->add_image_to_collision_list(buf_mgr, img_node);
		}

		if (rectangle_is_zero(pinfo.overlap_area) && rectangle_is_zero(pinfo.update_area) && (pinfo.img->empty_frame_flag != true)) {
			DBG("whole area collision, overlap type=%d\n", pinfo.overlap_type);
			free_image_mask(&pinfo);
			continue;
		}

		if (! calc_index_and_start_update(img_node, false, false)) {
			msleep(1);
			continue;
		}

		//free image node
		//set_current_state(TASK_INTERRUPTIBLE);
		switch (update_master) {
			case 0:
				if ((pinfo.collision_flag == 0) || (pinfo.img->empty_frame_flag)) {
					buf_mgr->dequeue_image(buf_mgr, img_node);
				}
				break;
			case 1:
				if ((pinfo.collision_flag == 0) || (pinfo.img->empty_frame_flag)) {
					buf_mgr->remove_image_from_collision_list(buf_mgr, img_node);
				}
				break;
			default:
				WARN("unkown update master(%d)\n", update_master);
				break;
		}

	}
	__set_current_state(TASK_RUNNING);
	return ret;
}
#endif


s32 eink_update_image(struct disp_eink_manager *manager,
				struct disp_layer_config_inner *config,
				unsigned int layer_num,
				int mode,
				struct area_info update_area, bool is_HandWrite)
{
	int ret = 0;

	mutex_lock(&manager->standby_lock);
	if (manager->suspend_state) {
		INF("eink is suspend(%d) don't update\n", manager->suspend_state);
		goto _exit;
	}

	if (! manager->waveform_init_flag) {
		ret = disp_al_init_waveform(manager->waveform_path);
		if (ret) {
			ERR("wavefile (%s) not found!\n", manager->waveform_path);
			goto _exit;
		} else {
			manager->waveform_init_flag = true;
		}
	}

	if (! manager->vcom_init_flag) {
		manager->vcom_voltage = __get_vcom_config_value(manager, manager->vcom_file_path);
		manager->vcom_init_flag = true;
	}

	ret = manager->enable(manager);
	if (ret) {
		ERR("enable eink manager fail, ret=%d\n", ret);
		goto _exit;
	}

	ret = manager->buffer_mgr->queue_image(manager->buffer_mgr, config,
							layer_num, mode, update_area, is_HandWrite);
_exit:
	mutex_unlock(&manager->standby_lock);
	return ret;
}

s32 eink_set_global_clean_counter(struct disp_eink_manager *manager, u32 cnt)
{
	struct eink_buffer_manager *buf_mgr = NULL;
	s32 ret = -1;

	CHECK_PARAM_NOT_NULL(manager);

	buf_mgr = manager->buffer_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);

	if (manager->buffer_mgr->set_global_clean_counter)
		ret = manager->buffer_mgr->set_global_clean_counter(buf_mgr, cnt);

	return ret;
}

#define MAX_WAIT_COMPLETE_CNT	200
int eink_wait_for_complete(struct disp_eink_manager *manager)
{
	struct eink_buffer_manager *buf_mgr = NULL;
	struct pipeline_manager *pipeline_mgr = NULL;
	int ret = -1;
	u32 cnt = 0;

	CHECK_PARAM_NOT_NULL(manager);

	buf_mgr = manager->buffer_mgr;
	pipeline_mgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);
	CHECK_PARAM_NOT_NULL(pipeline_mgr);

	DBG("eink_wait_for_complete start\n");
	while (cnt < MAX_WAIT_COMPLETE_CNT) {
		if (buf_mgr->is_collision_list_empty(buf_mgr) && buf_mgr->is_empty(buf_mgr) && pipeline_mgr->query_used_pipe(pipeline_mgr) == 0) {
			break;
		}
		wait_for_pipeline_empty(10);
		FDBG("wait for cnt = %d\n", cnt);
		cnt++;
	}
	if (cnt >= MAX_WAIT_COMPLETE_CNT) {
		WARN("eink_wait_for_complete timeout\n");
		ret = -3;
	} else {
		ret = 0;
		DBG("eink_wait_for_complete ok\n");
	}

	return ret;
}

int eink_is_busy(struct disp_eink_manager *manager)
{
	struct eink_buffer_manager *buf_mgr = NULL;
	struct pipeline_manager *pipeline_mgr = NULL;

	CHECK_PARAM_NOT_NULL(manager);
	buf_mgr = manager->buffer_mgr;
	pipeline_mgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);
	CHECK_PARAM_NOT_NULL(pipeline_mgr);

	return (buf_mgr->is_collision_list_empty(buf_mgr) && buf_mgr->is_empty(buf_mgr) && pipeline_mgr->query_used_pipe(pipeline_mgr) == 0) ? 0 : 1;
}

int eink_get_active_updates(struct disp_eink_manager *manager, u64 *ulist, int maxcount)
{
	struct eink_buffer_manager *buf_mgr = NULL;
	struct pipeline_manager *pipeline_mgr = NULL;
	int count = 0;

	CHECK_PARAM_NOT_NULL(manager);
	buf_mgr = manager->buffer_mgr;
	pipeline_mgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);
	CHECK_PARAM_NOT_NULL(pipeline_mgr);

	count += buf_mgr->get_used_list(buf_mgr, &ulist[count], maxcount - count);
	count += buf_mgr->get_collision_list(buf_mgr, &ulist[count], maxcount - count);
	count += pipeline_mgr->get_pipe_list(pipeline_mgr, &ulist[count], maxcount - count);
	return count;
}

s32 eink_enable(struct disp_eink_manager *manager)
{
	int ret = 0;
	static int first = 1;

	CHECK_PARAM_NOT_NULL(manager);
	CHECK_PARAM_NOT_NULL(manager->idx_mgr);
	CHECK_PARAM_NOT_NULL(manager->pipeline_mgr);

	mutex_lock(&manager->enable_lock);
	if (true == manager->enable_flag) {
		mutex_unlock(&manager->enable_lock);
		return 0;
	}

	ret = manager->idx_mgr->enable(manager->idx_mgr->disp);
	if (ret != 0) {
		ERR("fail to enable index mgr(%d)\n", ret);
		goto index_enable_fail;
	}

	if (first) {
		ret = __eink_clk_enable(manager);
		first = 0;
	}

	ret = manager->pipeline_mgr->enable_pipeline_mgr(manager->pipeline_mgr->disp);
	if (ret != 0) {
		ERR("fail to enable pipe mgr(%d)\n", ret);
		goto pipe_enable_fail;
	}

	manager->enable_flag = true;
	mutex_unlock(&manager->enable_lock);

	return 0;

index_enable_fail:
/*
	manager->convert_mgr->disable(manager->convert_mgr->disp);
*/

convert_enable_fail:
	manager->pipeline_mgr->disable_pipeline_mgr(manager->pipeline_mgr->disp);

pipe_enable_fail:
	manager->enable_flag = false;
	mutex_unlock(&manager->enable_lock);

	return ret;
}

s32 eink_disable(struct disp_eink_manager *manager)
{
	int ret = 0;

	CHECK_PARAM_NOT_NULL(manager);
	CHECK_PARAM_NOT_NULL(manager->idx_mgr);
	CHECK_PARAM_NOT_NULL(manager->pipeline_mgr);

	mutex_lock(&manager->enable_lock);
	if (false == manager->enable_flag) {
		mutex_unlock(&manager->enable_lock);
		return 0;
	}

	ret = manager->idx_mgr->disable(manager->idx_mgr->disp);
	if (ret != 0) {
		ERR("fail to disable index mgr(%d)\n", ret);
		goto index_disable_fail;
	}

	ret = manager->pipeline_mgr->disable_pipeline_mgr(manager->pipeline_mgr->disp);
	if (ret != 0) {
		ERR("fail to disable pipe(%d)\n", ret);
		goto pipe_disable_fail;
	}

	manager->enable_flag = false;
	mutex_unlock(&manager->enable_lock);

	return 0;

pipe_disable_fail:
	manager->idx_mgr->enable(manager->idx_mgr->disp);

index_disable_fail:
/*
	manager->convert_mgr->enable(manager->convert_mgr->disp);
*/

convert_disable_fail:
	manager->enable_flag = true;
	mutex_unlock(&manager->enable_lock);

	return ret;

}

s32 eink_resume(struct disp_eink_manager *manager)
{
	mutex_lock(&manager->standby_lock);
	if (manager->suspend_state == 0) {
		DBG("eink has already resume\n");
	} else {
		/* register eink irq */
		__eink_clk_enable(manager);

		//no need to enable eink engine here, it will be enable when update image
		manager->suspend_state = 0;

		mutex_unlock(&manager->standby_lock);

		// an update likely will come soon, wake up display to shorter delay
		EINK_power_on();
	}
	return 0;
}

s32 eink_suspend(struct disp_eink_manager *manager)
{
	int ret = 0;
	bool empty = false;
	u32 no_empty_cnt = 0;
	enum e_power_state powerstate = EINK_POWER_OFF;

	struct eink_buffer_manager *buf_mgr = NULL;
	struct pipeline_manager *pipeline_mgr = NULL;

	CHECK_PARAM_NOT_NULL(manager);
	buf_mgr = manager->buffer_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);
	pipeline_mgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(pipeline_mgr);

	mutex_lock(&manager->standby_lock);
	if (manager->suspend_state) {
		DBG("eink has already been suspend\n");
		goto _exit;
	}

	if (! (buf_mgr->is_collision_list_empty(buf_mgr) && buf_mgr->is_empty(buf_mgr))) {
		DBG("eink_suspend: busy\n");
		ret = -EBUSY;
		goto _exit;
	}

	pipeline_mgr->get_eink_power_state(pipeline_mgr, &powerstate);
	if (powerstate != EINK_POWER_OFF) {
		DBG("eink_suspend: powered on\n");
		ret = -EBUSY;
		goto _exit;
	}

	__eink_clk_disable(manager);

	/* disable eink engine. */
	ret = manager->disable(manager);
	if (ret == 0) {
		manager->suspend_state = 1;
	} else {
		WARN("fail to disable ee when suspend, ret=%d\n", ret);
	}

	stop_process_work();

	// force poweroff vhigh
	EINK_power_off();
_exit:
	mutex_unlock(&manager->standby_lock);
	return ret;
}

int disp_get_eink_resolution(unsigned int disp, unsigned int *xres, unsigned int *yres)
{
	struct disp_eink_manager *mgr = disp_get_eink_manager(disp);
	CHECK_PARAM_NOT_NULL(mgr);

	*xres = mgr->panel_info.width;
	*yres = mgr->panel_info.height;
	return 0;
}


int disp_init_eink(struct disp_bsp_init_para *para)
{
	int ret = 0;
	int i = 0, j = 0;
	unsigned int  disp;
	unsigned long image_buf_size;
	unsigned int wavedata_buf_size, hsync, vsync;
	struct eink_panel_info panel_info;
	struct disp_eink_manager *manager = NULL;
	struct eink_index_buf *index_buffer;
	struct eink_workbuffer *work_buffer;
	unsigned int chipid = 0;
	int wd_buf_id = 0;

	printk("e-ink driver version %s %s\n", EINK_DRIVER_VERSION, UTS_VERSION);

	eink_manager = (struct disp_eink_manager *)disp_sys_malloc("einkmgr", sizeof(struct disp_eink_manager) * MAX_EINK_ENGINE);
	if (eink_manager == NULL) {
		ret =  -ENOMEM;
		goto manager_malloc_err;
	}

	for (disp = 0; disp < MAX_EINK_ENGINE; disp++) {
		/* get sysconfig and config eink_param */
		manager = &eink_manager[disp];

		__eink_get_sys_config(disp, &panel_info);
		__print_panel_info(disp, panel_info);

		memcpy(&manager->panel_info, &panel_info, sizeof(panel_info));
		manager->disp = disp;
		manager->mgr = disp_get_layer_manager(disp);
		manager->eink_update = eink_update_image;
		manager->eink_wait_for_complete = eink_wait_for_complete;
		manager->eink_is_busy = eink_is_busy;
		manager->eink_set_global_clean_counter = eink_set_global_clean_counter;
		manager->enable = eink_enable;
		manager->disable = eink_disable;
		manager->resume = eink_resume;
		manager->suspend = eink_suspend;
		manager->waveform_init_flag = false;

		manager->enable_flag = false;
		manager->eink_clk = para->mclk[DISP_MOD_EINK];
		manager->edma_clk = para->mclk[DISP_MOD_EDMA];
		manager->eink_base_addr = (unsigned long)para->reg_base[DISP_MOD_EINK];
		manager->irq_no = para->irq_no[DISP_MOD_EINK];

		DBG("eink_clk: 0x%p; edma_clk: 0x%p; base_addr: 0x%p; irq_no: 0x%x\n",
					manager->eink_clk, manager->edma_clk, (void *)manager->eink_base_addr, manager->irq_no);

		disp_al_set_eink_base(disp, manager->eink_base_addr);

//#ifdef SUPPORT_WB
#if 0
		manager->convert_mgr = disp_get_format_manager(disp);
#else
		manager->convert_mgr = NULL;
#endif
		manager->suspend_state = 0;
		mutex_init(&manager->standby_lock);
		mutex_init(&manager->enable_lock);
		mutex_init(&pixprocess_mutex);
		INIT_LIST_HEAD(&manager->collision_list);

		/*register image ring buffer, then fill it to eink manager*/
		ring_buffer_manager_init(manager);

		image_buf_size = manager->panel_info.width * manager->panel_info.height;

		/* initial working buffer */
		work_buffer = &manager->work_buffer;
		work_buffer->workbuffer_size = image_buf_size;
		work_buffer->workbuffer_vaddr = disp_eink_malloc("wbuf", work_buffer->workbuffer_size, (void *)&work_buffer->workbuffer_paddr);
		if (work_buffer->workbuffer_vaddr == NULL) {
			ret =  -ENOMEM;
			goto alloc_work_buffer_fail;
		}
		memset(work_buffer->workbuffer_vaddr, 0x00, work_buffer->workbuffer_size);

		/* initial index buffer */
		index_buffer = &manager->index_buffer;
		memset(index_buffer, 0, sizeof(*index_buffer));
		mutex_init(&index_buffer->index_buf_mlock);

		/* 5bits */
		index_buffer->index_buf_size = image_buf_size << 1;

		for (j = 0; j < INDEX_BUFFER_NUM; j++) {
			index_buffer->index_vaddr[j] = disp_eink_malloc("ibuf", index_buffer->index_buf_size, (void *)&index_buffer->index_paddr[j]);
			if (index_buffer->index_vaddr[j] == NULL) {
				ret =  -ENOMEM;
				goto alloc_index_buffer_fail;
			}
			memset(index_buffer->index_vaddr[j], 0x00, index_buffer->index_buf_size);
		}


		memset(manager->waveform_path, 0, MAX_PATH_LEN);
		__eink_get_waveform_path(disp, manager->waveform_path);

		memset(manager->vcom_file_path, 0, MAX_PATH_LEN);
		__eink_get_vcom_path(disp, manager->vcom_file_path);

		pipeline_manager_init(manager);
		manager->idx_mgr = disp_get_index_manager(manager->disp);

		request_irq(manager->irq_no, __eink_interrupt_proc, 0, "lcdp", (void *)manager);

		INIT_DELAYED_WORK(&pix_work, eink_pixel_process_work);
/*

		manager->pixel_process_task = kthread_create(eink_pixel_process_thread, (void *)manager, "eink pixel proc");
		if (IS_ERR_OR_NULL(manager->pixel_process_task)) {
			ERR("create eink pixel process thread fail!\n");
			ret = PTR_ERR(manager->pixel_process_task);
			goto alloc_index_buffer_fail;
		}
		ret = wake_up_process(manager->pixel_process_task);
*/

	}

alloc_index_buffer_fail:
alloc_work_buffer_fail:
manager_malloc_err:
	return ret;
}


int disp_exit_eink(void)
{
	return 0;
}
#endif
