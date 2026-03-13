#ifndef __DISP_EINK_DATA_H__
#define __DISP_EINK_DATA_H__

#include "include.h"
#include "disp_eink.h"

/************OLD TCON INTERFACE********
D23->STV
D22->CKV
D21->STH
D20->OEH
D15->MODE
D13->LEH

D12->D7
D11->D6
D10->D5
D7->D4
D6->D3
D5->D2
D4->D1
D3->D0
*************************************/
typedef union
{
	__u32 dwval;
	struct
	{
		__u32 res0                  :  3 ;    //D0~D2
		__u32 d0                    	:  1 ;    //D3
		__u32 d1                    	:  1 ;    //D4
		__u32 d2                    	:  1 ;    //D5
		__u32 d3                    	:  1 ;    //D6
		__u32 d4                    	:  1 ;    //D7

		__u32 res1                  :  2 ;    //D8~D9
		__u32 d5                    	:  1 ;    //D10
		__u32 d6                    	:  1 ;    //D11
		__u32 d7                    	:  1 ;    //D12
		__u32 leh       		:  1 ;    //D13
		__u32 res2       		:  1 ;    //D14
		__u32 mode			:  1 ;	  //D15

		__u32 res3       		:  4 ;    //D16~D19
		__u32 oeh			:  1;    //D20
		__u32 sth			:  1;    //D21
		__u32 ckv			:  1;    //D22
		__u32 stv			:  1;    //D23

		__u32 res4                  :  8;    // D24~D31
	} bits;
} A13_WAVEDATA;

/************NEW TCON INTERFACE(8DATA)********
D15->D7
D14->D6
D13->D5
D12->D4
D11->D3
D10->D2
D9->D1
D8->D0

D5->STV
D4->CKV
D3->STH
D2->LEH
D1->OEH
D0->MODE
****************************************/
typedef union
{
	__u16 dwval;
	struct
	{
		__u16 gdoe               :  1 ;    //D0		MODE
		__u16 sdoe		:  1;     //D1	 	OEH
		__u16 sdle       		:  1 ;    //D2		LEH
		__u16 sdsp		:  1;     //D3		STH
		__u16 gdck		:  1;     //D4		CKV
		__u16 gdsp		:  1;     //D5		STV
		__u16 res0	       	:  2 ;    //D6~D7

		__u16 d0                    	:  1 ;    //D8
		__u16 d1                    	:  1 ;    //D9
		__u16 d2                    	:  1 ;    //D10
		__u16 d3                    	:  1 ;    //D11
		__u16 d4                    	:  1 ;    //D12
		__u16 d5                    	:  1 ;    //D13
		__u16 d6                    	:  1 ;    //D14
		__u16 d7                    	:  1 ;    //D15
	} bits;
} B100_WAVEDATA_8;


/************NEW TCON INTERFACE(16DATA)********
D23->D15
D22->D14
D21->D13
D20->D12
D19->D11
D18->D10
D17->D9
D16->D8

D15->D7
D14->D6
D13->D5
D12->D4
D11->D3
D10->D2
D9->D1
D8->D0

D5->STV
D4->CKV
D3->STH
D2->LEH
D1->OEH
D0->MODE
****************************************/

typedef union
{
	__u32 dwval;
	struct
	{
		__u32 gdoe               :  1 ;    //D0		MODE
		__u32 sdoe		:  1;     //D1	 	OEH
		__u32 sdle       		:  1 ;    //D2		LEH
		__u32 sdsp		:  1;     //D3		STH
		__u32 gdck		:  1;     //D4		CKV
		__u32 gdsp		:  1;     //D5		STV
		__u32 res0	       	:  2 ;    //D6~D7

		__u32 d0                    	:  1 ;    //D8
		__u32 d1                    	:  1 ;    //D9
		__u32 d2                    	:  1 ;    //D10
		__u32 d3                    	:  1 ;    //D11
		__u32 d4                    	:  1 ;    //D12
		__u32 d5                    	:  1 ;    //D13
		__u32 d6                    	:  1 ;    //D14
		__u32 d7                    	:  1 ;    //D15

		__u32 d8                    	:  1 ;    //D16
		__u32 d9                    	:  1 ;    //D17
		__u32 d10                   :  1 ;    //D18
		__u32 d11                   :  1 ;    //D19
		__u32 d12                   :  1 ;    //D20
		__u32 d13                   :  1 ;    //D21
		__u32 d14                   :  1 ;    //D22
		__u32 d15                   :  1 ;    //D23

		__u32 res1	              :  8 ;   //D24~D31
	} bits;
} B100_WAVEDATA_16;

extern int init_eink_ctrl_data_8(unsigned long wavedata_buf, struct eink_panel_info *eink_timing_info, unsigned int i);
extern int init_eink_ctrl_data_16(unsigned long wavedata_buf, struct eink_panel_info *eink_timing_info, unsigned int i);

#endif
