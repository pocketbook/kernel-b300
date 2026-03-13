/*
 * Copyright (C) 2015 Allwinnertech, z.q <zengqi@allwinnertech.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */

#include "disp_eink.h"
#include "disp_waveform.h"

#ifdef SUPPORT_EINK
#include "include.h"
#include "disp_private.h"
#include "memory.h"
#include "dev_disp.h"
#include <asm/neon.h>

#if 0
#define M_LOCK() do { DBG("M_LOCK %s\n", __func__ ); mutex_lock(&buffer_mgr->mlock); } while (0)
#define M_UNLOCK() do { DBG("M_UNLOCK %s\n", __func__ ); mutex_unlock(&buffer_mgr->mlock); } while (0)
#else
#define M_LOCK() mutex_lock(&buffer_mgr->mlock)
#define M_UNLOCK() mutex_unlock(&buffer_mgr->mlock)
#endif

extern struct format_manager *disp_get_format_manager(unsigned int id);
extern struct index_manager *disp_get_index_manager(unsigned int id);

extern int new_process_calc_index_for_overlap_part_for_du_5bit(struct disp_eink_manager *manager, struct pipe_info *pinfo, struct area_info *collision_area);

extern int calc_index_for_non_overlap_part_hw(struct disp_eink_manager *manager, struct pipe_info *pinfo);
extern int calc_index_for_overlap_part_for_du_5bit(struct disp_eink_manager *manager, struct pipe_info *pinfo, struct area_info *collision_area);
extern int calc_index_for_overlap_part_for_5bit(struct disp_eink_manager *manager, struct pipe_info *pinfo, struct area_info *collision_area);

extern struct disp_eink_manager *eink_manager;
static  unsigned int dequeue_order, queue_order;


static unsigned long new_index_data_paddr;
static unsigned long new_index_data_vaddr;
static struct image_buffer_node *g_last_2nd_image_node;
static struct image_buffer_node *g_last_image_node;
static struct image_buffer_node *g_cur_image_node;
static struct timeval cur_update_timer, last_update_timer;
static unsigned int continue_gu16_cnt;

static unsigned int du_cnt;
static struct image_buffer_node *first_node;

extern bool calc_index_and_start_update(struct image_buffer_node *img_node, bool is_new, bool use_softpipe);

//#define TRACK_UPDATE_BUFFER
#define TEST_QUEUE_BUFFER_TIME

#define COMBINE_THREADHOLD	(IMAGE_BUF_NUM + 1)	//never combine
#define DEFAULT_GC_COUNTER	6

#define START_LOCK_FAIL_MAX_CNT	200
#define REQUST_PIPE_FAIL_MAX_CNT	200
#define INIT_PIPE_FAIL_MAX_CNT		20

struct timeval  gamma_stimer, gamma_etimer;
u8 gamma_level;
u8 *tbl;
int index;
char *vaddr;
#ifdef TEST_QUEUE_BUFFER_TIME
struct timeval  queue_image_stimer, queue_image_etimer;
#endif

static void *common_image_vaddr, *common_image_paddr;

s32 get_delt_ms_timer(struct timeval start_timer, struct timeval end_timer)
{
	return ((end_timer.tv_sec - start_timer.tv_sec) * 1000 + (end_timer.tv_usec - start_timer.tv_usec)/1000);
}
EXPORT_SYMBOL(get_delt_ms_timer);

s32 get_delt_us_timer(struct timeval start_timer, struct timeval end_timer)
{
	return ((end_timer.tv_sec - start_timer.tv_sec) * 1000000 + (end_timer.tv_usec - start_timer.tv_usec));
}
EXPORT_SYMBOL(get_delt_us_timer);


bool rect_is_overlap(struct area_info a_area, struct area_info b_area)
{
	bool overlap_flag = true;

	if (rectangle_is_zero(a_area) || rectangle_is_zero(b_area)) {
		return false;
	}

	if ((max(a_area.x_top, b_area.x_top) <= min(a_area.x_bottom, b_area.x_bottom))
		&& (max(a_area.y_top, b_area.y_top) <= min(a_area.y_bottom, b_area.y_bottom))) {
		overlap_flag = true;
	} else {
		overlap_flag = false;
	}

	return overlap_flag;
}

/*
rectangle A include rectangle B, then return true;otherwise, return false
*/
bool rect_include_judge(struct area_info a_rect, struct area_info b_rect)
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


int rect_subtract_judge(struct area_info org_area, struct area_info sub_area, struct area_info *output_area)
{
	bool partial_overlap = false;

	if (output_area == NULL) {
		WARN("input param is NULL\n");
		return -1;
	}

	//is org_area and sub_area overlap?
	if (false == rect_is_overlap(org_area, sub_area)) {
		DBG("two area is no overlap, cannot subtract\n");
		return -2;
	}

	//is sub_area include org_area?
	if (rect_include_judge(sub_area, org_area)) {
		DBG("whole area is included,ORG:(%d,%d)~(%d,%d),SUB:(%d,%d)~(%d,%d)\n",
			org_area.x_top, org_area.y_top, org_area.x_bottom, org_area.y_bottom,
			sub_area.x_top, sub_area.y_top, sub_area.x_bottom, sub_area.y_bottom);
		return 0;
	}

	//is partial overlap
	if ((org_area.x_top == sub_area.x_top) && (org_area.x_bottom == sub_area.x_bottom)) {
		output_area->x_top = org_area.x_top;
		output_area->x_bottom = org_area.x_bottom;
		if (org_area.y_top == sub_area.y_top) {
			output_area->y_top = sub_area.y_bottom + 1;
			output_area->y_bottom = org_area.y_bottom;
			return 1;
		}

		if (org_area.y_bottom == sub_area.y_bottom) {
			output_area->y_top = org_area.y_top;
			output_area->y_bottom = sub_area.y_top - 1;
			return 1;
		}
	}


	if ((org_area.y_top == sub_area.y_top) && (org_area.y_bottom == sub_area.y_bottom)) {
		output_area->y_top = org_area.y_top;
		output_area->y_bottom = org_area.y_bottom;
		if (org_area.x_top == sub_area.x_top) {
			output_area->x_top = sub_area.x_bottom + 1;
			output_area->x_bottom = org_area.x_bottom;
			return 1;
		}

		if (org_area.x_bottom == sub_area.x_bottom) {
			output_area->x_top = org_area.x_top;
			output_area->x_bottom = sub_area.x_top - 1;
			return 1;
		}
	}

	DBG("partial area cannot subtract\n");
	return -3;
}

bool rect_merge_check(struct area_info new_rect, struct area_info old_rect)
{
	bool ret = false;

	if (false == rect_is_overlap(new_rect, old_rect)) {
		return false;
	}

	if (rect_include_judge(new_rect, old_rect)) {
		ret = true;
	} else {
		if (((new_rect.x_top == old_rect.x_top) && (new_rect.x_bottom == old_rect.x_bottom)) ||
			((new_rect.y_top == old_rect.y_top) && (new_rect.y_bottom == old_rect.y_bottom))) {
			ret = true;
		} else {
			ret = false;
		}
	}

	return ret;
}

int merge_mode(int a_mode /*new*/, int b_mode /*old*/)
{
	int anode_mode, bnode_mode, ret_mode;
	int anode_flag, bnode_flag, conbine_flag;

	anode_mode = a_mode & 0xff;
	anode_flag = a_mode & 0xffffff00;
	bnode_mode = b_mode & 0xff;
	bnode_flag = b_mode & 0xffffff00;
	conbine_flag = bnode_flag | anode_flag;

	if (anode_mode == EINK_A2_MODE) {
		ret_mode = bnode_mode;
	} else {
		if (anode_mode == EINK_DU_MODE) {
			if (bnode_mode == EINK_A2_MODE) {
				ret_mode = anode_mode;
			} else {
				ret_mode = bnode_mode;
			}
		} else {
			if (anode_mode == EINK_GU16_MODE) {
				if ((bnode_mode == EINK_A2_MODE) || (bnode_mode == EINK_DU_MODE)) {
					ret_mode = anode_mode;
				} else {
					ret_mode = bnode_mode;
				}
			} else {
				ret_mode = anode_mode;
			}
		}
	}

	return (ret_mode | conbine_flag);
}

bool __is_ring_queue_full(struct eink_buffer_manager *buffer_mgr)
{
	bool ret;
	unsigned int in_index, out_index;

	M_LOCK();
	if (list_empty(&buffer_mgr->image_free_list)) {
		ret = true;
	} else {
		ret = false;
	}
	M_UNLOCK();
	return ret;
}

bool __is_ring_queue_empty(struct eink_buffer_manager *buffer_mgr)
{
	bool ret;

	M_LOCK();
	if (list_empty(&buffer_mgr->image_used_list)) {
		ret = true;
	} else {
		ret = false;
	}
	M_UNLOCK();
	return ret;
}

bool __is_collision_list_empty(struct eink_buffer_manager *buffer_mgr)
{
	bool ret;

	M_LOCK();
	if (list_empty(&buffer_mgr->image_collision_list)) {
		ret = true;
	} else {
		ret = false;
	}
	M_UNLOCK();
	return ret;
}

static uint64_t pack_coordinates(struct eink_8bpp_image *img, int type)
{
	struct area_info *update_area = &img->update_area;
	uint64_t x = min(update_area->x_top, update_area->x_bottom);
	uint64_t y = min(update_area->y_top, update_area->y_bottom);
	uint64_t w = abs(update_area->x_bottom - update_area->x_top) + 1;
	uint64_t h = abs(update_area->y_bottom - update_area->y_top) + 1;
	uint64_t wf = eink_mode_to_num(img->update_mode);
	return (x << 0) | (y << 11) | (w << 22) | (h << 33) | (wf << 44) | ((uint64_t)type << 62);
}

static int __get_collision_list(struct eink_buffer_manager *buffer_mgr, u64 *outptr, int maxcount)
{
	struct image_buffer_node *img_node = NULL, *tmp_img_node = NULL;
	struct eink_8bpp_image *img;
	int count = 0;

	if (buffer_mgr == NULL) return false;

	M_LOCK();
	list_for_each_entry_safe(img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (count >= maxcount) break;
		img = img_node->img;
		if (! img) continue;
		*outptr++ = pack_coordinates(img, 1);
		count++;
	}
	M_UNLOCK();
	return count;
}

static int __get_used_list(struct eink_buffer_manager *buffer_mgr, u64 *outptr, int maxcount)
{
	struct image_buffer_node *img_node = NULL, *tmp_img_node = NULL;
	struct eink_8bpp_image *img;
	int count = 0;

	if (buffer_mgr == NULL) return false;

	M_LOCK();
	list_for_each_entry_safe(img_node, tmp_img_node, &buffer_mgr->image_used_list, node) {
		if (count >= maxcount) break;
		img = img_node->img;
		if (! img) continue;
		*outptr++ = pack_coordinates(img, 0);
		count++;
	}
	M_UNLOCK();
	return count;
}



static struct image_buffer_node *try_to_merge_image(struct image_buffer_node *anode, struct image_buffer_node *bnode)
{
	struct eink_8bpp_image *a_img = NULL, *b_img = NULL;
	struct image_buffer_node *tmp_anode = NULL, *tmp_bnode = NULL;
	unsigned int a_update_mode = 0, b_update_mode = 0;
	unsigned int new_x_top, new_y_top, new_x_bottom, new_y_bottom, new_mode;

	if ((anode == NULL) || (bnode == NULL)) {
		WARN("input param is null\n");
		return NULL;
	}

	if ((anode->img == NULL) || (bnode->img == NULL)) {
		WARN("input image is null\n");
		return NULL;
	}

	tmp_anode = (anode->update_order >= bnode->update_order) ? anode:bnode;	//new update
	tmp_bnode = (tmp_anode == anode)?bnode:anode;						//old update

	/* old update image is specify no merge, then return NULL*/
	if (IS_NO_MERGE(tmp_bnode->img->update_mode)) {
		DDBG("image specity no merge, mode=0x%x, order=%d\n", tmp_bnode->img->update_mode, tmp_bnode->update_order);
		return NULL;
	}

	// ---
	if ((false == rect_merge_check(tmp_anode->img->update_area, tmp_bnode->img->update_area)) && ((tmp_bnode->img->update_mode & 0xff) != EINK_DU_MODE)) {
		return NULL;
	}

	tmp_anode->collision_flag |= tmp_bnode->collision_flag;

	new_mode = merge_mode(tmp_anode->img->update_mode, tmp_bnode->img->update_mode);
	new_x_top = min(tmp_anode->img->update_area.x_top, tmp_bnode->img->update_area.x_top);
	new_x_bottom = max(tmp_anode->img->update_area.x_bottom, tmp_bnode->img->update_area.x_bottom);
	new_y_top = min(tmp_anode->img->update_area.y_top, tmp_bnode->img->update_area.y_top);
	new_y_bottom = max(tmp_anode->img->update_area.y_bottom, tmp_bnode->img->update_area.y_bottom);

	DDBG("merge_image: [%d] (%d.%d)~(%d.%d):%x + [%d] (%d.%d)~(%d.%d):%x = (%d.%d)~(%d.%d):%x\n",
		tmp_anode->update_order,
		tmp_anode->img->update_area.x_top, tmp_anode->img->update_area.y_top,
		tmp_anode->img->update_area.x_bottom, tmp_anode->img->update_area.y_bottom,
		tmp_anode->img->update_mode,
		tmp_bnode->update_order,
		tmp_bnode->img->update_area.x_top, tmp_bnode->img->update_area.y_top,
		tmp_bnode->img->update_area.x_bottom, tmp_bnode->img->update_area.y_bottom,
		tmp_bnode->img->update_mode,
		new_x_top, new_y_top,
		new_x_bottom, new_y_bottom,
		new_mode
	);

	tmp_anode->img->update_mode = new_mode;
	tmp_anode->img->update_area.x_top = new_x_top;
	tmp_anode->img->update_area.x_bottom = new_x_bottom;
	tmp_anode->img->update_area.y_top = new_y_top;
	tmp_anode->img->update_area.y_bottom = new_y_bottom;
	return tmp_anode;
}

static struct image_buffer_node *try_to_merge_collision(struct image_buffer_node *anode, struct image_buffer_node *bnode)
{
	struct eink_8bpp_image *a_img = NULL, *b_img = NULL;
	struct image_buffer_node *tmp_anode = NULL, *tmp_bnode = NULL;
	unsigned int a_update_mode = 0, b_update_mode = 0;
	unsigned int new_x_top, new_y_top, new_x_bottom, new_y_bottom, new_mode;

	if ((anode == NULL) || (bnode == NULL)) {
		WARN("input param is null\n");
		return NULL;
	}

	if ((anode->img == NULL) || (bnode->img == NULL)) {
		WARN("input image is null\n");
		return NULL;
	}

	tmp_anode = (anode->update_order >= bnode->update_order) ? anode:bnode;	//new update
	tmp_bnode = (tmp_anode == anode)?bnode:anode;						//old update

	/* old update image is specify no merge, then return NULL*/
	if (IS_NO_MERGE(tmp_bnode->img->update_mode)) {
		DBG("image specity no merge, mode=0x%x, order=%d\n", tmp_bnode->img->update_mode, tmp_bnode->update_order);
		return NULL;
	}

	// ---
	if ((false == rect_merge_check(tmp_anode->img->collision_area, tmp_bnode->img->collision_area)) && ((tmp_bnode->img->update_mode & 0xff) != EINK_DU_MODE)) {
		return NULL;
	}

	tmp_anode->collision_flag |= tmp_bnode->collision_flag;

	new_mode = merge_mode(tmp_anode->img->update_mode, tmp_bnode->img->update_mode);
	new_x_top = min(tmp_anode->img->collision_area.x_top, tmp_bnode->img->collision_area.x_top);
	new_x_bottom = max(tmp_anode->img->collision_area.x_bottom, tmp_bnode->img->collision_area.x_bottom);
	new_y_top = min(tmp_anode->img->collision_area.y_top, tmp_bnode->img->collision_area.y_top);
	new_y_bottom = max(tmp_anode->img->collision_area.y_bottom, tmp_bnode->img->collision_area.y_bottom);

	DDBG("merge_collision: [%d] (%d.%d)~(%d.%d):%x + [%d] (%d.%d)~(%d.%d):%x = (%d.%d)~(%d.%d):%x\n",
		tmp_anode->update_order,
		tmp_anode->img->collision_area.x_top, tmp_anode->img->collision_area.y_top,
		tmp_anode->img->collision_area.x_bottom, tmp_anode->img->collision_area.y_bottom,
		tmp_anode->img->update_mode,
		tmp_bnode->update_order,
		tmp_bnode->img->collision_area.x_top, tmp_bnode->img->collision_area.y_top,
		tmp_bnode->img->collision_area.x_bottom, tmp_bnode->img->collision_area.y_bottom,
		tmp_bnode->img->update_mode,
		new_x_top, new_y_top,
		new_x_bottom, new_y_bottom,
		new_mode
	);

	tmp_anode->img->update_mode = new_mode;
	tmp_anode->img->collision_area.x_top = new_x_top;
	tmp_anode->img->collision_area.x_bottom = new_x_bottom;
	tmp_anode->img->collision_area.y_top = new_y_top;
	tmp_anode->img->collision_area.y_bottom = new_y_bottom;
	return tmp_anode;
}

static int __add_image_to_collision_list(struct eink_buffer_manager *buffer_mgr, struct image_buffer_node *img_node)
{
	int ret = -1;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;
	int mode = 0;

	if ((buffer_mgr == NULL) || (img_node == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	DDBG("### add [%d] (%d,%d)~(%d,%d) (%d,%d)~(%d,%d) flag: %x\n",
		img_node->update_order,
		img_node->img->update_area.x_top, img_node->img->update_area.y_top,
		img_node->img->update_area.x_bottom, img_node->img->update_area.y_bottom,
		img_node->img->collision_area.x_top, img_node->img->collision_area.y_top,
		img_node->img->collision_area.x_bottom, img_node->img->collision_area.y_bottom,
		img_node->collision_flag);

	M_LOCK();
	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (img_node == cur_img_node) {	//already add
			DDBG("### !! image node is already here\n");
			ret = 0;
			goto out;
		}

		if (cur_img_node->img != NULL) {
			mode = GET_UPDATE_MODE(cur_img_node->img->update_mode);
			if ((mode == EINK_GL16_MODE) || (mode == EINK_GC16_MODE) || (mode == EINK_GU16_MODE)) {
				//cur_img_node->img->update_mode = EINK_GU16_MODE;
				//cur_img_node->img->update_mode = EINK_GL16_MODE;
			}
		}
	}

	__list_del_entry(&img_node->node);
	list_add_tail(&img_node->node, &buffer_mgr->image_collision_list);

out:
	M_UNLOCK();
	return ret;
}

static int __remove_image_from_collision_list(struct eink_buffer_manager *buffer_mgr, struct image_buffer_node *img_node)
{
	int ret = -1;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;
	unsigned int tmp_order = 0;

	if ((buffer_mgr == NULL) || (img_node == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	M_LOCK();
	if (list_empty(&buffer_mgr->image_collision_list)) {
		WARN("no collision image can be free\n");
		ret = 0;
		goto out;
	}

	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (img_node == cur_img_node) {
			tmp_order = cur_img_node->update_order;
			if (cur_img_node->img != NULL) {
				cur_img_node->img->state = FREE;
				cur_img_node->img->flash_mode = GLOBAL_MODE;
				cur_img_node->img->update_mode = EINK_INIT_MODE;
				cur_img_node->img->window_calc_enable = true;
			}
			DDBG("### remove [%d]\n", tmp_order);
			list_move_tail(&cur_img_node->node, &buffer_mgr->image_free_list);
			ret = 0;
			break;
		}
	}
out:
	M_UNLOCK();
	return ret;
}

static bool __update_collision_state(struct eink_buffer_manager *buffer_mgr, u32 state)
{
	bool valid_flag = false;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;

	if (buffer_mgr == NULL) return false;

	M_LOCK();
	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (cur_img_node != NULL) {
			cur_img_node->collision_flag &= (~state);
			DDBG("### upd [%d] flag:%x\n", cur_img_node->update_order, cur_img_node->collision_flag);
			if (cur_img_node->collision_flag == 0) {
				valid_flag = true;
			}
		}
	}
	M_UNLOCK();
	return valid_flag;
}


static bool __update_soft_pipe_collision_state(struct eink_buffer_manager *buffer_mgr, u32 state)
{
	bool valid_flag = false;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;

	if (buffer_mgr == NULL) {
		return false;
	}

	M_LOCK();
	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (cur_img_node != NULL) {
			cur_img_node->collision_flag &= (~state);
			DDBG("### upd [%d] flag:%x\n", cur_img_node->update_order, cur_img_node->collision_flag);
			if (cur_img_node->collision_flag == 0) {
				valid_flag = true;
			}
		}
	}
	M_UNLOCK();
	return valid_flag;
}



static void __cancel_collision_update(struct eink_buffer_manager *buffer_mgr, u32 update_order, int mode, struct area_info update_area)
{
	struct image_buffer_node *img_node = NULL, *combine_node = NULL, *free_node = NULL;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;
	struct area_info output_area;
	u32 tmp_order = 0;
	int ret = 0;

	if (buffer_mgr == NULL) {
		WARN("input param is null\n");
		return;
	}

	if (rectangle_is_zero(update_area)) {
		DBG("update area is zero\n");
		return;
	}

	memset(&output_area, 0, sizeof(output_area));

	M_LOCK();
	if (list_empty(&buffer_mgr->image_collision_list)) {
		DBG("collision list is empty\n");
		M_UNLOCK();
		return;
	}


	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (update_order < cur_img_node->update_order) {
			DBG("collision order=%d, update_order=%d\n", cur_img_node->update_order, update_order);
			continue;
		}

		ret = rect_subtract_judge(cur_img_node->img->update_area, update_area, &output_area);
		switch (ret) {
		case 0:	//whole area is cancel
			tmp_order = cur_img_node->update_order;
			if (cur_img_node->img != NULL) {
				cur_img_node->img->state = FREE;
				cur_img_node->img->flash_mode = GLOBAL_MODE;
				cur_img_node->img->update_mode = EINK_INIT_MODE;
				cur_img_node->img->window_calc_enable = true;
			}
			list_move_tail(&cur_img_node->node, &buffer_mgr->image_free_list);
			DBG("whole area cancel, free image(order=%d)\n", tmp_order);
			break;
		case 1:	//partial area is cancel
			tmp_order = cur_img_node->update_order;
			if (cur_img_node->img != NULL) {
				memcpy(&cur_img_node->img->update_area, &output_area, sizeof(output_area));
			}
			DBG("partial cancel(order=%d), area(%d,%d)~(%d,%d)\n", tmp_order,
				output_area.x_top, output_area.y_top, output_area.x_bottom, output_area.y_bottom);
			break;
		default:	//no cancel
			break;
		}
	}
	M_UNLOCK();
	return;
}

static struct image_buffer_node *__get_current_image_from_collision_list(struct eink_buffer_manager *buffer_mgr)
{
	struct image_buffer_node *img_node = NULL, *combine_node = NULL, *free_node = NULL;
	struct image_buffer_node *cur_img_node = NULL, *tmp_img_node = NULL;
	unsigned int tmp_order = 0;
	int ret = 0;

	if (buffer_mgr == NULL) {
		return NULL;
	}

	M_LOCK();
	if (list_empty(&buffer_mgr->image_collision_list)) {
		DDBG("### collision list empty\n");
		M_UNLOCK();
		return NULL;
	}

	//merge image node
	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		if (img_node == NULL) {
			img_node = cur_img_node;
			DDBG("### ==first node: %d (%d,%d)~(%d,%d) (%d,%d)~(%d,%d) cflag: %x\n",
				img_node->update_order,
				img_node->img ? img_node->img->update_area.x_top : 0,    img_node->img ? img_node->img->update_area.y_top : 0,
				img_node->img ? img_node->img->update_area.x_bottom : 0, img_node->img ? img_node->img->update_area.y_bottom : 0,
				img_node->img ? img_node->img->collision_area.x_top : 0,    img_node->img ? img_node->img->collision_area.y_top : 0,
				img_node->img ? img_node->img->collision_area.x_bottom : 0, img_node->img ? img_node->img->collision_area.y_bottom : 0,
				img_node->collision_flag);
		} else {
			//NO MERGE
			DDBG("###   next node: %d (%d,%d)~(%d,%d) (%d,%d)~(%d,%d) cflag: %x\n",
				cur_img_node->update_order,
				cur_img_node->img ? cur_img_node->img->update_area.x_top : 0,    cur_img_node->img ? cur_img_node->img->update_area.y_top : 0,
				cur_img_node->img ? cur_img_node->img->update_area.x_bottom : 0, cur_img_node->img ? cur_img_node->img->update_area.y_bottom : 0,
				cur_img_node->img ? cur_img_node->img->collision_area.x_top : 0,    cur_img_node->img ? cur_img_node->img->collision_area.y_top : 0,
				cur_img_node->img ? cur_img_node->img->collision_area.x_bottom : 0, cur_img_node->img ? cur_img_node->img->collision_area.y_bottom : 0,
				cur_img_node->collision_flag);

			combine_node = try_to_merge_collision(img_node, cur_img_node);
			if (combine_node == NULL) {
				break;
			} else {
				//merge success, free older image
				if (combine_node == img_node) {
					free_node = cur_img_node;
				} else {
					free_node = img_node;
					img_node = combine_node;
				}
				DDBG("###   merged: %d (%d,%d)~(%d,%d) (%d,%d)~(%d,%d) cflag: %x  free:%d\n",
					img_node->update_order,
					img_node->img ? img_node->img->update_area.x_top : -1,    img_node->img ? img_node->img->update_area.y_top : -1,
					img_node->img ? img_node->img->update_area.x_bottom : -1, img_node->img ? img_node->img->update_area.y_bottom : -1,
					img_node->img ? img_node->img->collision_area.x_top : -1,    img_node->img ? img_node->img->collision_area.y_top : -1,
					img_node->img ? img_node->img->collision_area.x_bottom : -1, img_node->img ? img_node->img->collision_area.y_bottom : -1,
					img_node->collision_flag,
					free_node->update_order
				);

				tmp_order = free_node->update_order;
				if (free_node->img != NULL) {
					free_node->img->state = FREE;
					free_node->img->flash_mode = GLOBAL_MODE;
					free_node->img->update_mode = EINK_INIT_MODE;
					free_node->img->window_calc_enable = true;
				}
				list_move_tail(&free_node->node, &buffer_mgr->image_free_list);
			}
		}
	}

	img_node = NULL;
	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
		DDBG("###  --- node: %d cflag: %x\n", cur_img_node->update_order, cur_img_node->collision_flag);
		if (cur_img_node->collision_flag == 0) {
			img_node = cur_img_node;
			break;
		}
	}

	if (img_node != NULL) {
		if ((img_node->img == NULL) || (img_node->img->state != USED)) {
			WARN("something is wrong: img_node state != USED\n");
		} else {
			memcpy(&img_node->img->update_area, &img_node->img->collision_area, sizeof(img_node->img->collision_area));
		}
	} else {
		//DBG("no valid collision node, please wait\n");
	}
	M_UNLOCK();
	return img_node;
}

struct image_buffer_node *__get_current_image(struct eink_buffer_manager *buffer_mgr)
{
	struct image_buffer_node *cur_img_node = NULL, *last_img_node = NULL, *tmp_img_node = NULL;
	struct image_buffer_node *img_node = NULL, *combine_node = NULL, *free_node = NULL;
	unsigned int tmp_order = 0;
	unsigned char overlap = 0;
	int ret = 0;

	M_LOCK();
	if (list_empty(&buffer_mgr->image_used_list)) {
		M_UNLOCK();
		return NULL;
	}

	list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_used_list, node) {
		if (img_node == NULL) {
			img_node = cur_img_node;
		} else {
			combine_node = try_to_merge_image(img_node, cur_img_node);
			if (combine_node == NULL) {
				break;
			} else {
				//merge success, free older image
				if (combine_node == img_node) {
					free_node = cur_img_node;
				} else {
					free_node = img_node;
					img_node = combine_node;
				}

				tmp_order = free_node->update_order;
				if (free_node->img != NULL) {
					free_node->img->state = FREE;
					free_node->img->flash_mode = GLOBAL_MODE;
					free_node->img->update_mode = EINK_INIT_MODE;
					free_node->img->window_calc_enable = true;
				}
				list_move_tail(&free_node->node, &buffer_mgr->image_free_list);
			}
		}
	}

	if (img_node != NULL) {
		if ((img_node->img == NULL) || (img_node->img->state != USED)) {
			WARN("something is wrong: img_node state != USED\n");
			img_node = NULL;
			goto out;
		} else {
			//check with collision list
#if 0
			if (list_empty(&buffer_mgr->image_collision_list)) {
				//no collision
			} else {
				if ((img_node->img->update_mode & 0xff) != EINK_DU_MODE) {
					list_for_each_entry_safe(cur_img_node, tmp_img_node, &buffer_mgr->image_collision_list, node) {
						if (rect_is_overlap(img_node->img->update_area, cur_img_node->img->update_area) &&
							(img_node->update_order > cur_img_node->update_order)) {
							overlap = 1;
							break;
						}
					}

					if (overlap) {
						img_node = NULL;
						DBG("current update overlap with collision list\n");
					}
				}
			}
#endif
		}
	} else {
		//DBG("no valid image node for update\n");
	}

out:
	M_UNLOCK();
	return img_node;
}


#define MAX_GRAY_LEVEL	16
#define UNIT_GRAY_VALUE	(256/MAX_GRAY_LEVEL)
static void trace_input_raw_8bit_image_buffer(u32 order, char *buf, u32 width, u32 height);

void fb_get_address_info(uint8_t **vaddr, int *pw, int *ph);

static s32 copy_8bpp_to_img(struct disp_layer_config_inner *config, struct eink_8bpp_image *cur_img, struct area_info update_area)
{
	s32 ret = 0;
	u32 layer_id = 0;
	u32 width = 0, height = 0, h = 0, w = 0, offset = 0, len = 0;
	u32 src_offset = 0, dst_offset = 0;
	struct dma_buf *dmabuf = NULL;
	struct ion_buffer *buffer = NULL;
	struct ion_client *client = NULL;
	struct file *file;
	uint8_t *fb_vaddr;
	uint8_t *src = NULL, *dest = NULL;
	u32 gray = 0, step = 0;
	int fb_width, fb_height;

	CHECK_PARAM_NOT_NULL(config);
	CHECK_PARAM_NOT_NULL(cur_img);

	u32 layer_x_offset = config->info.screen_win.x;
	u32 layer_y_offset = config->info.screen_win.y;
	u32 layer_height = config->info.screen_win.height;
	u32 layer_width = config->info.screen_win.width;

	{
		fb_get_address_info(&fb_vaddr, &fb_width, &fb_height);
		disp_eink_cache_sync(fb_vaddr, fb_vaddr + fb_width * fb_height);

		cur_img->vaddr = common_image_vaddr;
		cur_img->paddr = common_image_paddr;
		DBG("copy_8bpp vaddr=%08x %dx%d, area(%d,%d)~(%d,%d)\n", fb_vaddr, fb_width, fb_height, update_area.x_top, update_area.y_top, update_area.x_bottom, update_area.y_bottom);
		if ((update_area.x_top < 8) && (update_area.y_top < 8) && (update_area.x_bottom + 8 >= cur_img->size.width) && (update_area.y_bottom + 8 >= cur_img->size.height)) {
			memcpy((char *)(cur_img->vaddr), fb_vaddr, (cur_img->size.width * cur_img->size.height));
		} else {
			len = update_area.x_bottom - update_area.x_top + 1;
			for (h = update_area.y_top; h <= update_area.y_bottom; h++) {
				dst_offset = h * cur_img->size.width + update_area.x_top;
				src_offset = (h - layer_y_offset) * fb_width + update_area.x_top - layer_x_offset;
				src = (char *)fb_vaddr + src_offset;
				dest = (char *)(cur_img->vaddr) + dst_offset;
				memcpy(dest, src, len);
			}
		}
		DBG("copy_8bpp end\n");
	}
	return ret;
}



#define MAX_STATISTICS_GRAY_LEVEL			16
#define Y1_THRESHOLD		90
#define Y4_THRESHOLD		90
#define WHITE_THRESHOLD	50
struct timeval ams_stimer, ams_etimer;

static u32 local_mode_cnt;
/*
* Auto mode selection for image, it takes about 45ms for 1024x758
*/
static s32 auto_mode_select(struct eink_8bpp_image *img, int *mode)
{
	struct area_info *update_area = NULL;
	int auto_mode = EINK_INIT_MODE;
	u32 x = 0, y = 0, offset = 0;
	u32 area_width = 0, area_height = 0, area_size = 0;
	u32 scn_width = 0, scn_height = 0, scn_area_size = 0;
	u32 *data32_ptr = NULL;
	u8 *data8_prt = NULL;
	s32 x_top_align = 0, x_bottom_align = 0;
	u32 start_offset = 0, end_offset = 0;
	u32 data32_1 = 0, data32_2 = 0;
	u8 data1 = 0, data2 = 0, data3 = 0, data4 = 0;
	u32 gray_level = 0, tmp_gray_level = 0, valid_gray_level = 0;
	u32 image_histogram_table[256] = {0};
	u32 image_histogram_table16[16] = {0};
	u32 gray_ratio = 0;
	u32 total_pixel = 0, Y1_total_pixel = 0, Y4_total_pixel = 0, white_total_pixel = 0;
	u32 Y1_ratio = 0, Y4_ratio = 0, white_ratio = 0;
	u32 pixel_sum = 0;

	if ((img == NULL) || (mode == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	do_gettimeofday(&ams_stimer);

	update_area = &img->update_area;
	area_width = abs(update_area->x_bottom - update_area->x_top) + 1;
	area_height = abs(update_area->y_bottom - update_area->y_top) + 1;
	area_size = area_width * area_height;

	scn_width = img->size.width;
	scn_height = img->size.height;
	scn_area_size = scn_width * scn_height;

	if (0 == (update_area->x_top % 8)) {
		x_top_align = update_area->x_top;
	} else {
		x_top_align = ALIGN(update_area->x_top, 8);
	}

	if (0 == ((update_area->x_bottom + 1) % 8)) {	//x_bottom no-align 8 bytes
		x_bottom_align = update_area->x_bottom;	//include x_bottom col
	} else {
		x_bottom_align = ALIGN((update_area->x_bottom + 1), 8) - 9;
	}

	if ((area_width == img->size.width) && (0 == (img->size.width%8))) {
		//stripe len = screen width, use one loop to deal with it
		//DBG("stripe len = screen width, use one loop to deal with it\n");
		start_offset = img->size.width * update_area->y_top;
		end_offset = img->size.width * update_area->y_bottom + img->size.width - 1;
		data32_ptr = (u32 *)(img->vaddr) + (start_offset>>2);
		for (offset = start_offset; offset < end_offset; offset += 8) {
			data32_1 = *data32_ptr++;	// 4 bytes
			data32_2 = *data32_ptr++;	// 4 bytes

			data1 = data32_1 & 0xff;
			data2 = (data32_1 >> 8) & 0xff;
			data3 = (data32_1 >> 16) & 0xff;
			data4 = (data32_1 >> 24) & 0xff;
			image_histogram_table[data1]++;
			image_histogram_table[data2]++;
			image_histogram_table[data3]++;
			image_histogram_table[data4]++;

			data1 = data32_2 & 0xff;
			data2 = (data32_2 >> 8) & 0xff;
			data3 = (data32_2 >> 16) & 0xff;
			data4 = (data32_2 >> 24) & 0xff;
			image_histogram_table[data1]++;
			image_histogram_table[data2]++;
			image_histogram_table[data3]++;
			image_histogram_table[data4]++;
		}
	} else if (x_top_align >= x_bottom_align) {
		//width of area is smaller than 8, calculate directly
		//DBG("width of area is smaller than 8, calculate directly\n");
		for (y = update_area->y_top; y <= update_area->y_bottom; y++) {
			offset = y * img->size.width + update_area->x_top;
			data8_prt = (char *)(img->vaddr) + offset;
			for (x = update_area->x_top; x <= update_area->x_bottom; x++) {
				image_histogram_table[*data8_prt]++;
				data8_prt++;
			}
		}
	} else {
		/*
		*split area to 3 part: x_top -> x_top_align->x_bottom_align->x_bottom
		*/

		//DBG("split into 3 part area\n");
		//calc 1st part: (x_top,y_top)~(x_top_align, y_bottom), not align
		if (update_area->x_top < x_top_align) {
			//DBG("caculate 1st part\n");
			for (y = update_area->y_top; y <= update_area->y_bottom; y++) {
				offset = y * img->size.width + update_area->x_top;
				data8_prt = (char *)(img->vaddr) + offset;
				for (x = update_area->x_top; x < x_top_align; x++) {
					image_histogram_table[*data8_prt]++;
					data8_prt++;
				}
			}
		}

		//DBG("caculate 2nd part\n");
		//calc 2nd part: (x_top_align,y_top)~(x_bottom_align, y_bottom), 8byte align
		for (y = update_area->y_top; y <= update_area->y_bottom; y++) {
			offset = y * img->size.width + x_top_align;
			data32_ptr = (u32 *)(img->vaddr) + (offset>>2);

			// 8 bytes per cycle
			for (x = x_top_align; x <= x_bottom_align; x += 8) {
				data32_1 = *data32_ptr++;	// 4 bytes
				data32_2 = *data32_ptr++;	// 4 bytes

				data1 = data32_1 & 0xff;
				data2 = (data32_1 >> 8) & 0xff;
				data3 = (data32_1 >> 16) & 0xff;
				data4 = (data32_1 >> 24) & 0xff;
				image_histogram_table[data1]++;
				image_histogram_table[data2]++;
				image_histogram_table[data3]++;
				image_histogram_table[data4]++;

				data1 = data32_2 & 0xff;
				data2 = (data32_2 >> 8) & 0xff;
				data3 = (data32_2 >> 16) & 0xff;
				data4 = (data32_2 >> 24) & 0xff;
				image_histogram_table[data1]++;
				image_histogram_table[data2]++;
				image_histogram_table[data3]++;
				image_histogram_table[data4]++;
			}
		}

		//calc 3th part: (x_bottom_align,y_top)~(x_bottom, y_bottom), not align
		if (update_area->x_bottom > x_bottom_align) {
			//DBG("caculate 3th part\n");
			for (y = update_area->y_top; y <= update_area->y_bottom; y++) {
				offset = y * img->size.width + x_bottom_align;
				data8_prt = (char *)(img->vaddr) + offset;
				for (x = x_bottom_align; x < update_area->x_bottom; x++) {
					image_histogram_table[*data8_prt]++;
					data8_prt++;
				}
			}
		}
	}

	//calculate 256 gray level to 16 level, and process 16 gray level histogram
	total_pixel = area_width * area_height;
	pixel_sum = 0;
	memset(image_histogram_table16, 0, sizeof(image_histogram_table16));
	for (gray_level = 0; gray_level < 256; gray_level++) {
		tmp_gray_level = gray_level >> 4;
		image_histogram_table16[tmp_gray_level] += image_histogram_table[gray_level];
		pixel_sum += image_histogram_table[gray_level];
	}

	if (pixel_sum != total_pixel) {
		WARN("pixel total(%d) != sum(%d)\n", total_pixel, pixel_sum);
	}

	for (tmp_gray_level = G0; tmp_gray_level <= G15; tmp_gray_level++) {
		gray_ratio = image_histogram_table16[tmp_gray_level];
		if (gray_ratio != 0)
			valid_gray_level++;
		//DBG("G%d ratio = %d\n", tmp_gray_level, image_histogram_table16[tmp_gray_level]);
	}

	Y1_total_pixel = image_histogram_table16[G0] + image_histogram_table16[G15];
	Y4_total_pixel = image_histogram_table16[G0] + image_histogram_table16[G5] +
	image_histogram_table16[G10] + image_histogram_table16[G15];
	white_total_pixel = image_histogram_table16[G15];
	//printk(KERN_WARNING"Y1=%d,Y4=%d,White=%d\n",Y1_total_pixel,Y4_total_pixel,white_total_pixel);

	Y1_ratio = Y1_total_pixel * 100 / total_pixel;
	Y4_ratio = Y4_total_pixel * 100 / total_pixel;
	white_ratio = white_total_pixel * 100/total_pixel;

	if ((valid_gray_level <= 2) && (Y1_ratio >= Y1_THRESHOLD)) {
		auto_mode = EINK_GU16_MODE;
		local_mode_cnt++;
	} else {
		if (white_ratio >= WHITE_THRESHOLD) {
			//auto_mode = EINK_GU16_MODE;
			auto_mode = EINK_GU16_MODE;
			local_mode_cnt++;
		} else {
			//auto_mode = EINK_GU16_MODE;
			auto_mode = EINK_GU16_MODE;
			local_mode_cnt++;
		}
	}

	*mode = auto_mode;

	do_gettimeofday(&ams_etimer);

	//DBG("valid_gray_level=%d, Y1_ratio=%d, Y4_ratio=%d, white_ratio=%d, mode = 0x%x\n",
	//	valid_gray_level, Y1_ratio, Y4_ratio, white_ratio, *mode);

	DBG("auto mode: %x (take %d ms)\n", *mode, get_delt_ms_timer(ams_stimer, ams_etimer));
	return 0;
}

static s32 calculate_update_area(struct eink_8bpp_image *last_img, struct eink_8bpp_image *cur_img)
{
	struct index_manager *idx_mgr = NULL;
	s32 ret = -1;

	idx_mgr = disp_get_index_manager(0);
	if ((last_img == NULL) || (cur_img == NULL) || (idx_mgr == NULL)) {
		WARN("input param is null\n");
		return -1;
	}

	memset(&cur_img->update_area, 0, sizeof(struct area_info));
	if (idx_mgr->start_calc_index) {
		ret = idx_mgr->start_calc_index(0, new_index_data_paddr, new_index_data_paddr, last_img, cur_img);
	}

	DBG("get update area: <%d, %d>,<%d, %d>\n", \
		cur_img->update_area.x_top,
		cur_img->update_area.y_top,
		cur_img->update_area.x_bottom,
		cur_img->update_area.y_bottom);
	return ret;
}


static struct timeval index_stimer, index_etimer;


int eink_new_process(struct disp_eink_manager *manager, struct image_buffer_node *img_node)
{
	struct eink_buffer_manager *buf_mgr;

	CHECK_PARAM_NOT_NULL(manager);
	buf_mgr = manager->buffer_mgr;
	CHECK_PARAM_NOT_NULL(buf_mgr);

	if (! calc_index_and_start_update(img_node, true, true)) {
		WARN("calc_index_and_start_update error\n");
		return -1;
	}

	img_node->img->state = FREE;
	list_add_tail(&img_node->node, &buf_mgr->image_free_list);
	return 0;

}


static int auto_mode_cnt;
static int wacom_flag;

s32 __queue_image(struct eink_buffer_manager *buffer_mgr,
		struct disp_layer_config_inner *config,
		unsigned int layer_num,
		u32 mode,
		struct area_info update_area, bool is_HandWrite)
{
	int i = 0;
	int msleep_cnt = 0;
	bool queue_is_full;
	int ret = 0;
	unsigned int in_index, out_index, last_in_index;
	unsigned int buffer_used_num = 0;
	unsigned char combine_flag = 0;
	unsigned char drop_flag = 0;
	unsigned int buf_size;
	int retry = 2;
	int update_mode = 0, auto_mode = 0;
	struct eink_8bpp_image *last_img = NULL;
	struct eink_8bpp_image *cur_img = NULL;
	struct image_buffer_node *cur_img_node = NULL, *last_img_node = NULL, *tmp_img_node = NULL, *ttmp_img_node = NULL;
	unsigned long flags = 0;
	unsigned int order = 0;
	static unsigned int regal_flag = 1;
	uint8_t *fb_vaddr;

	struct disp_eink_manager *manager = &eink_manager[0];
	CHECK_PARAM_NOT_NULL(manager);
	struct pipeline_manager *pipe_mgr = manager->pipeline_mgr;
	CHECK_PARAM_NOT_NULL(pipe_mgr);

	if (false == disp_al_check_valid_waveform_mode(GET_UPDATE_MODE(mode))) {
		WARN("%08x -> AUTO mode\n", mode);
		update_mode = GET_UPDATE_INFO(mode) | EINK_AUTO_MODE;
	} else {
		update_mode = mode;
	}

	M_LOCK();

	if (is_HandWrite) {
		if (buffer_mgr->new_process_flag == 0 && list_empty(&buffer_mgr->image_used_list)) {
			buffer_mgr->new_process_flag = 1;
		}
	} else{
		if (buffer_mgr->new_process_flag == 1) {
			DBG("---- wake up process\n");
			ret = wake_up_process(manager->pixel_process_task);
			buffer_mgr->new_process_flag = 0;
		}
	}

	// not handwrite: always 0 here
	if (buffer_mgr->new_process_flag == 1) {
		g_cur_image_node = first_node;

	} else{
		if (list_empty(&buffer_mgr->image_free_list)) {
			DBG("!!!!! drop image [%d] (%d,%d)-(%d,%d)\n", g_last_image_node->update_order,
					g_last_image_node->img->update_area.x_top, g_last_image_node->img->update_area.y_top,
					g_last_image_node->img->update_area.x_bottom, g_last_image_node->img->update_area.y_bottom);
			g_cur_image_node = g_last_image_node;
			g_last_image_node = g_last_2nd_image_node;
		} else {
			tmp_img_node = g_cur_image_node;
			list_for_each_entry_safe(g_cur_image_node, ttmp_img_node, &buffer_mgr->image_free_list, node) {
				if (g_cur_image_node != NULL) {	//get the first node
					break;
				}
			}
			g_last_2nd_image_node = g_last_image_node;
			g_last_image_node = tmp_img_node;
		}
	}

	cur_img_node = g_cur_image_node;
	last_img_node = g_last_image_node;

	if ((cur_img_node == NULL) || (last_img_node == NULL) || (cur_img_node->img == NULL) || (last_img_node->img == NULL)) {
		WARN("fail to get last and current image node\n");
		ret = -EINVAL;
		goto out;
	}

	__list_del_entry(&cur_img_node->node);	//remove from free list
	buf_size = buffer_mgr->buf_size;

	cur_img_node->update_order = buffer_mgr->update_order++;
	order =  cur_img_node->update_order;
	queue_order = order;

	//if ((cur_img_node->update_order == 0) && (GET_UPDATE_MODE(mode) != EINK_INIT_MODE)) {
	//	update_mode = GET_UPDATE_INFO(mode) | EINK_GC16_MODE;
	//}

	last_img = last_img_node->img;
	cur_img = cur_img_node->img;
	cur_img->state = USED;

	DBG("queue_image [%d] (%d.%d)~(%d.%d) mode %x vaddr %x\n",
		cur_img_node->update_order,
		update_area.x_top, update_area.y_top,
		update_area.x_bottom, update_area.y_bottom,
		update_mode,
		cur_img->vaddr
	);

	/*white-black screen process*/
	mutex_lock(&indexcalc_mutex);
	copy_8bpp_to_img(config, cur_img, update_area);
	disp_eink_cache_sync(cur_img->vaddr, ((char *)cur_img->vaddr + (buffer_mgr->width * buffer_mgr->height)));
	mutex_unlock(&indexcalc_mutex);

	/*
	 *calculate update area for update buffer
	 */
	if ((cur_img_node->update_order == 0)) {
		// first update after boot
		cur_img->update_area.x_top = 0;
		cur_img->update_area.y_top = 0;
		cur_img->update_area.x_bottom = buffer_mgr->width - 1;
		cur_img->update_area.y_bottom = buffer_mgr->height-1;
		cur_img->window_calc_enable = false;
		//mode = EINK_GC16_MODE;
	} else {
		cur_img->flash_mode = LOCAL_MODE;
		memcpy(&cur_img->update_area, &update_area, sizeof(update_area));
	}

	cur_img->window_calc_enable = false;
	//calc update area successfully
	do_gettimeofday(&cur_update_timer);
	if (false == rectangle_is_zero(cur_img->update_area)) {

		memcpy(&last_update_timer, &cur_update_timer, sizeof(cur_update_timer));
		memcpy(&cur_img->update_area, &update_area, sizeof(update_area));
	} else {
		if (IS_NO_MERGE(update_mode)) {
			//two image is the same, but application specify not to drop it
			cur_img->update_area.x_top = 0;
			cur_img->update_area.y_top = 0;
			cur_img->update_area.x_bottom = buffer_mgr->width - 1;
			cur_img->update_area.y_bottom = buffer_mgr->height-1;
		} else {
			//two image is the same, no specify merge flag, then drog it
		}
	}

	if (cur_img->update_area.x_top >= buffer_mgr->width)
		cur_img->update_area.x_top = buffer_mgr->width - 1;

	if (cur_img->update_area.y_top >= buffer_mgr->height)
		cur_img->update_area.y_top = buffer_mgr->height - 1;

	if (cur_img->update_area.x_bottom >= buffer_mgr->width)
		cur_img->update_area.x_bottom = buffer_mgr->width - 1;

	if (cur_img->update_area.y_bottom >= buffer_mgr->height)
		cur_img->update_area.y_bottom = buffer_mgr->height - 1;

	/* area has been calculated, but the area is 0, it means that two image are the same */
	cur_img->empty_frame_flag = false;
	if (rectangle_is_zero(cur_img->update_area)) {
		if ((update_mode & 0xff) == EINK_DU_MODE) {
			cur_img->empty_frame_flag = true;
		} else {
			DBG("[Ignore] order=%d, two image are the same.\n", order);
			cur_img->state = FREE;
			list_add_tail(&cur_img_node->node, &buffer_mgr->image_free_list);
			goto out;
		}
	}

	//	disp_eink_cache_sync(cur_img->vaddr, ((char *)cur_img->vaddr + (buffer_mgr->width * buffer_mgr->height)));

	/*
	 * update mode information
	 */
	if (IS_AUTO_MODE(update_mode)) {	//auto mode selection
		INF("Using auto mode\n");
		ret = auto_mode_select(cur_img, &auto_mode);
		if (ret == 0) {
			cur_img->update_mode = GET_UPDATE_INFO(update_mode) | auto_mode;
			INF("auto select mode: %X\n", auto_mode);
		} else {
			INF("auto select mode fail, set default mode to GU16\n");
			cur_img->update_mode = GET_UPDATE_INFO(update_mode) | EINK_GU16_MODE;
		}
	} else {	//manual mode selection
		DBG("Using mode %X\n", update_mode);
		cur_img->update_mode = update_mode;
	}

	if (buffer_mgr->global_clean_cnt != 0) {
		if (cur_img->update_mode != EINK_GC16_MODE) {
			if (cur_img->state != FREE && cur_img->empty_frame_flag != true)
				continue_gu16_cnt++;
			if (continue_gu16_cnt >= buffer_mgr->global_clean_cnt) {
				continue_gu16_cnt = 0;
				//cur_img->update_mode = EINK_GC16_MODE;
			}
		} else {
			continue_gu16_cnt = 0;
		}
	} else {
		continue_gu16_cnt = 0;
	}

	if (epdc_override_mode != 0) {
		cur_img->update_mode = epdc_override_mode;
		DBG("Mode override: %x\n", epdc_override_mode);
	}

	list_add_tail(&cur_img_node->node, &buffer_mgr->image_used_list);
	start_process_work(HZ/1000);
	ret = 0;

out:
	if ((cur_img != NULL) && (cur_img_node != NULL)) {
		if (cur_img->state == USED) {
			DBG("add to update list [%d] (%d,%d)~(%d,%d):%x empty=%d\n",
					cur_img->update_area.x_top, cur_img->update_area.y_top,
					cur_img->update_area.x_bottom, cur_img->update_area.y_bottom,
					order, cur_img->update_mode,
					cur_img->empty_frame_flag);
		}
	}

	M_UNLOCK();
	return ret;
}


s32 __dequeue_image(struct eink_buffer_manager *buffer_mgr, struct image_buffer_node *img_node)
{
	bool queue_is_empty;
	int ret = 0;
	struct image_buffer_node *image_node = NULL, *tmp_image_node = NULL;
	struct eink_8bpp_image *img = NULL;
	unsigned long flags = 0;
	unsigned int order = 0;

	if (img_node == NULL) return 0;

	M_LOCK();
	list_for_each_entry_safe(image_node, tmp_image_node, &buffer_mgr->image_used_list, node) {
		if (image_node != img_node) {
			continue;
		}
		order = image_node->update_order;
		dequeue_order = order;
		if (image_node->img != NULL) {
			image_node->img->state = FREE;
			image_node->img->flash_mode = GLOBAL_MODE;
			image_node->img->update_mode = EINK_INIT_MODE;
			image_node->img->window_calc_enable = true;
		}
		list_move_tail(&image_node->node, &buffer_mgr->image_free_list);
	}
	M_UNLOCK();
	DBG("dequeue image buffer %d, order [%d]\n", img_node->buf_id, order);
	return ret;
}

static s32 __set_global_clean_counter(struct eink_buffer_manager *buffer_mgr, unsigned int cnt)
{
	if (buffer_mgr == NULL) {
		WARN("input param is null\n");
		return -1;
	}

	if (cnt > 20) {
		WARN("global clean counter is to large\n");
		return -2;
	}

	M_LOCK();
	buffer_mgr->global_clean_cnt = cnt;
	M_UNLOCK();
	return 0;
}

s32 ring_buffer_manager_init(struct disp_eink_manager *eink_manager)
{
	int i;
	int ret = 0;
	struct eink_buffer_manager *buffer_mgr = NULL;
	struct image_buffer_node *buf_node = NULL, *tmp_buf_node = NULL;
	unsigned int indexdata_buf_size = 0;

	buffer_mgr = (struct eink_buffer_manager *) disp_sys_malloc("bufmgr", sizeof(struct eink_buffer_manager));
	if (!buffer_mgr) {
		ERR("malloc eink buffer manager memory fail!\n");
		ret = -ENOMEM;
		goto buffer_mgr_err;
	}

	/* init in_index is 1,ring buffer is empty. out_index is 0,point to last image. */
	buffer_mgr->width = eink_manager->panel_info.width;
	buffer_mgr->height = eink_manager->panel_info.height;
	buffer_mgr->buf_size = buffer_mgr->width * buffer_mgr->height;
	buffer_mgr->update_order = 0;
	buffer_mgr->global_clean_cnt = DEFAULT_GC_COUNTER;
	mutex_init(&buffer_mgr->mlock);
	INIT_LIST_HEAD(&buffer_mgr->image_free_list);
	INIT_LIST_HEAD(&buffer_mgr->image_used_list);
	INIT_LIST_HEAD(&buffer_mgr->image_collision_list);
	buffer_mgr->max_image_num = IMAGE_BUF_NUM;
	buf_node = (struct image_buffer_node *)disp_sys_malloc("bufnode", buffer_mgr->max_image_num * sizeof(struct image_buffer_node));
	if (buf_node == NULL) {
		ERR("alloc buffer node fail\n");
		ret = -ENOMEM;
		goto buf_node_err;
	}
	first_node = buf_node;

	g_cur_image_node = buf_node;
	g_last_image_node = (buf_node + buffer_mgr->max_image_num - 1);
	g_last_2nd_image_node = (buf_node + buffer_mgr->max_image_num - 2);

	common_image_vaddr = disp_eink_malloc("cimg", buffer_mgr->buf_size, &common_image_paddr);
	if (common_image_vaddr == NULL) {ret = -ENOMEM; goto image_buffer_err; }

	tmp_buf_node = buf_node;
	for (i = 0; i < buffer_mgr->max_image_num; i++) {
		tmp_buf_node->buf_id = i;
		tmp_buf_node->update_order = 0;
		tmp_buf_node->img = (struct eink_8bpp_image *)disp_sys_malloc("img8bpp", sizeof(struct eink_8bpp_image));
		if (tmp_buf_node->img == NULL) {
			ERR("alloc 8bpp img node fail\n");
			ret = -ENOMEM;
			goto image_buffer_err;
		}

		tmp_buf_node->img->size.width = buffer_mgr->width;
		tmp_buf_node->img->size.height = buffer_mgr->height;

		/* fix it to match different drawer. */
		tmp_buf_node->img->size.align = 4;
		tmp_buf_node->img->update_mode = EINK_INIT_MODE;
		//tmp_buf_node->img->vaddr = disp_eink_malloc("img ", buffer_mgr->buf_size, &tmp_buf_node->img->paddr);
		tmp_buf_node->img->vaddr = common_image_vaddr;
		tmp_buf_node->img->paddr = common_image_paddr;
		DBG("image %d paddr=%08x, vaddr=%08x\n", i, tmp_buf_node->img->paddr, tmp_buf_node->img->vaddr);

		/* init mode need buf data 0xff */
		memset((void *)tmp_buf_node->img->vaddr, 0xff, buffer_mgr->buf_size);
		list_add_tail(&tmp_buf_node->node, &buffer_mgr->image_free_list);

		tmp_buf_node++;
	}
	if (eink_manager->panel_info.bit_num > EINK_BIT_4) {
		indexdata_buf_size = buffer_mgr->buf_size << 1;
	} else {
		indexdata_buf_size = buffer_mgr->buf_size;
	}
	//old_index_data_vaddr = disp_eink_malloc("oidx", indexdata_buf_size, (void *)&old_index_data_paddr);
	new_index_data_vaddr = disp_eink_malloc("nidx", indexdata_buf_size, (void *)&new_index_data_paddr);
	if (new_index_data_vaddr == NULL) {
		ERR("fail to alloc memory for calc update area\n");
		ret = -ENOMEM;
		goto index_buf_fail;
	}

	buffer_mgr->is_full = __is_ring_queue_full;
	buffer_mgr->is_empty = __is_ring_queue_empty;
	buffer_mgr->is_collision_list_empty = __is_collision_list_empty;
	buffer_mgr->add_image_to_collision_list = __add_image_to_collision_list;
	buffer_mgr->remove_image_from_collision_list = __remove_image_from_collision_list;
	buffer_mgr->update_collision_state = __update_collision_state;
	buffer_mgr->update_soft_pipe_collision_state = __update_soft_pipe_collision_state;
	buffer_mgr->cancel_collision_update = __cancel_collision_update;
	buffer_mgr->get_current_image_from_collision_list = __get_current_image_from_collision_list;
	buffer_mgr->get_current_image = __get_current_image;
	buffer_mgr->get_used_list = __get_used_list;
	buffer_mgr->get_collision_list = __get_collision_list;
	buffer_mgr->queue_image = __queue_image;
	buffer_mgr->dequeue_image = __dequeue_image;
	buffer_mgr->set_global_clean_counter = __set_global_clean_counter;
	eink_manager->buffer_mgr = buffer_mgr;

	return ret;

index_buf_fail:
image_buffer_err:
	tmp_buf_node = buf_node;
	for (i = 0; i < buffer_mgr->max_image_num; i++) {
		if (tmp_buf_node == NULL) {
			tmp_buf_node++;
			continue;
		}

		if (tmp_buf_node->img != NULL) {
			if (tmp_buf_node->img->vaddr) {
				tmp_buf_node->img->vaddr = NULL;
			}
			disp_sys_free("img8bpp", tmp_buf_node->img);
			tmp_buf_node->img = NULL;
		}
		tmp_buf_node++;
	}

buf_node_err:
	if (buf_node)
		disp_sys_free("bufnode", buf_node);
buffer_mgr_err:
	if (buffer_mgr)
		disp_sys_free("bufmgr", buffer_mgr);

	return ret;
}
#endif
