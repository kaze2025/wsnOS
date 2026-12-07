#ifndef CPU_H_
#define CPU_H_

#include "wsn_internal.h"

#define	OS_MSEC_PER_SYSTICK			1UL		// 两次 tick 中断之间的间隔，单位为 OS_MSEC_PER_SYSTICK(ms)
#define	SEC2TICKS( seconds )		( seconds * 1000UL / OS_MSEC_PER_SYSTICK )
#define	MSEC2TICKS( milliseconds )	( milliseconds / OS_MSEC_PER_SYSTICK )
#define	TICKS2MSEC( ticks )			( ticks * OS_MSEC_PER_SYSTICK )



#define	cpu_printf 	printf
//typedef  unsigned int        CPU_SR;


extern CPU_SR 	cpu_sr_save( void );
extern void 	cpu_sr_restore( CPU_SR sr );
extern void 	cpu_first_switch( void );
extern void 	cpu_context_switch( void );
extern void	cpu_enable_irqs( void );
extern void     cpu_disable_irqs( void );
#define cpu_int_exit_switch()		cpu_context_switch()


extern void bsp_init( void );
extern void cpu_systick_irq_enable( unsigned char irq_num );
extern void cpu_systick_irq_disable( unsigned char irq_num );


#if( CONFIG_IRQ_PATTERN > 0 )
extern void irq_enable( unsigned char irq_num );
extern void irq_disable( unsigned char irq_num );
#endif

#endif


