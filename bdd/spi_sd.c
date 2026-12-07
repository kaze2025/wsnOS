
#include "wsn_internal.h"



#if( CONFIG_SD_SPI > 0 )

#define	SECTOR_SIZE		512

static WSN_DRIVER spi_sd_drv;
static WSN_DEVICE spi_sd_dev;
static WSN_DEV_OPERATION  spi_sd_ops;



typedef struct SPI_SD_OPS_DATA
{
	pWSN_MSG_QUEUE rd_mqueue_ptr;
	pWSN_MSG_QUEUE wr_mqueue_ptr;	
	pWSN_IRQ_HANDLER rd_irq_hdl_ptr;
	pWSN_IRQ_HANDLER wr_irq_hdl_ptr;
	WSN_U32			rdwr_sector_num;
}SPI_SD_OPS_DATA, *pSPI_SD_OPS_DATA;




static WSN_U32 	spi_sd_install( struct DEV_OBJ* dev_obj_ptr )
{
	SD_SPI_Init();	
	wsn_printf("spi sd card install success...\r\n");
	return 0;
}


static WSN_U32 	spi_sd_uninstall( struct DEV_OBJ* dev_obj_ptr )
{
	SPI_Cmd( SPI3, DISABLE );	
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI3, DISABLE );
	GPIO_PinRemapConfig(GPIO_Remap_SPI3 ,DISABLE);
	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC|RCC_APB2Periph_GPIOA, DISABLE);
	wsn_printf("spi sd card uninstall success...\r\n");
 	return 0;
}


static WSN_VOID spi_sd_read_early( WSN_U8 irq_num, WSN_VOID *irq_arg )
{
	wsn_printf("spi_sd_read_early...\r\n");
}
static WSN_VOID spi_sd_read_later( WSN_U8 irq_num, WSN_VOID *irq_arg )
{
	wsn_printf("spi_sd_read_later...\r\n");

}

static WSN_VOID spi_sd_write_early( WSN_U8 irq_num, WSN_VOID *irq_arg )
{
	wsn_printf("spi_sd_write_early...\r\n");

}
static WSN_VOID spi_sd_write_later( WSN_U8 irq_num, WSN_VOID *irq_arg )
{
	wsn_printf("spi_sd_write_later...\r\n");

}

static WSN_U32	sd_open( struct WSN_DEVICE* dev_ptr )
{
	WSN_U8 cnt = 0;
	pSPI_SD_OPS_DATA ops_data_ptr;
	
	ops_data_ptr = (pSPI_SD_OPS_DATA)wsn_mem_alloc( wsn_sizeof( SPI_SD_OPS_DATA ) );
	if( ops_data_ptr == WSN_NULL ) {
		wsn_printf("! alloc ops data fail.\r\n");
		return 1;
	}

	if( CAN_RD( dev_ptr->open_mode ) ) {

		ops_data_ptr->rd_mqueue_ptr = (pWSN_MSG_QUEUE)wsn_mem_alloc( wsn_sizeof( WSN_MSG_QUEUE ) );	
		if( ops_data_ptr->rd_mqueue_ptr == WSN_NULL ) {
			wsn_printf("! alloc read msg quque fail.\r\n");
			goto free_rd_mqueue;
		}
		ops_data_ptr->rd_irq_hdl_ptr = (pWSN_IRQ_HANDLER)wsn_mem_alloc( wsn_sizeof( WSN_IRQ_HANDLER ) );	
		if( ops_data_ptr->rd_irq_hdl_ptr == WSN_NULL ) {
			wsn_printf("! alloc read irq handler fail.\r\n");
			goto free_rd_irq_hdl;
		}
		
		wsn_mqueue_init( ops_data_ptr->rd_mqueue_ptr , MQUEUE_PLACE_BY_FIFO );
		//irq_handler_init( ops_data_ptr->rd_irq_hdl_ptr, spi_sd_read_early, spi_sd_read_later, WSN_NULL );
		//wsn_irq_request( SPI_SD_RX_IRQ, WSN_NULL, ops_data_ptr->rd_irq_hdl_ptr );
	}

	if( CAN_WR( dev_ptr->open_mode ) ) {

		ops_data_ptr->wr_mqueue_ptr = (pWSN_MSG_QUEUE)wsn_mem_alloc( wsn_sizeof( WSN_MSG_QUEUE ) );	
		if( ops_data_ptr->wr_mqueue_ptr == WSN_NULL ) {
			wsn_printf("! alloc write msg quque fail.\r\n");
			goto free_wr_mqueue;
		}
		ops_data_ptr->wr_irq_hdl_ptr = (pWSN_IRQ_HANDLER)wsn_mem_alloc( wsn_sizeof( WSN_IRQ_HANDLER ) );	
		if( ops_data_ptr->wr_irq_hdl_ptr == WSN_NULL ) {
			wsn_printf("! alloc write irq handler fail.\r\n");
			goto free_wr_irq_hdl;
		}
		
		wsn_mqueue_init( ops_data_ptr->wr_mqueue_ptr , MQUEUE_PLACE_BY_FIFO );
		//irq_handler_init( ops_data_ptr->wr_irq_hdl_ptr, spi_sd_write_early, spi_sd_write_later, WSN_NULL );
		//wsn_irq_request( SPI_SD_TX_IRQ, WSN_NULL, ops_data_ptr->wr_irq_hdl_ptr );
	}	

	ops_data_ptr->rdwr_sector_num = 0;

	while( cnt++ < 5 ){
		if( SD_Initialize() == 0 ){
			dev_ptr->ops_data = (WSN_VOID *)ops_data_ptr;
//			wsn_printf("SD card open success...\r\n");
			return 0;
		}
	}

	wsn_printf("! SD card open fail...\r\n");
		
free_wr_irq_hdl:
	wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->wr_irq_hdl_ptr) );
free_wr_mqueue:
	wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->wr_mqueue_ptr) );
free_rd_irq_hdl:
	wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->rd_irq_hdl_ptr) );
free_rd_mqueue:
	wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->rd_mqueue_ptr) );	
	wsn_mem_free( (WSN_U8 * *)&ops_data_ptr );	
	return 1;
}



static WSN_U32	sd_ioctl( struct WSN_DEVICE* dev_ptr, WSN_U32 cmd, WSN_VOID* arg )
{
	pSPI_SD_OPS_DATA ops_data_ptr = (pSPI_SD_OPS_DATA)dev_ptr->ops_data;

	switch( cmd ) {

	case 0:
		ops_data_ptr->rdwr_sector_num = (WSN_U32)arg;
		break;
	default:
		break;

	}

	return 0;
}

static WSN_U32 sd_read_disk( struct WSN_DEVICE* dev_ptr, WSN_U8 *data, WSN_U32 len )
{
	CPU_SR_ALLOC();
	pSPI_SD_OPS_DATA ops_data_ptr = (pSPI_SD_OPS_DATA)dev_ptr->ops_data;
	WSN_U32	count = len/SECTOR_SIZE + ( len%SECTOR_SIZE ) ? 1 : 0;

//	wsn_printf( "sd_read_disk sector NO. = %d, count = %d...\r\n", ops_data_ptr->rdwr_sector_num, count );

	WSN_ENTER_CRITICAL();

	SD_ReadDisk(data, ops_data_ptr->rdwr_sector_num, count );
	ops_data_ptr->rdwr_sector_num = ops_data_ptr->rdwr_sector_num + count;

	WSN_EXIT_CRITICAL();

	return 0;

}

static WSN_U32 sd_write_disk( struct WSN_DEVICE* dev_ptr, WSN_U8 *data, WSN_U32 len )
{
	CPU_SR_ALLOC();
	pSPI_SD_OPS_DATA ops_data_ptr = (pSPI_SD_OPS_DATA)dev_ptr->ops_data;
	WSN_U32	count = len/SECTOR_SIZE;
//	wsn_printf( "sd_write_disk sector NO. = %d, count = %d...\r\n", ops_data_ptr->rdwr_sector_num, count );

	WSN_ENTER_CRITICAL();

	SD_WriteDisk(data, ops_data_ptr->rdwr_sector_num, count );
	ops_data_ptr->rdwr_sector_num = ops_data_ptr->rdwr_sector_num + count;

	WSN_EXIT_CRITICAL();

	return 0;

}
static WSN_U32	sd_close( struct WSN_DEVICE* dev_ptr )
{
	pSPI_SD_OPS_DATA ops_data_ptr = (pSPI_SD_OPS_DATA)(dev_ptr->ops_data);

	if( ops_data_ptr->rd_irq_hdl_ptr != WSN_NULL ) {
		wsn_irq_free( SPI_SD_RX_IRQ, WSN_NULL);
		wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->rd_irq_hdl_ptr) );
	}
	if( ops_data_ptr->rd_mqueue_ptr != WSN_NULL ) {
		wsn_mqueue_delete( ops_data_ptr->rd_mqueue_ptr );
		wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->rd_mqueue_ptr) );
	}
	if( ops_data_ptr->wr_irq_hdl_ptr != WSN_NULL ) {
		wsn_irq_free( SPI_SD_TX_IRQ, WSN_NULL);
		wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->wr_irq_hdl_ptr) );		
	}
	if( ops_data_ptr->wr_mqueue_ptr != WSN_NULL ) {
		wsn_mqueue_delete( ops_data_ptr->wr_mqueue_ptr );
		wsn_mem_free( (WSN_U8 * *)&(ops_data_ptr->wr_mqueue_ptr) );
	}

	wsn_mem_free( (WSN_U8 * *)&ops_data_ptr );

//	wsn_printf("SD card close success...\r\n");

	return 0;

}	

WSN_VOID spi_sd_bdd_init( WSN_VOID )
{
//	wsn_irq_register( SPI_SD_RX_IRQ, SPI_SD_RX_IRQ, irq_enable, irq_disable, IRQ_UNIQUE );
//	wsn_irq_register( SPI_SD_TX_IRQ, SPI_SD_TX_IRQ, irq_enable, irq_disable, IRQ_UNIQUE );

	wsn_drv_init( &spi_sd_drv, TYPE_ONLY_ONCE, spi_sd_install, spi_sd_uninstall, "spi_sd" );
	wsn_drv_register( &spi_sd_drv, "/vbus" );
	wsn_dev_init( &spi_sd_dev, "spi_sd", ~0, WSN_NULL );
	wsn_ops_init( &spi_sd_ops, sd_open, sd_close,sd_read_disk,sd_write_disk, sd_ioctl );
	wsn_dev_register( &spi_sd_dev, &spi_sd_ops,  "/vbus" );

}

#endif






