/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: wsn_event_flags.h
*
*  QQ : 493578882
*
* Description:
* ============
*
****************************************************************************************************/
#ifndef WSN_EVENT_FLAGS_H_
#define WSN_EVENT_FLAGS_H_


typedef struct WSN_EFLAGS
{
	WSN_U32			eflags;
	LIST			block_list;
	WSN_OBJ_TYPE	obj_type;

}WSN_EFLAGS;

typedef WSN_U8	EFLAGS_OPT;
enum /** get option */
{
	EFLAGS_OPT_OR			= 0x00,
	EFLAGS_OPT_AND 			= 0x01,
	EFLAGS_OPT_OR_CLEAR		= 0x02,
	EFLAGS_OPT_AND_CLEAR	= 0x03,
};//EFLAGS_OPT
#define EFLAGS_OPT_MAX	0x03

/*****************user API******************/
extern WSN_ERR_NO wsn_eflags_init( WSN_EFLAGS *p_eflags, WSN_U32 init_eflags);
extern WSN_ERR_NO wsn_eflags_set( WSN_EFLAGS *p_eflags, WSN_U32 set_eflags, EFLAGS_OPT set_option );
extern WSN_ERR_NO wsn_eflags_get( WSN_EFLAGS *p_eflags, WSN_U32 ask_eflags, EFLAGS_OPT get_option, WSN_U32 wait_option );
#if( CONFIG_OBJ_DELETE > 0 )
extern WSN_ERR_NO wsn_eflags_delete( WSN_EFLAGS *p_eflags );
#endif
/*******************************************/


#endif/*WSN_EVENT_FLAGS_H_*/



