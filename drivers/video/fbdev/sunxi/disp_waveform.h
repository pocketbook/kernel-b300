/*
 * Allwinner SoCs display driver.
 *
 * Copyright (C) 2016 Allwinner.
 *
 * This file is licensed under the terms of the GNU General Public
 * License version 2.  This program is licensed "as is" without any
 * warranty of any kind, whether express or implied.
 */

#ifndef DISP_WAVEFORM_H
#define DISP_WAVEFORM_H

#include "include.h"

enum {
        C_INIT_MODE_NUM = 0,         /*0xA0*/
        C_GC16_MODE_NUM = 1,         /*0xA4*/
        C_GC4_MODE_NUM = 2,          /*0xA8*/
        C_DU_MODE_NUM = 3,           /*0xAC*/
        C_A2_MODE_NUM = 4,           /*0xB0*/
        C_GC16_LOCAL_MODE_NUM = 5,   /*0xB4*/
        C_GC4_LOCAL_MODE_NUM = 6,    /*0xB8*/
        C_A2_IN_MODE_NUM = 7,        /*0xBC*/
        C_A2_OUT_MODE_NUM = 8,       /*0xC0*/
        C_GL16_MODE_NUM = 9,         /*0xC4*/
        C_GLR16_MODE_NUM = 10,       /*0xC8*/
        C_GLN16_MODE_NUM = 11,       /*0xCC*/
        C_GCC16_MODE_NUM = 12,       /*0xD0*/

        C_MODE_COUNT = 13
};

extern const char *waveform_mode_names[16];

int init_waveform(const char *path);
char *get_waveform_name(void);
int get_waveform_info(char *buf, int maxlen);
bool check_valid_waveform_mode(int mode);
bool check_native_waveform(int mode);
extern int get_waveform_data(int mode, u32 temp, u32 *total_frames, u32 *wf_paddr, u8 **wf_vaddr);
int  get_glx_mode(void);
void set_glx_mode(int mode);
int  get_a2_ratio(void);
void set_a2_ratio(int value);
u32 eink_mode_to_num(int mode);

#endif

