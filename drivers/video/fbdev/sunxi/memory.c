#include "dev_disp.h"
#include <asm/cacheflush.h>

void *disp_sys_malloc(const char *name, u32 size)
{
	void *vaddr = kmalloc(size, GFP_KERNEL | __GFP_ZERO);
	if (vaddr) {
		DBG("disp_sys_malloc %s addr=%p size=%d\n", name, vaddr, size);
		memset(vaddr, 0, size);
	} else {
		ERR("disp_sys_malloc %s fail size=%d\n", name, size);
	}
	return vaddr;
}

void disp_sys_free(const char *name, void *vaddr)
{
	DBG("disp_sys_free %s vaddr=%p\n", name, vaddr);
	kfree(vaddr);
}

void *disp_eink_malloc(const char *name, u32 num_bytes, void *phys_addr)
{
	void *vaddr = alloc_pages_exact(num_bytes, GFP_KERNEL);
	if (! vaddr) ERR("*disp_eink_malloc: could not allocate %d bytes for %s\n", num_bytes, name);

	u32 paddr = dma_map_single(g_disp_drv.dev, vaddr, num_bytes, DMA_BIDIRECTIONAL);
	*((u32 *)phys_addr) = paddr;
	DBG("disp_eink_malloc %s size=0x%08x, vaddr=0x%08x, paddr=0x%08x\n", name, num_bytes, vaddr, paddr);
	return vaddr;
}
EXPORT_SYMBOL(disp_eink_malloc);

void disp_eink_cache_sync(const void *start_addr, const void *end_addr)
{
	dmac_flush_range(start_addr, end_addr);
}
EXPORT_SYMBOL(disp_eink_cache_sync);

