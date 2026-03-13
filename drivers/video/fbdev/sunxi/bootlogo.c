#include "include.h"
#include "dev_disp.h"
#include "bootlogo.h"

#define EPDC_MAX_BOOTLOGO_SIZE 2700000

static inline uint32_t read4(u8 *p, int off)
{
    return p[off] + (p[off+1] << 8) + (p[off+2] << 16) + (p[off+3] << 24);
}

int epdc_read_file(char *name, loff_t offset, u8 *addr, size_t maxsize)
{
	struct file *fp;
	mm_segment_t old_fs;
	loff_t pos = offset;
	int i;
	ssize_t len;

	for (i=0; i<15; i++) {
		fp = filp_open(name, O_RDONLY, 0);
		if(IS_ERR(fp)) {
			msleep(100);
			continue;
		}
		old_fs = get_fs();
		set_fs(KERNEL_DS);
		len = vfs_read(fp, addr, maxsize-1, &pos);
		filp_close(fp, NULL);
		set_fs(old_fs);
		if (len > 0) addr[len] = 0;
		INF("read %s (%d bytes)\n", name, len);
		return len;
	}
	ERR("epdc_read_file: cannot read %s\n", name);
	return -1;
}

int epdc_check_bitmap(uint8_t *data, int maxsize, int *pw, int *ph)
{
	if (data[0] != 'B' || data[1] != 'M') {
		return 0;
	} else {
		uint32_t fsize = read4(data,0x02);
		uint32_t start = read4(data,0x0a);
		uint32_t hsize = read4(data,0x0e);
		uint32_t w = read4(data,0x12);
		uint32_t h = read4(data,0x16);
		uint32_t bpp = *((short *)(data+0x1c));
		uint32_t comp = read4(data,0x1e);
		uint32_t scanlen = ((w * bpp + 7) / 8 + 3) & ~0x3;
		if (w < 8 || h < 8) return 0;
		if (w > 2048 || h > 2048) return 0;
		if (fsize < 40 || fsize > maxsize) return 0;
		if (start < 40 || start + h*scanlen > fsize) return 0;
		if (hsize != 40) return 0;
		if (comp != 0) return 0;
		if (bpp != 8 && bpp != 4) return 0;
		*pw = w;
		*ph = h;
		return 1;
	}
}

int epdc_parse_bitmap(uint8_t *data, uint8_t *fbaddr, int fbwidth, int fbheight)
{
	uint8_t palette[256];
	int i, x, y, xx, yy;

	uint32_t fsize = read4(data,0x02);
	uint32_t start = read4(data,0x0a);
	uint32_t hsize = read4(data,0x0e);
	int w = read4(data,0x12);
	int h = read4(data,0x16);
	uint32_t bpp = *((short *)(data+0x1c));
	uint32_t scanlen = ((w * bpp + 7) / 8 + 3) & ~0x3;
	uint8_t *src = data + 14 + hsize;
	uint8_t *dest;
	int rotate = 0;
	int dx;

	if (w <= fbwidth && h <= fbheight) {
		xx = (fbwidth - w) / 2;
		yy = (fbheight - h) / 2;
		rotate = 0;
	} else if (w <= fbheight && h <= fbwidth) {
		xx = (fbheight - w) / 2;
		yy = (fbwidth - h) / 2;
		rotate = 1;
	} else {
		WARN("bootlogo %dx%d can't fit to slot %dx%d\n", w, h, fbwidth, fbheight);
		return 0;
	}
	INF("bootlogo bitmap @%p %dx%d rotate %d bpp%d fbaddr=%p %dx%d\n", data, w, h, rotate, bpp, fbaddr, fbwidth, fbheight);

	if (bpp < 16) {
		int npal = (bpp == 4) ? 16 : 256;
		for (i=0; i<npal; i++) {
			palette[i] = (src[0] + src[1]*6 + src[2]*3) / 10;
			src += 4;
		}
	}

	for (y=0; y<h; y++) {
		src = data + start + (h - y - 1) * scanlen;
		switch (rotate & 3) {
			case 0: dest = fbaddr + (yy + y) * fbwidth + xx; dx = 1; break;
			case 1: dest = fbaddr + (fbheight - xx - 1) * fbwidth + (yy + y); dx = -fbwidth; break;
			case 2: dest = fbaddr + (fbheight - (yy + y) - 1) * fbwidth + (fbwidth - xx - 1); dx = -1; break;
			case 3: dest = fbaddr + xx * fbwidth + (fbwidth - (yy + y) - 1); dx = fbwidth; break;
		}
		if (bpp == 4) {
			for (x=0; x<w-3; x+=4) {
				*dest = palette[ ((src[x/2+0] << 0) >> 4) & 0xf ]; dest += dx;
				*dest = palette[ ((src[x/2+0] << 4) >> 4) & 0xf ]; dest += dx;
				*dest = palette[ ((src[x/2+1] << 0) >> 4) & 0xf ]; dest += dx;
				*dest = palette[ ((src[x/2+1] << 4) >> 4) & 0xf ]; dest += dx;
			}
		} else {
			for (x=0; x<w-3; x+=4) {
				*dest = palette[ src[x+0] ]; dest += dx;
				*dest = palette[ src[x+1] ]; dest += dx;
				*dest = palette[ src[x+2] ]; dest += dx;
				*dest = palette[ src[x+3] ]; dest += dx;
			}
		}
	}
	return fsize;
}

int epdc_bootlogo(int type)
{
	u8 *logo_addr = NULL;
	int logo_size = EPDC_MAX_BOOTLOGO_SIZE;
	int fb_width, fb_height;
	int bmw, bmh;
	u8 *fb_addr;

	fb_get_address_info(&fb_addr, &fb_width, &fb_height);
	if (! fb_addr) {
		ERR("Cannot obtain framebuffer for bootlogo\n");
		return -1;
	}

	if (type == LOGO_NONE || type == LOGO_CRITICAL) return 0;

	logo_addr = vmalloc(EPDC_MAX_BOOTLOGO_SIZE);
	if (! logo_addr) {
		ERR("No memory for bootlogo\n");
		return 0;
	}

	DBG("bootlogo start (%d)\n", type);

	switch(type) {
		case LOGO_LOWBAT:
			logo_size = epdc_read_file("/dev/mmcblk0p3", 47104 * 512, logo_addr, EPDC_MAX_BOOTLOGO_SIZE);
			break;
		default:
			logo_size = epdc_read_file("/dev/mmcblk0p3", 2048 * 512, logo_addr, EPDC_MAX_BOOTLOGO_SIZE);
			break;
	}

	memset(fb_addr, 0xff, fb_width * fb_height);

	if (epdc_check_bitmap(logo_addr, EPDC_MAX_BOOTLOGO_SIZE, &bmw, &bmh)) {
		epdc_parse_bitmap(logo_addr, fb_addr, fb_width, fb_height);
	} else {
		WARN("Bootlogo: bitmap format incorrect\n");
	}

	disp_send_update(0, 0, fb_width, fb_height, EINK_GCC16_MODE);

	DBG("bootlogo complete\n");
	vfree(logo_addr);
	return 0;
}
