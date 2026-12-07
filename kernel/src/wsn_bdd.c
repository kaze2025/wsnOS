

#include "wsn_internal.h"

#if( CONFIG_BDD_PATTERN > 0 )

static WSN_BUS wsn_virtual_bus;

pDEV_OBJ search_dev_obj_by_name( WSN_U8 *name , WSN_U32 id, pDEV_OBJ bind_bus_obj_ptr )
{
	LIST *dev_list_head = &(bind_bus_obj_ptr->subdev_head);
	LIST *q;	
	pDEV_OBJ dev_obj_ptr;

	for( q = dev_list_head->next; q != dev_list_head; q = q->next ) {

		dev_obj_ptr = list_entry( q, DEV_OBJ, dev_list );
		if( wsn_strcmp( name, dev_obj_ptr->name ) != 0 ){
			continue;
		}
		if( dev_obj_ptr->id == id ){
			return dev_obj_ptr;
		}
	}
	return WSN_NULL;
}



pDEV_OBJ search_dev_obj( WSN_U8 *dev_path )
{
	WSN_U8 state = 0, dat, i = 0, getId = 0;
	WSN_U8 name[CONFIG_DEV_NAME_LEN_MAX];
	WSN_U8 id_str[4];
	WSN_U32 id = 0;
	WSN_BOOL err;
	pDEV_OBJ dev_obj_ptr;
	
	while( 1 ){
		
		dat = *dev_path++;
		switch( state ) {

		case 0:
			if( i < 5){
				name[i++] = dat;
			}
			else {
				name[i++] = dat;
				name[i] = '\0';

				if( wsn_strcmp( name, "/vbus/" ) == 0 ) {
					state = 1;
					dev_obj_ptr = &(wsn_virtual_bus.dev_obj);
					i = 0;  
				}
				else if( wsn_strcmp( name, "/vbus" ) == 0  ) {	
                    return &(wsn_virtual_bus.dev_obj);
				}
				else {
					return WSN_NULL;
				}
			}
			break;
		case 1:

			if( getId ) {

				if( i < 3 ) {
					id_str[i++] = dat;
					
				}
				else if( dat == '\0' ){
					id_str[i] = dat;
					if( wsn_str2int( id_str, &id ) == WSN_FALSE ) {
						return WSN_NULL;
					}
					else {
						return search_dev_obj_by_name( name, id, dev_obj_ptr);
					}
				}
				else if( dat == '/'){
					id_str[i] = '\0';
					if( wsn_str2int( id_str, &id ) == WSN_FALSE ) {
						return WSN_NULL;
					}
					else {
						dev_obj_ptr = search_dev_obj_by_name( name, id, dev_obj_ptr);
						if( dev_obj_ptr == WSN_NULL ) {
							return WSN_NULL;
						}
						else{
							getId = 0;
							i = 0;
							id = 0;
						}
					}					
				}
				else {
					return WSN_NULL;
				}
				break;
			}
			
			switch( dat ){

			case '\0':
				if( i == 0){
					return dev_obj_ptr; 	// "/vbus"
				} 
				

				name[i] = dat;
				return search_dev_obj_by_name( name, ~0, dev_obj_ptr);

			case '/':
				if( i == 0 ){
						
					return WSN_NULL;
				} 
				else {
					name[i] = '\0';
					dev_obj_ptr = search_dev_obj_by_name( name, ~0, dev_obj_ptr);
					if( dev_obj_ptr == WSN_NULL ) {
						return WSN_NULL;
					}
					else{
						i = 0;
					}					
				}
				break;
			case '-':
				if( i == 0 ) {
					return WSN_NULL;
				}
				else {
					name[i] = '\0';
					getId = 1;
					i = 0;
					id = 0;
				}
				break;
			default:
				name[i++] = dat;
				break;
			}
			break;
		default:
			break;
		}
	}
}



WSN_VOID bus_add_dev( pDEV_OBJ dev_obj_ptr,  pWSN_BUS bus_ptr )
{
	LIST *drv_list_head = &(bus_ptr->drv_head);
	LIST *q;
	pWSN_DRIVER drv_ptr;
	WSN_U32 err_num;
	CPU_SR_ALLOC();
	
	WSN_ENTER_CRITICAL();
	for( q = drv_list_head->next; q != drv_list_head; q = q->next ) {

		drv_ptr = list_entry( q, WSN_DRIVER, drv_list );

		if( wsn_strcmp( drv_ptr->name, dev_obj_ptr->name) == 0 ) {

			dev_obj_ptr->dev_drv = drv_ptr;
			drv_ptr->bind_dev_cnt++;
			
			if( drv_ptr->drv_type == TYPE_EVERY_TIME || drv_ptr->bind_dev_cnt == 1 ) {
				if( drv_ptr->install != WSN_NULL ) {
					/* 装驱动和报错都在临界区外：驱动可能阻塞，printf 也可能很慢 */
					WSN_EXIT_CRITICAL();
					err_num = drv_ptr->install(dev_obj_ptr);
					if( err_num != 0 ) {
						wsn_printf("! device:%s,id:%d, install driver err no.=%d", dev_obj_ptr->name,dev_obj_ptr->id, err_num );
					}
					WSN_ENTER_CRITICAL();
				}
			}
			WSN_EXIT_CRITICAL();
			return;
		}
	}
	WSN_EXIT_CRITICAL();
}

WSN_VOID bus_add_drv( pWSN_DRIVER drv_ptr,  pWSN_BUS bus_ptr )
{
	LIST *dev_list_head = &( (bus_ptr->dev_obj).subdev_head );
	LIST *q;
	pDEV_OBJ dev_obj_ptr;
	WSN_U32 err_num;
	CPU_SR_ALLOC();
	
	WSN_ENTER_CRITICAL();
	for( q = dev_list_head->next; q != dev_list_head; q = q->next ) {

		dev_obj_ptr = list_entry( q, DEV_OBJ, dev_list );
		
		if( wsn_strcmp( drv_ptr->name, dev_obj_ptr->name) == 0 ) {

			dev_obj_ptr->dev_drv = drv_ptr;
			drv_ptr->bind_dev_cnt++;

			if( drv_ptr->drv_type == TYPE_EVERY_TIME || drv_ptr->bind_dev_cnt == 1 ){
				if( drv_ptr->install != WSN_NULL ){
					
					WSN_EXIT_CRITICAL();
					err_num = drv_ptr->install(dev_obj_ptr);
					if( err_num != 0 ) {
						wsn_printf("! device:%s,id:%d, install driver err no.=%d", dev_obj_ptr->name,dev_obj_ptr->id, err_num );
					}
					WSN_ENTER_CRITICAL();

				}
			}
		}
	}
	WSN_EXIT_CRITICAL();
}

WSN_BOOL is_drv_exists( pWSN_BUS bind_bus_ptr,  pWSN_DRIVER drv_ptr )
{
	pWSN_DRIVER drv;
	LIST *q;
	LIST *head =  &(bind_bus_ptr->drv_head);	

	for( q = head->next; q != head; q = q->next ) {

		drv = list_entry( q, WSN_DRIVER, drv_list );

		if( wsn_strcmp( drv->name, drv_ptr->name ) == 0 ) {
			return WSN_TRUE;
		}
	}
	return WSN_FALSE;
}

WSN_BOOL is_dev_exists( pWSN_BUS bind_bus_ptr, pDEV_OBJ dev_obj_ptr )
{
	pDEV_OBJ dev_ptr;
	LIST *q;
	LIST *head =  &((bind_bus_ptr->dev_obj).subdev_head);

	for( q =head->next; q != head; q = q->next ) {
		
		dev_ptr = list_entry( q, DEV_OBJ, dev_list );
		if( wsn_strcmp( dev_obj_ptr->name, dev_ptr->name )== 0  ) {

			if( dev_obj_ptr->id == dev_ptr->id ) {
				return WSN_TRUE;
			}
		}
	}
	return WSN_FALSE;
}



WSN_VOID os_vbus_init( WSN_VOID )
{

	pWSN_BUS vbus_ptr = &wsn_virtual_bus;
	
	(vbus_ptr->dev_obj).type = OBJ_BUS;
	(vbus_ptr->dev_obj).id = ~0;	
	(vbus_ptr->dev_obj).dev_drv = WSN_NULL;
		
	wsn_strcpy( "vbus" , (vbus_ptr->dev_obj).name, wsn_strlen("vbus") );
	
	list_init( &((vbus_ptr->dev_obj).dev_list) );
	list_init( &((vbus_ptr->dev_obj).subdev_head) );
	list_init( &(vbus_ptr->drv_head) );
	vbus_ptr->bind_bus = WSN_NULL;

}
	
WSN_VOID wsn_bus_init( pWSN_BUS bus_ptr , WSN_U8 *name, WSN_U32 id, WSN_VOID *resource  )
{
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();


	(bus_ptr->dev_obj).type = OBJ_BUS;
	(bus_ptr->dev_obj).id = id;	
	(bus_ptr->dev_obj).dev_drv = WSN_NULL;
	wsn_strcpy( name, (bus_ptr->dev_obj).name, \
				wsn_strlen(name) > CONFIG_DEV_NAME_LEN_MAX - 1 ? \
				CONFIG_DEV_NAME_LEN_MAX - 1 : wsn_strlen(name) );
	list_init( &(bus_ptr->drv_head) );
	
	bus_ptr->resource = resource;
	bus_ptr->ops_data = WSN_NULL;
	list_init( &((bus_ptr->dev_obj).dev_list) );
	list_init( &((bus_ptr->dev_obj).subdev_head) );
	
	bus_ptr->bind_bus = WSN_NULL;
	bus_ptr->dev_ops = WSN_NULL;
	bus_ptr->open_count = 0;
	
	bus_ptr->open_mode = 0;

	
	WSN_EXIT_CRITICAL();
}

WSN_ERR_NO wsn_bus_register( pWSN_BUS bus_ptr, pWSN_DEV_OPERATION ops_ptr, WSN_U8 *bind_bus_path )
{
	pWSN_BUS bind_bus_ptr;
	pDEV_OBJ dev_obj_ptr;

	CPU_SR_ALLOC();

	if( (bus_ptr->dev_obj).type != OBJ_BUS )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();
	bus_ptr->dev_ops = ops_ptr;
	
	dev_obj_ptr = search_dev_obj( bind_bus_path );

	if( dev_obj_ptr == WSN_NULL ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_BUS_PATH;
	}
	if( dev_obj_ptr->type != OBJ_BUS ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_TYPE;
	}
	bind_bus_ptr = list_entry( dev_obj_ptr, WSN_BUS, dev_obj );

	if( is_dev_exists( bind_bus_ptr, &(bus_ptr->dev_obj) ) == WSN_TRUE ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! bus has be registered.\r\n");
		return WSN_ERR_EXISTS;
	}
	list_insert( &(dev_obj_ptr->subdev_head), &( (bus_ptr->dev_obj).dev_list ), 1);

	bus_ptr->bind_bus = bind_bus_ptr;
	bus_ptr->open_count = 0;

	
	WSN_EXIT_CRITICAL();
	bus_add_dev( &(bus_ptr->dev_obj), bind_bus_ptr );
	
	return WSN_ERR_NON;
}
//总线需要保证该总线上没有挂载驱动跟设备才可以卸载。
WSN_ERR_NO wsn_bus_unregister( pWSN_BUS bus_ptr )
{
	pWSN_BUS bind_bus_ptr;
	pWSN_DRIVER drv_ptr;
	WSN_U32 err_num;
	CPU_SR_ALLOC();	
	
	if( (bus_ptr->dev_obj).type != OBJ_BUS )
		return WSN_ERR_OBJ_TYPE;
	
	WSN_ENTER_CRITICAL();


	if( (bus_ptr->drv_head).next != &(bus_ptr->drv_head) || \
		((bus_ptr->dev_obj).subdev_head).next != &((bus_ptr->dev_obj).subdev_head)) {
		 WSN_EXIT_CRITICAL();
		 wsn_printf("! bus is busy and can't be unregister\r\n");
		 return WSN_ERR_BUS_BUSY;
	}
	
	//如果挂在的总线为空，直接退出
	bind_bus_ptr = bus_ptr->bind_bus;
	if( bind_bus_ptr == WSN_NULL ) {

		(bus_ptr->dev_obj).type = OBJ_NULL;
		(bus_ptr->dev_obj).dev_drv = WSN_NULL;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	
	//从父设备或总线的子设备列表里摘除
	list_remove( &((bus_ptr->dev_obj).dev_list) );

	//如果设备还没有驱动，直接返回
	drv_ptr = (bus_ptr->dev_obj).dev_drv;
	if( drv_ptr == WSN_NULL ) {

		(bus_ptr->dev_obj).type = OBJ_NULL;
		bus_ptr->bind_bus = WSN_NULL;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	
	drv_ptr->bind_dev_cnt--;	//驱动绑定的设备数减1 

	if( drv_ptr->drv_type == TYPE_EVERY_TIME || drv_ptr->bind_dev_cnt == 0 ) {
		if( drv_ptr->uninstall != WSN_NULL ) {
			
			WSN_EXIT_CRITICAL();
			err_num = drv_ptr->uninstall( &(bus_ptr->dev_obj) ) ;
			if( err_num != 0 ) {
				wsn_printf("! bus:%s,id:%d, uninstall driver err no.=%d\r\n", (bus_ptr->dev_obj).name,(bus_ptr->dev_obj).id, err_num );
			}
			WSN_ENTER_CRITICAL();

		}
	}
	(bus_ptr->dev_obj).type = OBJ_NULL;
	(bus_ptr->dev_obj).dev_drv = WSN_NULL;
	bus_ptr->bind_bus = WSN_NULL;
	
	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}


WSN_VOID wsn_dev_init( pWSN_DEVICE dev_ptr, WSN_U8 *name, WSN_U32 id, WSN_VOID *resource )
{
	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();	

	(dev_ptr->dev_obj).type = OBJ_DEVICE;
	(dev_ptr->dev_obj).id = id;	
	(dev_ptr->dev_obj).dev_drv = WSN_NULL;
	wsn_strcpy( name, (dev_ptr->dev_obj).name, \
				wsn_strlen(name) > CONFIG_DEV_NAME_LEN_MAX - 1 ? \
				CONFIG_DEV_NAME_LEN_MAX - 1 : wsn_strlen(name) );

	dev_ptr->resource = resource;
	
	dev_ptr->ops_data = WSN_NULL;

	list_init( &((dev_ptr->dev_obj).dev_list) );
	list_init( &((dev_ptr->dev_obj).subdev_head) );

	dev_ptr->bind_bus = WSN_NULL;
	dev_ptr->dev_ops = WSN_NULL;
	dev_ptr->open_count = 0;
	dev_ptr->ops_data = WSN_NULL;
	dev_ptr->open_mode = 0;
	
	WSN_EXIT_CRITICAL();
}

WSN_VOID wsn_ops_init( pWSN_DEV_OPERATION dev_ops_ptr, \
							DEV_OPEN_FUNC open_func, \
							DEV_CLOSE_FUNC close_func, \
							DEV_READ_FUNC read_func, \
							DEV_WRITE_FUNC write_func, \
							DEV_IOCTL_FUNC ioctl_func )
{

	CPU_SR_ALLOC();

	if( dev_ops_ptr ==  WSN_NULL )
		return;
	
	WSN_ENTER_CRITICAL();
	
	dev_ops_ptr->open = open_func;
	dev_ops_ptr->close = close_func;	
	dev_ops_ptr->ioctl = ioctl_func;
	dev_ops_ptr->read = read_func;
	dev_ops_ptr->write = write_func;
	
	WSN_EXIT_CRITICAL();

	return;
}


WSN_ERR_NO wsn_dev_register( pWSN_DEVICE dev_ptr, pWSN_DEV_OPERATION ops_ptr, WSN_U8 *bind_bus_path )
{
	pWSN_BUS bind_bus_ptr;
	pDEV_OBJ dev_obj_ptr;

	CPU_SR_ALLOC();

	if( (dev_ptr->dev_obj).type != OBJ_DEVICE )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();

	dev_ptr->dev_ops = ops_ptr;
	
	dev_obj_ptr = search_dev_obj( bind_bus_path );

	if( dev_obj_ptr == WSN_NULL ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_BUS_PATH;
	}
	if( dev_obj_ptr->type != OBJ_BUS ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_TYPE;
	}
	bind_bus_ptr = list_entry( dev_obj_ptr, WSN_BUS, dev_obj );

	if( is_dev_exists( bind_bus_ptr, &(dev_ptr->dev_obj) ) == WSN_TRUE ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! device has be registered.\r\n");
		return WSN_ERR_EXISTS;
	}
	list_insert( &(dev_obj_ptr->subdev_head), &( (dev_ptr->dev_obj).dev_list ), 1);

	dev_ptr->bind_bus = bind_bus_ptr;
	dev_ptr->open_count = 0;

	WSN_EXIT_CRITICAL();
	bus_add_dev( &(dev_ptr->dev_obj), bind_bus_ptr );

	wsn_printf("dev_ptr = %08x register seccuss\r\n", (WSN_U32)dev_ptr );
	
	

	return WSN_ERR_NON;

}


WSN_ERR_NO wsn_dev_unregister( pWSN_DEVICE dev_ptr )
{
	pWSN_BUS bind_bus_ptr;
	pWSN_DRIVER drv_ptr;
	WSN_U32 err_num;
	CPU_SR_ALLOC();	
	
	if( (dev_ptr->dev_obj).type != OBJ_DEVICE )
		return WSN_ERR_OBJ_TYPE;
	
	WSN_ENTER_CRITICAL();
	
	//如果挂在的总线为空，直接退出
	bind_bus_ptr = dev_ptr->bind_bus;
	if( bind_bus_ptr == WSN_NULL ) {

		(dev_ptr->dev_obj).type = OBJ_NULL;
		(dev_ptr->dev_obj).dev_drv = WSN_NULL;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	
	//从父设备或总线的子设备列表里摘除
	list_remove( &((dev_ptr->dev_obj).dev_list) );

	//如果设备还没有驱动，直接返回
	drv_ptr = (dev_ptr->dev_obj).dev_drv;
	if( drv_ptr == WSN_NULL ) {

		(dev_ptr->dev_obj).type = OBJ_NULL;
		dev_ptr->bind_bus = WSN_NULL;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	
	drv_ptr->bind_dev_cnt--;	//驱动绑定的设备数减1 

	if( drv_ptr->drv_type == TYPE_EVERY_TIME ||  drv_ptr->bind_dev_cnt == 0 ) {

		if( drv_ptr->uninstall != WSN_NULL ) {
			
			WSN_EXIT_CRITICAL();
			err_num = drv_ptr->uninstall( &(dev_ptr->dev_obj) );
			if( err_num != 0 ) {
				wsn_printf("! device:%s,id:%d, uninstall driver err no.=%d\r\n", (dev_ptr->dev_obj).name,(dev_ptr->dev_obj).id, err_num );
			}
			WSN_ENTER_CRITICAL();
		}
	}
		
	(dev_ptr->dev_obj).type = OBJ_NULL;
	(dev_ptr->dev_obj).dev_drv = WSN_NULL;
	dev_ptr->bind_bus = WSN_NULL;
	
	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}



WSN_VOID wsn_drv_init( pWSN_DRIVER drv_ptr, \
						DRIVER_TYPE drv_type, \
						DRV_INSTALL_FUNC install, \
						DRV_UNINSTALL_FUNC uninstall, \
						WSN_U8 *name )
{

	CPU_SR_ALLOC();

	WSN_ENTER_CRITICAL();	

	drv_ptr->type = OBJ_DRIVER;
	drv_ptr->drv_type = drv_type;
	wsn_strcpy( name, drv_ptr->name, \
				wsn_strlen(name) > CONFIG_DEV_NAME_LEN_MAX - 1 ? \
				CONFIG_DEV_NAME_LEN_MAX - 1 : wsn_strlen(name) );

	drv_ptr->bind_dev_cnt = 0;
	list_init( &(drv_ptr->drv_list) );
	drv_ptr->install = install;
	drv_ptr->uninstall = uninstall;	
	drv_ptr->bind_bus = WSN_NULL;

	WSN_EXIT_CRITICAL();

}

WSN_ERR_NO wsn_drv_register( pWSN_DRIVER drv_ptr, WSN_U8 *bind_bus_path )
{
	pWSN_BUS bind_bus_ptr;
	pDEV_OBJ dev_obj_ptr;

	CPU_SR_ALLOC();

	if( drv_ptr->type != OBJ_DRIVER )
		return WSN_ERR_OBJ_TYPE;

	WSN_ENTER_CRITICAL();
	
	dev_obj_ptr = search_dev_obj( bind_bus_path );

	if( dev_obj_ptr == WSN_NULL ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_BUS_PATH;
	}
	if( dev_obj_ptr->type != OBJ_BUS ) {
		WSN_EXIT_CRITICAL();
		return WSN_ERR_BIND_TYPE;
	}
	bind_bus_ptr = list_entry( dev_obj_ptr, WSN_BUS, dev_obj );

	if( is_drv_exists( bind_bus_ptr, drv_ptr ) == WSN_TRUE ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! driver has be registered.\r\n");
		return WSN_ERR_EXISTS;
	}

	list_insert( &(bind_bus_ptr->drv_head), &(drv_ptr->drv_list), 1);
	drv_ptr->bind_bus = bind_bus_ptr;
	drv_ptr->bind_dev_cnt = 0;
	WSN_EXIT_CRITICAL();
	bus_add_drv( drv_ptr, bind_bus_ptr );
	
	

	return WSN_ERR_NON;	
}

WSN_ERR_NO wsn_drv_unregister( pWSN_DRIVER drv_ptr )
{

	pWSN_BUS bind_bus_ptr;
	pDEV_OBJ dev_obj;
	LIST *q,*head;
	WSN_U32 err_num;
	CPU_SR_ALLOC();	
	
	if( drv_ptr->type != OBJ_DRIVER )
		return WSN_ERR_OBJ_TYPE;
	
	WSN_ENTER_CRITICAL();
	
	bind_bus_ptr = drv_ptr->bind_bus;
	if( bind_bus_ptr == WSN_NULL ) {

		drv_ptr->type = OBJ_NULL;
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}

	list_remove( &(drv_ptr->drv_list) );
	head = &( (bind_bus_ptr->dev_obj).subdev_head );

	for( q = head->next; q != head; q = q->next ) {

		dev_obj = list_entry( q, DEV_OBJ, dev_list );
		if( wsn_strcmp( dev_obj->name ,drv_ptr->name ) == 0 ) {
			
			drv_ptr->bind_dev_cnt--;
			if( drv_ptr->drv_type == TYPE_EVERY_TIME ||  drv_ptr->bind_dev_cnt == 0 ) {
				if( drv_ptr->uninstall != WSN_NULL ){
					WSN_EXIT_CRITICAL();
					err_num = drv_ptr->uninstall( dev_obj );
					if( err_num  != 0 ) {
						wsn_printf("! device:%s,id:%d, uninstall driver err no.=%d\r\n", dev_obj->name,dev_obj->id, err_num );
					}
					WSN_ENTER_CRITICAL();

				}
			}
			dev_obj->dev_drv = WSN_NULL;
		}
		if( drv_ptr->bind_dev_cnt == 0 )
			break;
	}

	drv_ptr->type = OBJ_NULL;
	drv_ptr->bind_bus = WSN_NULL;
	WSN_EXIT_CRITICAL();

	return WSN_ERR_NON;
}

	
/*************************************************************************
*
*return :
*		WSN_ERR_NON			:	dev open success
*		WSN_ERR_DEV_FID_NULL	:	dev_fid is invalid
*		WSN_ERR_PATH_INVALID	:	dev_path is invalid
*		WSN_ERR_DEV_OCCUPY	:	dev is opened
*		WSN_ERR_DEV_OPEN		:	open dev fail
*		WSN_ERR_OBJ_TYPE		:	obj type is wrong
*		WSN_ERR_OPS_NULL		:	dev's operations is hiatus
**************************************************************************/
WSN_ERR_NO dev_open( WSN_U8 *dev_path, WSN_U32 mode, DEV_OPEN_ID *dev_fid )
{
	pDEV_OBJ dev_obj_ptr = WSN_NULL;
	pWSN_DEVICE dev_ptr = WSN_NULL;
	WSN_U32 open_err_num = 0;

	CPU_SR_ALLOC();

	if ( dev_fid == WSN_NULL ) 
		return WSN_ERR_DEV_FID_NULL;
	
	WSN_ENTER_CRITICAL();

	*dev_fid = ~0;
	dev_obj_ptr = search_dev_obj( dev_path );
	if( dev_obj_ptr == WSN_NULL ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! dev_open() path invalid.\r\n");
		return WSN_ERR_PATH_INVALID;
	}

	if( dev_obj_ptr->type != OBJ_DEVICE && dev_obj_ptr->type != OBJ_BUS ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! dev_open() OBJ type not device or bus.\r\n");
		return WSN_ERR_OBJ_TYPE;
	}

	dev_ptr = list_entry( dev_obj_ptr, WSN_DEVICE, dev_obj );

	if( dev_ptr->dev_ops == WSN_NULL ) {

		WSN_EXIT_CRITICAL();
		wsn_printf("! dev_ptr->dev_ops == WSN_NULL.\r\n");
		return WSN_ERR_OPS_NULL;
	}

	if( dev_ptr->open_count > 0 ) {
		WSN_EXIT_CRITICAL();
		wsn_printf("! dev_ptr->open_count occupy\r\n");
		return WSN_ERR_DEV_OCCUPY;
	}
	

	dev_ptr->open_count++;
	dev_ptr->open_mode = mode;
	*dev_fid = (DEV_OPEN_ID)dev_ptr;

	WSN_EXIT_CRITICAL();

	if( dev_ptr->dev_ops->open == WSN_NULL )
		return WSN_ERR_NON;

	open_err_num = dev_ptr->dev_ops->open( dev_ptr );
	if( open_err_num != 0 ) {
		CPU_ENTER_CRITICAL();
		dev_ptr->open_count--;
		dev_ptr->open_mode = 0;
		*dev_fid = ~0;
		CPU_EXIT_CRITICAL();
		wsn_printf("! open dev fail : err no. = %d\r\n", open_err_num );
		return WSN_ERR_DEV_OPEN;
	}

	return WSN_ERR_NON;

}


WSN_ERR_NO	dev_ioctl(DEV_OPEN_ID dev_id, WSN_U32 cmd, WSN_VOID* arg )
{
	pWSN_DEVICE dev_ptr;
	WSN_ERR_NO err = WSN_ERR_NON;
	WSN_U32 ioc_err_num;
	CPU_SR_ALLOC();

	if( dev_id == WSN_NULL || dev_id == ~0 )
		return WSN_ERR_DEV_NOT_OPEN;

	WSN_ENTER_CRITICAL();

	dev_ptr = (pWSN_DEVICE)dev_id;

	if( dev_ptr->open_count == 0 ){
		err = WSN_ERR_DEV_NOT_OPEN;
	}
	else if( dev_ptr->dev_ops == WSN_NULL ) {
		err = WSN_ERR_OPS_NULL;		
	}

	WSN_EXIT_CRITICAL();

	if( err == WSN_ERR_NON ) {
        if( dev_ptr->dev_ops->ioctl == NULL ) {
            return 0;		
        }
		ioc_err_num = dev_ptr->dev_ops->ioctl( dev_ptr, cmd, arg );
		if( ioc_err_num != 0 ) {
			wsn_printf("! ioctl dev fail : err no. = %d\r\n ", ioc_err_num );
			err = WSN_ERR_DEV_IOCTL;
		}
	}
	return err;
	
}


WSN_ERR_NO	dev_write(DEV_OPEN_ID dev_id, WSN_U8 *data, WSN_U32 len )
{
	pWSN_DEVICE dev_ptr;
	WSN_ERR_NO err = WSN_ERR_NON;
	WSN_U32 wr_err_num;
	CPU_SR_ALLOC();

	if( dev_id == WSN_NULL || dev_id == ~0 )
		return WSN_ERR_DEV_NOT_OPEN;

	WSN_ENTER_CRITICAL();

	dev_ptr = (pWSN_DEVICE)dev_id;

	if( dev_ptr->open_count == 0 ){
		err = WSN_ERR_DEV_NOT_OPEN;
	}
	else if( dev_ptr->dev_ops == WSN_NULL ) {
		err = WSN_ERR_OPS_NULL;		
	}

	WSN_EXIT_CRITICAL();

	if( err == WSN_ERR_NON ) {
        if( dev_ptr->dev_ops->write == NULL ) {
                return 0;	
        }
		wr_err_num = dev_ptr->dev_ops->write( dev_ptr, data, len ) ;
		if( wr_err_num != 0 ) {
			wsn_printf("! write dev fail : err no. = %d\r\n ", wr_err_num );
			err = WSN_ERR_DEV_WRITE;
		}
	}
	return err;
	
}


WSN_ERR_NO	dev_read(DEV_OPEN_ID dev_id, WSN_U8 *data, WSN_U32 len )
{
	pWSN_DEVICE dev_ptr;
	WSN_ERR_NO err = WSN_ERR_NON;
	WSN_U32 rd_err_num;
	CPU_SR_ALLOC();

	if( dev_id == WSN_NULL || dev_id == ~0 )
		return WSN_ERR_DEV_NOT_OPEN;

	WSN_ENTER_CRITICAL();

	dev_ptr = (pWSN_DEVICE)dev_id;

	
	if( dev_ptr->open_count == 0 ){

		err = WSN_ERR_DEV_NOT_OPEN;
	}
	else if( dev_ptr->dev_ops == WSN_NULL ) {
		err = WSN_ERR_OPS_NULL;		
	}

	WSN_EXIT_CRITICAL();

	if( err == WSN_ERR_NON ) {
		if( dev_ptr->dev_ops->read == NULL) {
            return 0;
        }
		rd_err_num = dev_ptr->dev_ops->read( dev_ptr, data, len ) ;
		if( rd_err_num != 0 ) {
			wsn_printf("! read dev fail : err no. = %d\r\n ", rd_err_num );
			err = WSN_ERR_DEV_READ;
		}
	}

	return err;
	
}


WSN_ERR_NO dev_close( DEV_OPEN_ID dev_id )
{
	pWSN_DEVICE dev_ptr;
	WSN_U32 close_err_num;
	CPU_SR_ALLOC();
	
	if( dev_id == WSN_NULL || dev_id == ~0  ) {
		return WSN_ERR_NON;
	}
	
	WSN_ENTER_CRITICAL();

	dev_ptr = (pWSN_DEVICE)dev_id;


    if(dev_ptr->open_count == 0){        
		WSN_EXIT_CRITICAL();
		return 0;
    }
	if( (dev_ptr->dev_obj).type != OBJ_DEVICE &&  (dev_ptr->dev_obj.type != OBJ_BUS) ){
		WSN_EXIT_CRITICAL();
		return WSN_ERR_NON;
	}
	dev_ptr->open_count = 0;
	dev_ptr->open_mode = 0;

	WSN_EXIT_CRITICAL();
	
	if( dev_ptr->dev_ops->close == WSN_NULL )
		return WSN_ERR_NON;

	close_err_num = dev_ptr->dev_ops->close(dev_ptr);
	if( close_err_num != 0 ) {
		
		wsn_printf("! close dev fail : err no. = %d\r\n ", close_err_num );
		return WSN_ERR_DEV_CLOSE;		
	}
	return WSN_ERR_NON;

}


WSN_VOID os_bdd_init( WSN_VOID )
{
	os_vbus_init();

	
}


#endif 



