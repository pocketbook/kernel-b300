obj-$(CONFIG_DISP2_SUNXI) += disp.o

MIPI_DSI_IP_VERSION := 28
-include $(obj)/lowlevel_v2x/Makefile

disp-objs :=  dev_disp.o
disp-objs +=  dev_fb.o
disp-objs += disp_sys_intf.o
disp-objs += disp_display.o disp_device.o disp_lcd.o disp_manager.o disp_private.o disp_sysfs.o bootlogo.o memory.o
disp-objs += lcd/panels.o lcd/lcd_source.o lcd/default_eink.o
disp-objs += disp_eink_manager.o eink_buffer_manager.o disp_index_manager.o eink_pipeline_manager.o disp_eink_data.o disp_waveform.o 
disp-$(CONFIG_DISP2_PMIC_INTERNAL) += pmic/pmic.o pmic/tps65185.o pmic/sy7636.o
disp-objs += $(obj_low)

