#include <linux/module.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/delay.h>
#include <linux/slab.h>
#include <linux/interrupt.h>
#include <linux/keyboard.h>
#include <linux/ioport.h>
#include <asm/irq.h>
#include <asm/io.h>
#include <linux/timer.h>
#include <linux/clk.h>
#include <linux/irq.h>
#include <linux/of_platform.h>
#include <linux/of_irq.h>
#include <linux/of_address.h>
#include <linux/of_gpio.h>
#include <linux/sunxi-gpio.h>

//////////////////////////////////////////////lradc ///////////////////////////////////////////////////////////////
static void __iomem *lradc_base=NULL;
static void __iomem *gpio_base=NULL;
#define LRADC_CTRL              (0x00)
#define LRADC_INTC              (0x04)
#define LRADC_INT_STA           (0x08)
#define LRADC_DATA0             (0x0c)
#define LRADC_DATA1             (0x10)

#define FIRST_CONCERT_DLY       (0<<24)
#define CHAN                    (0x0)
#define ADC_CHAN_SELECT         (CHAN<<22)
#define LRADC_KEY_MODE          (0)
#define KEY_MODE_SELECT         (LRADC_KEY_MODE<<12)
#define LEVELB_VOL              (0<<4)
#define LRADC_HOLD_EN           (1<<6)
#define LRADC_SAMPLE_32HZ       (3<<2)
#define LRADC_SAMPLE_62HZ       (2<<2)
#define LRADC_SAMPLE_125HZ      (1<<2)
#define LRADC_SAMPLE_250HZ      (0<<2)
#define LRADC_EN                (1<<0)

#define LRADC_ADC1_UP_EN        (1<<12)
#define LRADC_ADC1_DOWN_EN      (1<<9)
#define LRADC_ADC1_DATA_EN      (1<<8)

#define LRADC_ADC0_UP_EN        (1<<4)
#define LRADC_ADC0_DOWN_EN      (1<<1)
#define LRADC_ADC0_DATA_EN      (1<<0)

#define LRADC_ADC1_UPPEND       (1<<12)
#define LRADC_ADC1_DOWNPEND     (1<<9)
#define LRADC_ADC1_DATAPEND     (1<<8)


#define LRADC_ADC0_UPPEND       (1<<4)
#define LRADC_ADC0_DOWNPEND     (1<<1)
#define LRADC_ADC0_DATAPEND     (1<<0)

//#define  CONCERT_DLY_SET  (1<<0)
//#define  ADC_CHAN_SET     (1<<1)
//#define  KEY_MODE_SET     (1<<2)
//#define  LRADC_HOLD_SET   (1<<3)
//#define  LEVELB_VOL_SET   (1<<4)
//#define  LRADC_SAMPLE_SET (1<<5)
//#define  LRADC_EN_SET     (1<<6)

enum int_mode {
	ADC0_DOWN_INT_SET = (1<<0),
	ADC0_UP_INT_SET = (1<<1),
	ADC0_DATA_INT_SET = (1<<2),
};

struct sunxi_lradc {
	volatile u32 ctrl;         /* lradc control */
	volatile u32 intc;         /* interrupt control */
	volatile u32 ints;         /* interrupt status */
	volatile u32 data0;        /* lradc 0 data */
	volatile u32 data1;        /* lradc 1 data */
};

enum key_mode {
	CONCERT_DLY_SET = (1<<0),
	ADC_CHAN_SET = (1<<1),
	KEY_MODE_SET = (1<<2),
	LRADC_HOLD_SET = (1<<3),
	LEVELB_VOL_SET = (1<<4),
	LRADC_SAMPLE_SET = (1<<5),
	LRADC_EN_SET = (1<<6),
};

#define LRADC_VOLTAGE 1350000
#define LRADC_REG_RAW_MAX 0x3F

void adc_en(bool onoff){ //pb08
	u32 ctrl_reg = 0;	
	gpio_base=ioremap(0x0300B000,4);
	ctrl_reg = readl(gpio_base + 0x0028);
	printk("ctrl_reg 1 =0x%x\n",ctrl_reg);
	if(1==onoff){
	ctrl_reg = ctrl_reg &((~7)|0x01);
  }else{
  ctrl_reg = ctrl_reg |0x07;
  }
	printk("ctrl_reg 2 =0x%x\n",ctrl_reg);	
	writel(ctrl_reg, gpio_base + 0x0028);
	
	
	ctrl_reg = readl(gpio_base + 0x0034);
	printk("ctrl_reg 3 =0x%x\n",ctrl_reg);
	ctrl_reg = ctrl_reg |(0x01<<8);
	printk("ctrl_reg 4=0x%x\n",ctrl_reg);	
	writel(ctrl_reg, gpio_base + 0x0034);
        msleep(100);
}




static void sunxi_keyboard_int_set(struct sunxi_lradc *sunxi_key_base ,enum int_mode int_mode, u32 para)
{
	u32 ctrl_reg = 0;

	if (para != 0)
		ctrl_reg =sunxi_key_base->intc;

	if (ADC0_DOWN_INT_SET & int_mode)
		ctrl_reg |= (LRADC_ADC0_DOWN_EN & para);
	if (ADC0_UP_INT_SET & int_mode)
		ctrl_reg |= (LRADC_ADC0_UP_EN & para);
	if (ADC0_DATA_INT_SET & int_mode)
		ctrl_reg |= (LRADC_ADC0_DATA_EN & para);

	sunxi_key_base->intc=ctrl_reg;
}


static void sunxi_keyboard_ctrl_set(struct sunxi_lradc *sunxi_key_base ,enum key_mode key_mode, u32 para)
{
	u32 ctrl_reg = 0;

	if (para != 0)
		ctrl_reg =sunxi_key_base->ctrl;

	if (CONCERT_DLY_SET & key_mode)
		ctrl_reg |= (FIRST_CONCERT_DLY & para);
	if (ADC_CHAN_SET & key_mode)
		ctrl_reg |= (ADC_CHAN_SELECT & para);
	if (KEY_MODE_SET & key_mode)
		ctrl_reg |= (KEY_MODE_SELECT & para);
	if (LRADC_HOLD_SET & key_mode)
		ctrl_reg |= (LEVELB_VOL & para);
	if (LEVELB_VOL_SET & key_mode)
		ctrl_reg |= (LEVELB_VOL & para);
	if (LRADC_SAMPLE_SET & key_mode)
		ctrl_reg |= (LRADC_SAMPLE_250HZ & para);
	if (LRADC_EN_SET & key_mode)
		ctrl_reg |= (LRADC_EN & para);

	sunxi_key_base->ctrl=ctrl_reg;
}


static int sunxi_lradc_init(void)
{
  struct sunxi_lradc *sunxi_key_base =NULL;
	static int __is_inited = 0;

	if (__is_inited)
		return 0;
	__is_inited = 1;

	unsigned long mode, para;
	lradc_base=ioremap(0x05070800,4);

	sunxi_key_base = (struct sunxi_lradc *)lradc_base;

//	mode = ADC0_DOWN_INT_SET | ADC0_UP_INT_SET | ADC0_DATA_INT_SET;
//	para = LRADC_ADC0_DOWN_EN | LRADC_ADC0_UP_EN | LRADC_ADC0_DATA_EN;
//	sunxi_keyboard_int_set(sunxi_key_base, mode, para);
//	mode = CONCERT_DLY_SET | ADC_CHAN_SET | KEY_MODE_SET		| LRADC_HOLD_SET | LEVELB_VOL_SET		| LRADC_SAMPLE_SET | LRADC_EN_SET;
//	para = FIRST_CONCERT_DLY|LEVELB_VOL|KEY_MODE_SELECT		|LEVELB_VOL|ADC_CHAN_SELECT		|LRADC_SAMPLE_250HZ|LRADC_EN;
//	sunxi_keyboard_ctrl_set(sunxi_key_base, mode, para);

	return 0;
}

static int sunxi_lradc_configure(void) {

	struct sunxi_lradc *sunxi_key_base = (struct sunxi_lradc *)lradc_base;

	//setup adc work mode
	sunxi_key_base->ctrl = 0x4C;

	/* disable all key irq */
	sunxi_key_base->intc = 0;
	sunxi_key_base->ints = 0x1f;
	return 0;
}

static int sunxi_lradc_enable(bool en) {
	struct sunxi_lradc *sunxi_key_base = (struct sunxi_lradc *)lradc_base;

	if (en)
		sunxi_key_base->ctrl |= 0x1U;
	else
		sunxi_key_base->ctrl &= ~0x1U;

	return 0;
}

//return raw adc register value when data interrupt status is set or after timeout
int sunxi_lradc_read(void) {
    u32 ints;

    int value = -1;
    int count = 10; // x5ms = 50ms
    struct sunxi_lradc *sunxi_key_base = (struct sunxi_lradc *)lradc_base;

    //clear already set status
    ints = sunxi_key_base->ints;
    if (ints) {
    	sunxi_key_base->ints |= ints;
    }

    while (count--) {
    	uint32_t ctrl = sunxi_key_base->ctrl;
    	uint32_t intc = sunxi_key_base->intc;
    	uint32_t data = sunxi_key_base->data0;
    	ints = sunxi_key_base->ints;

    	printk("[%s] ctrl = %x; intc = %x; ints = %x; data0 = %x\n", __func__, ctrl, intc, ints, data);

    	if (ints & 0x1) {
    		value = data;
    		break;
    	}

    	msleep(5);
    }
    
    return value;
}

static int sunxi_lradc_read_raw(void)
{
	int v = -1;

	//enable gpio pb8
	adc_en(1);

	sunxi_lradc_init();
	sunxi_lradc_configure();
	sunxi_lradc_enable(true);

	v = sunxi_lradc_read();
	sunxi_lradc_enable(false);
	adc_en(0);

	//retry if
	if (v == -1) {
		//enable gpio pb8
		adc_en(1);
		printk("[%s] Try one more time!!!\n", __func__);
		sunxi_lradc_init();
		sunxi_lradc_configure();
		sunxi_lradc_enable(true);

		v = sunxi_lradc_read();
		sunxi_lradc_enable(false);
		adc_en(0);

		//return max adc if cant read value
		if (v == -1) {
			printk("[%s] Cant read lradc!!!\n", __func__);
			v = LRADC_REG_RAW_MAX;
		}
	}
	return v;
}

/* This functions reads current ADC raw value and converts in into volts
 * X.YYY volts => XYYY
 * */
int get_b300_lradc(void)
{
	int adc, raw;

	raw = sunxi_lradc_read_raw();
	adc = (raw * LRADC_VOLTAGE) / LRADC_REG_RAW_MAX;
    printk("lradc raw=0x%x,vol=%d uv \n",raw,adc);
	return adc;
}
EXPORT_SYMBOL(get_b300_lradc);

/////////////////////////////////////////////////////////////////////////////////gpadc////////////////////////////////////////////////
static void __iomem *CCMU_base=NULL;
#define     GPADC_BGR_REG 0x09EC
static void __iomem *gpadc_base=NULL;
#define GP_SR_REG		(0x00) /* GPADC Sample Rate config register */
#define GP_CTRL_REG		(0x04) /* GPADC control register */
#define GP_CS_EN_REG		(0x08) /* GPADC compare and select enable register */
#define GP_FIFO_INTC_REG	(0x0c) /* GPADC FIFO interrupt config register */
#define GP_FIFO_INTS_REG	(0x10) /* GPADC FIFO interrupt status register */
#define GP_FIFO_DATA_REG	(0X14) /* GPADC FIFO data register */
#define GP_CB_DATA_REG		(0X18) /* GPADC calibration data register */
#define GP_DATAL_INTC_REG	(0x20)
#define GP_DATAH_INTC_REG	(0x24)
#define GP_DATA_INTC_REG	(0x28)
#define GP_DATAL_INTS_REG	(0x30)
#define GP_DATAH_INTS_REG	(0x34)
#define GP_DATA_INTS_REG	(0x38)
#define GP_CH0_CMP_DATA_REG	(0x40) /* GPADC channal 0 compare data register */
#define GP_CH1_CMP_DATA_REG	(0x44) /* GPADC channal 1 compare data register */
#define GP_CH2_CMP_DATA_REG	(0x48) /* GPADC channal 2 compare data register */
#define GP_CH3_CMP_DATA_REG 	(0x4c) /* GPADC channal 3 compare data register */
#define GP_CH0_DATA_REG		(0x80) /* GPADC channal 0 data register */
#define GP_CH1_DATA_REG		(0x84) /* GPADC channal 1 data register */
#define GP_CH2_DATA_REG		(0x88) /* GPADC channal 2 data register */
#define GP_CH3_DATA_REG		(0x8c) /* GPADC channal 3 data register */
#define GP_CH0_DATA_MASK		(0xfff << 0) /* channel 0 data mask */
#define GP_CALIBRATION_ENABLE		(0x1 << 17)
static int sunxi_gpadc_init(void)
{

	static int __is_gpadc_inited = 0;

	if (__is_gpadc_inited)
		return 0;

	__is_gpadc_inited = 1;

	u32 ctrl_reg = 0;
	CCMU_base =ioremap(0x03001000,4);
	gpadc_base =ioremap(0x05070000,4);
	
	ctrl_reg=readl(CCMU_base + GPADC_BGR_REG);
	ctrl_reg |=1 <<16;            //GPADC_BGR_REG
	writel(ctrl_reg, CCMU_base + GPADC_BGR_REG);
	ctrl_reg |=1<<0;            //GPADC_BGR_REG
	writel(ctrl_reg, CCMU_base + GPADC_BGR_REG);
	
	ctrl_reg=0x1df<<16|0x2f;            //GP_SR_CON 0X2F [15:0] 0x1df [31:16]
	writel(ctrl_reg, gpadc_base + GP_SR_REG);
	
	
	ctrl_reg=readl(gpadc_base + GP_CTRL_REG);
    ctrl_reg |=0x02<<18;                 //GP_CTRL 
	writel(ctrl_reg, gpadc_base + GP_CTRL_REG);	
	
	
	ctrl_reg = readl(gpadc_base + GP_CTRL_REG);
	ctrl_reg |= GP_CALIBRATION_ENABLE;
	writel(ctrl_reg, gpadc_base + GP_CTRL_REG);
	
	
    ctrl_reg=readl(gpadc_base + GP_CS_EN_REG);
	ctrl_reg |=1<<0;                     //GP_CS_EN
	writel(ctrl_reg, gpadc_base + GP_CS_EN_REG);	
	
	ctrl_reg=readl(gpadc_base + GP_CTRL_REG);
    ctrl_reg |=1<<16;                //GP_CTRL 
	writel(ctrl_reg, gpadc_base + GP_CTRL_REG);	

	msleep(10);

	return 0;
}

static int sunxi_pgadc_read_raw(void)
{
	int v;
	//u32 ctrl_reg = 0;
	adc_en(1);
	sunxi_gpadc_init();
	//ctrl_reg=readl(gpadc_base + GP_DATA_INTS_REG);
	//printk("GP_DATA_INTS_REG=0x%x \n",ctrl_reg); 
	v=readl(gpadc_base + GP_CH0_DATA_REG) & GP_CH0_DATA_MASK;		
	adc_en(0);	
	return v;
}

#define GPADC_VOLTAGE 1800000
#define GPADC_REG_RAW_MAX 0xFFF

int get_b300_gpadc(void)
{
	int adc, raw;

	raw = sunxi_pgadc_read_raw();
	adc = (raw * GPADC_VOLTAGE) / GPADC_REG_RAW_MAX;
    printk("gpadc raw=0x%x, vol=%d uv \n",raw,adc);
	return adc;
}
EXPORT_SYMBOL(get_b300_gpadc);

/////////////////////////////////////////attr ////////////////////////////////////////////////////////////////////
static ssize_t lradc_vol_show(struct class *class, struct class_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", get_b300_lradc());
}

static ssize_t gpadc_vol_show(struct class *class, struct class_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", get_b300_gpadc());
}

static struct class_attribute gpadc_class_attrs[] = {
	__ATTR(lradc,    0644, lradc_vol_show, NULL),
	__ATTR(gpadc,    0644, gpadc_vol_show, NULL),	
	__ATTR_NULL,
};

static struct class gpadc_class = {
	.name		= "sunxi-adc",
	.owner		= THIS_MODULE,
	.class_attrs	= gpadc_class_attrs,
};

static int __init adc_class_init(void)
{
	int status;

	status = class_register(&gpadc_class);
	if (status < 0)
		pr_err("%s,%d err, status:%d\n", __func__, __LINE__, status);
	else
		pr_info("%s,%d, success\n", __func__, __LINE__);

	return status;
}
postcore_initcall(adc_class_init);

























