#ifndef _SD_DRIVER_H_
#define _SD_DRIVER_H_


/* SPI总线速度设置*/
#define SPI_SPEED_LOW   0
#define SPI_SPEED_MID   1
#define SPI_SPEED_HIGH  2
/* SD传输数据结束后是否释放总线宏定义 */
#define NO_RELEASE      0
#define RELEASE         1





/* Private function prototypes -----------------------------------------------*/
extern void SPI_Configuration(void);
extern void SPI_SetSpeed(u8 SpeedSet);
extern u8 SPI_ReadWriteByte(u8 TxData);                //SPI总线读写一个字节

extern void SPI3_IRQHandler(void);

#endif
