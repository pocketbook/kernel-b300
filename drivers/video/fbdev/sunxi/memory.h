#ifndef __DISP_MEMORY_H__
#define __DISP_MEMORY_H__

#include "disp_eink.h"

void *disp_sys_malloc(const char *name, u32 size);
void disp_sys_free(const char *name, void *vaddr);

void *disp_eink_malloc(const char *name, u32 num_bytes, void *phys_addr);
void  disp_eink_free(void *virt_addr, void *phys_addr, u32 num_bytes);
void disp_eink_cache_sync(const void *start_addr, const void *end_addr);

#endif
