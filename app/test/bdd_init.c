/****************************************************************************************************
*  wsnOS - Copyright (c) 2013 by Shengnan Wu, All Rights Reserved
*
*  File: bdd_init.c
*
*  QQ : 493578882
*
* 描述：
* ============
*
****************************************************************************************************/
#include "wsn_api.h"

#if( CONFIG_BDD_PATTERN > 0 )


WSN_U16	led1_resource = GPIO_Pin_4;
WSN_U16	led2_resource = GPIO_Pin_5;
WSN_U16	led3_resource = GPIO_Pin_6;
WSN_U16	led4_resource = GPIO_Pin_7;

WSN_U32 ledbus_drv_install( struct DEV_OBJ* dev_obj_ptr )
{
	wsn_printf("device name : %s, id : %d install. driver name : %s\r\n", dev_obj_ptr->name, dev_obj_ptr->id, (dev_obj_ptr->dev_drv)->name );
	return 0;
}
WSN_U32 ledbus_drv_uninstall( struct DEV_OBJ* dev_obj_ptr )
{
	wsn_printf("device name : %s, id : %d uninstall. driver name : %s\r\n", dev_obj_ptr->name,dev_obj_ptr->id , (dev_obj_ptr->dev_drv)->name );
	return 0;
}


WSN_U32 led1to2_drv_install( struct DEV_OBJ* dev_obj_ptr )
{
    GPIO_InitTypeDef GPIO_InitStructure;
	pWSN_DEVICE dev = list_entry( dev_obj_ptr, WSN_DEVICE, dev_obj );
	WSN_U16 *resource = (WSN_U16 *)(dev->resource);

	wsn_printf("device name : %s, id : %d install. driver name : %s\r\n", dev_obj_ptr->name, dev_obj_ptr->id, (dev_obj_ptr->dev_drv)->name );

	GPIO_InitStructure.GPIO_Pin = *resource;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	return 0;
}

WSN_U32 led1to2_drv_uninstall( struct DEV_OBJ* dev_obj_ptr )
{
	wsn_printf("device name : %s, id : %d uninstall. driver name : %s\r\n", dev_obj_ptr->name,dev_obj_ptr->id , (dev_obj_ptr->dev_drv)->name );
	return 0;
}


WSN_U32 led3_drv_install( struct DEV_OBJ* dev_obj_ptr )
{

    GPIO_InitTypeDef GPIO_InitStructure;
	pWSN_DEVICE dev = list_entry( dev_obj_ptr, WSN_DEVICE, dev_obj );
	WSN_U16 *resource = (WSN_U16 *)(dev->resource);
	wsn_printf("device name : %s, id : %d install. driver name : %s\r\n", dev_obj_ptr->name, dev_obj_ptr->id, (dev_obj_ptr->dev_drv)->name );
	GPIO_InitStructure.GPIO_Pin = *resource;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_Init(GPIOA, &GPIO_InitStructure);
	return 0;
}
WSN_U32 led3_drv_uninstall( struct DEV_OBJ* dev_obj_ptr )
{
	wsn_printf("device name : %s, id : %d uninstall. driver name : %s\r\n", dev_obj_ptr->name,dev_obj_ptr->id , (dev_obj_ptr->dev_drv)->name );
	return 0;
}



WSN_U32 test_open( pWSN_DEVICE dev_ptr )
{
	GPIO_InitTypeDef GPIO_InitStructure;
	WSN_U16 *resource = (WSN_U16 *)(dev_ptr->resource);
	dev_ptr->ops_data = dev_ptr->resource;
	wsn_printf(" device %s is opened.\r\n", dev_ptr->dev_obj.name );
	
	if( wsn_strcmp( dev_ptr->dev_obj.name, "led4" ) == 0 ) {
		
		GPIO_InitStructure.GPIO_Pin = *resource;
		GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
		GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
		GPIO_Init(GPIOA, &GPIO_InitStructure);
	}	
	return 0;
}

WSN_U32 test_close( pWSN_DEVICE dev_ptr )
{
	GPIO_InitTypeDef GPIO_InitStructure;
	WSN_U16 *resource = (WSN_U16 *)(dev_ptr->resource);
	dev_ptr->ops_data = dev_ptr->resource;
	
	wsn_printf(" device %s is closed.\r\n", dev_ptr->dev_obj.name );

	if( wsn_strcmp( dev_ptr->dev_obj.name, "led4" ) == 0 ) {
		
		GPIO_InitStructure.GPIO_Pin = *resource;
		GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
		GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
		GPIO_Init(GPIOA, &GPIO_InitStructure);
	}	

	return 0;
}

WSN_U32 test_ioctl( pWSN_DEVICE dev_ptr, WSN_U32 cmd, WSN_VOID* arg)
{
	WSN_U16 *LED = (WSN_U16 *)(dev_ptr->ops_data);

	if( cmd == 1) {
		 GPIO_SetBits(GPIOA, *LED);
	}
	else {
		GPIO_ResetBits(GPIOA, *LED);
	}
	return 0;
}




WSN_VOID wsn_led_bdd_init()
{

	pWSN_DRIVER ledbus_drv_ptr = (pWSN_DRIVER)wsn_mem_alloc( wsn_sizeof(WSN_DRIVER) );
	pWSN_DRIVER led1to2_drv_ptr = (pWSN_DRIVER)wsn_mem_alloc( wsn_sizeof(WSN_DRIVER) );
	pWSN_DRIVER led3_drv_ptr = (pWSN_DRIVER)wsn_mem_alloc( wsn_sizeof(WSN_DRIVER) );
	
	pWSN_BUS  ledbus_bus_ptr = (pWSN_BUS)wsn_mem_alloc( wsn_sizeof(WSN_BUS) );
	pWSN_DEVICE virtual_dev_ptr = (pWSN_DEVICE)wsn_mem_alloc( wsn_sizeof(WSN_DEVICE) );
	pWSN_DEVICE led1_dev_ptr = (pWSN_DEVICE)wsn_mem_alloc( wsn_sizeof(WSN_DEVICE) );
	pWSN_DEVICE led2_dev_ptr = (pWSN_DEVICE)wsn_mem_alloc( wsn_sizeof(WSN_DEVICE) );
	pWSN_DEVICE led3_dev_ptr = (pWSN_DEVICE)wsn_mem_alloc( wsn_sizeof(WSN_DEVICE) );
	pWSN_DEVICE led4_dev_ptr = (pWSN_DEVICE)wsn_mem_alloc( wsn_sizeof(WSN_DEVICE) );
	pWSN_DEV_OPERATION ops_ptr = (pWSN_DEV_OPERATION)wsn_mem_alloc( wsn_sizeof(WSN_DEV_OPERATION) );

	wsn_ops_init(ops_ptr,test_open,test_close,test_ioctl);

	wsn_drv_init( ledbus_drv_ptr, TYPE_ONLY_ONCE, ledbus_drv_install, ledbus_drv_uninstall, "ledbus");
	wsn_drv_register( ledbus_drv_ptr, "/vbus/" );
	wsn_bus_init( ledbus_bus_ptr, "ledbus", 1, WSN_NULL );	
	wsn_bus_register( ledbus_bus_ptr, "/vbus" );

	wsn_dev_init( virtual_dev_ptr,"virtual_dev",~0, WSN_NULL);
	wsn_dev_register( virtual_dev_ptr, ops_ptr, "/vbus");



	wsn_drv_init( led1to2_drv_ptr, TYPE_EVERY_TIME, led1to2_drv_install, led1to2_drv_uninstall, "led1to2");	
	wsn_drv_register( led1to2_drv_ptr, "/vbus/ledbus-001");


	wsn_dev_init( led1_dev_ptr,"led1to2", 1, (WSN_VOID *)&led1_resource );
	wsn_dev_init( led2_dev_ptr,"led1to2", 2, (WSN_VOID *)&led2_resource );
	wsn_dev_init( led3_dev_ptr,"led3", ~0, (WSN_VOID *)&led3_resource );
	wsn_dev_init( led4_dev_ptr,"led4", ~0, (WSN_VOID *)&led4_resource );
	

	wsn_dev_register( led1_dev_ptr, ops_ptr, "/vbus/ledbus-001");
	wsn_dev_register( led2_dev_ptr, ops_ptr, "/vbus/ledbus-001");
	wsn_dev_register( led3_dev_ptr, ops_ptr, "/vbus/ledbus-001");
	wsn_dev_register( led4_dev_ptr, ops_ptr, "/vbus/ledbus-001");
	
	wsn_drv_init( led3_drv_ptr, TYPE_ONLY_ONCE, led3_drv_install, led3_drv_uninstall, "led3");	
	wsn_drv_register( led3_drv_ptr, "/vbus/ledbus-001");


}

#endif

