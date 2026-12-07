/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_test.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/

#ifndef WSN_TEST_H_
#define WSN_TEST_H_

#include "wsn_config.h"
#include "wsn_platform.h"

/* 演示名之后的可选参数（argv[2]）；不存在时为 NULL。 */
extern const char *wsn_demo_arg;

extern WSN_VOID wsn_sleep_test();

#if ( CONFIG_EVENT_FLAGS > 0 )
extern WSN_VOID wsn_eflags_test();
#endif
#if ( CONFIG_SEMAPHORE > 0 )
extern WSN_VOID wsn_sem_test();
#endif
#if( CONFIG_ASYNC_SIGNAL > 0 )
extern WSN_VOID wsn_signal_test();
#endif
#if ( CONFIG_ROUND_ROBIN > 0 )
extern WSN_VOID wsn_slice_test();
#endif
#if ( CONFIG_MSG_QUEUE > 0 )
extern WSN_VOID wsn_mqueue_test();
#endif
#if ( CONFIG_MUTEX > 0 )
extern WSN_VOID wsn_mutex_test();
#endif
#if ( CONFIG_TIMER > 0 )
extern WSN_VOID wsn_timer_test();
#endif
#if ( CONFIG_IRQ_PATTERN > 0 )
extern WSN_VOID wsn_irq_test();
#endif

#if ( CONFIG_MEM_MANAGE > 0 )
extern WSN_VOID wsn_mem_test();
#endif 


#if ( CONFIG_CIRCLE_QUEUE > 0  && CONFIG_MEM_MANAGE > 0 )
extern WSN_VOID wsn_cqueue_test();
#endif

#if ( CONFIG_LVGL > 0 )
extern WSN_VOID wsn_lvgl_test( WSN_VOID );
#endif

#if ( CONFIG_FS > 0 )
extern WSN_VOID wsn_fs_test( WSN_VOID );
#endif

#if ( CONFIG_JS > 0 )
extern WSN_VOID wsn_js_test( WSN_VOID );
#endif

#if ( CONFIG_JS > 0 && CONFIG_LVGL > 0 )
extern WSN_VOID wsn_js_ui_test( WSN_VOID );
#endif

#if ( CONFIG_LVGL > 0 && CONFIG_FS > 0 )
extern WSN_VOID wsn_watch_test( WSN_VOID );
#endif

/* 最小系统框架产品：没有应用，主界面 / 边缘页面都是纯色。 */
#if ( CONFIG_LVGL > 0 && CONFIG_FS > 0 )
extern WSN_VOID wsn_wsndemo_test( WSN_VOID );
#endif


#if( CONFIG_BDD_PATTERN > 0 )
extern WSN_VOID  wsn_led_bdd_init();
extern WSN_VOID	 test_bdd();
#endif

/* BDD 扬声器演示（bdd/bdd_speaker/）——仅用于 Windows 仿真器。 */
#if ( CONFIG_BDD_PATTERN > 0 ) && ( GCC_EMULATE > 0 ) && ( WSN_PLATFORM_WINDOWS )
extern WSN_VOID wsn_speaker_test( WSN_VOID );
/* BDD 视频播放器演示（bdd/bdd_video/）——仅用于 Windows 仿真器。 */
extern WSN_VOID wsn_video_test( WSN_VOID );
#endif

extern WSN_VOID spi_sd_driver_init( WSN_VOID );
extern WSN_VOID wsn_sd_test( WSN_VOID );


extern WSN_VOID wsn_fatfs_test( WSN_VOID );


extern WSN_VOID wsn_smartChef();

extern WSN_VOID wsn_timer_grapher( WSN_VOID );

extern WSN_VOID wsn_bluetooth_test( WSN_VOID );


#if (GCC_EMULATE > 0)
extern WSN_VOID wsn_logic_test( WSN_VOID );
#endif

#endif /* WSN_TEST_H_ */

