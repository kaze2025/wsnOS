#ifndef BDD_INIT_TABLE_H_
#define BDD_INIT_TABLE_H_


extern WSN_VOID spi_sd_bdd_init( WSN_VOID );

/* 扬声器驱动（bdd/bdd_speaker/）。
 * 注册 "/vbus/speaker"；在没有音频输出的目标平台上为空操作。 */
extern WSN_VOID bdd_spk_register( WSN_VOID );

/* 视频解码驱动（bdd/bdd_video/）。
 * 注册 "/vbus/video"（MP4 / MPEG-TS -> RGB565 + PCM）；在没有解码器的
 * 目标平台上为空操作。 */
extern WSN_VOID bdd_vid_register( WSN_VOID );

/* 显示驱动（bdd/bdd_lcd/）。
 * 注册 "/vbus/lcd"：RGB565（默认）或 ARGB8888 面板，帧缓冲位于 PSRAM 中；
 * 在没有 LCD 的目标平台上为空操作。 */
extern WSN_VOID bdd_lcd_register( WSN_VOID );

/* 触摸/键盘输入驱动（bdd/bdd_touch/）。
 * 注册 "/vbus/touch"；在没有输入设备的目标平台上为空操作。 */
extern WSN_VOID bdd_touch_register( WSN_VOID );

/* 人体传感器驱动（bdd/bdd_sensors/）。
 * 注册 "/vbus/sensors"：心率、SpO2、步数、电量等以一份快照的形式提供；
 * 在没有传感器模块的目标平台上为空操作。 */
extern WSN_VOID bdd_sensors_register( WSN_VOID );

/* 旋转编码器驱动（bdd/bdd_encoder/）。
 * 注册 "/vbus/encoder"：转动、按键，以及归纳出来的单击 / 连击 / 长按；
 * 在没有编码器的目标平台上为空操作。 */
extern WSN_VOID bdd_encoder_register( WSN_VOID );


#endif /* BDD_INIT_TABLE_H_ */
