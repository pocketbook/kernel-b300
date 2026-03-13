/*
 * Copyright (C) 2015 Allwinnertech, z.q <zengqi@allwinnertech.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */

#include "disp_eink.h"
#include <asm/cacheflush.h>
#include <asm/neon.h>
#include <linux/encode.h>
#include <linux/random.h>
#include "memory.h"

unsigned int g_decode_sframe_cnt;
unsigned int g_decode_tframe_cnt;
unsigned int g_sw_decode_tframe_cnt;

#ifdef SUPPORT_EINK

//#define DEBUG_PIPELINE

#define PIPELINE_NUM 16
#define SOFT_PIPELINE_NUM 32

#define MAX_PIPELINE_MGR		1

#define PRE_DECODE_NUM		1

#ifdef TEST_EDMA
static void *g_wavedata_vaddr;
static unsigned int g_wavedata_paddr;
#endif
extern unsigned int g_decode_eframe_cnt;
extern void print_eink_register(unsigned int start_addr, unsigned int end_addr);
extern s32 save_bin_file(u8 *buf, char *file_name, u32 lenght, loff_t pos);
extern s32 get_delt_us_timer(struct timeval start_timer, struct timeval end_timer);
extern s32 get_delt_ms_timer(struct timeval start_timer, struct timeval end_timer);

static struct pipeline_manager *g_pipeline_mgr[MAX_PIPELINE_MGR];

static DECLARE_COMPLETION(pipeline_empty_completion);

static volatile bool request_decode;
static volatile bool decode_complete;

/*********************************************************************/

#define MASKLISTSTZE 64
static void *mask_addr_list[MASKLISTSTZE];
static int masklistptr = 0;

void *alloc_image_mask(struct pipe_info *pinfo, int size, uint8_t value)
{
	int i;
	if (mask_addr_list[masklistptr]) {
		MASKDBG("FREE %p !!MEMORY LEAK!!\n", pinfo->update_image_mask);
		vfree(mask_addr_list[masklistptr]);
		mask_addr_list[masklistptr] = NULL;
	}
	pinfo->update_image_mask = mask_addr_list[masklistptr] = vmalloc(size);
	if (pinfo->update_image_mask == NULL) {
		WARN("fail to alloc mask buffer, size=%d\n", size);
		return NULL;
	}
	MASKDBG("ALLOC size=%d %p\n", size, pinfo->update_image_mask);
	if (++masklistptr == MASKLISTSTZE) masklistptr = 0;
	memset(pinfo->update_image_mask, value, size);
	return pinfo->update_image_mask;
}

void free_image_mask(struct pipe_info *pinfo)
{
	int i;
	if (pinfo->update_image_mask == NULL) return;
	MASKDBG("FREE %p\n", pinfo->update_image_mask);
	vfree(pinfo->update_image_mask);
	for (i=0; i<MASKLISTSTZE; i++) {
		if (mask_addr_list[i] == pinfo->update_image_mask) {
			mask_addr_list[i] = NULL;
			break;
		}
	}
	pinfo->update_image_mask = NULL;
}

void free_all_image_masks(void)
{
	int i;
	for (i=0; i<MASKLISTSTZE; i++) {
		if (mask_addr_list[i]) {
			MASKDBG("FREE %p\n", mask_addr_list[i]);
			vfree(mask_addr_list[i]);
			mask_addr_list[i] = NULL;
		}
	}
}

static struct pipeline_manager *get_pipeline_manager(unsigned int disp)
{
	return (disp < MAX_PIPELINE_MGR)?g_pipeline_mgr[disp]:NULL;
}

static int __init_wavedata_buffer(struct wavedata_queue *queue, struct eink_panel_info info)
{
	int buf_id = 0, hsync = 0, vsync = 0;
	unsigned int wavedata_buf_size = 0;
	int ret = -1;

	/*init wavedata ring queue,it includes several wavedata buffer and queue infomation.*/
	memset(queue, 0, sizeof(struct wavedata_queue));

	spin_lock_init(&queue->slock);
	queue->head = 0;
	queue->tail = 0;
	queue->size.width = info.width;
	queue->size.height = info.height;
	/* align param need match with drawer's pitch */
	queue->size.align = 4;

	hsync = info.lsl + info.lbl + info.ldl + info.lel;
	vsync = info.fsl + info.fbl + info.fdl + info.fel;
	DBG("lsl=%d, lbl=%d, ldl=%d, lel=%d\n", info.lsl, info.lbl,  info.ldl, info.lel);
	DBG("fsl=%d, fbl=%d, fdl=%d, fel=%d\n", info.fsl, info.fbl,  info.fdl, info.fel);

	switch (info.data_len) {
	case 8:
		queue->wavedata_buf_size = 2 * hsync * vsync;	// 8 bit data + 8 bit control data = 16 bit
		break;
	case 16:
		queue->wavedata_buf_size = 4 * hsync * vsync;	// 16 bit data + 8 bit control data + 8 bit reserved = 32 bit
		break;
	default:
		queue->wavedata_buf_size = 4 * hsync * vsync;	// 16 bit data + 8 bit control data + 8 bit reserved = 32 bit
		WARN("unkown eink data len(%d)\n", info.data_len);
		break;
	}

	/*init wave data, if need lager memory,open the LARGE_MEM_TEST.*/
	for (buf_id = 0; buf_id < WAVE_DATA_BUF_NUM; buf_id++) {
		queue->wavedata_vaddr[buf_id] = (void *)disp_eink_malloc("wave", queue->wavedata_buf_size, &queue->wavedata_paddr[buf_id]);
		if (queue->wavedata_vaddr[buf_id] == NULL) {
			WARN("malloc eink wavedata memory fail, size=%d, id=%d\n", queue->wavedata_buf_size, buf_id);
			ret =  -ENOMEM;
			goto alloc_fail;
		}
		memset((void *)queue->wavedata_vaddr[buf_id], 0, queue->wavedata_buf_size);

		ret = disp_al_init_eink_ctrl_data(0, queue->wavedata_vaddr[buf_id], &info, buf_id);
		if (ret != 0) {
			WARN("fail to init control data, id=%d\n", buf_id);
			//goto alloc_fail;
		}
		disp_eink_cache_sync(queue->wavedata_vaddr[buf_id], (((u8 *)queue->wavedata_vaddr[buf_id]) + queue->wavedata_buf_size));
		FDBG("wavedata id=%d, virt-addr=0x%x, phy-addr=0x%x\n", buf_id, ((u32)queue->wavedata_vaddr[buf_id]), queue->wavedata_paddr[buf_id]);
	}

#ifdef TEST_EDMA
	g_wavedata_vaddr = (void *)disp_eink_malloc("wave", queue->wavedata_buf_size, (void *)&g_wavedata_paddr);
	if (g_wavedata_vaddr == NULL) {
		WARN("malloc debug wavedata memory fail, size=%d\n", queue->wavedata_buf_size);
	}
#endif

	return 0;

alloc_fail:
	return ret;
}

void reset_wavedata_buffer(char *buf, struct eink_panel_info pinfo)
{
	u16 *data = NULL;
	u16 tmp = 0;
	u32 x = 0, y = 0, start_y = 0, end_y = 0, start_x = 0, end_x = 0;
	u32 pitch = 0, offset = 0;

	if (buf == NULL) {
		WARN("reset_wavedata_buffer: input param is null\n");
		return;
	}

	pitch = pinfo.lsl + pinfo.lbl + pinfo.ldl + pinfo.lel;

	start_x = pinfo.lsl + pinfo.lbl;
	end_x = pinfo.lsl + pinfo.lbl + pinfo.ldl;

	start_y = pinfo.fsl + pinfo.fbl;
	end_y = pinfo.fsl + pinfo.fbl + pinfo.fdl;

	for (y = start_y; y < end_y; y++) {
		offset = y * pitch + start_x;
		data = (u16 *)((u16 *)buf + offset);
		for (x = start_x; x < end_x; x++) {
			tmp = *data & 0x00ff;
			*(data+x) = tmp;
		}
	}
}

void __clear_wavedata_buffer(struct wavedata_queue *queue)
{
	int i = 0;
	unsigned long flags = 0;

	spin_lock_irqsave(&queue->slock, flags);
	queue->head = 0;
	queue->tail = 0;
	queue->tmp_tail = 0;
	queue->tmp_head = 0;
	for (i = 0; i < WAVE_DATA_BUF_NUM; i++)
		queue->buffer_state[i] = WV_INIT_STATE;

	spin_unlock_irqrestore(&queue->slock, flags);
}


/* return a physic address for tcon used to display wavedata,then dequeue wavedata buffer */
static void *__request_buffer_for_display(struct wavedata_queue *queue)
{
	void *ret = NULL;
	unsigned long flags = 0;
	unsigned int head = 0, tail = 0, tmp_tail = 0;
	enum wv_buffer_state state;
	bool is_wavedata_buf_empty;

	spin_lock_irqsave(&queue->slock, flags);

	head = queue->head;
	tail = queue->tail;
	tmp_tail = queue->tmp_tail;

	state = queue->buffer_state[tmp_tail];
	is_wavedata_buf_empty = (head == tmp_tail) ? true : false;

	if (is_wavedata_buf_empty) goto out;
	if (state != WV_READY_STATE) goto out;

	ret = (void *)queue->wavedata_paddr[tmp_tail];
	disp_eink_cache_sync(queue->wavedata_vaddr[tmp_tail], (((u8 *)queue->wavedata_vaddr[tmp_tail]) + queue->wavedata_buf_size));
	queue->buffer_state[tmp_tail] = WV_DISPLAY_STATE;
	DBG("__request_buffer_for_display:%d\n", tmp_tail);
	queue->tmp_tail = (tmp_tail + 1) % WAVE_DATA_BUF_NUM;

out:
	spin_unlock_irqrestore(&queue->slock, flags);
	return ret;
}

/* return a physic address for eink engine used to decode one frame, then queue wavedata buffer */
static void *__request_buffer_for_decode(struct wavedata_queue *queue, u32 *vaddr)
{
	void *ret = NULL;
	unsigned long flags = 0;
	unsigned int head = 0, tail = 0, tmp_head = 0;
	bool is_wavedata_buf_full;
	enum wv_buffer_state state;

	spin_lock_irqsave(&queue->slock, flags);
	head = queue->head;
	tail = queue->tail;
	tmp_head = queue->tmp_head;

	is_wavedata_buf_full = ((tmp_head + 1)%WAVE_DATA_BUF_NUM == tail) ? true : false;
	state = queue->buffer_state[tmp_head];
	if (is_wavedata_buf_full || (state != WV_INIT_STATE)) goto out;

	*vaddr = (unsigned int)queue->wavedata_vaddr[tmp_head];
	ret = (void *)queue->wavedata_paddr[tmp_head];
	queue->buffer_state[tmp_head] = WV_DECODE_STATE;
	DBG("__request_buffer_for_decode:%d\n", tmp_head);
	queue->tmp_head = (tmp_head + 1)%WAVE_DATA_BUF_NUM;
	#ifdef TEST_EDMA
	vaddr = g_wavedata_vaddr;
	ret = g_wavedata_paddr;
	#endif

out:
	spin_unlock_irqrestore(&queue->slock, flags);
	return ret;
}

static s32 __queue_wavedata_buffer(struct wavedata_queue *queue)
{
	int ret = 0;
	unsigned long flags = 0;
	unsigned int head = 0, tail = 0, tmp_head = 0;
	bool all_done_flag = false;

	spin_lock_irqsave(&queue->slock, flags);

	head = queue->head;
	tail = queue->tail;
	tmp_head = queue->tmp_head;

	if (queue->buffer_state[head] == WV_DECODE_STATE) {
		DBG("__queue_wavedata_buffer:%d\n", head);
		queue->buffer_state[head] = WV_READY_STATE;
		queue->head = (head + 1) % WAVE_DATA_BUF_NUM;
		disp_eink_cache_sync(queue->wavedata_vaddr[head], (((u8 *)queue->wavedata_vaddr[head]) + queue->wavedata_buf_size));
	}

out:

	spin_unlock_irqrestore(&queue->slock, flags);

	return ret;
}

static s32 __clean_used_wavedata_buffer(struct wavedata_queue *queue)
{
	int ret = 0;
	unsigned int head = 0, tail = 0, tmp_tail = 0;
	enum wv_buffer_state state = 0;
	unsigned long flags = 0;

	spin_lock_irqsave(&queue->slock, flags);

	head = queue->head;
	tail = queue->tail;
	tmp_tail = queue->tmp_tail;
	state = queue->buffer_state[tail];
	if (state == WV_DISPLAY_STATE) {
		queue->buffer_state[tail] = WV_INIT_STATE;
		DBG("__clean_used_wavedata_buffer:%d\n", tail);
		queue->tail = (tail + 1) % WAVE_DATA_BUF_NUM;
	}

	spin_unlock_irqrestore(&queue->slock, flags);

	return ret;
}

static void __prepare_and_trigger_decode(struct pipeline_manager *mgr, unsigned long new_idx_addr, unsigned long wav_data_paddr, struct eink_panel_info *param)
{
	DBG("## prepare and trigger decode IDX=%x\n", new_idx_addr);
	disp_al_eink_prepare_decode(mgr->disp, new_idx_addr, wav_data_paddr, param);
	disp_al_eink_triger_decode(mgr->disp);
}

/*
* This function will be called in IRQ context, do print anything , because it will let CPU sleep
*/
static int g_frames;
static int write_edma(struct pipeline_manager *mgr)
{
	int ret = 0, cur_line = 0, start_delay = 0;
	unsigned long wavedata_paddr = 0;
	unsigned int f_flags = 0;
	unsigned int addr = 0;

	g_frames++;
	g_frames = g_frames % MAX_TOTAL_FRAME;

	wavedata_paddr = (unsigned long)__request_buffer_for_display(&mgr->wavedata_ring_buffer);
	if (! wavedata_paddr) {
		DBG("frame no wavedata!\n");
		mgr->list.miss_wavedata_flag[g_frames] = (u8)wavedata_paddr;
		mgr->list.all_miss_wavedata_cnt++;
		return -EBUSY;
	}

	start_delay = disp_al_lcd_get_start_delay(mgr->disp, NULL);
	ret = disp_al_eink_edma_cfg_addr(mgr->disp, wavedata_paddr);

	cur_line = disp_al_lcd_get_cur_line(mgr->disp, NULL);
	while (cur_line < start_delay) {
		cur_line = disp_al_lcd_get_cur_line(mgr->disp, NULL);
	}
	ret = disp_al_dbuf_rdy();
#if 0
	if (cur_line < start_delay) {
		//__wrn("cfg edma too quicker.\n");
		mgr->list.miss_edma_flag[g_frames] = 1;
		mgr->list.all_miss_edma_cnt++;
	} else {
		ret = disp_al_dbuf_rdy();
	}
#endif

	/*
	for (addr = 0x00; addr <= 0x44; addr += 4) {
		mgr->list.edma_reg_val[g_frames][addr] = readl(addr | 0xf1400400);
	}
	*/

	return ret;
}

static int write_edma_first(struct pipeline_manager *mgr)
{
	int ret = 0;
	unsigned long wavedata_paddr = 0;
	unsigned int addr = 0;

	g_frames = 0;

	wavedata_paddr = (unsigned long)__request_buffer_for_display(&mgr->wavedata_ring_buffer);
	if (! wavedata_paddr) {
		WARN("first frame(%d) no wavedata!\n", g_frames);
		mgr->list.miss_wavedata_flag[g_frames] = (u8)wavedata_paddr;
		mgr->list.all_miss_wavedata_cnt++;
		return -EBUSY;
	}

	ret = disp_al_edma_config(mgr->disp, wavedata_paddr, &mgr->panel_info);
	ret = disp_al_edma_write(mgr->disp, 1);
	ret = disp_al_dbuf_rdy();

	/*
	for (addr = 0x00; addr <= 0x44; addr += 4) {
		mgr->list.edma_reg_val[g_frames][addr] = readl(addr | 0xf1400400);
	}
	*/

	return ret;
}

int write_edma_second(struct pipeline_manager *mgr)
{
	int ret = 0, cur_line = 0, start_delay = 0;
	unsigned long wavedata_paddr = 0;
	unsigned int addr = 0;

	g_frames++;
	g_frames = g_frames % MAX_TOTAL_FRAME;

	cur_line = disp_al_lcd_get_cur_line(mgr->disp, 0);
	start_delay = disp_al_lcd_get_start_delay(mgr->disp, 0);

	while (cur_line < start_delay)
			cur_line = disp_al_lcd_get_cur_line(mgr->disp, 0);

	wavedata_paddr = (unsigned long)__request_buffer_for_display(&mgr->wavedata_ring_buffer);
	if (! wavedata_paddr) {
		WARN("second frame(%d) no wavedata!\n", g_frames);
		mgr->list.miss_wavedata_flag[g_frames] = (u8)wavedata_paddr;
		mgr->list.all_miss_wavedata_cnt++;
		return -EBUSY;
	}

	ret = disp_al_eink_edma_cfg_addr(mgr->disp, wavedata_paddr);
	ret = disp_al_dbuf_rdy();

	/*
	for (addr = 0x00; addr <= 0x44; addr += 4) {
		mgr->list.edma_reg_val[g_frames][addr] = readl(addr | 0xf1400400);
	}
	*/

	return ret;
}

/*
* update index and wait for update to pipeline manager
*/
static int update_index_addr_sync(struct pipeline_manager *mgr, u32 id, unsigned long index_paddr, char *index_vaddr)
{
	u32 timeout = 200;	// unit is ms
	int ret = 0;
	unsigned long flag = 0;

	DBG("update_index_addr_sync id=%d vaddr=%x\n", id, index_vaddr);

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	mgr->list.index_addr.new_paddr = index_paddr;
	mgr->list.index_addr.new_vaddr = index_vaddr;
	init_completion(&mgr->list.index_addr.comp);
	mgr->list.index_addr.update_flag = true;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	ret = wait_for_completion_timeout(&mgr->list.index_addr.comp, msecs_to_jiffies(timeout));
	if (!ret) {
		spin_lock_irqsave(&mgr->list.list_lock, flag);
		mgr->list.index_addr.update_flag = false;
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		DBG("wait for index address update timeout, t=%d ms\n", timeout);
		ret = 0;
	} else {
		ret = 0;
	}
	return ret;
}

/*
* directly update index addr to pipeline, this can only be called when E-ink engine is NOT started
*/
static void update_index_addr(struct pipeline_manager *mgr, unsigned long index_paddr, char *index_vaddr)
{
	unsigned long flag = 0;

	DBG("update_index_addr IDX=%x\n", index_paddr);

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	mgr->list.index_addr.paddr = index_paddr;
	mgr->list.index_addr.vaddr = index_vaddr;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static bool get_eink_engine_state(struct pipeline_manager *mgr)
{
	bool state = 0;
	unsigned long flag = 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	state = mgr->list.ee_proccessing;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return state;
}
/*
EINK_POWER_OFF = 0,
EINK_POWER_ON = 1,
*/
static void set_eink_power_state(struct pipeline_manager *mgr, unsigned int state)
{
	struct disp_device *plcd = NULL;

	if (mgr == NULL) {
		ERR("set_eink_power_state: input param is null\n");
		return;
	}

	mutex_lock(&mgr->power_mlock);
	switch (state) {
	case EINK_POWER_ON:
		if (mgr->power_state == EINK_POWER_OFF) {
			LCD->enable(LCD);
			mgr->power_state = EINK_POWER_ON;
		}
		if (mgr->power_on_wait_flag) {
			complete(&mgr->power_on_comp);
			mgr->power_on_wait_flag = false;
		}
		break;
	case EINK_POWER_OFF:
		if (mgr->power_state == EINK_POWER_ON) {
			LCD->disable(LCD);
			mgr->power_state = EINK_POWER_OFF;
		}

		if (mgr->power_off_wait_flag) {
			complete(&mgr->power_off_comp);
			mgr->power_off_wait_flag = false;
		}
		break;
	default:
		WARN("unkown power state(%d)\n", state);
		break;
	}
	mutex_unlock(&mgr->power_mlock);
}


static int wait_for_eink_power_off(struct pipeline_manager *mgr)
{
	int ret = 0;
	int t = 1000;

	if (mgr == NULL) {
		ERR("wait_for_eink_power_off: input param is null\n");
		return -1;
	}

	mutex_lock(&mgr->power_mlock);
	if ((mgr->power_state == EINK_POWER_OFF)) {
		DBG("eink is power off already\n");
		mutex_unlock(&mgr->power_mlock);
		return 0;
	}

	init_completion(&mgr->power_off_comp);
	mgr->power_off_wait_flag = true;
	mutex_unlock(&mgr->power_mlock);

	ret = wait_for_completion_timeout(&mgr->power_off_comp, msecs_to_jiffies(t));
	if (!ret) {
		WARN("wait for eink power off timeout, t=%d ms\n", t);
		ret = -1;
	} else {
		DBG("wait for eink power off ok\n");
		ret = 0;
	}

	return ret;
}

static int wait_for_eink_power_on(struct pipeline_manager *mgr)
{
	int ret = 0;
	int t = 1000;

	if (mgr == NULL) {
		ERR("wait_for_eink_power_on: input param is null\n");
		return -1;
	}

	mutex_lock(&mgr->power_mlock);
	if ((mgr->power_state == EINK_POWER_ON)) {
		mutex_unlock(&mgr->power_mlock);
		return 0;
	}

	init_completion(&mgr->power_on_comp);
	mgr->power_on_wait_flag = true;
	mutex_unlock(&mgr->power_mlock);

	ret = wait_for_completion_timeout(&mgr->power_on_comp, msecs_to_jiffies(t));
	if (!ret) {
		WARN("wait for eink power on timeout, t=%d ms\n", t);
		ret = -1;
	} else {
		DBG("wait for eink power on ok\n");
		ret = 0;
	}

	return ret;
}



#ifdef DEBUG_PIPELINE
static void print_free_pipe_list(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tpipe;
	unsigned long flag = 0;
	int i = 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.free_list)) {
		FDBG("FREE_LIST is empty\n");
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pipe, tpipe, &mgr->list.free_list, node) {
		FDBG("FREE_LIST: pipe %d is free\n", pipe->pipe_id);
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static void print_used_pipe_list(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tpipe;
	unsigned long flag = 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.used_list)) {
		FDBG("USED_LIST is empty\n");
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pipe, tpipe, &mgr->list.used_list, node) {
		FDBG("USED_LIST: pipe %d is used\n", pipe->pipe_id);
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static void print_free_soft_pipe_list(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tpipe;
	unsigned long flag = 0;
	int i = 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.free_list)) {
		FDBG("FREE_SOFT_PIPE_LIST is empty\n");
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pipe, tpipe, &mgr->list.soft_pipe_free_list, node) {
		FDBG("FREE_SOFT_PIPE_LIST: soft pipe %d is free\n", pipe->pipe_id);
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static void print_used_soft_pipe_list(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tpipe;
	unsigned long flag = 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.used_list)) {
		FDBG("USED_SOFT_PIPE_LIST is empty\n");
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pipe, tpipe, &mgr->list.soft_pipe_used_list, node) {
		FDBG("USED_SOFT_PIPE_LIST: soft pipe %d is used\n", pipe->pipe_id);
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}


#endif


inline bool is_invalid_pipe_id(struct pipeline_manager *mgr, int id)
{
	return ((id < 0) || (id >= mgr->max_pipe_num));
}

inline bool is_invalid_soft_pipe_id(struct pipeline_manager *mgr, int id)
{
	return ((id < 0) || (id >= SOFT_PIPELINE_NUM));
}


static u32 query_free_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pinfo = NULL, *tmp_pinfo = NULL;
	u32 pipe_free_state = 0;
	unsigned long flag = 0;

	if (mgr == NULL) {
		WARN("input para is null\n");
		return 0;
	}

	pipe_free_state = 0;
	spin_lock_irqsave(&mgr->list.list_lock, flag);

	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.free_list, node) {
		pipe_free_state = pipe_free_state | (1 << pinfo->pipe_id);
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return pipe_free_state;
}

static u32 query_used_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pinfo = NULL, *tmp_pinfo = NULL;
	u32 pipe_used_state = 0;
	unsigned long flag = 0;

	if (mgr == NULL) {
		ERR("query_used_pipe: input para is null\n");
		return 0;
	}

	pipe_used_state = 0;
	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.used_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.used_list, node) {
		pipe_used_state = pipe_used_state | (1 << pinfo->pipe_id);
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return pipe_used_state;
}

static uint64_t pack_pipe_coordinates(struct pipe_info *info, int type)
{
	struct area_info *update_area = &info->update_area;
	uint64_t id = info->pipe_id & 31;
	uint64_t x = min(update_area->x_top, update_area->x_bottom);
	uint64_t y = min(update_area->y_top, update_area->y_bottom);
	uint64_t w = abs(update_area->x_bottom - update_area->x_top) + 1;
	uint64_t h = abs(update_area->y_bottom - update_area->y_top) + 1;
	uint64_t wf = eink_mode_to_num(info->mode) & 255;
	uint64_t frames_left = info->total_frames - info->fresh_frame_cnt;
	if (frames_left > 255) frames_left = 255;
	return (x << 0) | (y << 11) | (w << 22) | (h << 33) | (wf << 44) | (id << 48) | (frames_left << 54) | ((u64)type << 62);
}

static int get_pipe_list(struct pipeline_manager *mgr, u64 *outptr, int maxcount)
{
	struct pipe_info *pinfo = NULL, *tmp_pinfo = NULL;
	struct eink_8bpp_image *img;
	int count = 0;
	unsigned long flag = 0;

	if (mgr == NULL) return 0;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.used_list, node) {
		if (count >= maxcount) break;
		*outptr++ = pack_pipe_coordinates(pinfo, 2);
		count++;
	}
	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.soft_pipe_used_list, node) {
		if (count >= maxcount) break;
		*outptr++ = pack_pipe_coordinates(pinfo, 3);
		count++;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return count;
}

static int request_pipe(struct pipeline_manager *mgr)
{
	unsigned long flags = 0;
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flag = 0;
	int id = -1;

	if (mgr == NULL) return -1;

#ifdef DEBUG_PIPELINE
	WARN("before request pipe\n");
	print_free_pipe_list(mgr);
	print_used_pipe_list(mgr);
#endif

	spin_lock_irqsave(&mgr->list.list_lock, flag);

	if (list_empty(&mgr->list.free_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		WARN("free pipe list is empty\n");
		return -2;
	}

	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.free_list, node) {
		if (!(pipe->configure_flag || pipe->active_flag)) {
			id = pipe->pipe_id;

			//remove from free_list and add to used_list
			list_move_tail(&pipe->node, &mgr->list.used_list);
			break;
		} else {
			WARN("something is wrong in free list\n");
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

#ifdef DEBUG_PIPELINE
	WARN("after request pipe, id=%d\n", id);
	print_free_pipe_list(mgr);
	print_used_pipe_list(mgr);
#endif

	DBG("request pipe id=%d\n", pipe->pipe_id);
	return id;
}

/*
* must protect by caller
*/
static void __release_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	unsigned int id = 0;

	free_image_mask(pipe);

	//disable this pipe in HW
	disp_al_eink_pipe_disable(mgr->disp, pipe->pipe_id);

	//initial and add to free list
	pipe->active_flag = false;
	pipe->collision_flag = 0;
	pipe->configure_flag = false;
	pipe->overlap_flag = 0;
	pipe->dec_frame_cnt = 0;
	pipe->fresh_frame_cnt = 0;
	pipe->total_frames = 0;
	pipe->update_order = 0;

	DBG("P%d release\n", pipe->pipe_id);
	complete(&pipeline_empty_completion);
	return;
}

static void release_pipe(struct pipeline_manager *mgr, int id)
{
	unsigned long flags = 0, flag = 0;
	struct pipe_info *pipe = NULL, *tmp_pipe = NULL;

	CHECK_PARAM_NOT_NULL(mgr);

	if (is_invalid_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		if (id != pipe->pipe_id) {
			//clear overlap and collision flag with other pipe
			//pipe->collision_flag = pipe->collision_flag & (~(1<<id));
			//pipe->overlap_flag = pipe->overlap_flag & (~(1<<id));
			continue;
		}

		 __release_pipe(mgr, pipe);

		 //remove from used_list and add to free_list
		 list_move_tail(&pipe->node, &mgr->list.free_list);
		break;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}


static void __release_soft_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	unsigned int id = 0;

	free_image_mask(pipe);

	//initial and add to free list
	pipe->active_flag = false;
	pipe->collision_flag = 0;
	pipe->configure_flag = false;
	pipe->overlap_flag = 0;
	pipe->dec_frame_cnt = 0;
	pipe->fresh_frame_cnt = 0;
	pipe->total_frames = 0;
	pipe->update_order = 0;

	DBG("S%d release\n", pipe->pipe_id);

	return;
}


static void release_soft_pipe(struct pipeline_manager *mgr, int id)
{
	unsigned long flags = 0, flag = 0;
	struct pipe_info *pipe = NULL, *tmp_pipe = NULL;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return;
	}

	if (is_invalid_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		if (id != pipe->pipe_id) {
			//clear overlap and collision flag with other pipe
			//pipe->collision_flag = pipe->collision_flag & (~(1<<id));
			//pipe->overlap_flag = pipe->overlap_flag & (~(1<<id));
			continue;
		}

		 __release_soft_pipe(mgr, pipe);

		 //remove from used_list and add to free_list
		 list_move_tail(&pipe->node, &mgr->list.soft_pipe_free_list);
		break;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}


static void release_all_pipe(struct pipeline_manager *mgr)
{
	unsigned long flags = 0, flag = 0;
	struct pipe_info *pipe = NULL, *tmp_pipe = NULL;

	if (mgr == NULL) return;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		if (pipe->active_flag) {
			 __release_pipe(mgr, pipe);

			 //remove from used_list and add to free_list
			list_move_tail(&pipe->node, &mgr->list.free_list);
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static void release_all_soft_pipe(struct pipeline_manager *mgr)
{
	unsigned long flags = 0, flag = 0;
	struct pipe_info *pipe = NULL, *tmp_pipe = NULL;

	if (mgr == NULL) return;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		if (pipe->active_flag) {
			 __release_soft_pipe(mgr, pipe);
			 //remove from used_list and add to free_list
			list_move_tail(&pipe->node, &mgr->list.soft_pipe_free_list);
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
}

static u32 query_free_soft_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pinfo = NULL, *tmp_pinfo = NULL;
	u32 pipe_free_state = 0;
	unsigned long flag = 0;

	if (mgr == NULL) return 0;

	pipe_free_state = 0;
	spin_lock_irqsave(&mgr->list.list_lock, flag);

	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.soft_pipe_free_list, node) {
		pipe_free_state = pipe_free_state | (1 << pinfo->pipe_id);
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return pipe_free_state;
}


static u32 query_used_soft_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pinfo = NULL, *tmp_pinfo = NULL;
	u32 pipe_used_state = 0;
	unsigned long flag = 0;

	if (mgr == NULL) return 0;

	pipe_used_state = 0;
	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (list_empty(&mgr->list.soft_pipe_used_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	list_for_each_entry_safe(pinfo, tmp_pinfo, &mgr->list.soft_pipe_used_list, node) {
		pipe_used_state = pipe_used_state | (1 << pinfo->pipe_id);
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return pipe_used_state;
}


static int request_soft_pipe(struct pipeline_manager *mgr)
{
	unsigned long flags = 0;
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flag = 0;
	int id = -1;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);

	if (list_empty(&mgr->list.soft_pipe_free_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		WARN("free soft pipe list is empty\n");
		return -2;
	}

	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_free_list, node) {
		if (!(pipe->configure_flag || pipe->active_flag)) {
			id = pipe->pipe_id;
			//remove from free_list and add to used_list
			list_move_tail(&pipe->node, &mgr->list.soft_pipe_used_list);
			break;
		} else {
			WARN("something is wrong in soft pipe free list\n");
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	DBG("S%d request\n", pipe->pipe_id);
	return id;
}


static int init_soft_pipe(struct pipeline_manager *mgr, int id, struct pipe_info info)
{
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flags = 0, flag = 0;
	u32 order = 0;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	if (is_invalid_soft_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return -2;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		if (pipe->pipe_id != id) {
			continue;
		}
		mgr->cur_mode = info.mode;
		pipe->active_flag = false;
		pipe->update_order = info.update_order;
		pipe->mode = info.mode;

		memcpy(&pipe->update_area, &info.update_area, sizeof(info.update_area));
		memcpy(&pipe->overlap_area, &info.overlap_area, sizeof(info.overlap_area));
		memcpy(&pipe->org_update_area, &info.org_update_area, sizeof(info.org_update_area));

		//the follow info must be processed by index thread, so that it can reduce time
		pipe->overlap_flag = info.overlap_flag;
		pipe->collision_flag = info.collision_flag;
		pipe->update_image_mask = info.update_image_mask;
		pipe->total_frames = info.total_frames;
		pipe->waveform_paddr = info.waveform_paddr;		//waveform first phy address
		pipe->waveform_vaddr = info.waveform_vaddr;		//waveform first virtual address
		pipe->dec_frame_cnt = 0;
		pipe->fresh_frame_cnt = 0;

		pipe->soft_pipe_cur_waveform_paddr = pipe->waveform_paddr;

		//pipe has been configed now, and active it at the next VSYNC blanking period
		pipe->configure_flag = true;
		DBG("S%d init frames=%d UPD:(%d,%d)~(%d,%d), OVP:(%d,%d)~(%d,%d)\n",
				pipe->pipe_id, pipe->total_frames,
				pipe->update_area.x_top, pipe->update_area.y_top,
				pipe->update_area.x_bottom, pipe->update_area.y_bottom,
				pipe->overlap_area.x_top, pipe->overlap_area.y_top,
				pipe->overlap_area.x_bottom, pipe->overlap_area.y_bottom);

		break;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return 0;
}

static int __active_soft_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	if ((true != pipe->configure_flag) || (true == pipe->active_flag)) {
		return -1;
	}

	//this pipe is active now
	pipe->active_flag = true;
	DBG("S%d active\n", pipe->pipe_id);
	return 0;
}

static int __inactive_soft_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	if (true != pipe->configure_flag) {
		return -1;
	}

	//this pipe is inactive now
	pipe->active_flag = false;
	DBG("S%d inactive\n", pipe->pipe_id);
	return 0;
}

static int active_soft_pipe(struct pipeline_manager *mgr, int id, struct frame_cnt *frame)
{
	struct pipe_info *pipe, *tmp_pipe;
	void *wvdata_paddr = NULL;
	unsigned int wvdata_vaddr = NULL;
	unsigned long dec_left_frames = 0, tframes = 0;
	unsigned long flags = 0, flag = 0;
	unsigned int wave_buf_fail_cnt = 0;
	unsigned int tmp_total = 0, tmp_dec_cnt = 0, tmp_fresh_cnt = 0, tmp_cur_total = 0;
	int ret = -1;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	if (is_invalid_soft_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return -2;
	}

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	tmp_total = mgr->list.all_total_frames;
	tmp_fresh_cnt = mgr->list.all_fresh_frame_cnt;
	tmp_dec_cnt = mgr->list.all_decode_frame_cnt;
	if (((tmp_fresh_cnt + 5) < tmp_total) && (tmp_fresh_cnt != 0)) {
		//normal
	} else {
		if ((tmp_fresh_cnt == 0) || (tmp_fresh_cnt >= tmp_total)) {
			//normal
		} else {
			mgr->list.all_total_frames = (tmp_total += 5);
			//spin_unlock_irqrestore(&mgr->list.frame_slock, flags);
			DBG("active_soft_pipe: + tmp_fresh_cnt=%d tmp_total=%d\n", tmp_fresh_cnt, tmp_total);
			//return -3;
		}
	}
	frame->all_total_frames = tmp_total;
	frame->all_fresh_frame_cnt = tmp_fresh_cnt;
	frame->all_decode_frame_cnt = tmp_dec_cnt;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		if (pipe->pipe_id != id) {
			continue;
		}

		ret = __active_soft_pipe(mgr, pipe);
		if (ret == 0) {
			tframes =  pipe->total_frames;
		}
		break;
	}

	if (tframes == 0) {
		WARN("[ERROR]total frame of pipe %d is zero or not found this pipe\n", id);
		ret = -1;
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return ret;
	}

	if (false == mgr->list.ee_proccessing) {
		if ((mgr->list.index_addr.vaddr == 0) || (mgr->list.index_addr.paddr == 0)) {
			WARN("please set index addr and wavedata addr first\n");
		}
		wvdata_paddr = (unsigned long)__request_buffer_for_decode(&mgr->wavedata_ring_buffer, &wvdata_vaddr);
		if (wvdata_paddr == NULL) {
			//request buffer fail, set this pipe to inactive, active it next time
			WARN("no valid decode buffer, set S%d to inactive\n", pipe->pipe_id);
			__inactive_soft_pipe(mgr, pipe);
			ret = -1;
			spin_unlock_irqrestore(&mgr->list.list_lock, flag);
			return ret;
		}

	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	//active one pipe successfully, update total frames
	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	tmp_total = mgr->list.all_total_frames;
	tmp_fresh_cnt = mgr->list.all_fresh_frame_cnt;
	tmp_dec_cnt = mgr->list.all_decode_frame_cnt;
	if (((tmp_fresh_cnt + 2) < tmp_total) && (tmp_fresh_cnt != 0)) {
		mgr->list.all_total_frames +=  tframes;
		ret = 0;
	} else {
		if ((tmp_fresh_cnt == 0) || (tmp_fresh_cnt >= tmp_total)) {
			mgr->list.all_total_frames = tframes;
			mgr->list.all_fresh_frame_cnt = 0;
			mgr->list.all_decode_frame_cnt = 0;
			ret = 0;
		} else {
			//TODO: too late to insert, pls wait power off
			//mgr->list.all_total_frames = tframes;
			//mgr->list.all_fresh_frame_cnt = 0;
			//mgr->list.all_decode_frame_cnt = 0;
			ret = -4;
			WARN("inserting pipe(%d) is not fast, total=%d, fresh=%d, decode=%d\n",
				id, tmp_total, tmp_fresh_cnt, tmp_dec_cnt);
		}
	}
	tmp_cur_total = mgr->list.all_total_frames;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	if (ret == 0) {
		spin_lock_irqsave(&mgr->list.list_lock, flag);
		if (false == mgr->list.ee_proccessing) {
			//reset_wavedata_buffer(wvdata_vaddr, mgr->panel_info);
			mgr->list.wavedata_addr.paddr = wvdata_paddr;
			mgr->list.wavedata_addr.vaddr = wvdata_vaddr;
			__prepare_and_trigger_decode(mgr, mgr->list.index_addr.paddr, wvdata_paddr, &mgr->panel_info);

			mgr->list.ee_proccessing = true;
		}
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	}

	return ret;
}

static int update_and_active_soft_pipe(struct pipeline_manager *mgr, int id, unsigned long index_paddr, char *index_vaddr, struct pipe_info pinfo,  struct frame_cnt *frame)
{
	static u32 last_decode_irq_counter = 0;
	int ret = 0;

	if (false == get_eink_engine_state(mgr)) {
		//eink engine is not enable
		update_index_addr(mgr, index_paddr, index_vaddr);
		ret = active_soft_pipe(mgr, id, frame);
	} else {
		if (mgr->decode_irq_counter == last_decode_irq_counter) {
			// too fast, update index and wait
			ret = update_index_addr_sync(mgr, id, index_paddr, index_vaddr);
			if (ret) {
				//update index buffer timeout
				if (false == get_eink_engine_state(mgr)) {
					update_index_addr(mgr, index_paddr, index_vaddr);
					ret = active_soft_pipe(mgr, id, frame);
					WARN("wait for update index timeout, re-active soft pipe(%d)\n", id);
				} else {
					WARN("engine is on, but wait for update index timeout,soft pipe=%d\n", id);
				}
			} else {
				DBG("update index addr and wait ok, soft pipe=%d\n", id);
			}
		} else {
			update_index_addr(mgr, index_paddr, index_vaddr);
		}
	}

	last_decode_irq_counter = mgr->decode_irq_counter;
	return ret;
}



static int init_pipe(struct pipeline_manager *mgr, int id, struct pipe_info info)
{
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flags = 0, flag = 0;
	u32 order = 0;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	if (is_invalid_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return -2;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		if (pipe->pipe_id != id) {
			continue;
		}
		mgr->cur_mode = info.mode;
		pipe->active_flag = false;
		pipe->update_order = info.update_order;
		pipe->mode = info.mode;
		memcpy(&pipe->update_area, &info.update_area, sizeof(info.update_area));
		memcpy(&pipe->overlap_area, &info.overlap_area, sizeof(info.overlap_area));
		memcpy(&pipe->org_update_area, &info.org_update_area, sizeof(info.org_update_area));

		//the follow info must be processed by index thread, so that it can reduce time
		pipe->overlap_flag = info.overlap_flag;
		pipe->collision_flag = info.collision_flag;
		pipe->update_image_mask = info.update_image_mask;
		pipe->total_frames = info.total_frames;
		pipe->waveform_paddr = info.waveform_paddr;		//waveform first phy address
		pipe->waveform_vaddr = info.waveform_vaddr;		//waveform first virtual address
		pipe->dec_frame_cnt = 0;
		pipe->fresh_frame_cnt = 0;

		//config this pipe in HW, but DO NOT active it
		disp_al_eink_pipe_config(mgr->disp,  pipe->pipe_id, pipe->update_area);
		disp_al_eink_pipe_config_wavefile(mgr->disp, pipe->waveform_paddr, pipe->pipe_id);

		//pipe has been configed now, and active it at the next VSYNC blanking period
		pipe->configure_flag = true;
		#if 1
		DBG("P%d init frames=%d UPD:(%d,%d)~(%d,%d), OVP:(%d,%d)~(%d,%d)\n",
				pipe->pipe_id, pipe->total_frames,
				pipe->update_area.x_top, pipe->update_area.y_top,
				pipe->update_area.x_bottom, pipe->update_area.y_bottom,
				pipe->overlap_area.x_top, pipe->overlap_area.y_top,
				pipe->overlap_area.x_bottom, pipe->overlap_area.y_bottom);
		#endif
		break;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return 0;
}

static int __active_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	if (true != pipe->configure_flag) {
		DBG("!configure_flag\n");
		return -1;
	}
	if (true == pipe->active_flag) {
		DBG("!active_flag\n");
		return -1;
	}

	//active this pipe in HW, even this pipe will calculate by SW
	//disp_al_eink_pipe_config_wavefile(mgr->disp, pipe->waveform_addr, pipe->pipe_id);
	disp_al_eink_pipe_enable(mgr->disp, pipe->pipe_id);

	//this pipe is active now
	pipe->active_flag = true;
	DBG("P%d active\n", pipe->pipe_id);

	return 0;
}

static int __inactive_pipe(struct pipeline_manager *mgr, struct pipe_info *pipe)
{
	if (true != pipe->configure_flag) {
		return -1;
	}

	//active this pipe in HW, even this pipe will calculate by SW
	//disp_al_eink_pipe_config_wavefile(mgr->disp, pipe->waveform_addr, pipe->pipe_id);
	disp_al_eink_pipe_disable(mgr->disp, pipe->pipe_id);

	//this pipe is inactive now
	pipe->active_flag = false;
	DBG("P%d inactive\n", pipe->pipe_id);

	return 0;
}


/*
* active the pipe that has already configured,
* this function MUST be called before Eink engine is started
* if this function return fail, wait for moment and call again
*/
static int active_pipe(struct pipeline_manager *mgr, int id, struct frame_cnt *frame)
{
	struct pipe_info *pipe, *tmp_pipe;
	void *wvdata_paddr = NULL;
	unsigned int wvdata_vaddr = NULL;
	unsigned long dec_left_frames = 0, tframes = 0;
	unsigned long flags = 0, flag = 0;
	unsigned int wave_buf_fail_cnt = 0;
	unsigned int tmp_total = 0, tmp_dec_cnt = 0, tmp_fresh_cnt = 0, tmp_cur_total = 0;
	int ret = -1;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	if (is_invalid_pipe_id(mgr, id)) {
		WARN("pipe id(=%d) is invalid\n", id);
		return -2;
	}

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	tmp_total = mgr->list.all_total_frames;
	tmp_fresh_cnt = mgr->list.all_fresh_frame_cnt;
	tmp_dec_cnt = mgr->list.all_decode_frame_cnt;
	if (((tmp_fresh_cnt + 5) < tmp_total) && (tmp_fresh_cnt != 0)) {
		//normal
	} else {
		if ((tmp_fresh_cnt == 0) || (tmp_fresh_cnt >= tmp_total)) {
			//normal
		} else {
			mgr->list.all_total_frames = (tmp_total += 5);
			//spin_unlock_irqrestore(&mgr->list.frame_slock, flags);
			DBG("active_pipe: + tmp_fresh_cnt=%d tmp_total=%d\n", tmp_fresh_cnt, tmp_total);
			//return -3;
		}
	}
	frame->all_total_frames = tmp_total;
	frame->all_fresh_frame_cnt = tmp_fresh_cnt;
	frame->all_decode_frame_cnt = tmp_dec_cnt;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		if (pipe->pipe_id != id) {
			continue;
		}

		ret = __active_pipe(mgr, pipe);
		if (ret == 0) {
			tframes =  pipe->total_frames;
		}
		break;
	}

	if (tframes == 0) {
		WARN("[ERROR]total frame of pipe %d is zero or not found this pipe\n", id);
		ret = -1;
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return ret;
	}

	if (false == mgr->list.ee_proccessing) {
		if ((mgr->list.index_addr.vaddr == 0) || (mgr->list.index_addr.paddr == 0)) {
			WARN("please set index addr and wavedata addr first\n");
		}
		wvdata_paddr = (unsigned long)__request_buffer_for_decode(&mgr->wavedata_ring_buffer, &wvdata_vaddr);
		if (wvdata_paddr == NULL) {
			//request buffer fail, set this pipe to inactive, active it next time
			WARN("no valid decode buffer, set P%d to inactive\n", pipe->pipe_id);
			__inactive_pipe(mgr, pipe);
			ret = -1;
			spin_unlock_irqrestore(&mgr->list.list_lock, flag);
			return ret;
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	//active one pipe successfully, update total frames
	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	tmp_total = mgr->list.all_total_frames;
	tmp_fresh_cnt = mgr->list.all_fresh_frame_cnt;
	tmp_dec_cnt = mgr->list.all_decode_frame_cnt;
	if (((tmp_fresh_cnt + 2) < tmp_total) && (tmp_fresh_cnt != 0)) {
		mgr->list.all_total_frames +=  tframes;
		ret = 0;
	} else {
		if ((tmp_fresh_cnt == 0) || (tmp_fresh_cnt >= tmp_total)) {
			mgr->list.all_total_frames = tframes;
			mgr->list.all_fresh_frame_cnt = 0;
			mgr->list.all_decode_frame_cnt = 0;
			ret = 0;
		} else {
			//TODO: too late to insert, pls wait power off
			//mgr->list.all_total_frames = tframes;
			//mgr->list.all_fresh_frame_cnt = 0;
			//mgr->list.all_decode_frame_cnt = 0;
			ret = -4;
			WARN("inserting pipe  (%d) is not fast, total=%d, fresh=%d, decode=%d\n",
				id, tmp_total, tmp_fresh_cnt, tmp_dec_cnt);
		}
	}
	tmp_cur_total = mgr->list.all_total_frames;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	if (ret == 0) {
		spin_lock_irqsave(&mgr->list.list_lock, flag);
		if (false == mgr->list.ee_proccessing) {
			//reset_wavedata_buffer(wvdata_vaddr, mgr->panel_info);
			mgr->list.wavedata_addr.paddr = wvdata_paddr;
			mgr->list.wavedata_addr.vaddr = wvdata_vaddr;
			__prepare_and_trigger_decode(mgr, mgr->list.index_addr.paddr, wvdata_paddr, &mgr->panel_info);

			#ifdef SUPPORT_DEC_TIMER
			g_decode_sframe_cnt = 0;
			do_gettimeofday(&mgr->list.dec_stimer[g_decode_sframe_cnt]);
			g_decode_sframe_cnt++;
			#endif

			mgr->list.ee_proccessing = true;
		}
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	}

	return ret;
}

static int update_and_active_pipe(struct pipeline_manager *mgr, int id, unsigned long index_paddr, char *index_vaddr, struct pipe_info pinfo,  struct frame_cnt *frame)
{
	int ret = 0;

	if (false == get_eink_engine_state(mgr)) {
		//eink engine is not enable
		update_index_addr(mgr, index_paddr, index_vaddr);
		ret = active_pipe(mgr, id, frame);
	} else {
		//eink engine is enable, update index and wait
		ret = update_index_addr_sync(mgr, id, index_paddr, index_vaddr);
		if (ret) {
			//update index buffer timeout
			if (false == get_eink_engine_state(mgr)) {
				update_index_addr(mgr, index_paddr, index_vaddr);
				ret = active_pipe(mgr, id, frame);
				WARN("wait for update index timeout, re-active pipe(%d)\n", id);
			} else {
				WARN("engine is on, but wait for update index timeout, pipe=%d\n", id);
			}
		} else {
			DBG("update index addr and wait ok, pipe=%d\n", id);
		}
	}

	return ret;
}

static void  __change_wavedata_to_local_mode(char *dest, char *src, char bits_num)
{
	unsigned int gray_level = 0;
	unsigned int old_gray = 0, new_gray = 0;
	unsigned int offset = 0;

	if ((src == NULL) || (dest == NULL)) {
		WARN("input param is null\n");
		return;
	}

	if (bits_num == 5) {
		gray_level = 32;
	} else if (bits_num == 4) {
		gray_level = 16;
	} else {
		WARN("this bit num(%d) is no support\n", bits_num);
		return;
	}

	memcpy(dest, src, (gray_level * gray_level));

	for (new_gray = 0; new_gray < gray_level; new_gray++) {
		offset = (new_gray << bits_num) + new_gray;
		*(dest + offset) = 0;
	}
}

static void  __change_wavedata_to_du_mode(char *dest, char *src, char bits_num)
{
	unsigned int gray_level = 0;
	unsigned int old_gray = 0, new_gray = 0;
	unsigned int offset = 0;
	u8 wf_b_b = 0, wf_b_w = 0, wf_w_b = 0, wf_w_w = 0;

	if ((src == NULL) || (dest == NULL)) {
		WARN("input param is null\n");
		return;
	}

	memcpy(dest, src, (gray_level * gray_level));

	if (bits_num == 5) {
		wf_b_b = *(src + 0);
		wf_b_w = *(src + 0x1f);
		wf_w_b = *(src + 0x3e0);
		wf_w_w = *(src + 0x3ff);
	} else if (bits_num == 4) {
		wf_b_b = *(src + 0);
		wf_b_w = *(src + 0xf);
		wf_w_b = *(src + 0xf0);
		wf_w_w = *(src + 0xff);
	} else {
		WARN("this bit num(%d) is no support\n", bits_num);
		return;
	}

	*(dest + 0) = wf_w_b;
	*(dest + 1) = wf_b_w;
	*(dest + 2) = wf_w_b;
	*(dest + 3) = wf_w_w;

}


static void __calc_wavedata_5bit_8data(struct pipeline_manager *mgr, struct pipe_info *pipe, unsigned int wavefile_offset)
{
	register u8 *wavedata_addr = NULL;
	register u32 *indexdata_addr = NULL;
	register u8 *waveform_addr = NULL;
	register u32 *update_image_mask = NULL, mask_data = 0;
	register u8 t_wavedata1 = 0, t_wavedata2 = 0;
	register u8 tmp_wavedata = 0, wavedata = 0;
	register u8 image_mask1 = 0, image_mask2 = 0, image_mask3 = 0, image_mask4 = 0;
	register u16 index_data1 = 0, index_data2 = 0, index_data3 = 0, index_data4 = 0;
	register u16 index_data5 = 0, index_data6 = 0, index_data7 = 0, index_data8 = 0;
	register u8 pixel1 = 0, pixel2 = 0, pixel3 = 0, pixel4 = 0;
	register u8 pixel5 = 0, pixel6 = 0, pixel7 = 0, pixel8 = 0;
	register u32  mask_ptr = 0, index_offset = 0;
	register u32 wv_width = 0, wv_offset = 0;
	register u32 x_start_align = 0, x_end_align = 0, w_align = 0;
	register u32 y_start = 0, y_end = 0, w = 0, h = 0;
	register u32 screen_width = 0;
	register u8 mask_flag = 0;
	struct timeval stimer, etimer;
	struct area_info overlap_area_align;
	u8 waveform_array[1024];

	if ((mgr == NULL) || (pipe == NULL)) {
		return;
	}

	if (pipe->update_image_mask == NULL) {
		WARN("mask buffer is null\n");
		return;
	}

	do_gettimeofday(&stimer);

	align_area(pipe->overlap_area, &overlap_area_align, 8);
	screen_width = mgr->panel_info.width;
	wv_width = mgr->panel_info.lbl + mgr->panel_info.lsl + mgr->panel_info.ldl + mgr->panel_info.lel;

	x_start_align = overlap_area_align.x_top;
	x_end_align = overlap_area_align.x_bottom;
	y_start = overlap_area_align.y_top;
	y_end = overlap_area_align.y_bottom;

	w_align = (x_end_align - x_start_align + 1);

	waveform_addr = pipe->waveform_vaddr + wavefile_offset;


	__change_wavedata_to_local_mode(waveform_array, waveform_addr, 5);
	asm ("PLD [%0, #64]"::"r" (pipe->update_image_mask));
	for (h = y_start; h <= y_end; h++) {
		update_image_mask = GETMASKPTR32(pipe->update_image_mask, (h - y_start) * w_align);

		index_offset = h * screen_width + x_start_align;
		indexdata_addr = (u32 *)((u8 *)mgr->list.index_addr.vaddr + (index_offset << 1));

		wv_offset = (h + mgr->panel_info.fsl + mgr->panel_info.fbl) * wv_width +
			(mgr->panel_info.lbl + mgr->panel_info.lsl) + (x_start_align >> 2);	// 4 byte in one wavedata

		wavedata_addr = (u8 *)((u8 *)mgr->list.wavedata_addr.vaddr + (wv_offset << 1));
		//memcpy(waveform_array, waveform_addr, 1024); //refresh cache

		for (w = x_start_align; w <= x_end_align; w += 4) {
			mask_data = *update_image_mask++;
			if (mask_data == 0x03030303) {			// 4 pixel is mask, skip this
				indexdata_addr += 2;			// 4 bytes per cycle
				wavedata_addr += 2;
				continue;
			} else if (mask_data == 0x0) {
				mask_flag = 0;
			} else {
				image_mask1 = mask_data;
				image_mask2 = mask_data >> 6;
				image_mask3 = mask_data >> 12;
				image_mask4 = mask_data >> 18;
				mask_flag = (image_mask4) | (image_mask3) | (image_mask2) | (image_mask1);
			}

			// 4 pixel per cycle
			index_data1 = (*indexdata_addr);
			index_data2 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data3 = (*indexdata_addr);
			index_data4 = (*indexdata_addr) >> 16;
			indexdata_addr++;

			pixel1 = waveform_array[index_data1];
			pixel2 = waveform_array[index_data2];
			pixel3 = waveform_array[index_data3];
			pixel4 = waveform_array[index_data4];
			t_wavedata1 = (pixel1 | (pixel2 << 2) | (pixel3 << 4) | (pixel4 << 6)) & (~mask_flag);

			wavedata_addr++;
			wavedata = *wavedata_addr & mask_flag | t_wavedata1;
			*wavedata_addr = wavedata;

			wavedata_addr++;
		}
	}
	do_gettimeofday(&etimer);
	DBG("pipe(%d) decode(%d,%d)~(%d,%d), time=%d us\n",
		pipe->pipe_id,
		x_start_align, y_start,
		x_end_align, y_end,
		get_delt_us_timer(stimer, etimer));

	return;
}

static void __calc_wavedata_5bit_16data(struct pipeline_manager *mgr, struct pipe_info *pipe, unsigned int wavefile_offset)
{
	register u32 *wavedata_addr = NULL;
	register u32 *indexdata_addr = NULL;
	register u8 *waveform_addr = NULL;
	register u32 *update_image_mask = NULL, mask_data1 = 0, mask_data2 = 0;
	register u32 t_wavedata1 = 0;
	register u32 wavedata = 0;
	register u32 image_mask1 = 0, image_mask2 = 0, image_mask3 = 0, image_mask4 = 0;
	register u32 image_mask5 = 0, image_mask6 = 0, image_mask7 = 0, image_mask8 = 0;
	register u16 index_data1 = 0, index_data2 = 0, index_data3 = 0, index_data4 = 0;
	register u16 index_data5 = 0, index_data6 = 0, index_data7 = 0, index_data8 = 0;
	register u32 pixel1 = 0, pixel2 = 0, pixel3 = 0, pixel4 = 0;
	register u32 pixel5 = 0, pixel6 = 0, pixel7 = 0, pixel8 = 0;
	register u32  mask_ptr = 0, index_offset = 0;
	register u32 wv_width = 0, wv_offset = 0;
	register u32 x_start_align = 0, x_end_align = 0, w_align = 0;
	register u32 y_start = 0, y_end = 0, w = 0, h = 0;
	register u32 screen_width = 0;
	register u32 mask_flag = 0;
	struct timeval stimer, etimer;
	struct area_info overlap_area_align;
	u8 waveform_array[1024];
	unsigned int total_pixel = 0, no_change_pixel = 0, change_pixel = 0, change_band_pixel = 0;

	if ((mgr == NULL) || (pipe == NULL)) {
		return;
	}

	if (pipe->update_image_mask == NULL) {
		WARN("mask buffer is null\n");
		return;
	}
	do_gettimeofday(&stimer);

	align_area(pipe->overlap_area, &overlap_area_align, 8);
	screen_width = mgr->panel_info.width;
	wv_width = mgr->panel_info.lbl + mgr->panel_info.lsl + mgr->panel_info.ldl + mgr->panel_info.lel;

	x_start_align = overlap_area_align.x_top;
	x_end_align = overlap_area_align.x_bottom;
	y_start = overlap_area_align.y_top;
	y_end = overlap_area_align.y_bottom;

	w_align = (x_end_align - x_start_align + 1);

	waveform_addr = pipe->waveform_vaddr + wavefile_offset;

	__change_wavedata_to_local_mode(waveform_array, waveform_addr, 5);
	asm ("PLD [%0, #64]"::"r" (pipe->update_image_mask));
	for (h = y_start; h <= y_end; h++) {
		update_image_mask = GETMASKPTR32(pipe->update_image_mask, (h - y_start) * w_align);

		index_offset = h * screen_width + x_start_align;
		indexdata_addr = (u32 *)((u8 *)mgr->list.index_addr.vaddr + (index_offset << 1));

		wv_offset = (h + mgr->panel_info.fsl + mgr->panel_info.fbl) * wv_width +
			(mgr->panel_info.lbl + mgr->panel_info.lsl) + (x_start_align >> 3);	// 8 byte in one wavedata

		wavedata_addr = (u32 *)((u8 *)mgr->list.wavedata_addr.vaddr + (wv_offset << 2));
		//memcpy(waveform_array, waveform_addr, 1024); //refresh cache

		for (w = x_start_align; w <= x_end_align; w += 8) {
			mask_data1 = *update_image_mask++;
			mask_data2 = *update_image_mask++;

			total_pixel++;

			if ((mask_data1 == 0x03030303) && (mask_data2 == 0x03030303)) {		// 8 pixel is mask, skip this
				indexdata_addr += 4;				// 8 bytes per cycle
				wavedata_addr += 1;

				no_change_pixel++;
				continue;
			}

			change_pixel++;
			image_mask1 = (mask_data1 & 0xff) << 8;
			image_mask2 = (mask_data1 & 0xff00) << 2;
			image_mask3 = (mask_data1 & 0xff0000) >> 4;
			image_mask4 = (mask_data1 & 0xff000000) >> 10;
			image_mask5 = (mask_data2 & 0xff) << 16;
			image_mask6 = (mask_data2 & 0xff00) << 10;
			image_mask7 = (mask_data2 & 0xff0000) << 4;
			image_mask8 = (mask_data2 & 0xff000000) >> 2;
			mask_flag = 0xff0000ff | (image_mask4) | (image_mask3) | (image_mask2) | (image_mask1) | \
				(image_mask8) | (image_mask7) | (image_mask6) | (image_mask5);

			// 8 pixel per cycle
			index_data1 = (*indexdata_addr);
			index_data2 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data3 = (*indexdata_addr);
			index_data4 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data5 = (*indexdata_addr);
			index_data6 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data7 = (*indexdata_addr);
			index_data8 = (*indexdata_addr) >> 16;
			indexdata_addr++;

			pixel1 = waveform_array[index_data1];
			pixel2 = waveform_array[index_data2];
			pixel3 = waveform_array[index_data3];
			pixel4 = waveform_array[index_data4];
			pixel5 = waveform_array[index_data5];
			pixel6 = waveform_array[index_data6];
			pixel7 = waveform_array[index_data7];
			pixel8 = waveform_array[index_data8];

			t_wavedata1 = ((pixel1 << 8) | (pixel2 << 10) | (pixel3 << 12) | (pixel4 << 14) | \
				(pixel5 << 16) | (pixel6 << 18) | (pixel7 << 20) | (pixel8 << 22)) & (~mask_flag);

			wavedata = *wavedata_addr & mask_flag | t_wavedata1;
			*wavedata_addr = wavedata;
			wavedata_addr++;
		}
	}
	do_gettimeofday(&etimer);

/*
	DBG("pipe(%d) decode(%d,%d)~(%d,%d), time=%d us\n",
		pipe->pipe_id,
		x_start_align, y_start,
		x_end_align,y_end,
		get_delt_us_timer(stimer, etimer));

	DBG("total_pixel=%d, no_chg_pixel=%d, chg_pixel=%d\n",
		total_pixel, no_change_pixel, change_pixel);

*/
	return;
}


static void __calc_wavedata_5bit_16data_du(struct pipeline_manager *mgr, struct pipe_info *pipe, unsigned int wavefile_offset)
{
	register u32 *wavedata_addr = NULL;
	register u32 *indexdata_addr = NULL;
	register u8 *waveform_addr = NULL;
	register u32 *update_image_mask = NULL, mask_data1 = 0, mask_data2 = 0;
	register u32 t_wavedata1 = 0, t_wavedata2 = 0;
	register u32 tmp_wavedata = 0, wavedata = 0;
	register u32 image_mask1 = 0, image_mask2 = 0, image_mask3 = 0, image_mask4 = 0;
	register u32 image_mask5 = 0, image_mask6 = 0, image_mask7 = 0, image_mask8 = 0;
	register u16 index_data1 = 0, index_data2 = 0, index_data3 = 0, index_data4 = 0;
	register u16 index_data5 = 0, index_data6 = 0, index_data7 = 0, index_data8 = 0;
	register u32 pixel1 = 0, pixel2 = 0, pixel3 = 0, pixel4 = 0;
	register u32 pixel5 = 0, pixel6 = 0, pixel7 = 0, pixel8 = 0;
	register u32  mask_ptr = 0, index_offset = 0;
	register u32 wv_width = 0, wv_offset = 0;
	register u32 x_start_align = 0, x_end_align = 0, w_align = 0;
	register u32 x_start_org = 0, x_end_org = 0;
	register u32 y_start = 0, y_end = 0, w = 0, h = 0;
	register u32 screen_width = 0;
	register u32 mask_flag = 0;
	struct timeval stimer, etimer;
	struct area_info overlap_area_align;
	u8 waveform_array[1024];
	unsigned int total_pixel = 0, no_change_pixel = 0, change_pixel = 0, change_band_pixel = 0;
	struct area_info *overlap_org_area;

	if ((mgr == NULL) || (pipe == NULL)) {
		return;
	}

	if (pipe->update_image_mask == NULL) {
		WARN("mask buffer is null\n");
		return;
	}
	do_gettimeofday(&stimer);
	overlap_org_area = &pipe->overlap_area;

	align_area(pipe->overlap_area, &overlap_area_align, 8);
	screen_width = mgr->panel_info.width;
	wv_width = mgr->panel_info.lbl + mgr->panel_info.lsl + mgr->panel_info.ldl + mgr->panel_info.lel;

	x_start_align = overlap_area_align.x_top;
	x_end_align = overlap_area_align.x_bottom;
	y_start = overlap_area_align.y_top;
	y_end = overlap_area_align.y_bottom;
	x_start_org = overlap_org_area->x_top;
	x_end_org = overlap_org_area->x_bottom;
	u32 mid = (y_start + y_end) >> 1;

	w_align = (x_end_align - x_start_align + 1);

	waveform_addr = pipe->waveform_vaddr + wavefile_offset;

	__change_wavedata_to_du_mode(waveform_array, waveform_addr, 5);


	asm ("PLD [%0, #64]"::"r" (pipe->update_image_mask));
	for (h = y_start; h <= y_end; h++) {
		mask_ptr = (h - y_start) * w_align;
		update_image_mask = (u32 *)((u8 *)pipe->update_image_mask + mask_ptr);

		index_offset = h * screen_width + x_start_align;
		indexdata_addr = (u32 *)((u8 *)mgr->list.index_addr.vaddr + (index_offset << 1));

		wv_offset = (h + mgr->panel_info.fsl + mgr->panel_info.fbl) * wv_width +
			(mgr->panel_info.lbl + mgr->panel_info.lsl) + (x_start_align >> 3);	// 8 byte in one wavedata

		wavedata_addr = (u32 *)((u8 *)mgr->list.wavedata_addr.vaddr + (wv_offset << 2));
		//memcpy(waveform_array, waveform_addr, 1024); //refresh cache

		for (w = x_start_align; w <= x_end_align; w += 8) {
			mask_data1 = *update_image_mask++;
			mask_data2 = *update_image_mask++;

			total_pixel++;

			if ((mask_data1 == 0x03030303) && (mask_data2 == 0x03030303)) {		// 8 pixel is mask, skip this
				indexdata_addr += 4;				// 8 bytes per cycle
				wavedata_addr += 1;

				no_change_pixel++;
				continue;
			}

			change_pixel++;
			image_mask1 = (mask_data1 & 0xff) << 8;
			image_mask2 = (mask_data1 & 0xff00) << 2;
			image_mask3 = (mask_data1 & 0xff0000) >> 4;
			image_mask4 = (mask_data1 & 0xff000000) >> 10;
			image_mask5 = (mask_data2 & 0xff) << 16;
			image_mask6 = (mask_data2 & 0xff00) << 10;
			image_mask7 = (mask_data2 & 0xff0000) << 4;
			image_mask8 = (mask_data2 & 0xff000000) >> 2;
			mask_flag = 0xff0000ff | (image_mask4) | (image_mask3) | (image_mask2) | (image_mask1) | \
				(image_mask8) | (image_mask7) | (image_mask6) | (image_mask5);

			// 8 pixel per cycle

			index_data1 = (*indexdata_addr);
			index_data2 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data3 = (*indexdata_addr);
			index_data4 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data5 = (*indexdata_addr);
			index_data6 = (*indexdata_addr) >> 16;
			indexdata_addr++;
			index_data7 = (*indexdata_addr);
			index_data8 = (*indexdata_addr) >> 16;
			indexdata_addr++;



			index_data1 = (index_data1  >> 8) | ((index_data1 & 0x10) >> 4);
			index_data2 = (index_data2  >> 8) | ((index_data2 & 0x10) >> 4);
			index_data3 = (index_data3  >> 8) | ((index_data3 & 0x10) >> 4);
			index_data4 = (index_data4  >> 8) | ((index_data4 & 0x10) >> 4);
			index_data5 = (index_data5  >> 8) | ((index_data5 & 0x10) >> 4);
			index_data6 = (index_data6  >> 8) | ((index_data6 & 0x10) >> 4);
			index_data7 = (index_data7  >> 8) | ((index_data7 & 0x10) >> 4);
			index_data8 = (index_data8  >> 8) | ((index_data8 & 0x10) >> 4);


			pixel1 = waveform_array[index_data1];
			pixel2 = waveform_array[index_data2];
			pixel3 = waveform_array[index_data3];
			pixel4 = waveform_array[index_data4];
			pixel5 = waveform_array[index_data5];
			pixel6 = waveform_array[index_data6];
			pixel7 = waveform_array[index_data7];
			pixel8 = waveform_array[index_data8];


			t_wavedata1 = ((pixel1 << 8) | (pixel2 << 10) | (pixel3 << 12) | (pixel4 << 14) | \
				(pixel5 << 16) | (pixel6 << 18) | (pixel7 << 20) | (pixel8 << 22)) & (~mask_flag);

			wavedata = *wavedata_addr & mask_flag | t_wavedata1;
			*wavedata_addr = wavedata;
			wavedata_addr++;
		}
	}
	do_gettimeofday(&etimer);

/*
	DBG("pipe(%d) decode(%d,%d)~(%d,%d), time=%d us\n",
		pipe->pipe_id,
		x_start_align, y_start,
		x_end_align,y_end,
		get_delt_us_timer(stimer, etimer));

	DBG("total_pixel=%d, no_chg_pixel=%d, chg_pixel=%d\n",
		total_pixel, no_change_pixel, change_pixel);

*/
	return;
}





/*static void __calc_wavedata_5bit_16data_neon(struct pipeline_manager *mgr, struct pipe_info *pipe, unsigned int wavefile_offset)
{
	register u32 *wavedata_addr = NULL;
	register u32 *indexdata_addr = NULL;
	register u8 *waveform_addr = NULL;
	register u32 *update_image_mask = NULL, mask_data1 = 0, mask_data2 = 0;
	register u32 t_wavedata1 = 0, t_wavedata2 = 0;
	register u32 tmp_wavedata = 0, wavedata = 0;
	register u32 image_mask1 = 0, image_mask2 = 0, image_mask3 = 0, image_mask4 = 0;
	register u32 image_mask5 = 0, image_mask6 = 0, image_mask7 = 0, image_mask8 = 0;
	register u16 index_data1 = 0, index_data2 = 0, index_data3 = 0, index_data4 = 0;
	register u16 index_data5 = 0, index_data6 = 0, index_data7 = 0, index_data8 = 0;
	register u32 pixel1 = 0, pixel2 = 0, pixel3 = 0, pixel4 = 0;
	register u32 pixel5 = 0, pixel6 = 0, pixel7 = 0, pixel8 = 0;
	register u32  mask_offset = 0, index_offset = 0;
	register u32 wv_width = 0, wv_offset = 0;
	register u32 x_start_align = 0, x_end_align = 0, w_align = 0;
	register u32 y_start = 0, y_end = 0, w = 0, h = 0;
	register u32 screen_width = 0;
	register u32 mask_flag = 0;
	struct timeval stimer, etimer;
	struct area_info overlap_area_align;
	u8 waveform_array[1024];
	unsigned int total_pixel = 0, no_change_pixel = 0, change_pixel = 0, change_band_pixel = 0;
	u32 mask_data[8] = {0};

	if ((mgr == NULL) || (pipe == NULL)) {
		return;
	}

	if (pipe->update_image_mask == NULL) {
		WARN("mask buffer is null\n");
		return;
	}
	do_gettimeofday(&stimer);

	align_area(pipe->overlap_area, &overlap_area_align, NEON_DATA_ALIGN);
	screen_width = mgr->panel_info.width;
	wv_width = mgr->panel_info.lbl + mgr->panel_info.lsl + mgr->panel_info.ldl + mgr->panel_info.lel;

	x_start_align = overlap_area_align.x_top;
	x_end_align = overlap_area_align.x_bottom;
	y_start = overlap_area_align.y_top;
	y_end = overlap_area_align.y_bottom;

	w_align = (x_end_align - x_start_align + 1);

	waveform_addr = pipe->waveform_vaddr + wavefile_offset;

	__change_wavedata_to_du_mode(waveform_array, waveform_addr, 5);
	asm ("PLD [%0, #64]"::"r" (pipe->update_image_mask));

//	printk("y_s(%d) y_e(%d) x_s(%d),x_e(%d)\n",y_start,y_end,x_start_align,x_end_align);
	for (h = y_start; h <= y_end; h++) {
		mask_offset = (h - y_start) * w_align;
		update_image_mask = (u32 *)((u8 *)pipe->update_image_mask + mask_offset);

		index_offset = h * screen_width + x_start_align;
		indexdata_addr = (u32 *)((u8 *)mgr->list.index_addr.vaddr + (index_offset << 1));

		wv_offset = (h + mgr->panel_info.fsl + mgr->panel_info.fbl) * wv_width +
			(mgr->panel_info.lbl + mgr->panel_info.lsl) + (x_start_align >> 3);	// 8 byte in one wavedata

		wavedata_addr = (u32 *)((u8 *)mgr->list.wavedata_addr.vaddr + (wv_offset << 2));
		//memcpy(waveform_array, waveform_addr, 1024); //refresh cache

		kernel_neon_begin();
		for (w = x_start_align; w <= x_end_align; w += 32) {
			neon_encode_core_function((u8 *)update_image_mask, (u16 *)indexdata_addr, waveform_array, wavedata_addr);
			update_image_mask += 8;
			indexdata_addr += 16;				// 8 bytes per cycle
			wavedata_addr += 4;
		}
		kernel_neon_end();
	}
	do_gettimeofday(&etimer);

	DBG("pipe(%d) decode(%d,%d)~(%d,%d), neon time=%d us\n",
		pipe->pipe_id,
		x_start_align, y_start,
		x_end_align, y_end,
		get_delt_us_timer(stimer, etimer));


	return;
}
*/


static void calc_wavedata(struct pipeline_manager *mgr, struct pipe_info *pipe, unsigned int wavefile_offset)
{
	unsigned int bit_num = mgr->panel_info.bit_num;
	unsigned int data_len = mgr->panel_info.data_len;

	if ((data_len != 8) && (data_len != 16)) {
		WARN("unkown data len=%d\n", data_len);
		return;
	}
	// 5-bit
	if (data_len == 8) {
		__calc_wavedata_5bit_8data(mgr, pipe, wavefile_offset);
	} else {
		__calc_wavedata_5bit_16data(mgr, pipe, wavefile_offset);
	}
	return;
}



/*
* active all pipe that has already configured but not active yet,
* this function MUST be called in within DECODE interrupt and VSYNC interrupt
*/
static int active_all_valid_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flags = 0, flag = 0;
	unsigned long dec_left_frames = 0;
	unsigned long tframes = 0, tmp_frames = 0;
	unsigned int cur_wave_paddr = 0;
	unsigned int bit_num = 0, step_pow = 0;
	int ret = -1;
	u32 wavefile_offset = 0;
	u32 order = 0;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}


	bit_num = mgr->panel_info.bit_num;
	step_pow = bit_num << 1;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		BUG_ON(pipe == NULL);
		if (true != pipe->configure_flag) {
			continue;
		}
		if (false == pipe->active_flag) {
			//this pipe has been configed in init_pipe, here we just enable it
			DBG("  :::  P%d start\n", pipe->pipe_id);
			ret = __active_pipe(mgr, pipe);
			if (ret == 0) {
				tmp_frames = max(tframes, pipe->total_frames);
				tframes = tmp_frames;
				order = pipe->update_order;
			}
		} else {
			pipe->dec_frame_cnt++;
			if (pipe->dec_frame_cnt >= pipe->total_frames) {
				//calc overlap area part for the last one frame
				if (false == rectangle_is_zero(pipe->overlap_area)) {
					wavefile_offset = disp_al_eink_pipe_get_config_wavefile(pipe->pipe_id) - pipe->waveform_paddr;
					calc_wavedata(mgr, pipe, wavefile_offset);
				}

				//all frame has been decoded, disable this pipe in HW
				DBG("  :::  P%d complete\n", pipe->pipe_id);
				disp_al_eink_pipe_disable(mgr->disp, pipe->pipe_id);
			} else {
				//calc overlap area part for current frame
				if (false == rectangle_is_zero(pipe->overlap_area)) {
					wavefile_offset = disp_al_eink_pipe_get_config_wavefile(pipe->pipe_id) - pipe->waveform_paddr;
					calc_wavedata(mgr, pipe, wavefile_offset);
				}

				//config waveform of next frame
				DDBG("  :::  P%d frame %d\n", pipe->pipe_id, pipe->dec_frame_cnt);
				cur_wave_paddr = pipe->waveform_paddr + (pipe->dec_frame_cnt << step_pow);
				disp_al_eink_pipe_config_wavefile(mgr->disp, cur_wave_paddr, pipe->pipe_id);
			}
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	//insert one or more pipe
	if (tframes) {
		spin_lock_irqsave(&mgr->list.frame_slock, flags);
		dec_left_frames = mgr->list.all_total_frames - mgr->list.all_decode_frame_cnt;
		if (dec_left_frames <= tframes) {
			mgr->list.all_total_frames +=  (tframes - dec_left_frames + 1);
		}
		spin_unlock_irqrestore(&mgr->list.frame_slock, flags);
		//printk("new insert: order=%d, left frames=%d, t=%d, all total frames=%d\n", order, dec_left_frames, tframes, mgr->list.all_total_frames);
	}

	return 0;
}


static int active_all_valid_soft_pipe(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flags = 0, flag = 0;
	unsigned long dec_left_frames = 0;
	unsigned long tframes = 0, tmp_frames = 0;
	unsigned int bit_num = 0, step_pow = 0;
	int ret = -1;
	u32 wavefile_offset = 0;
	u32 order = 0;

	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}
	bit_num = mgr->panel_info.bit_num;
	step_pow = bit_num << 1;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		BUG_ON(pipe == NULL);
		if (true != pipe->configure_flag) {
			continue;
		}
		if (pipe->mode == 0x402) {
//			pipe->total_frames = 3;
		}

		if (false == pipe->active_flag) {
			//this pipe has been configed in init_pipe, here we just enable it
			ret = __active_soft_pipe(mgr, pipe);
			if (ret == 0) {
				tmp_frames = max(tframes, pipe->total_frames);
				tframes = tmp_frames;
				order = pipe->update_order;
			}
		} else {
			pipe->dec_frame_cnt++;
			if (pipe->dec_frame_cnt >= pipe->total_frames) {
				//calc overlap area part for the last one frame
				if (false == rectangle_is_zero(pipe->overlap_area)) {
					wavefile_offset = pipe->soft_pipe_cur_waveform_paddr - pipe->waveform_paddr;
					calc_wavedata(mgr, pipe, wavefile_offset);
				}
			} else {
				//calc overlap area part for current frame
				if (false == rectangle_is_zero(pipe->overlap_area)) {
					wavefile_offset = pipe->soft_pipe_cur_waveform_paddr - pipe->waveform_paddr;
					calc_wavedata(mgr, pipe, wavefile_offset);
				}
				//config waveform of next frame
				pipe->soft_pipe_cur_waveform_paddr = pipe->waveform_paddr + (pipe->dec_frame_cnt << step_pow);
			}
		}
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	//insert one or more pipe
	if (tframes) {
		spin_lock_irqsave(&mgr->list.frame_slock, flags);
		dec_left_frames = mgr->list.all_total_frames - mgr->list.all_decode_frame_cnt;
		if (dec_left_frames <= tframes) {
			mgr->list.all_total_frames +=  (tframes - dec_left_frames + 1);
		}
		spin_unlock_irqrestore(&mgr->list.frame_slock, flags);
		//printk("new insert: order=%d, left frames=%d, t=%d, all total frames=%d\n", order, dec_left_frames, tframes, mgr->list.all_total_frames);
	}

	return 0;
}


bool is_overlap(struct area_info a_area, struct area_info b_area)
{
	bool overlap_flag = true;

	if (rectangle_is_zero(a_area) || rectangle_is_zero(b_area)) {
		return false;
	}

	if ((max(a_area.x_top, b_area.x_top) <= min(a_area.x_bottom, b_area.x_bottom))
		&& (max(a_area.y_top, b_area.y_top) <= min(a_area.y_bottom, b_area.y_bottom))) {
		overlap_flag = true;
		/*__debug("[OVERLAP]A: (%d,%d)~(%d,%d); B: (%d,%d)~(%d,%d)\n",
			a_area.x_top, a_area.y_top, a_area.x_bottom, a_area.y_bottom,
			b_area.x_top, b_area.y_top, b_area.x_bottom, b_area.y_bottom);*/
	} else {
		overlap_flag = false;
	}

	return overlap_flag;
}

/*
* A area and B area MUST overlap
* output is overlap area
*/
void get_overlap_area(struct area_info a_area, struct area_info b_area, struct area_info *overlap_area)
{
	overlap_area->x_top = max(a_area.x_top, b_area.x_top);
	overlap_area->x_bottom = min(a_area.x_bottom, b_area.x_bottom);

	overlap_area->y_top = max(a_area.y_top, b_area.y_top);
	overlap_area->y_bottom = min(a_area.y_bottom, b_area.y_bottom);
	/*
	__debug("overlap_area(%d,%d)~(%d,%d)\n",
		  overlap_area->x_top, overlap_area->y_top,
		  overlap_area->x_bottom, overlap_area->y_bottom);
	*/
}

/*
* merge two area and write back area to merge_area
*/
void merge_area(struct area_info *merge_area, struct area_info b_area)
{
	struct area_info a_area;

	//backup original area
	memcpy(&a_area, merge_area, sizeof(*merge_area));

	merge_area->x_top = min(a_area.x_top, b_area.x_top);
	merge_area->x_bottom = max(a_area.x_bottom, b_area.x_bottom);

	merge_area->y_top = min(a_area.y_top, b_area.y_top);
	merge_area->y_bottom = max(a_area.y_bottom, b_area.y_bottom);
}

/*
* align x_top and x_bottom  to x_top_align and x_bottom_align,
* x_top_align <= x_top && x_bottom_align >= x_bottom
* so this function will expand the original area, which include the original area
*/
void align_area(struct area_info area, struct area_info *area_align, unsigned int align)
{
	unsigned int x_top_align = 0, x_bottom_align = 0;

	if ((area.x_top == 0) && (area.y_top == 0) && (area.x_bottom == 0) && (area.y_bottom == 0)) {
		area_align->x_top = 0;
		area_align->x_bottom = 0;
		area_align->y_top = 0;
		area_align->y_bottom = 0;
	} else {
		x_top_align = ALIGN(area.x_top, align);
		x_bottom_align = ALIGN(area.x_bottom, align);

		area_align->x_top = (x_top_align < align)?0:(x_top_align - align);
		area_align->x_bottom = (x_bottom_align <= area.x_bottom)?(x_bottom_align + align - 1):(x_bottom_align - 1);
		area_align->y_top = area.y_top;
		area_align->y_bottom = area.y_bottom;
	}

	/*
	__debug("area:(%d,%d)~(%d,%d), area_align:(%d,%d)~(%d,%d), align=%d\n",
		area.x_top,area.y_top, area.x_bottom, area.y_bottom,
		area_align->x_top, area_align->y_top, area_align->x_bottom, area_align->y_bottom,
		align);
	*/
}
EXPORT_SYMBOL(align_area);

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

/*
two area MUST macth one of the follow condition:
1. A.x_top = B.x_top and A.x_bottom = B.x_bottom
2. A.y_top = B.y_top and A.y_bottom = B.y_bottom
*/
bool rect_split_into_two_part(struct area_info org_area, struct area_info max_overlap_area,
	struct area_info *update_area)
{
	bool ret = false;

	if ((org_area.x_top == max_overlap_area.x_top) && (org_area.x_bottom == max_overlap_area.x_bottom)) {
		if (org_area.y_top == max_overlap_area.y_top) {
			ret = true;
			update_area->x_top = org_area.x_top;
			update_area->x_bottom = org_area.x_bottom;
			update_area->y_top = max_overlap_area.y_bottom + 1;
			update_area->y_bottom = org_area.y_bottom;
		} else {
			if (org_area.y_bottom == max_overlap_area.y_bottom) {
				ret = true;
				update_area->x_top = org_area.x_top;
				update_area->x_bottom = org_area.x_bottom;
				update_area->y_top = org_area.y_top;
				update_area->y_bottom = max_overlap_area.y_top - 1;
			} else {
				ret = false;
			}
		}

		return ret;
	}


	if ((org_area.y_top == max_overlap_area.y_top) && (org_area.y_bottom == max_overlap_area.y_bottom)) {
		if (org_area.x_top == max_overlap_area.x_top) {
			ret = true;
			update_area->x_top = max_overlap_area.x_bottom + 1;
			update_area->x_bottom = org_area.x_bottom;
			update_area->y_top = org_area.y_top;
			update_area->y_bottom = org_area.y_bottom;
		} else {
			if (org_area.x_bottom == max_overlap_area.x_bottom) {
				ret = true;
				update_area->x_top = org_area.x_top;
				update_area->x_bottom = max_overlap_area.x_top - 1;
				update_area->y_top = org_area.y_top;
				update_area->y_bottom = org_area.y_bottom;
			} else {
				ret = false;
			}
		}

		return ret;
	}

	return ret;
}

/*
* two area Must overlap, this function will split the org_area into big part and small part,
* according to max_overlap_area.
*/
bool rect_split_overlap_to_two_part(struct area_info org_area, struct area_info max_overlap_area,
	struct area_info *not_overlap_part_area, struct area_info *overlap_part_area)
{
	bool ret = false;
	struct area_info not_overlap_part, overlap_part;

	if ((not_overlap_part_area == NULL) || (overlap_part_area == NULL)) {
		WARN("input param is null\n");
		return false;
	}

	overlap_part.x_top = org_area.x_top;
	overlap_part.x_bottom = org_area.x_bottom;
	not_overlap_part.x_top = org_area.x_top;
	not_overlap_part.x_bottom = org_area.x_bottom;

	if (((org_area.x_top == max_overlap_area.x_top) && (org_area.y_top == max_overlap_area.y_top))
	|| ((org_area.x_bottom == max_overlap_area.x_bottom) && (org_area.y_top == max_overlap_area.y_top))) {
		overlap_part.y_top = org_area.y_top;
		overlap_part.y_bottom = max_overlap_area.y_bottom;

		not_overlap_part.y_top = max_overlap_area.y_bottom + 1;
		not_overlap_part.y_bottom = org_area.y_bottom;

		ret = true;
	} else if (((org_area.x_top == max_overlap_area.x_top) && (org_area.y_bottom == max_overlap_area.y_bottom))
 || ((org_area.x_bottom == max_overlap_area.x_bottom) && (org_area.y_bottom == max_overlap_area.y_bottom))) {
		overlap_part.y_top = max_overlap_area.y_top;
		overlap_part.y_bottom = org_area.y_bottom;

		not_overlap_part.y_top = org_area.y_top;
		not_overlap_part.y_bottom = max_overlap_area.y_top - 1;

		ret = true;
	} else {
		ret = false;
	}

	if (true == ret) {
		memcpy(not_overlap_part_area, &not_overlap_part, sizeof(not_overlap_part));
		memcpy(overlap_part_area, &overlap_part, sizeof(overlap_part));
	}

	return ret;
}

bool rectangle_is_too_large(struct area_info area, int mode)
{
	bool ret = true;
	u32 max_area = 0, rect_area = 0;

	rect_area = (area.x_bottom - area.x_top + 1) * (area.y_bottom - area.y_top + 1);
	if ((mode & 0xff) == EINK_DU_MODE) {
		max_area = 600000;
	} else {
		max_area = 100000;
	}

	if (rect_area > max_area) {
		ret = true;
	} else {
		ret = false;
	}

	return ret;
}

bool rectangle_is_same(struct area_info a, struct area_info b)
{
    if ((a.x_top == b.x_top) && (a.x_bottom == b.x_bottom)
	&& (a.y_top == b.y_top) && (a.y_bottom == b.y_bottom)) {
	return true;
    }

    return false;
}

/*
* ONLY split the y_top or y_bottom of overlap_area and org_area is the same
*/
void split_overlap_area(struct area_info org_area, struct area_info overlap_area, struct area_info *out_area)
{
    if (rectangle_is_same(org_area, overlap_area)) {
	out_area->x_top = 0;
	out_area->y_top = 0;
	out_area->x_bottom = 0;
	out_area->y_bottom = 0;
	return;
    }
	if ((org_area.y_top == overlap_area.y_top) || (org_area.y_bottom == overlap_area.y_bottom)) {
		out_area->x_top = org_area.x_top;
		out_area->x_bottom = org_area.x_bottom;
		out_area->y_top = max(org_area.y_top, overlap_area.y_top);
		out_area->y_bottom = min(org_area.y_bottom, overlap_area.y_bottom);
	} else {
		//overlap_area is not part of org_area, can NOT split
		out_area->x_top = org_area.x_top;
		out_area->y_top = org_area.y_top;
		out_area->x_bottom = org_area.x_bottom;
		out_area->y_bottom = org_area.y_bottom;
	}
}


//#define TEST_SW_CALC_WAVEDATA
/*
* input update area info, compare with area in other pipe.
* if update area is overlap with other pipe, then split update area into update area + overlap_area
* overlap_area MUST align with 32-bit
*/
static int get_collision_relationship(struct pipeline_manager *mgr, struct pipe_info *pinfo)
{
	struct pipe_info *pipe, *tmp_pipe;
	struct area_info tmp_area_array[16], max_overlap_area, overlap_area_align;
	struct area_info overlap_part_area, not_overlap_part_area;
	unsigned int overlap_flag = 0, collision_flag = 0;
	unsigned int align = 0;
	unsigned int i = 0;
	unsigned int h = 0, width = 0, height = 0, start = 0, end = 0;
	char *tmp_mask = NULL;
	unsigned int offset = 0, x_top = 0, y_top = 0, x_bottom = 0, y_bottom = 0;
	unsigned int valid_len = 0;
	bool split_flag = false;
	u32 data_len = 0;
	int mode = 0;
	unsigned long flag = 0;

	if ((mgr == NULL) || (pinfo == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	memset(tmp_area_array, 0, sizeof(tmp_area_array));
	memset(&overlap_area_align, 0, sizeof(overlap_area_align));
	max_overlap_area.x_top = (unsigned int)(-1);
	max_overlap_area.y_top = (unsigned int)(-1);
	max_overlap_area.x_bottom = 0;
	max_overlap_area.y_bottom = 0;
	data_len = mgr->panel_info.data_len;

	pinfo->overlap_type = OVERLAP_NOT_COLLISION;

	if (pinfo->img->empty_frame_flag) {
		DBG("empty frame\n");
		memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
		memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
		pinfo->overlap_flag = 0;
		pinfo->collision_flag = 0;

		return 0;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);

	if (list_empty(&mgr->list.used_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);

		memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
		memcpy(&pinfo->update_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
		pinfo->overlap_flag = 0;
		pinfo->collision_flag = 0;

		DBG("used list is empty, no overlap\n");
		return 0;
	}

	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		if (is_overlap(pipe->org_update_area, pinfo->org_update_area)) {
			overlap_flag = overlap_flag | (1 << pipe->pipe_id);
			get_overlap_area(pipe->org_update_area, pinfo->org_update_area, &tmp_area_array[pipe->pipe_id]);
			/*if ((false == disp_al_is_local_update_mode(pipe->mode)) ||
			  (false == disp_al_is_local_update_mode(pinfo->img->update_mode))) {
			  collision_flag = collision_flag | (1 << pipe->pipe_id);
			  }*/

			max_overlap_area.x_top = min(max_overlap_area.x_top, tmp_area_array[pipe->pipe_id].x_top);
			max_overlap_area.x_bottom = max(max_overlap_area.x_bottom, tmp_area_array[pipe->pipe_id].x_bottom);
			max_overlap_area.y_top = min(max_overlap_area.y_top, tmp_area_array[pipe->pipe_id].y_top);
			max_overlap_area.y_bottom = max(max_overlap_area.y_bottom, tmp_area_array[pipe->pipe_id].y_bottom);
		}
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	mode = pinfo->img->update_mode;

#if SUPPORT_NEON_ALGORITHM
	if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
		align = NEON_DATA_ALIGN;	//align 32 according to NEON algorithm
	} else {
		align = 8;	// pixel per cycle
	}
#else
	align = 8;	// pixel per cycle
	#endif
	if (overlap_flag) {
		if (true == rect_include_judge(max_overlap_area, pinfo->org_update_area)) {
			memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
			if (collision_flag == overlap_flag) {
				pinfo->overlap_type = OVERLAP_WHOLE_COLLISION;
				memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
				//__debug("two area include and whole collision\n");
			} else {
				pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
				memcpy(&pinfo->overlap_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
				if ((true == rectangle_is_too_large(pinfo->overlap_area, mode))) {
					collision_flag = overlap_flag;
					pinfo->overlap_type = OVERLAP_WHOLE_COLLISION;
					memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
				}
				//__debug("two area include and partial collision\n");
			}
		} else {
			// ---
			if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
				memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
				if ((true == rectangle_is_too_large(pinfo->org_update_area, mode))) {	//too large for SW decode
					split_flag = rect_split_overlap_to_two_part(pinfo->org_update_area, max_overlap_area,
							&not_overlap_part_area, &overlap_part_area);
					if ((true == split_flag) && (false == rectangle_is_too_large(overlap_part_area, mode))) {
						memcpy(&pinfo->update_area, &not_overlap_part_area, sizeof(not_overlap_part_area));
						memcpy(&pinfo->overlap_area, &overlap_part_area, sizeof(overlap_part_area));
						if (collision_flag) {
							pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
							memcpy(&pinfo->img->update_area, &pinfo->overlap_area, sizeof(pinfo->overlap_area));
						}
					} else {
						collision_flag = overlap_flag;
						pinfo->overlap_type = OVERLAP_WHOLE_COLLISION;
						memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
					}
				} else {
					memcpy(&pinfo->overlap_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
					if (collision_flag) {
						pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
						memcpy(&pinfo->img->update_area, &max_overlap_area, sizeof(max_overlap_area));
					}
				}
			} else {
				if (true == rect_split_into_two_part(pinfo->org_update_area, max_overlap_area, &pinfo->update_area)) {
					//partial update but can be splited into two part
					if ((true == rectangle_is_too_large(max_overlap_area, mode))) {
						collision_flag = overlap_flag;
						memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
						//__debug("two area split into 2 part, but overlap area is too large\n");
					} else {
						memcpy(&pinfo->overlap_area, &max_overlap_area, sizeof(max_overlap_area));
						//__debug("two area split into 2 part, and overlap area is fine\n");
					}

					if (collision_flag) {
						pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
						memcpy(&pinfo->img->update_area, &max_overlap_area, sizeof(max_overlap_area));
						//__debug("two area split into 2 part, and decrease update area(partial collision)\n");
					}
				} else {
					//partial update and cannot split into two part
					memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
					if ((true == rectangle_is_too_large(pinfo->org_update_area, mode))) {	//too large for SW decode

						split_flag = rect_split_overlap_to_two_part(pinfo->org_update_area, max_overlap_area,
							&not_overlap_part_area, &overlap_part_area);
						if ((true == split_flag) && (false == rectangle_is_too_large(overlap_part_area, mode))) {
							memcpy(&pinfo->update_area, &not_overlap_part_area, sizeof(not_overlap_part_area));
							memcpy(&pinfo->overlap_area, &overlap_part_area, sizeof(overlap_part_area));
							if (collision_flag) {
								pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
								memcpy(&pinfo->img->update_area, &pinfo->overlap_area, sizeof(pinfo->overlap_area));
							}
						} else {
							collision_flag = overlap_flag;
							pinfo->overlap_type = OVERLAP_WHOLE_COLLISION;
							memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
						}
						//__debug("cannot split and area is large, set it as whole collision\n");
					} else {
						memcpy(&pinfo->overlap_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
						//__debug("cannot split but area is fine\n");
						if (collision_flag) {
							pinfo->overlap_type = OVERLAP_PARTIAL_COLLISION;
							memcpy(&pinfo->img->update_area, &max_overlap_area, sizeof(max_overlap_area));
							//__debug("cannot split and decrease update area(partial collision)\n");
						}
					}
				}
			}
		}

		pinfo->overlap_flag = overlap_flag;
		pinfo->collision_flag = collision_flag;

		align_area(pinfo->overlap_area, &overlap_area_align, align);

		if (rectangle_is_zero(pinfo->overlap_area)) {
			//__debug("whole area collision(%d) or overlap area is zero\n", pinfo->overlap_type);
			return 0;
		}
		width = overlap_area_align.x_bottom - overlap_area_align.x_top + 1;
		height = overlap_area_align.y_bottom - overlap_area_align.y_top + 1;

		//alloc mask buffer
		if (! alloc_image_mask(pinfo, MASKSIZE(width, height), 0xff)) return -2;

		//set default value to 0x0(update), outside the update area set to 0x03(mask)
		start = pinfo->overlap_area.x_top - overlap_area_align.x_top;
		end = pinfo->overlap_area.x_bottom - overlap_area_align.x_top;
		valid_len = end - start + 1;
		//__debug("overlap: start=%d, end=%d, width=%d, height=%d\n", start, end, width, height);

		for (h = 0; h < height; h++) {
			//tmp_mask = (char *)pinfo->update_image_mask + h * width + start;
			//memset(tmp_mask, 0x00, valid_len);
			SETMASKVALUES(pinfo->update_image_mask, h * width + start, valid_len, 0);
		}

		//mask the overlap area
		for (i = 0; i < ARRAY_SIZE(tmp_area_array); i++) {
			if (overlap_flag & (1 << i)) {
				//set tmp_area_array[i] area to 0x3(mask)
				x_top = tmp_area_array[i].x_top - overlap_area_align.x_top;
				y_top = tmp_area_array[i].y_top - overlap_area_align.y_top;
				x_bottom = tmp_area_array[i].x_bottom - overlap_area_align.x_top;
				y_bottom = tmp_area_array[i].y_bottom - overlap_area_align.y_top;

				/*__debug("overlap area: (%d,%d)~(%d,%d),(%d,%d)~(%d,%d)\n",
					tmp_area_array[i].x_top,tmp_area_array[i].y_top,
					tmp_area_array[i].x_bottom, tmp_area_array[i].y_bottom,
					x_top,y_top,x_bottom,y_bottom);*/
				if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
					for (h = y_top; h <= y_bottom; h++) {
						offset = h * width + x_top;
						//tmp_mask = (char *)pinfo->update_image_mask + offset;
						//memset(tmp_mask, 0x03, (x_bottom - x_top + 1));
						SETMASKVALUES(pinfo->update_image_mask, h * width + x_top, (x_bottom - x_top + 1), 3);
					}
				} else {
					for (h = y_top; h <= y_bottom; h++) {
						offset = h * width + x_top;
						//tmp_mask = (char *)pinfo->update_image_mask + offset;
						//memset(tmp_mask, (i+1), (x_bottom - x_top + 1));
						SETMASKVALUES(pinfo->update_image_mask, h * width + x_top, (x_bottom - x_top + 1), i+1);
					}
				}
			}
		}
	} else {
		memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
		memcpy(&pinfo->update_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
		pinfo->overlap_flag = 0;
	}

	return 0;
}


static int soft_pipe_get_collision_relationship(struct pipeline_manager *mgr, struct pipe_info *pinfo)
{
	struct pipe_info *pipe, *tmp_pipe;
	struct area_info tmp_area_array[32], max_overlap_area, overlap_area_align;
	unsigned int overlap_flag = 0, collision_flag = 0;
	unsigned int align = 0;
	unsigned int i = 0;
	unsigned int h = 0, width = 0, height = 0, start = 0, end = 0;
	char *tmp_mask = NULL;
	unsigned int offset = 0, x_top = 0, y_top = 0, x_bottom = 0, y_bottom = 0;
	unsigned int valid_len = 0;
	u32 data_len = 0;
	int mode = 0;
	unsigned long flag = 0;

	if ((mgr == NULL) || (pinfo == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	memset(tmp_area_array, 0, sizeof(tmp_area_array));
	memset(&overlap_area_align, 0, sizeof(overlap_area_align));
	max_overlap_area.x_top = (unsigned int)(-1);
	max_overlap_area.y_top = (unsigned int)(-1);
	max_overlap_area.x_bottom = 0;
	max_overlap_area.y_bottom = 0;
	data_len = mgr->panel_info.data_len;

	pinfo->overlap_type = OVERLAP_NOT_COLLISION;

	if (pinfo->img->empty_frame_flag) {
		DBG("empty frame\n");
		memset(&pinfo->overlap_area, 0, sizeof(pinfo->overlap_area));
		memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
		pinfo->overlap_flag = 0;
		pinfo->collision_flag = 0;

		return 0;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);

	if (list_empty(&mgr->list.soft_pipe_used_list)) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);

#if 1
		memcpy(&pinfo->overlap_area, &pinfo->org_update_area, sizeof(pinfo->overlap_area));
		memset(&pinfo->update_area, 0, sizeof(pinfo->org_update_area));
		pinfo->overlap_flag = 0;
		pinfo->collision_flag = 0;
		align = 8;
		align_area(pinfo->overlap_area, &overlap_area_align, align);
		width = overlap_area_align.x_bottom - overlap_area_align.x_top + 1;
		height = overlap_area_align.y_bottom - overlap_area_align.y_top + 1;
		//alloc mask buffer
		if (! alloc_image_mask(pinfo, MASKSIZE(width, height), 0x00)) return -2;
#endif
		DBG("soft pipe list is empty, no overlap\n");
		return 0;
	}

	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		if (is_overlap(pipe->org_update_area, pinfo->org_update_area)) {
			overlap_flag = overlap_flag | (1 << pipe->pipe_id);
			get_overlap_area(pipe->org_update_area, pinfo->org_update_area, &tmp_area_array[pipe->pipe_id]);
			/*if ((false == disp_al_is_local_update_mode(pipe->mode)) ||
				(false == disp_al_is_local_update_mode(pinfo->img->update_mode))) {
				collision_flag = collision_flag | (1 << pipe->pipe_id);
			}*/

			max_overlap_area.x_top = min(max_overlap_area.x_top, tmp_area_array[pipe->pipe_id].x_top);
			max_overlap_area.x_bottom = max(max_overlap_area.x_bottom, tmp_area_array[pipe->pipe_id].x_bottom);
			max_overlap_area.y_top = min(max_overlap_area.y_top, tmp_area_array[pipe->pipe_id].y_top);
			max_overlap_area.y_bottom = max(max_overlap_area.y_bottom, tmp_area_array[pipe->pipe_id].y_bottom);
		}
	}

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	mode = pinfo->img->update_mode;

	#if SUPPORT_NEON_ALGORITHM
	if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
		align = NEON_DATA_ALIGN;	//align 32 according to NEON algorithm
	} else {
		align = 8;	// pixel per cycle
	}
	#else
	align = 8;	// pixel per cycle
	#endif


	if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
		memset(&pinfo->update_area, 0, sizeof(pinfo->update_area));
		memcpy(&pinfo->overlap_area, &pinfo->org_update_area, sizeof(pinfo->org_update_area));
	}
	pinfo->overlap_flag = overlap_flag;
	pinfo->collision_flag = collision_flag;

	align_area(pinfo->overlap_area, &overlap_area_align, align);

	if (rectangle_is_zero(pinfo->overlap_area)) {
		//DBG("whole area collision(%d) or overlap area is zero\n", pinfo->overlap_type);
		return 0;
	}
	width = overlap_area_align.x_bottom - overlap_area_align.x_top + 1;
	height = overlap_area_align.y_bottom - overlap_area_align.y_top + 1;

	//alloc mask buffer
	if (! alloc_image_mask(pinfo, MASKSIZE(width, height), 0xff)) return -2;

	//set default value to 0x0(update), outside the update area set to 0x03(mask)
	start = pinfo->overlap_area.x_top - overlap_area_align.x_top;
	end = pinfo->overlap_area.x_bottom - overlap_area_align.x_top;
	valid_len = end - start + 1;
	//__debug("overlap: start=%d, end=%d, width=%d, height=%d\n", start, end, width, height);

	for (h = 0; h < height; h++) {
		//tmp_mask = (char *)pinfo->update_image_mask + h * width + start;
		//memset(tmp_mask, 0x00, valid_len);
		SETMASKVALUES(pinfo->update_image_mask, h * width + start, valid_len, 0);
	}

	//mask the overlap area
	for (i = 0; i < ARRAY_SIZE(tmp_area_array); i++) {
		if (overlap_flag & (1 << i)) {
			//set tmp_area_array[i] area to 0x3(mask)
			x_top = tmp_area_array[i].x_top - overlap_area_align.x_top;
			y_top = tmp_area_array[i].y_top - overlap_area_align.y_top;
			x_bottom = tmp_area_array[i].x_bottom - overlap_area_align.x_top;
			y_bottom = tmp_area_array[i].y_bottom - overlap_area_align.y_top;

			/*__debug("overlap area: (%d,%d)~(%d,%d),(%d,%d)~(%d,%d)\n",
				tmp_area_array[i].x_top,tmp_area_array[i].y_top,
				tmp_area_array[i].x_bottom, tmp_area_array[i].y_bottom,
				x_top,y_top,x_bottom,y_bottom);*/
			if ((pinfo->mode & 0xff) == EINK_DU_MODE) {
				for (h = y_top; h <= y_bottom; h++) {
					offset = h * width + x_top;
					//tmp_mask = (char *)pinfo->update_image_mask + offset;
					//memset(tmp_mask, 0x03, (x_bottom - x_top + 1));
					SETMASKVALUES(pinfo->update_image_mask, h * width + x_top, (x_bottom - x_top + 1), 3);
				}
			} else {
				for (h = y_top; h <= y_bottom; h++) {
					offset = h * width + x_top;
					//tmp_mask = (char *)pinfo->update_image_mask + offset;
					//memset(tmp_mask, (i+1), (x_bottom - x_top + 1));
					SETMASKVALUES(pinfo->update_image_mask, h * width + x_top, (x_bottom - x_top + 1), i+1);
				}
			}
		}
	}

	return 0;
}


static int get_eink_power_state(struct pipeline_manager *mgr, enum e_power_state *state)
{
	if ((mgr == NULL) || (state == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	mutex_lock(&mgr->power_mlock);
	*state = mgr->power_state;
	mutex_unlock(&mgr->power_mlock);

	return 0;
}

static int enable_pipeline_mgr(u32 disp)
{
	struct pipeline_manager *mgr = NULL;
	unsigned long flag = 0;
	int ret = -1;

	mgr = get_pipeline_manager(disp);
	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}
	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (true == mgr->list.ee_enable) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	/* init eink and edma*/
	ret = disp_al_eink_config(mgr->disp, &mgr->panel_info);
	ret = disp_al_edma_init(mgr->disp, &mgr->panel_info);

	disp_al_eink_irq_enable(mgr->disp);

	mgr->list.ee_enable = true;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return ret;
}

static int disable_pipeline_mgr(u32 disp)
{
	struct pipeline_manager *mgr = NULL;
	unsigned long flag = 0;
	int ret = 0;

	mgr = get_pipeline_manager(disp);
	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (false == mgr->list.ee_enable) {
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return 0;
	}

	//TODO: manager clk for ee and sperate index and decoder irq
	//ret = disp_al_eink_irq_disable(mgr->disp);

	/* disable eink engine. */
	ret = disp_al_eink_disable(mgr->disp);

	mgr->list.ee_enable = false;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);
	return ret;
}

static int image_update_start(void)
{
	unsigned long flags = 0;
	struct pipeline_manager *mgr = NULL;
	int ret = -1;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	spin_lock_irqsave(&mgr->list.update_protect_slock, flags);
	if (mgr->list.update_state == 0) {
		mgr->list.update_state = 2;
		ret = 0;
	}
	spin_unlock_irqrestore(&mgr->list.update_protect_slock, flags);

	return ret;
}

static void image_update_end(void)
{
	unsigned long flags = 0;
	struct pipeline_manager *mgr = NULL;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("input param is null\n");
		return;
	}

	spin_lock_irqsave(&mgr->list.update_protect_slock, flags);
	if (mgr->list.update_state == 2) {
		mgr->list.update_state = 0;
	}
	spin_unlock_irqrestore(&mgr->list.update_protect_slock, flags);

	return;
}

static void power_on_work(struct work_struct *work)
{
	struct pipeline_manager *mgr = NULL;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("pipeline manager not init yet!\n");
		return;
	}

	set_eink_power_state(mgr, EINK_POWER_ON);
}

static void power_down_work(struct work_struct *work)
{
	struct pipeline_manager *mgr = NULL;
	unsigned long	flags = 0, fflags = 0, flag = 0;
	unsigned long	all_total_frames;
	unsigned long	all_decode_frame_cnt;
	unsigned long	all_fresh_frame_cnt;
	unsigned long	all_miss_wavedata_cnt;
	unsigned long	all_miss_edma_cnt;
	unsigned long	miss_wavedata_flag;
	unsigned long	frames = 0;
	unsigned int addr = 0, frame_id = 0;
	int hw_decode_time = 0, sw_decode_time = 0, schedule_time = 0;
	int test_time1 = 0, test_time2 = 0, test_time3 = 0, disp_time = 0;
	int t = 0;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("pipeline manager not init yet!\n");
		return;
	}

	set_eink_power_state(mgr, EINK_POWER_OFF);

	//disp_al_lcd_disable(mgr->disp, NULL);
	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	all_total_frames = mgr->list.all_total_frames;
	all_decode_frame_cnt = mgr->list.all_decode_frame_cnt;
	all_fresh_frame_cnt = mgr->list.all_fresh_frame_cnt;
	all_miss_wavedata_cnt = mgr->list.all_miss_wavedata_cnt;
	all_miss_edma_cnt = mgr->list.all_miss_edma_cnt;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	DBG("total=%ld, dec_frame=%ld, fresh_frame=%ld, miss_wv=%ld, miss_edma=%ld\n",
		all_total_frames, all_decode_frame_cnt, all_fresh_frame_cnt,
		all_miss_wavedata_cnt, all_miss_edma_cnt);

	for (frames = 0; frames < all_total_frames; frames++) {
		if (mgr->list.miss_wavedata_flag[frames]) {
			printk(KERN_ERR "miss %d frame wavedata\n", frames);
			mgr->list.miss_wavedata_flag[frames] = 0;
		}


		test_time1 = test_time1 + get_delt_ms_timer(mgr->list.dec_stimer[frames], mgr->list.dec_etimer[frames]);
		test_time2 = test_time2 + get_delt_ms_timer(mgr->list.dec_etimer[frames], mgr->list.dec_ttimer[frames]);
		test_time3 = test_time3 + get_delt_ms_timer(mgr->list.dec_ttimer[frames], mgr->list.sdec_timer[frames]);

		if (mgr->list.miss_edma_flag[frames]) {
			printk(KERN_ERR "miss %d frame edma, cur_line=%d\n", frames, mgr->list.miss_edma_flag[frames]);
			mgr->list.miss_edma_flag[frames] = 0;
		}
	}
	disp_time = get_delt_ms_timer(mgr->list.disp_stimer, mgr->list.disp_etimer);

	FDBG("[---%s]: hw %d ms, sw %d ms, sch %d ms, disp %d ms\n", __func__,
				test_time1, test_time3, test_time2, disp_time);

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	mgr->list.all_miss_wavedata_cnt = 0;
	mgr->list.all_miss_edma_cnt = 0;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	flush_work(&mgr->frame_ctrl_work);
	if (all_miss_wavedata_cnt) {
		spin_lock_irqsave(&mgr->list.frame_slock, flags);
		mgr->list.all_decode_frame_cnt = 0;
		spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

		disable_pipeline_mgr(mgr->disp);

	}
	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (mgr->list.ee_proccessing == true)
		mgr->list.ee_proccessing = false;

	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	release_all_soft_pipe(mgr);
	release_all_pipe(mgr);
	free_all_image_masks();

	__clear_wavedata_buffer(&(mgr->wavedata_ring_buffer));

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	mgr->list.all_fresh_frame_cnt = 0;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	spin_lock_irqsave(&mgr->list.update_protect_slock, fflags);
	if (mgr->list.update_state == 1) {
		mgr->list.update_state = 0;
	}
	spin_unlock_irqrestore(&mgr->list.update_protect_slock, fflags);
}


static void ee_decode_irq(unsigned long param)
{
	struct pipeline_manager *mgr = NULL;
	unsigned long dec_frames = 0, total_frame = 0, fresh_frames = 0, all_dec_frame = 0;
	unsigned long flags = 0, flag = 0;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("cannot found pipeline mgr\n");
		return;
	}

	DBG("* DECODE IRQ [%d] *\n", disp_al_lcd_get_cur_line(mgr->disp, NULL));

	decode_complete = true;

	//one frame has been decode, can get to display
	__queue_wavedata_buffer(&mgr->wavedata_ring_buffer);

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	mgr->list.all_decode_frame_cnt++;
	dec_frames = mgr->list.all_decode_frame_cnt;
	fresh_frames = mgr->list.all_fresh_frame_cnt;
	total_frame = mgr->list.all_total_frames;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	/* all frame has been decoded completely */
	if (dec_frames >= total_frame) {
		//disable E-ink engine
		spin_lock_irqsave(&mgr->list.frame_slock, flags);
		all_dec_frame = mgr->list.all_decode_frame_cnt;
		//mgr->list.all_decode_frame_cnt = 0;
		spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

		disable_pipeline_mgr(mgr->disp);

		spin_lock_irqsave(&mgr->list.list_lock, flag);
		mgr->list.ee_proccessing = false;
		spin_unlock_irqrestore(&mgr->list.list_lock, flag);
		return;
	}

	/* pre-decode PRE_DECODE_NUM frames for EDMA */
	if (dec_frames == PRE_DECODE_NUM) {
		write_edma_first(mgr);

		//set_eink_power_state(mgr, EINK_POWER_ON);
		schedule_work(&mgr->power_on_work);
		//disp_al_tcon_enable_for_eink(mgr->disp);

		DDBG("start delay=%d\n", disp_al_lcd_get_start_delay(mgr->disp, NULL));
		//it will wait for VSYNC
		write_edma_second(mgr);
		do_gettimeofday(&mgr->list.disp_stimer);
	}

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	if (mgr->list.index_addr.update_flag) {
		DBG("update_index_addr_sync IDX=%x\n", mgr->list.index_addr.paddr);
		mgr->list.index_addr.paddr = mgr->list.index_addr.new_paddr;
		mgr->list.index_addr.vaddr = mgr->list.index_addr.new_vaddr;
	}

	DBG("## schedule decode by DECODE IRQ\n");
	request_decode = true;
	
	if (mgr->list.index_addr.update_flag) {
		mgr->list.index_addr.update_flag = false;
		complete(&mgr->list.index_addr.comp);
		DBG("==complete== index_addr.comp\n");
	}
	mgr->decode_irq_counter++;
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

}


static bool fresh_frame_counter(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tmp_pipe;
	unsigned long flag = 0;
	bool used_list_empty_flag = false;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.used_list, node) {
		BUG_ON(pipe == NULL);
		if (false == pipe->active_flag) {
			continue;
		}

		pipe->fresh_frame_cnt++;

		if (pipe->fresh_frame_cnt >= pipe->total_frames) {
			//all frame for this pipe has completely fresh out, free this pipe
			 __release_pipe(mgr, pipe);
			list_move_tail(&pipe->node, &mgr->list.free_list);
		}
	}

	if (list_empty(&mgr->list.used_list)) {
		used_list_empty_flag = true;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return used_list_empty_flag;
}


static bool fresh_frame_soft_pipe_counter(struct pipeline_manager *mgr)
{
	struct pipe_info *pipe, *tmp_pipe;
	//struct disp_device *plcd = NULL;
	unsigned long flag = 0;
	//unsigned int total_frame = 0, decode_cnt = 0, fresh_cnt = 0;
	bool used_list_empty_flag = false;

	spin_lock_irqsave(&mgr->list.list_lock, flag);
	list_for_each_entry_safe(pipe, tmp_pipe, &mgr->list.soft_pipe_used_list, node) {
		BUG_ON(pipe == NULL);
		if (false == pipe->active_flag) {
			continue;
		}

		pipe->fresh_frame_cnt++;

		if (pipe->fresh_frame_cnt >= pipe->total_frames) {
			//all frame for this pipe has completely fresh out, free this pipe
			 __release_soft_pipe(mgr, pipe);
			list_move_tail(&pipe->node, &mgr->list.soft_pipe_free_list);
		}
	}

	if (list_empty(&mgr->list.used_list)) {
		used_list_empty_flag = true;
	}
	spin_unlock_irqrestore(&mgr->list.list_lock, flag);

	return used_list_empty_flag;
}



static void fresh_frame_workqueue(struct work_struct *work)
{
	struct pipeline_manager *mgr = NULL;
	unsigned long flags = 0;
	unsigned int fresh_cnt = 0;
	bool used_list_empty_flag = false;
	u32 lcd_debug_reg = 0;

	mgr = get_pipeline_manager(0);
	if (mgr == NULL) {
		WARN("cannot found pipeline mgr\n");
		return;
	}

	fresh_frame_soft_pipe_counter(mgr);
	fresh_frame_counter(mgr);

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	fresh_cnt = mgr->list.all_fresh_frame_cnt;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);


	//FIXME: for debug
	//read tcon status
	lcd_debug_reg = disp_al_tcon_get_debug_reg(0);
	if (lcd_debug_reg & 0x80000000) {
		printk("frame %d under flow, lcd_debug_reg=0x%08x\n", fresh_cnt, lcd_debug_reg);
	}
}


int tcon_vsync_irq(struct pipeline_manager *mgr)
{
	unsigned long flags = 0, fflags = 0;
	int ret = 0;
	//unsigned int i = 0;
	//unsigned int index_buffer_valid = 0;
	//struct disp_device *plcd = NULL;
	unsigned int fresh_cnt = 0, decode_cnt = 0, total_frame = 0;
	//int cur_line = 0;
	//static int start_delay;
	//unsigned int addr = 0;

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	total_frame = mgr->list.all_total_frames;
	decode_cnt = mgr->list.all_decode_frame_cnt;
	mgr->list.all_fresh_frame_cnt++;
	fresh_cnt = mgr->list.all_fresh_frame_cnt;

	DBG("* VSYNC IRQ %d/%d *\n", fresh_cnt, total_frame);

	if (total_frame == 0) {
		DBG("vsync: invalid interrupt, total_frame=0!\n");
		mgr->list.all_fresh_frame_cnt = 0;
		spin_unlock_irqrestore(&mgr->list.frame_slock, flags);
		return ret;
	}
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	if ((fresh_cnt >= total_frame + 2)) {
		DBG("vsync: no more frames\n");
		do_gettimeofday(&mgr->list.disp_etimer);
		spin_lock_irqsave(&mgr->list.update_protect_slock, fflags);
		schedule_work(&mgr->frame_ctrl_work);
		__clean_used_wavedata_buffer(&mgr->wavedata_ring_buffer);

		//Here we need to disable TCON immediately
		if (mgr->list.update_state == 0) {
			disp_al_tcon_disable_for_eink(mgr->disp);
			mgr->list.update_state = 1;
			schedule_work(&mgr->power_down_work);
			g_frames = 0;
		}
		spin_unlock_irqrestore(&mgr->list.update_protect_slock, fflags);
	} else if (fresh_cnt < total_frame) {
		tasklet_schedule(&mgr->vsync_task);
	}

	return ret;
}

static void vsync_tasklet(unsigned long param)
{
	struct pipeline_manager *mgr = (struct pipeline_manager *) param;
	int start_delay = 0;
	int cur_line = 0;
	unsigned int fresh_cnt = 0, decode_cnt = 0, total_frame = 0;
	unsigned long flags;

	struct timeval stimer, etimer;

	if (mgr == NULL) return;

	DBG("* VSYNC TASK *\n");

	spin_lock_irqsave(&mgr->list.frame_slock, flags);
	total_frame = mgr->list.all_total_frames;
	decode_cnt = mgr->list.all_decode_frame_cnt;
	fresh_cnt = mgr->list.all_fresh_frame_cnt;
	spin_unlock_irqrestore(&mgr->list.frame_slock, flags);

	start_delay = disp_al_lcd_get_start_delay(mgr->disp, NULL);
	cur_line = disp_al_lcd_get_cur_line(mgr->disp, NULL);

	do_gettimeofday(&stimer);
/*
	while (cur_line < start_delay) {
		cur_line = disp_al_lcd_get_cur_line(mgr->disp, NULL);
		do_gettimeofday(&etimer);
	
		if (get_delt_ms_timer(stimer, etimer) > 12) {
			pr_err("cur_line too late!\n");
			break;
		}
		asm("NOP");
	}
*/
	write_edma(mgr);

	schedule_work(&mgr->frame_ctrl_work);
	__clean_used_wavedata_buffer(&mgr->wavedata_ring_buffer);
}


int tcon_line_irq(struct pipeline_manager *mgr)
{
	DBG("* LINE IRQ *\n");

	// activate new pipes early
	if (decode_complete) {
		active_all_valid_soft_pipe(mgr);
		active_all_valid_pipe(mgr);
		decode_complete = false;
	}

	struct wavedata_queue *q = &mgr->wavedata_ring_buffer;

	//triger to decode next frame
	if (request_decode) {
		unsigned long index_buf_paddr = mgr->list.index_addr.paddr;
		//disp_al_eink_triger_decode(mgr->disp);
		if (q->tail == q->head || (q->tail + 1)%WAVE_DATA_BUF_NUM == q->head) {
			u32 wavedata_vaddr;
			unsigned long wavedata_paddr = (unsigned long)__request_buffer_for_decode(&mgr->wavedata_ring_buffer, &wavedata_vaddr);
			if (wavedata_paddr == 0) {
				WARN("=================== Tcon tasklet slow, if cpu usage too high?\n");
				return 0;
			}
			mgr->list.wavedata_addr.paddr = wavedata_paddr;
			mgr->list.wavedata_addr.vaddr = wavedata_vaddr;
			DBG("#2 trigger_decode by LINE IDX=%x [%d,%d]\n", index_buf_paddr, q->tail, q->head);
			__prepare_and_trigger_decode(mgr, index_buf_paddr, wavedata_paddr, &mgr->panel_info);
		        //__queue_wavedata_buffer(&mgr->wavedata_ring_buffer); // !!!
			request_decode = false;
		} else {
			DBG("#2 too many frames, no decode\n");
		}
	}

	return 0;
}

void pipe_mgr_ensure_frames(struct pipeline_manager *mgr)
{
	if (mgr->list.all_decode_frame_cnt + 3 >= mgr->list.all_total_frames) mgr->list.all_total_frames += 3;
}

void wait_for_pipeline_empty(int ms)
{
	wait_for_completion_timeout(&pipeline_empty_completion, msecs_to_jiffies(ms));
	reinit_completion(&pipeline_empty_completion);
}

void neon_function_test(void)
{
	u8 src_randon_data[32] = {0};
	u8 dst[32] = {0};
	u32 len = 0, i = 0;
	u8 src_mask_data[32] = {0}, tmp_data = 0;
	u16 dst_mask_data[4] = {0};
	u16 src_index_data[32] = {0};
	u8 dst_index_data[32] = {0};
	u8 tmp_old_data = 0, tmp_new_data = 0;
	u8 waveform[8] = {0};
	u16 wvdata[4] = {0};
	u32 test_cnt = 0, error = 0;
	bool ret = false;

	for (test_cnt = 0; test_cnt < 100; test_cnt++) {
		kernel_neon_begin();

		memset(src_randon_data, 0, sizeof(src_randon_data));
		memset(dst, 0, sizeof(dst));
		//printk("memory copy test:\n");
		for (i = 0; i < ARRAY_SIZE(src_randon_data); i++) {
			get_random_bytes(&src_randon_data[i], sizeof(src_randon_data[0]));
			//printk("0x%x ", src_randon_data[i]);
		}
		//printk("\n");

		len = neon_memcpy(dst, src_randon_data, sizeof(src_randon_data));
		ret = neon_memcpy_check(dst, src_randon_data, 32);
		if (false == ret) {
			printk("memory copy test fail\n");
			error = 1;
			goto err;
		} else {
			//printk("memory copy test ok\n");
		}

		//printk("mask combine test:\n");
		memset(src_mask_data, 0, sizeof(src_mask_data));
		memset(dst_mask_data, 0, sizeof(dst_mask_data));
		for (i = 0; i < ARRAY_SIZE(src_mask_data); i++) {
			get_random_bytes(&tmp_data, 1);
			src_mask_data[i] = (tmp_data%2)?0:0x3;
			//printk("0x%x ", src_mask_data[i]);
		}
		//printk("\n");
		neon_mask_combine(dst_mask_data, src_mask_data);

		ret = neon_mask_combine_check(dst_mask_data, src_mask_data, 32);
		if (false == ret) {
			printk("mask combine test fail\n");
			error = 2;
			goto err;
		} else {
			//printk("mask combine test ok\n");
		}

		//printk("index data reduce bit test:\n");
		memset(src_index_data, 0, sizeof(src_index_data));
		memset(dst_index_data, 0, sizeof(dst_index_data));
		for (i = 0; i < ARRAY_SIZE(src_index_data); i++) {
			get_random_bytes(&tmp_old_data, 1);
			get_random_bytes(&tmp_new_data, 1);
			src_index_data[i] = (tmp_old_data & 0x1f) << 5 | (tmp_new_data & 0x1f);
			//printk("0x%x ", src_index_data[i]);
		}
		//printk("\n");

		neon_index_bit_reduce(dst_index_data, src_index_data);
		ret = neon_index_bit_reduce_check(dst_index_data, src_index_data);
		if (false == ret) {
			printk("index data reduce bit test fail\n");
			error = 3;
			goto err;
		} else {
			//printk("index data reduce bit test ok\n");
		}

		//printk("waveform lookup test:\n");
		memset(waveform, 0, sizeof(waveform));
		memset(wvdata, 0, sizeof(wvdata));
		for (i = 0; i < ARRAY_SIZE(waveform); i++) {
			get_random_bytes(&tmp_data, 1);
			tmp_data = tmp_data & 0x3;
			waveform[i] = (tmp_data > 2)?2:tmp_data;
			//printk("0x%x ", waveform[i]);
		}
		//printk("\n");

		neon_lookup_waveform(wvdata, dst_index_data, waveform);
		ret = neon_lookup_waveform_check(wvdata, dst_index_data, waveform);
		if (false == ret) {
			printk("waveform lookup test fail\n");
			error = 4;
			goto err;
		} else {
			//printk("waveform lookup test ok\n");
		}

		kernel_neon_end();

		printk("round %d neon test ok\n", test_cnt);
	}
err:
	kernel_neon_end();
}


int pipeline_manager_init(struct disp_eink_manager *eink_manager)
{
	int ret = 0;
	int i;
	struct pipeline_manager *mgr;
	struct pipe_info *pipe[PIPELINE_NUM];
	struct pipe_info *soft_pipe[SOFT_PIPELINE_NUM];
	mgr = (struct pipeline_manager *) disp_sys_malloc("pipemgr", sizeof(*mgr));
	if (!mgr) {
		ERR("malloc eink pipeline manager memory fail!\n");
		ret = -ENOMEM;
		goto pipeline_mgr_err;
	}

	mgr->disp = eink_manager->disp;
	mgr->max_pipe_num = PIPELINE_NUM;
	memcpy(&mgr->panel_info, &eink_manager->panel_info, sizeof(eink_manager->panel_info));
	if ((mgr->panel_info.width == 0) || (mgr->panel_info.height == 0)) {
		WARN("please init panel info first\n");
		ret = -EINVAL;
		goto pipeline_mgr_err;
	}

	spin_lock_init(&mgr->list.frame_slock);
	spin_lock_init(&mgr->list.update_protect_slock);
	//mutex_init(&mgr->list.list_lock);
	spin_lock_init(&mgr->list.list_lock);
	mutex_init(&mgr->power_mlock);
	INIT_LIST_HEAD(&mgr->list.free_list);
	INIT_LIST_HEAD(&mgr->list.used_list);
	INIT_LIST_HEAD(&mgr->list.soft_pipe_free_list);
	INIT_LIST_HEAD(&mgr->list.soft_pipe_used_list);

	//mgr->hi_workqueue = alloc_workqueue("EINK_DECODE_WORK",
	//			WQ_HIGHPRI | WQ_CPU_INTENSIVE | WQ_MEM_RECLAIM | WQ_POWER_EFFICIENT, 1);

	//INIT_WORK(&mgr->decode_ctrl_work, decode_frame_workqueue);
	INIT_WORK(&mgr->frame_ctrl_work, fresh_frame_workqueue);
	INIT_WORK(&mgr->power_on_work, power_on_work);
	INIT_WORK(&mgr->power_down_work, power_down_work);
	tasklet_init(&mgr->vsync_task, vsync_tasklet, (unsigned long)mgr);

	mgr->list.update_state = 0;
	mgr->power_state = EINK_POWER_OFF;

	for (i = 0; i < PIPELINE_NUM; i++) {
		pipe[i] = (struct pipe_info *)disp_sys_malloc("pipe", sizeof(struct pipe_info));
		if (pipe[i] == NULL) {
			ERR("malloc eink pipeline memory fail!\n");
			ret = -ENOMEM;
			goto pipeline_err;
		}
		pipe[i]->pipe_id = i;

		list_add_tail(&pipe[i]->node, &mgr->list.free_list);
	}


	for (i = 0; i < SOFT_PIPELINE_NUM; i++) {
		soft_pipe[i] = (struct pipe_info *)disp_sys_malloc("softpipe", sizeof(struct pipe_info));
		if (soft_pipe[i] == NULL) {
			ERR("malloc eink pipeline memory fail!\n");
			ret = -ENOMEM;
			goto soft_pipeline_err;
		}
		soft_pipe[i]->pipe_id = i;
		list_add_tail(&soft_pipe[i]->node, &mgr->list.soft_pipe_free_list);
	}

	ret = __init_wavedata_buffer(&mgr->wavedata_ring_buffer, mgr->panel_info);
	if (ret != 0) {
		goto pipeline_err;
	}

	mgr->enable_pipeline_mgr = enable_pipeline_mgr;
	mgr->disable_pipeline_mgr = disable_pipeline_mgr;
	mgr->query_free_pipe = query_free_pipe;
	mgr->query_used_pipe = query_used_pipe;
	mgr->request_pipe = request_pipe;
	mgr->release_pipe = release_pipe;
	mgr->get_pipe_list = get_pipe_list;
	mgr->image_update_start = image_update_start;
	mgr->image_update_end = image_update_end;
	mgr->init_pipe = init_pipe;
	//mgr->active_pipe = active_pipe;
	mgr->update_and_active_pipe = update_and_active_pipe;
	//mgr->active_all_valid_pipe = active_all_valid_pipe;
	//mgr->get_overlap_status = get_overlap_status;
	mgr->get_collision_relationship = get_collision_relationship;
	//mgr->get_collision_status = get_collision_status;
	//mgr->update_index_addr_sync = update_index_addr_sync;
	mgr->update_index_addr = update_index_addr;
	mgr->tcon_vblank_control = tcon_vsync_irq;
	mgr->tcon_line_control = tcon_line_irq;
	mgr->get_eink_engine_state = get_eink_engine_state;
	mgr->get_eink_power_state = get_eink_power_state;
	mgr->wait_for_eink_power_off = wait_for_eink_power_off;
	mgr->wait_for_eink_power_on = wait_for_eink_power_on;
	mgr->decode_ctrl_func = ee_decode_irq;

	mgr->query_used_soft_pipe = query_used_soft_pipe;
	mgr->query_free_soft_pipe = query_free_soft_pipe;

	mgr->request_soft_pipe = request_soft_pipe;
	mgr->release_soft_pipe = release_soft_pipe;
	mgr->init_soft_pipe = init_soft_pipe;
	mgr->update_and_active_soft_pipe = update_and_active_soft_pipe;
	mgr->soft_pipe_get_collision_relationship = soft_pipe_get_collision_relationship;

	eink_manager->pipeline_mgr = mgr;

	g_pipeline_mgr[eink_manager->disp] = mgr;

	//neon_function_test();

	return 0;

pipeline_err:
	for (i = 0; i < PIPELINE_NUM; i++) {
		if (pipe[i])
			disp_sys_free("pipe", pipe[i]);
	}

soft_pipeline_err:
	for (i = 0; i < PIPELINE_NUM; i++) {
		if (soft_pipe[i])
			disp_sys_free("softpipe", soft_pipe[i]);
	}



pipeline_mgr_err:
	if (mgr)
		disp_sys_free("pipemgr", mgr);

	return ret;
}

#endif
