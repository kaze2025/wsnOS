/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: os_cpu_a.S
*
* 描述：
* ============
*  Cortex-M3 的上下文切换（GNU as 版本）。
*
*  和 os_cpu_a.asm 是同一份移植的两个方言：
*
*      os_cpu_a.asm   Keil MDK / ARMCC（原工程用的）
*      os_cpu_a.S     arm-none-eabi-gcc（GCC 工程用这个）
*
*  两个都只导出同一组符号：
*
*      cpu_sr_save / cpu_sr_restore   进入 / 退出临界区（PRIMASK）
*      cpu_first_switch               启动第一个任务（触发 PendSV）
*      cpu_context_switch             任务里发起切换（触发 PendSV）
*      PendSV_Handler                 真正的保存 / 恢复现场
*
*  约定（和 kernel/inc/wsn_type.h 的 TCB 布局、port/wsn_port.c 的
*  port_stack_init() 一致）：
*
*    - TCB 的第一个字段就是 p_task_stack 指针；
*    - 任务栈保存顺序：R4-R11 在低地址，然后是异常帧 R0-R3/R12/LR/PC/xPSR；
*    - 任务跑在 PSP 上，异常处理跑在 MSP 上。
****************************************************************************************************/

    .syntax unified
    .cpu cortex-m3
    .thumb

    .text

/*---------------------------------------------------------------------------*/
    .global cpu_sr_save
    .type   cpu_sr_save, %function
    .thumb_func
cpu_sr_save:
    mrs     r0, primask
    cpsid   i
    bx      lr
    .size   cpu_sr_save, . - cpu_sr_save

/*---------------------------------------------------------------------------*/
    .global cpu_sr_restore
    .type   cpu_sr_restore, %function
    .thumb_func
cpu_sr_restore:
    msr     primask, r0
    bx      lr
    .size   cpu_sr_restore, . - cpu_sr_restore

/*---------------------------------------------------------------------------*/
/* 启动第一个任务：PendSV 里用 PSP=0 判断“第一次切换”，不做保存。 */
    .global cpu_first_switch
    .type   cpu_first_switch, %function
    .thumb_func
cpu_first_switch:
    ldr     r4, =0xE000ED22         /* NVIC_SYSPRI14：PendSV 优先级          */
    movs    r5, #0                  /* 0 = 最高（和 SVC 同档）               */
    str     r5, [r4]

    movs    r4, #0
    msr     psp, r4                 /* PSP = 0：告诉 PendSV 这次不用保存现场 */

    ldr     r4, =0xE000ED04         /* NVIC_INT_CTRL                         */
    ldr     r5, =0x10000000         /* NVIC_PENDSVSET                        */
    str     r5, [r4]

    cpsie   i                       /* 放中断，等 PendSV 把第一个任务带起来   */
1:
    b       1b                      /* 永远回不到这里                         */
    .size   cpu_first_switch, . - cpu_first_switch

/*---------------------------------------------------------------------------*/
/* 任务里发起切换：只挂 PendSV，真正的保存/恢复在异常里做（不打断临界区）。 */
    .global cpu_context_switch
    .type   cpu_context_switch, %function
    .thumb_func
cpu_context_switch:
    push    {r4, r5}
    ldr     r4, =0xE000ED04
    ldr     r5, =0x10000000
    str     r5, [r4]
    pop     {r4, r5}
    bx      lr
    .size   cpu_context_switch, . - cpu_context_switch

/*---------------------------------------------------------------------------*/
    .global PendSV_Handler
    .type   PendSV_Handler, %function
    .thumb_func
PendSV_Handler:
    mrs     r0, psp
    cbz     r0, 1f                  /* PSP == 0：第一次切换，没有现场可存     */

    subs    r0, r0, #0x20           /* 给 R4-R11 腾 32 字节                   */
    stmia   r0, {r4-r11}            /* 存到任务自己的栈上                     */

    ldr     r1, =wsn_highest_tcb    /* wsn_highest_tcb->p_task_stack = SP     */
    ldr     r1, [r1]                /* TCB 指针（p_task_stack 是第一个字段）  */
    str     r0, [r1]

1:
    ldr     r0, =wsn_active_tcb     /* 取下一个任务（wsn_active_tcb）          */
    ldr     r0, [r0]
    ldr     r0, [r0]                /* 它的 p_task_stack                      */
    ldmia   r0, {r4-r11}            /* 恢复 R4-R11                            */
    adds    r0, r0, #0x20
    msr     psp, r0                 /* 异常返回时硬件接着弹剩下的帧           */
    orr     lr, lr, #0x04           /* 返回后继续用进程栈（PSP）              */
    bx      lr
    .size   PendSV_Handler, . - PendSV_Handler

    .end
