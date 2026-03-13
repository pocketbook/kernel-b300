#include "disp_eink_data.h"
#include "disp_waveform.h"

#define GDOE_START_LINE	0

int init_eink_ctrl_data_8(unsigned long wavedata_buf, struct eink_panel_info *eink_timing_info, unsigned int i)
{
	B100_WAVEDATA_8 *wave = (B100_WAVEDATA_8 *)wavedata_buf;
	struct eink_panel_info *info = eink_timing_info;

	u32 LTL = 0, FTL = 0;
	u32 w = 0, h = 0;

	CHECK_PARAM_NOT_NULL(wave);
	CHECK_PARAM_NOT_NULL(info);

	LTL = info->lsl + info->lbl + info->ldl + info->lel;
	FTL = info->fsl + info->fbl + info->fdl + info->fel;

	for (h = 0; h < FTL; h++) {
		for (w = 0; w < LTL; w++) {
			if ((h >= (info->fsl + info->fbl)) && (h < (info->fsl + info->fbl + info->fdl))) {
				if (w < info->lsl) {
					wave->bits.sdle = 1;
				} else {
					wave->bits.sdle = 0;
				}

				if ((w >= (info->lsl + info->lbl)) && (w < (info->lsl + info->lbl + info->ldl))) {
					wave->bits.sdsp = 0;
				} else {
					wave->bits.sdsp = 1;
				}
			} else {
				wave->bits.sdsp = 1;
				wave->bits.sdle = 0;
			}

			if ((h < (info->fsl + info->fbl + info->fdl)) &&
				(w >= (info->gdck_sta + info->lsl)) &&
				(w < (info->gdck_sta + info->lsl + info->lgonl))) {
				wave->bits.gdck = 1;
			} else {
				wave->bits.gdck = 0;
			}

			if (((h == 0) && (w >= (info->gdck_sta + (info->lgonl>>1)))) ||
				((h > 0) && (h < info->fsl)) ||
				((h == info->fsl) && (w < (LTL - info->gdck_sta - (info->lgonl>>1))))) {
				wave->bits.gdsp = 0;
			} else {
				wave->bits.gdsp = 1;
			}

			#if 0
			if (((h == (info->fsl + info->fbl)) && (w >= info->gdck_sta)) ||
				((h > (info->fsl + info->fbl)) && (h < (info->fsl + info->fbl + info->fdl))) ||
				((h == (info->fsl + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.sdoe = 1;
			} else {
				wave->bits.sdoe = 0;
			}


			if (((h == info->fsl) && (w >= info->gdck_sta)) ||
				((h > info->fsl) && (h < (info->fsl + info->fbl + info->fdl))) ||
				((h == (info->fsl + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.gdoe = 1;
			} else {
				wave->bits.gdoe = 0;
			}
			#else
			if (((h == (GDOE_START_LINE + info->fbl)) && (w >= info->gdck_sta)) ||
				((h > (GDOE_START_LINE + info->fbl)) && (h < (GDOE_START_LINE + info->fbl + info->fdl))) ||
				((h == (GDOE_START_LINE + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.sdoe = 1;
			} else {
				wave->bits.sdoe = 0;
			}

			if (((h == GDOE_START_LINE) && (w >= info->gdck_sta)) ||
				((h > GDOE_START_LINE) && (h < (GDOE_START_LINE + info->fbl + info->fdl))) ||
				((h == (GDOE_START_LINE + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.gdoe = 1;
			} else {
				wave->bits.gdoe = 0;
			}
			#endif

			wave++;
		}
	}

	return 0;
}

int init_eink_ctrl_data_16(unsigned long wavedata_buf, struct eink_panel_info *eink_timing_info, unsigned int i)
{
	B100_WAVEDATA_16 *wave = (B100_WAVEDATA_16 *)wavedata_buf;
	struct eink_panel_info *info = eink_timing_info;

	u32 LTL = 0, FTL = 0;
	u32 w = 0, h = 0;

	CHECK_PARAM_NOT_NULL(wave);
	CHECK_PARAM_NOT_NULL(info);

	LTL = info->lsl + info->lbl + info->ldl + info->lel;
	FTL = info->fsl + info->fbl + info->fdl + info->fel;

	for (h = 0; h < FTL; h++) {
		for (w = 0; w < LTL; w++) {
			if ((h > (info->fsl + info->fbl)) && (h < (info->fsl + info->fbl + info->fdl))) {
				if (w < info->lsl) {
					wave->bits.sdle = 1;
				} else {
					wave->bits.sdle = 0;
				}
			} else {
				wave->bits.sdle = 0;
			}

			if ((h >= (info->fsl + info->fbl)) && (h < (info->fsl + info->fbl + info->fdl))) {
				if ((w >= (info->lsl + info->lbl)) && (w < (info->lsl + info->lbl + info->ldl))) {
					wave->bits.sdsp = 0;
				} else {
					wave->bits.sdsp = 1;
				}
			} else {
				wave->bits.sdsp = 1;
			}

			if ((h < (info->fsl + info->fbl + info->fdl)) &&
				(w >= (info->gdck_sta + info->lsl)) &&
				(w < (info->gdck_sta + info->lsl + info->lgonl))) {
				wave->bits.gdck = 1;
			} else {
				wave->bits.gdck = 0;
			}

			if (((h == 0) && (w >= (info->gdck_sta + (info->lgonl>>1)))) ||
				((h > 0) && (h < info->fsl)) ||
				((h == info->fsl) && (w < (LTL - info->gdck_sta - (info->lgonl>>1))))) {
				wave->bits.gdsp = 0;
			} else {
				wave->bits.gdsp = 1;
			}

			#if 0
			if (((h == (info->fsl + info->fbl)) && (w >= info->gdck_sta)) ||
				((h > (info->fsl + info->fbl)) && (h < (info->fsl + info->fbl + info->fdl))) ||
				((h == (info->fsl + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.sdoe = 1;
			} else {
				wave->bits.sdoe = 0;
			}

			if (((h == info->fsl) && (w >= info->gdck_sta)) ||
				((h > info->fsl) && (h < (info->fsl + info->fbl + info->fdl))) ||
				((h == (info->fsl + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.gdoe = 1;
			} else {
				wave->bits.gdoe = 0;
			}
			#else

			if (((h == (GDOE_START_LINE + info->fbl)) && (w >= info->gdck_sta)) ||
				((h > (GDOE_START_LINE + info->fbl)) && (h < (GDOE_START_LINE + info->fbl + info->fdl))) ||
				((h == (GDOE_START_LINE + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.sdoe = 1;
			} else {
				wave->bits.sdoe = 0;
			}

			if (((h == GDOE_START_LINE) && (w >= info->gdck_sta)) ||
				((h > GDOE_START_LINE) && (h < (GDOE_START_LINE + info->fbl + info->fdl))) ||
				((h == (GDOE_START_LINE + info->fbl + info->fdl)) && (w < info->gdck_sta))) {
				wave->bits.gdoe = 1;
			} else {
				wave->bits.gdoe = 0;
			}
			#endif

			wave++;
		}
	}

	return 0;
}

