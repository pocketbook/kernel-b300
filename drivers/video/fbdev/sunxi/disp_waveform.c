/*
 * Allwinner SoCs display driver.
 *
 * Copyright (C) 2016 Allwinner.
 *
 * This file is licensed under the terms of the GNU General Public
 * License version 2.  This program is licensed "as is" without any
 * warranty of any kind, whether express or implied.
 */

/*
Description: awf waveform file decoder
Version	: v0.1
Author	: oujunxi
Date	: 2015/07/10
*/

#include "disp_waveform.h"
#include "memory.h"

#define MAX_WF_LENGTH (12*1024*1024)

#define    C_HEADER_INFO_OFFSET			0
#define    C_HEADER_TYPE_ID_OFFSET			0		//eink type(eink id)
#define    C_HEADER_VERSION_STR_OFFSET		1
#define    C_HEADER_INFO_SIZE					128		//size of awf file header
#define    C_TEMP_TBL_OFFSET					(C_HEADER_INFO_OFFSET+C_HEADER_INFO_SIZE)	//temperature table offset from the beginning of the awf file
#define    C_TEMP_TBL_SIZE					32	// temperature table size

#define    C_MODE_ADDR_TBL_OFFSET			(C_TEMP_TBL_OFFSET+C_TEMP_TBL_SIZE)			//mode address table offset
#define    C_MODE_ADDR_TBL_SIZE			64

#define MODE_ADDR_OFFSET(off)  (0xa0 + (off) * 4)

const char *waveform_mode_names[16] = {
	"INIT  ","GC16  ","GC4   ","DU    ","A2    ","GC16L ","GC4L  ","A2IN  ",
	"A2OUT ","GL16  ","GLR16 ","GLN16 ","GCC16 ","GCC16L","WF14  ","WF15 "
};

typedef struct {
	u8 load_flag;			//when awf has been loaded, init_flag = 1
	int glxmode;			//when GLR16 mode is available, 0, else -1
	int a2_ratio;                   //A2 percentage of DU waveform length
	char wavefile_name[128];
	u8 wf_temp_area_tbl[C_TEMP_TBL_SIZE];	//temperature table

	u32 wf_mask;         // for each wf, 1 = loaded
	u32 wf_native;       // for each wf, 1 = has native implementation
	struct {
		u8 *vaddr;			// virtual address of waveform file
		u32 paddr;			// phy address of waveform file
	} wf[16];

} AWF_WAVEFILE;

static AWF_WAVEFILE g_waveform_file;

/*
Description	: get temperature range index from temperature table, if temperature match
			  TBL[id] <= temperature < TBL[id + 1] condition, then temp range index = id
Input		: temperature -- temperature of eink panel
Output		: None
Return		: 0 & positive -- temperature range index, negative -- fail
*/
static __s32 get_temp_range_index(int temperature, u8 *virt)
{
	__s32 index = -EINVAL;

	for (index = 0; index < C_TEMP_TBL_SIZE; index++) {

		int t = g_waveform_file.wf_temp_area_tbl[index];
		u32 mode_temp_offset =  *((u32 *)virt + index);
		if (((mode_temp_offset == 0) || (t == 0)) && (index > 0)) break;
		if (temperature <= t) break;
	}

	if (index > 0) index -= 1;
	return index;
}

u32 eink_mode_to_num(int mode)
{
	switch (mode & 0xff)  {
		case EINK_INIT_MODE:  return C_INIT_MODE_NUM;
		case EINK_DU_MODE:    return C_DU_MODE_NUM;
		case EINK_GC16_MODE:  return C_GC16_MODE_NUM;
		case EINK_GC4_MODE:   return C_GC4_MODE_NUM;
		case EINK_A2_MODE:    return C_A2_MODE_NUM;
		case EINK_A2IN_MODE:  return C_A2_IN_MODE_NUM;
		case EINK_GL16_MODE:  return C_GL16_MODE_NUM;
		case EINK_GLR16_MODE: return C_GLR16_MODE_NUM;
		case EINK_GLN16_MODE: return C_GLN16_MODE_NUM;
		case EINK_GU16_MODE:  return C_GC16_LOCAL_MODE_NUM;
		case EINK_CLEAR_MODE: return C_GC16_LOCAL_MODE_NUM;
		case EINK_GC4L_MODE:  return C_GC4_LOCAL_MODE_NUM;
		case EINK_GCC16_MODE: return C_GCC16_MODE_NUM;
		default:              return C_GC16_LOCAL_MODE_NUM;
	}
}

bool check_valid_waveform_mode(int mode)
{
	if (mode == EINK_AUTO_MODE) return true;

	u32 num = eink_mode_to_num(mode);
	return (g_waveform_file.wf_mask & (1 << num)) ? true : false;
}

bool check_native_waveform(int mode)
{
	u32 num = eink_mode_to_num(mode);
	return (g_waveform_file.wf_native & (1 << num)) ? true : false;
}

/*
Description	: load waveform file to memory, and save each flush mode of address. This function
			  should be called before waveform data has been used.
Input		: path -- path of waveform file
Output		: None
Return		: 0 -- load waveform ok, others -- fail
*/
static void read_wf_addr(u8 *vaddr, u32 paddr, u32 num, u32 compatible)
{
	u32 off = *((u32 *)(vaddr + MODE_ADDR_OFFSET(num)));
	if (off) {
		g_waveform_file.wf[num].paddr = paddr + off;
		g_waveform_file.wf[num].vaddr = vaddr + off;
		g_waveform_file.wf_mask |= (1 << num);
		g_waveform_file.wf_native |= (1 << num);
	} else {
		g_waveform_file.wf[num].paddr = g_waveform_file.wf[compatible].paddr;
		g_waveform_file.wf[num].vaddr = g_waveform_file.wf[compatible].vaddr;
		g_waveform_file.wf_mask |= (1 << num);
	}
	INF("%s : %08x/%08p (%d)\n", waveform_mode_names[num], g_waveform_file.wf[num].paddr, g_waveform_file.wf[num].vaddr, off ? num : compatible);
}

/*
void generate_glr16_waveform(void)
{
	u8 *virt = get_mode_virt_address(EINK_GC16_MODE);
	if (! virt) return;

	for (i=0; i<C_TEMP_TBL_SIZE; i++) {
		total[i] = 0;
		u32 offset = *((u32 *)virt + i);
		if (! offset continue;		
		total[i] = *((u16 *)(virt + offset)) + 1;
	
}
*/

int init_waveform(const char *path)
{
	struct file *fp = NULL;
	__s32 file_len = 0;
	__s32 read_len = 0;
	mm_segment_t fs;
	loff_t pos;
	__s32 ret = -EINVAL;
	char *pp;

	u8 *vaddr;
	u32 paddr;

	if (path == NULL) {
		WF_ERR("path is null\n");
		return -EINVAL;
	}

	fp = filp_open(path, O_RDONLY, 0);
	if (IS_ERR(fp))	{
		fp = filp_open(FALLBACK_WAVEFORM_PATH, O_RDONLY, 0);
		if (IS_ERR(fp))	{
			WF_ERR("fail to open waveform file(%s)\n", path);
			return -EBADF;
		}
		ERR("********** NO WAVEFORM, USING FALLBACK PATH ***********\n");
	}

	fs = get_fs();
	set_fs(KERNEL_DS);
	pos = 0;
	file_len = fp->f_path.dentry->d_inode->i_size;
	if (file_len > MAX_WF_LENGTH) {
		WF_ERR("waveform file too large, len=%d\n", file_len);
		goto error;
	}
	//wf_buffer_len = file_len+1023;

	vaddr = (u8 *) disp_eink_malloc("[wf]", file_len, (u32 *)(&paddr));
	if (! vaddr) {
		WF_ERR("fail to alloc memory for waveform file, len=%d\n", file_len);
			ret = -ENOMEM;
			goto error;
	}

	read_len = vfs_read(fp, vaddr, file_len, &pos);
	if (read_len != file_len) {
		WF_ERR("maybe miss some data(read=%d byte, file=%d byte) when reading waveform file\n", read_len, file_len);
		ret = -EAGAIN;
		goto error;
	}

	//ret = EInk_Init(g_waveform_file.p_wf_vaddr);
	//if(ret) {
	//	WF_ERR("EInk_Init failed, the regal will be invalid\n", ret);
	//}

	memset(g_waveform_file.wavefile_name, 0, sizeof(g_waveform_file.wavefile_name));
	memcpy(g_waveform_file.wavefile_name, vaddr + 1, (sizeof(g_waveform_file.wavefile_name) - 1));
	for (pp=g_waveform_file.wavefile_name; *pp; pp++) {
		if (*pp <= ' ' || *pp == '.') *pp = 0;
	}
	WF_DBG("waveform: %s\n", g_waveform_file.wavefile_name);

	//starting to load data
	memcpy(g_waveform_file.wf_temp_area_tbl, (vaddr+C_TEMP_TBL_OFFSET), C_TEMP_TBL_SIZE);

	read_wf_addr(vaddr, paddr, C_INIT_MODE_NUM, 0);
	read_wf_addr(vaddr, paddr, C_GC16_MODE_NUM, 0);
	read_wf_addr(vaddr, paddr, C_GC4_MODE_NUM, C_GC16_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_DU_MODE_NUM, C_GC4_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_A2_MODE_NUM, C_DU_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GC16_LOCAL_MODE_NUM, C_GC16_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GC4_LOCAL_MODE_NUM, C_GC4_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_A2_IN_MODE_NUM, C_DU_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_A2_OUT_MODE_NUM, C_GC16_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GL16_MODE_NUM, C_GC16_LOCAL_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GLR16_MODE_NUM, C_GL16_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GLN16_MODE_NUM, C_GL16_MODE_NUM);
	read_wf_addr(vaddr, paddr, C_GCC16_MODE_NUM, C_GC16_MODE_NUM);

	//generate_glr16_waveform();

	if (fp) {
		filp_close(fp, NULL);
		set_fs(fs);
	}

	g_waveform_file.a2_ratio = 65;
	g_waveform_file.load_flag = 1;
	g_waveform_file.glxmode = check_native_waveform(EINK_GLR16_MODE) ? 0 : -1;

	WF_DBG("load waveform file(%s) successfully, glxmode=%d\n", path, g_waveform_file.glxmode);
	return 0;

error:
	g_waveform_file.load_flag = 0;

	if (fp) {
		filp_close(fp, NULL);
		set_fs(fs);
	}

	return ret;
}

/*
Description: get waveform data address according to mode and temperature
Input: None
Output: type -- save the type of eink panel
Return: 0 -- get eink panel type successfully, others -- fail
*/
int get_waveform_data(int mode, u32 temp, u32 *total_frames, u32 *wf_paddr, u8 **wf_vaddr)
{
	u32 phys = 0;
	u8 *virt = NULL;
	u32 mode_temp_offset = 0;
	u8 *p_mode_temp_addr = NULL;
	//u16 *p_pointer = NULL;
	u32 temp_range_id = 0;

	int modenum = eink_mode_to_num(mode);
	int xratio = (modenum == C_A2_MODE_NUM) ? (100 - g_waveform_file.a2_ratio) : 0;
	if (modenum == C_A2_MODE_NUM) modenum = C_DU_MODE_NUM;

	if (g_waveform_file.load_flag != 1) {
		WF_ERR("waveform hasn't init yet, pls init first\n");
		return -EAGAIN;
	}

	if ((total_frames == NULL) || (wf_paddr == NULL) || (wf_vaddr == NULL)) {
		WF_ERR("input param is null\n");
		return -EINVAL;
	}

	virt = g_waveform_file.wf[modenum].vaddr;
	if (virt == NULL) {
		WF_ERR("get mode virturl address fail, mode=0x%x\n", mode);
		return -EINVAL;
	}

	phys = g_waveform_file.wf[modenum].paddr;
	if (phys == 0) {
		WF_ERR("get mode phy address fail, mode=0x%x\n", mode);
		return -EINVAL;
	}

	temp_range_id = get_temp_range_index(temp, virt);
	if (temp_range_id < 0) {
		WF_ERR("get temp range index fail, temp=0x%x\n", temp);
		return -EINVAL;
	}

	mode_temp_offset =  *((u32 *)virt + temp_range_id);
	p_mode_temp_addr = virt + mode_temp_offset;

	int framecount = *((u16 *)p_mode_temp_addr);
	int frame_decrement = (framecount * xratio) / 100;

	*wf_paddr = (phys + mode_temp_offset + 4) + frame_decrement * 1024;
	*wf_vaddr = (virt + mode_temp_offset + 4) + frame_decrement * 1024;
	*total_frames = framecount - frame_decrement;

	WF_DBG("mode=%04x, temp=%d, temp_id=%d, temp_offset=%08x, total=%d, virt=%08p phys=%08x\n",
		mode, temp, temp_range_id, mode_temp_offset, *total_frames, *wf_vaddr, *wf_paddr);

	return 0;
}

char *get_waveform_name(void)
{
	return g_waveform_file.wavefile_name;
}

int get_waveform_info(char *buf, int maxlen)
{
	int n = 0;
	int i;

	n += snprintf(buf+n, maxlen-n, "Waveform:    %s\n", g_waveform_file.wavefile_name);
	n += snprintf(buf+n, maxlen-n, "Temp ranges: ");
	for (i=0; i<32; i++) {
		n += snprintf(buf+n, maxlen-n, "%d ", g_waveform_file.wf_temp_area_tbl[i]);
		if (g_waveform_file.wf_temp_area_tbl[i+1] == 0) break;
	}
	n += snprintf(buf+n, maxlen-n, "\n\n");
	for (i=0; i<C_MODE_COUNT; i++) {
		n += snprintf(buf+n, maxlen-n, "%s %c %08x\n",
			waveform_mode_names[i],
			(g_waveform_file.wf_mask & (1 << i)) ? '*' : ' ',
			g_waveform_file.wf[i].paddr
		);
	}
	return n;
}

int  get_glx_mode(void) { return g_waveform_file.glxmode; }
void set_glx_mode(int mode) { g_waveform_file.glxmode = mode; }

int  get_a2_ratio(void) { return g_waveform_file.a2_ratio; }
void set_a2_ratio(int value) { g_waveform_file.a2_ratio = value; }

