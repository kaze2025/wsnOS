

#ifndef WSN_BDD_H_
#define WSN_BDD_H_



enum
{
	O_RDONLY	= ( 0<<1 | 1<<0 ),	//only can read
	O_WRONLY	= ( 1<<1 | 0<<0 ),	//only can write
	O_RDWR		= ( 1<<0 | 1<<1 ),	//can read and write	
	O_NONBLOCK		= ( 1<<2 ),			//not block
};

#define CAN_RD( mode )		(mode & O_RDONLY == O_RDONLY )
#define	CAN_WR( mode )		(mode & O_WRONLY == O_WRONLY )
#define CAN_BLOCK( mode )	(mode & O_NONBLOCK != O_NONBLOCK )


struct WSN_DRIVER;
struct WSN_DEVICE;
struct DEV_OBJ;
struct WSN_DEV_OPERATION;

typedef enum
{
	//当驱动的第一个对应设备被注册时，调用加载程序。
	//当驱动的最后一个设备被注销时，调用卸载程序。
	TYPE_ONLY_ONCE,
	//每注册一个设备，驱动的加载程序被调用一次
	//每注销一个设备，驱动的卸载程序被调用一次
	TYPE_EVERY_TIME,	
}DRIVER_TYPE;



typedef WSN_ADDR	DEV_OPEN_ID;
#define DEV_OPEN_ID_INVALID     (~0)
typedef WSN_U32 	(*DRV_INSTALL_FUNC)( struct DEV_OBJ* );	
typedef WSN_U32 	(*DRV_UNINSTALL_FUNC)( struct DEV_OBJ* );	
typedef WSN_U32		(*DEV_OPEN_FUNC)( struct WSN_DEVICE* );
typedef WSN_U32		(*DEV_CLOSE_FUNC)( struct WSN_DEVICE* );
typedef WSN_U32		(*DEV_READ_FUNC)( struct WSN_DEVICE*, WSN_U8 *data, WSN_U32 len );
typedef WSN_U32		(*DEV_WRITE_FUNC)( struct WSN_DEVICE*, WSN_U8 *data, WSN_U32 len );

typedef WSN_U32		(*DEV_IOCTL_FUNC)( struct WSN_DEVICE* , WSN_U32, WSN_VOID*);


#define DEV_DEV_ID_INVALID     (~0)
typedef struct DEV_OBJ
{
	WSN_OBJ_TYPE 			type;
	WSN_U32					id;	
	struct WSN_DRIVER		*dev_drv;
	WSN_U8					name[CONFIG_DEV_NAME_LEN_MAX];
	LIST 					dev_list;
	LIST					subdev_head;	//only use for bus, not use for device
}DEV_OBJ, *pDEV_OBJ;




typedef struct WSN_DEVICE
{
	DEV_OBJ						dev_obj;
	LIST 			        	drv_head;
	struct WSN_DEVICE				*bind_bus;
	WSN_VOID 					*resource;	//作为发送给加载驱动时的资源
	
	WSN_U32						open_count;	//被打开计数	
	struct WSN_DEV_OPERATION	*dev_ops;
	WSN_VOID 					*ops_data;
	WSN_U32						open_mode;
}WSN_DEVICE, *pWSN_DEVICE;

#define WSN_BUS     WSN_DEVICE
#define pWSN_BUS    pWSN_DEVICE
#define _WSN_BUS    _WSN_DEVICE

typedef struct WSN_DRIVER
{
	WSN_OBJ_TYPE			type;
	DRIVER_TYPE				drv_type;
	WSN_U8					name[CONFIG_DEV_NAME_LEN_MAX];
	WSN_U32					bind_dev_cnt;
	LIST					drv_list;
	DRV_INSTALL_FUNC 		install;
	DRV_UNINSTALL_FUNC		uninstall;
	pWSN_BUS				bind_bus;
	
}WSN_DRIVER, *pWSN_DRIVER;


typedef struct WSN_DEV_OPERATION
{
	WSN_U32		(*open)( pWSN_DEVICE );
	WSN_U32		(*close)( pWSN_DEVICE );
	WSN_U32 	(*ioctl)( pWSN_DEVICE, WSN_U32 cmd, WSN_VOID* arg);
	WSN_U32		(*write)( pWSN_DEVICE, WSN_U8 *data, WSN_U32 len );
	WSN_U32		(*read)( pWSN_DEVICE,  WSN_U8 *data, WSN_U32 len );

}WSN_DEV_OPERATION, *pWSN_DEV_OPERATION;



extern WSN_VOID os_vbus_init( WSN_VOID );
extern WSN_VOID wsn_bus_init( pWSN_BUS bus_ptr , WSN_U8 *name, WSN_U32 id, WSN_VOID *resource  );
extern WSN_VOID wsn_dev_init( pWSN_DEVICE dev_ptr, WSN_U8 *name, WSN_U32 id, WSN_VOID *resource  );
extern WSN_VOID wsn_ops_init( pWSN_DEV_OPERATION dev_ops_ptr, DEV_OPEN_FUNC open_func, DEV_CLOSE_FUNC close_func, DEV_READ_FUNC read_func, DEV_WRITE_FUNC write_func, DEV_IOCTL_FUNC ioctl_func );
extern WSN_VOID wsn_drv_init( pWSN_DRIVER drv_ptr, DRIVER_TYPE drv_type, DRV_INSTALL_FUNC install, DRV_UNINSTALL_FUNC uninstall, WSN_U8 *name );
extern WSN_ERR_NO wsn_bus_register( pWSN_BUS bus_ptr, pWSN_DEV_OPERATION ops_ptr, WSN_U8 *bind_bus_path );
extern WSN_ERR_NO wsn_dev_register( pWSN_DEVICE dev_ptr, pWSN_DEV_OPERATION ops_ptr, WSN_U8 *bind_bus_path );
extern WSN_ERR_NO wsn_dev_unregister( pWSN_DEVICE dev_ptr );
extern WSN_ERR_NO wsn_drv_register( pWSN_DRIVER drv_ptr, WSN_U8 *bind_bus_path );

extern WSN_ERR_NO 	dev_open( WSN_U8 *dev_path, WSN_U32 mode, DEV_OPEN_ID *dev_fid );
extern WSN_ERR_NO	dev_ioctl(DEV_OPEN_ID dev_id, WSN_U32 cmd, WSN_VOID* arg);
extern WSN_ERR_NO	dev_write(DEV_OPEN_ID dev_id, WSN_U8 *data, WSN_U32 len );
extern WSN_ERR_NO	dev_read(DEV_OPEN_ID dev_id, WSN_U8 *data, WSN_U32 len );
extern WSN_ERR_NO 	dev_close( DEV_OPEN_ID dev_id );



#endif //WSN_BDD_H_


