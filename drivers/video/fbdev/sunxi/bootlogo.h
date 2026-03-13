#ifndef __BOOTLOGO_H__
#define __BOOTLOGO_H__

#define LOGO_NONE            0
#define LOGO_NORMAL          1
#define LOGO_LOWBAT_CHARGING 2
#define LOGO_LOWBAT          3
#define LOGO_CRITICAL        4

int epdc_bootlogo(int type);

#endif
